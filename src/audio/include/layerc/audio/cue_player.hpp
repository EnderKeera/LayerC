#pragma once

// Plays sound cues. Owns the audio thread, the device stream and the mixer.
// The caller's thread never touches a device and never waits for one.

#include "layerc/audio/audio_output.hpp"
#include "layerc/core/cue_sound.hpp"
#include "layerc/core/cue_tracker.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace layerc::audio {

inline constexpr core::Milliseconds audio_shutdown_bound{2'000};

enum class AudioState : std::uint8_t {
  // Nothing needs sound, or the device was released after the last cue.
  closed,
  opening,
  open,
  // The last attempt failed; the next cue tries again after a pause.
  fault,
  // This build or system has no audio output.
  unavailable,
};

struct AudioStatus {
  AudioState state{AudioState::closed};
  // Set in fault and unavailable.
  std::string reason;
  // Starts that never sounded: the queue was full, or no device was open in
  // time.
  std::uint64_t dropped{};

  bool operator==(const AudioStatus &) const = default;
};

class CuePlayer {
public:
  using Clip = std::shared_ptr<const core::CueClip>;
  // The decoded user sound of a file cue; null plays the default sine.
  using ClipLookup = std::function<Clip(const core::CueStart &)>;

  // `changed` runs on the audio thread when the status changed. It may only
  // wake its owner's loop: no locks that loop holds, no calls into the player.
  // It is never called after begin_stop() or shutdown() returned.
  explicit CuePlayer(std::unique_ptr<AudioOutput> output = make_audio_output(),
                     std::function<void()> changed = {});
  ~CuePlayer();
  CuePlayer(const CuePlayer &) = delete;
  CuePlayer &operator=(const CuePlayer &) = delete;

  // Hands over one tracker update. A full queue drops starts, never a stop.
  void apply(const core::CueUpdate &update, const ClipLookup &clip = {});
  // When the tracker's next cue is due: CueTracker::next_deadline(), the
  // earliest one when several trackers share the player. The device opens
  // shortly before it.
  void expect(std::optional<core::TimePoint> next_cue);
  // Percent, 0 to 100. Muting releases every voice at once and keeps the
  // device closed.
  void set_volume(std::uint32_t percent, bool muted);
  void release_all();

  [[nodiscard]] AudioStatus status() const;
  [[nodiscard]] bool has_thread() const noexcept { return thread_ != nullptr; }

  // Asks the thread to fade out, close the device and end, without waiting.
  void begin_stop();
  // The same, then joins the thread. False when the thread did not finish in
  // time; the player still owns it and the join can be retried. Destruction
  // waits for the default bound at most. A thread stuck in a device call after
  // that keeps the output and everything else it uses until the call returns.
  [[nodiscard]] bool shutdown(core::Milliseconds bound = audio_shutdown_bound);

private:
  struct Shared;
  void ensure_thread();

  std::shared_ptr<Shared> shared_;
  struct Thread;
  std::unique_ptr<Thread> thread_;
};

} // namespace layerc::audio
