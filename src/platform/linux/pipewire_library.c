#include "pipewire_library.h"

#include <pipewire/pipewire.h>
#include <spa/support/log-impl.h>

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The default journal logger leaves libsystemd's process-global socket open
// after pw_deinit. Keep library diagnostics on the already-owned stderr instead
// of allowing demand to acquire a persistent journal/file logging descriptor.
static struct layerc_pw_log {
  struct spa_log log;
  struct spa_log_methods methods;
} layerc_log;

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static unsigned leases;
// Stays loaded once found: its threads and plugins do not survive an unload.
static void *library;
static __typeof__(pw_get_library_version) *library_version;
static __typeof__(pw_log_set) *log_set;
static __typeof__(pw_init) *init;
static __typeof__(pw_deinit) *deinit;

// ISO C has no conversion from an object pointer to a function pointer.
static int find(void *function, const char *name) {
  void *const symbol = dlsym(library, name);
  memcpy(function, &symbol, sizeof(symbol));
  return symbol != NULL;
}

static const char *load(void) {
  if (library) return NULL;
  // Capture links the library directly; this then finds the same copy.
  library = dlopen("libpipewire-0.3.so.0", RTLD_NOW | RTLD_LOCAL);
  if (!library) return "pipewire_library_missing";
  if (find(&library_version, "pw_get_library_version") && find(&log_set, "pw_log_set") &&
      find(&init, "pw_init") && find(&deinit, "pw_deinit"))
    return NULL;
  dlclose(library);
  library = NULL;
  return "pipewire_library_unusable";
}

static const char *check(unsigned major, unsigned minor, const char *too_old) {
  unsigned found_major = 0, found_minor = 0;
  if (sscanf(library_version(), "%u.%u", &found_major, &found_minor) != 2 || found_major < major ||
      (found_major == major && found_minor < minor))
    return too_old;
  // Custom client configs may execute programs or enable data-loop threads.
  // Refuse that override rather than changing the process-wide environment.
  const char *config = getenv("PIPEWIRE_CONFIG_NAME");
  if (config && strcmp(config, "null") != 0) return "pipewire_config_override";
  return NULL;
}

int layerc_pw_library_acquire(unsigned major, unsigned minor, const char *too_old,
                              const char **reason) {
  pthread_mutex_lock(&mutex);
  const char *failed = load();
  if (!failed) failed = check(major, minor, too_old);
  if (!failed && leases++ == 0) {
    // Only here: replacing the logger while another lease logs is a race.
    layerc_log = (struct layerc_pw_log)SPA_LOG_IMPL_INIT(layerc_log);
    log_set(&layerc_log.log);
    init(NULL, NULL);
  }
  pthread_mutex_unlock(&mutex);
  *reason = failed;
  return failed ? -1 : 0;
}

void layerc_pw_library_release(void) {
  pthread_mutex_lock(&mutex);
  // PipeWire 0.3.49 and later frees its global resources here.
  if (leases > 0 && --leases == 0) deinit();
  pthread_mutex_unlock(&mutex);
}

void *layerc_pw_library_symbol(const char *name) { return dlsym(library, name); }
