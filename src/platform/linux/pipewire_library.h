#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// The one owner of PipeWire's process-wide state: its initialization and its
// logger. Screen capture and sound cues each hold a lease while they use the
// library, from any thread. The library's globals are set up for the first
// lease and freed after the last.

// Returns 0 with a lease, or -1 with a static reason. `too_old` is the reason
// for a library older than major.minor.
int layerc_pw_library_acquire(unsigned major, unsigned minor, const char *too_old,
                              const char **reason);
void layerc_pw_library_release(void);

// A function of the library, or null. Only while a lease is held. Lets a
// program use PipeWire without needing it to start.
void *layerc_pw_library_symbol(const char *name);

#ifdef __cplusplus
}
#endif
