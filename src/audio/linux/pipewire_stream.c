#include "pipewire_stream.h"
#include "pipewire_library.h"

#include <pipewire/pipewire.h>
#include <pipewire/impl.h>
#include <spa/param/audio/format-utils.h>
#include <spa/pod/builder.h>

#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define RATE LAYERC_PW_PLAYBACK_RATE
#define NANOSECONDS 1000000000ll
// Frames kept ready beyond the one block PipeWire takes next: the audio
// thread's time to refill, 20 ms.
#define RESERVE 960u
#define MAX_BLOCK 8192u
// A power of two, clear of RESERVE + MAX_BLOCK.
#define RING 16384u

// The library is loaded on demand, so none of these may be linked.
#define FUNCTIONS(X)                                                                               \
  X(pw_thread_loop_new)                                                                            \
  X(pw_thread_loop_destroy)                                                                        \
  X(pw_thread_loop_get_loop)                                                                       \
  X(pw_thread_loop_start)                                                                          \
  X(pw_thread_loop_stop)                                                                           \
  X(pw_properties_new)                                                                             \
  X(pw_context_new)                                                                                \
  X(pw_context_destroy)                                                                            \
  X(pw_context_add_spa_lib)                                                                        \
  X(pw_context_load_module)                                                                        \
  X(pw_context_connect)                                                                            \
  X(pw_core_disconnect)                                                                            \
  X(pw_stream_new)                                                                                 \
  X(pw_stream_destroy)                                                                             \
  X(pw_stream_add_listener)                                                                        \
  X(pw_stream_connect)                                                                             \
  X(pw_stream_get_time_n)                                                                          \
  X(pw_stream_dequeue_buffer)                                                                      \
  X(pw_stream_queue_buffer)

struct functions {
#define DECLARE(name) __typeof__(name) *name;
  FUNCTIONS(DECLARE)
#undef DECLARE
};

struct layerc_pw_playback {
  struct functions pw;
  struct pw_thread_loop *loop;
  struct pw_context *context;
  struct pw_core *core;
  struct pw_stream *stream;
  struct spa_hook core_listener, stream_listener;
  bool core_hooked, connected; // connected: loop thread only
  int event_fd;

  _Atomic(const char *) lost;
  // Positions only grow; their difference is what the ring holds. The audio
  // thread moves `written`, PipeWire's data thread `taken`.
  _Atomic uint64_t written, taken;
  // How much PipeWire takes at a time; 0 until it first asks.
  _Atomic uint32_t block;
  // When the frame at position 0 would have been heard. It moves on whenever
  // the ring runs dry.
  _Atomic int64_t origin;
  float ring[RING];
};

static void notify(struct layerc_pw_playback *self) {
  const uint64_t one = 1;
  // Fails only when the counter is full, and then it is readable already.
  const ssize_t ignored = write(self->event_fd, &one, sizeof(one));
  (void)ignored;
}

static void lose(struct layerc_pw_playback *self, const char *reason) {
  const char *none = NULL;
  // The first reason is the cause; later ones follow from it.
  if (atomic_compare_exchange_strong(&self->lost, &none, reason)) notify(self);
}

static void core_error(void *data, uint32_t id, int seq, int result, const char *message) {
  (void)seq;
  (void)message;
  if (id == PW_ID_CORE || result == -EPIPE || result == -ECONNRESET)
    lose(data, "pipewire_connection_lost");
}

static void state_changed(void *data, enum pw_stream_state old, enum pw_stream_state state,
                          const char *message) {
  (void)old;
  (void)message;
  struct layerc_pw_playback *self = data;
  if (state == PW_STREAM_STATE_ERROR || (self->connected && state == PW_STREAM_STATE_UNCONNECTED))
    lose(self, "pipewire_stream_lost");
  if (state >= PW_STREAM_STATE_PAUSED) self->connected = true;
}

static int64_t now(void) {
  struct timespec time;
  clock_gettime(CLOCK_MONOTONIC, &time);
  return time.tv_sec * NANOSECONDS + time.tv_nsec;
}

static int64_t duration_of(uint64_t frames) {
  // In two parts, so that a stream open for days cannot overflow.
  return (int64_t)(frames / RATE) * NANOSECONDS + (int64_t)(frames % RATE) * NANOSECONDS / RATE;
}

// On PipeWire's data thread: when a frame handed over from now on is heard.
static int64_t next_heard_at(struct layerc_pw_playback *self) {
  struct pw_time time = {0};
  if (self->pw.pw_stream_get_time_n(self->stream, &time, sizeof(time)) < 0 || time.now == 0)
    return now();
  int64_t delay = duration_of(time.queued + time.buffered);
  if (time.rate.denom) delay += time.delay * NANOSECONDS * time.rate.num / time.rate.denom;
  // A driver that reports nonsense must not move cues by more than this.
  return time.now + SPA_CLAMP(delay, 0ll, NANOSECONDS / 2);
}

// On PipeWire's data thread: no locks, no allocation, no waiting.
static void process(void *data) {
  struct layerc_pw_playback *self = data;
  struct pw_buffer *const buffer = self->pw.pw_stream_dequeue_buffer(self->stream);
  if (!buffer) return;
  struct spa_data *const target = &buffer->buffer->datas[0];
  float *const samples = target->data;
  uint32_t count = samples ? SPA_MIN(target->maxsize / (uint32_t)sizeof(float), MAX_BLOCK) : 0;
  if (buffer->requested && buffer->requested < count) count = (uint32_t)buffer->requested;
  uint64_t taken = atomic_load_explicit(&self->taken, memory_order_relaxed);
  const uint64_t held = atomic_load_explicit(&self->written, memory_order_acquire) - taken;
  const uint32_t ready = held < count ? (uint32_t)held : count;
  for (uint32_t frame = 0; frame < ready; ++frame)
    samples[frame] = self->ring[(taken + frame) % RING];
  for (uint32_t frame = ready; frame < count; ++frame) samples[frame] = 0.0f;
  target->chunk->offset = 0;
  target->chunk->stride = sizeof(float);
  target->chunk->size = count * (uint32_t)sizeof(float);
  buffer->size = count;
  self->pw.pw_stream_queue_buffer(self->stream, buffer);

  taken += ready;
  atomic_store_explicit(&self->origin, next_heard_at(self) - duration_of(taken),
                        memory_order_relaxed);
  atomic_store_explicit(&self->taken, taken, memory_order_release);
  if (count) atomic_store_explicit(&self->block, count, memory_order_release);
  notify(self);
}

static bool load(struct functions *pw) {
#define LOAD(name)                                                                                 \
  {                                                                                                \
    void *const symbol = layerc_pw_library_symbol(#name);                                          \
    if (!symbol) return false;                                                                     \
    memcpy(&pw->name, &symbol, sizeof(symbol));                                                    \
  }
  FUNCTIONS(LOAD)
#undef LOAD
  return true;
}

// Null, or why the stream could not be started. Nothing here waits for the
// server beyond connecting to its local socket.
static const char *start(struct layerc_pw_playback *self) {
  const struct functions *const pw = &self->pw;
  self->loop = pw->pw_thread_loop_new("layerc-audio", NULL);
  if (!self->loop) return "pipewire_start_failed";
  // Only the modules a playback stream needs, and no configuration file that
  // could load more.
  self->context = pw->pw_context_new(
      pw->pw_thread_loop_get_loop(self->loop),
      pw->pw_properties_new(PW_KEY_CONFIG_NAME, "null", PW_KEY_APP_NAME, "LayerC", NULL), 0);
  if (!self->context) return "pipewire_start_failed";
  pw->pw_context_add_spa_lib(self->context, "audio.convert.*", "audioconvert/libspa-audioconvert");
  pw->pw_context_add_spa_lib(self->context, "support.*", "support/libspa-support");
  if (!pw->pw_context_load_module(self->context, "libpipewire-module-protocol-native", NULL,
                                  NULL) ||
      !pw->pw_context_load_module(self->context, "libpipewire-module-client-node", NULL, NULL) ||
      !pw->pw_context_load_module(self->context, "libpipewire-module-adapter", NULL, NULL))
    return "pipewire_modules_missing";
  self->core = pw->pw_context_connect(self->context, NULL, 0);
  if (!self->core) return "pipewire_not_running";
  static const struct pw_core_events core_events = {PW_VERSION_CORE_EVENTS, .error = core_error};
  pw_core_add_listener(self->core, &self->core_listener, &core_events, self);
  self->core_hooked = true;

  // node.async: other applications' sound never waits for this process.
  // PipeWire before 1.2 ignores it.
  self->stream = pw->pw_stream_new(
      self->core, "LayerC cues",
      pw->pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback",
                            PW_KEY_MEDIA_ROLE, "Game", PW_KEY_NODE_NAME, "LayerC",
                            PW_KEY_NODE_LATENCY, "960/48000", "node.async", "true", NULL));
  if (!self->stream) return "pipewire_start_failed";
  static const struct pw_stream_events events = {
      PW_VERSION_STREAM_EVENTS, .state_changed = state_changed, .process = process};
  pw->pw_stream_add_listener(self->stream, &self->stream_listener, &events, self);

  uint8_t storage[1024];
  struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
  struct spa_audio_info_raw format = {.format = SPA_AUDIO_FORMAT_F32, .rate = RATE, .channels = 1};
  format.position[0] = SPA_AUDIO_CHANNEL_MONO;
  const struct spa_pod *params[] = {
      spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &format)};
  // Without DONT_RECONNECT the session manager moves the stream when the user
  // picks another output.
  const enum pw_stream_flags flags =
      PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS;
  if (!params[0] ||
      pw->pw_stream_connect(self->stream, PW_DIRECTION_OUTPUT, PW_ID_ANY, flags, params, 1) < 0)
    return "pipewire_start_failed";
  // From here on the callbacks run.
  return pw->pw_thread_loop_start(self->loop) < 0 ? "pipewire_start_failed" : NULL;
}

struct layerc_pw_playback *layerc_pw_playback_new(int event_fd, const char **reason,
                                                  int *permanent) {
  *permanent = 1;
  if (layerc_pw_library_acquire(1, 0, "pipewire_version_requires_1_0", reason) < 0) return NULL;
  struct layerc_pw_playback *self = calloc(1, sizeof(*self));
  if (!self || !load(&self->pw)) {
    *reason = self ? "pipewire_library_unusable" : "pipewire_allocation_failed";
    *permanent = self != NULL;
    free(self);
    layerc_pw_library_release();
    return NULL;
  }
  self->event_fd = event_fd;
  *permanent = 0;
  *reason = start(self);
  if (!*reason) return self;
  layerc_pw_playback_destroy(self);
  return NULL;
}

void layerc_pw_playback_destroy(struct layerc_pw_playback *self) {
  if (!self) return;
  const struct functions *const pw = &self->pw;
  // Ends the loop thread first, so that no callback runs beside this.
  if (self->loop) pw->pw_thread_loop_stop(self->loop);
  if (self->stream) pw->pw_stream_destroy(self->stream);
  if (self->core_hooked) spa_hook_remove(&self->core_listener);
  if (self->core) pw->pw_core_disconnect(self->core);
  if (self->context) pw->pw_context_destroy(self->context);
  if (self->loop) pw->pw_thread_loop_destroy(self->loop);
  free(self);
  layerc_pw_library_release();
}

const char *layerc_pw_playback_lost(struct layerc_pw_playback *self) {
  return atomic_load(&self->lost);
}

size_t layerc_pw_playback_wanted(struct layerc_pw_playback *self) {
  const uint32_t block = atomic_load_explicit(&self->block, memory_order_acquire);
  if (block == 0) return 0;
  const uint64_t held = atomic_load_explicit(&self->written, memory_order_relaxed) -
                        atomic_load_explicit(&self->taken, memory_order_acquire);
  const uint64_t target = block + RESERVE;
  return held < target ? (size_t)(target - held) : 0;
}

int64_t layerc_pw_playback_heard_at(struct layerc_pw_playback *self) {
  return atomic_load_explicit(&self->origin, memory_order_relaxed) +
         duration_of(atomic_load_explicit(&self->written, memory_order_relaxed));
}

void layerc_pw_playback_write(struct layerc_pw_playback *self, const float *frames, size_t count) {
  const uint64_t written = atomic_load_explicit(&self->written, memory_order_relaxed);
  for (size_t frame = 0; frame < count; ++frame)
    self->ring[(written + frame) % RING] = frames[frame];
  atomic_store_explicit(&self->written, written + count, memory_order_release);
}
