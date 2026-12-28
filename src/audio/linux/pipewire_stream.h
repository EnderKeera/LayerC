#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// C confinement for SPA's compound-literal builders, like the capture
// transport. One mono 32-bit float playback stream on a pw_thread_loop.
//
// The audio thread is the only caller. PipeWire's data thread takes frames
// from a lock-free ring and never waits for the audio thread; a ring that runs
// dry plays silence. `event_fd` becomes readable when there is something new
// to look at.
struct layerc_pw_playback;

#define LAYERC_PW_PLAYBACK_RATE 48000u

struct layerc_pw_playback *layerc_pw_playback_new(int event_fd, const char **reason,
                                                  int *permanent);
void layerc_pw_playback_destroy(struct layerc_pw_playback *playback);

// Why the stream broke, or null while it has not.
const char *layerc_pw_playback_lost(struct layerc_pw_playback *playback);
// Frames to write now; 0 before PipeWire first asks for any.
size_t layerc_pw_playback_wanted(struct layerc_pw_playback *playback);
// When the next frame written will be heard, in CLOCK_MONOTONIC nanoseconds.
int64_t layerc_pw_playback_heard_at(struct layerc_pw_playback *playback);
// At most the count last returned by wanted().
void layerc_pw_playback_write(struct layerc_pw_playback *playback, const float *frames,
                              size_t count);

#ifdef __cplusplus
}
#endif
