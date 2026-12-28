#pragma once

// Commands on their way to the audio thread. Every list is bounded: when one
// is full a start is dropped, but a stop, a mute or a release-all always
// arrives, if need be as the stronger command.

#include "layerc/core/cue_sound.hpp"
#include "layerc/core/cue_tracker.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace layerc::audio {

inline constexpr std::size_t max_queued_starts = 32;
inline constexpr std::size_t max_queued_retargets = 32;
inline constexpr std::size_t max_queued_stops = 64;

struct QueuedStart {
  core::CueStart command;
  std::shared_ptr<const core::CueClip> clip;
};

// Apply in this order: release_all, stops, retargets, starts.
struct CueCommands {
  bool release_all{};
  std::vector<core::CueVoiceId> stops;
  std::vector<core::CueRetarget> retargets;
  std::vector<QueuedStart> starts;
  // The rest is state, not a command: it holds until it changes.
  bool starts_waiting{};
  std::optional<core::TimePoint> expected;
  // 0 to 1, and 0 while muted.
  double volume{};
  bool stopping{};
};

class CueMailbox {
public:
  void start(const core::CueStart &command, std::shared_ptr<const core::CueClip> clip);
  void retarget(const core::CueRetarget &command);
  void stop(core::CueVoiceId voice);
  void release_all();
  // These three return whether anything changed.
  bool expect(std::optional<core::TimePoint> next_cue);
  bool set_volume(double volume);
  bool request_stop();

  // Something may have to sound, so the audio thread is needed.
  [[nodiscard]] bool has_demand() const;
  [[nodiscard]] std::uint64_t dropped() const;

  // Takes the commands into `out`. Before the device streams there are no
  // voices, so starts stay queued until they are too late and the rest has
  // nothing to act on.
  void take(CueCommands &out, bool streaming, core::TimePoint now);

private:
  void release_all_locked();
  void stop_locked(core::CueVoiceId voice);

  mutable std::mutex mutex_;
  std::vector<QueuedStart> starts_;
  std::vector<core::CueRetarget> retargets_;
  std::vector<core::CueVoiceId> stops_;
  bool release_all_{};
  std::optional<core::TimePoint> expected_;
  double volume_{1.0};
  bool stopping_{};
  std::uint64_t dropped_{};
};

} // namespace layerc::audio
