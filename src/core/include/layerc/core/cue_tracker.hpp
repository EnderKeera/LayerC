#pragma once

// Decides when a cooldown's sound cues play. Pure and deterministic: it reads
// engine snapshots, compares event counters, and returns voice commands with
// absolute monotonic times. It never opens a device and never reads a clock.

#include "layerc/core/cue.hpp"
#include "layerc/core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace layerc::core {

// A cue that could be predicted may start this late, for example after a
// stall. Anything later is silent.
inline constexpr Milliseconds max_timed_cue_lateness{1'000};
// Triggers, resets, refunds and reductions cannot be predicted. Their sound
// has to follow the key press closely or not at all.
inline constexpr Milliseconds max_untimed_cue_lateness{250};
// A moved deadline may carry a fixed-length cue this far past its start.
inline constexpr Milliseconds max_jumped_cue{100};
// Identical sounds that start this close together play once.
inline constexpr Milliseconds same_cue_window{10};

using CueVoiceId = std::uint64_t;

struct CueStart {
  CueVoiceId voice{};
  CueShape shape{};
  // May lie in the past: a sustained cue then joins its ramp midway.
  TimePoint start{};
  // Do not begin after this.
  TimePoint latest_start{};
  // Set for a sustained cue: the voice releases here by itself.
  std::optional<TimePoint> anchor{};
  // Set for a fixed-length cue. Neither set: a whole file, or
  // default_cue_length for a built-in sound.
  std::optional<Milliseconds> length{};
  // Where the cue is stored, to look up its user sound.
  std::size_t cooldown{};
  std::size_t cue{};
};

// A sounding sustained voice whose anchor moved.
struct CueRetarget {
  CueVoiceId voice{};
  TimePoint start{};
  TimePoint anchor{};
};

// Apply in this order: stops, retargets, starts. A stop or retarget for a
// voice that already ended, or whose start was dropped, does nothing.
struct CueUpdate {
  std::vector<CueVoiceId> stops;
  std::vector<CueRetarget> retargets;
  std::vector<CueStart> starts;

  [[nodiscard]] bool empty() const noexcept {
    return stops.empty() && retargets.empty() && starts.empty();
  }
};

class CueTracker {
public:
  // `voice_space` keeps the voice IDs of trackers that share one mixer apart.
  explicit CueTracker(std::span<const CooldownDefinition> cooldowns, std::uint32_t voice_space = 0);

  // No cue could ever play, so the session needs neither updates nor audio.
  [[nodiscard]] bool empty() const noexcept { return cues_.empty(); }

  // The engine was reconfigured or replaced. The next update stops every
  // sounding voice and is silent: cues that are already due are consumed, and
  // later ones in a running cooldown still play.
  void reconfigure(std::span<const CooldownDefinition> cooldowns);

  // False when update() would change nothing. Lets an input path skip building
  // a snapshot. `revision` is CooldownEngine::revision().
  [[nodiscard]] bool needs_update(std::uint64_t revision, TimePoint now,
                                  bool audible) const noexcept;

  // `states` is the engine's snapshot at `now`, `revision` its revision after
  // that snapshot. The first update, and the first after silence, only
  // observes, so call this as soon as `audible` changes: not muted, volume
  // above zero, and the game in the foreground. The result stays valid until
  // the next call.
  const CueUpdate &update(std::span<const CooldownState> states, std::uint64_t revision,
                          TimePoint now, bool audible);

  // When update() must run next even without any input. This is always the
  // start of a predictable cue, so it also tells when to open the device.
  // Absent while silent.
  [[nodiscard]] std::optional<TimePoint> next_deadline() const noexcept { return next_deadline_; }

private:
  struct Cue {
    CueDefinition definition;
    std::string cooldown_id;
    std::size_t cooldown{};
    std::size_t index{};
    // Events of the anchor seen so far.
    std::uint64_t seen{};
    // The wait an early cue belongs to: which one, and where it ends.
    std::uint64_t wait{};
    std::optional<TimePoint> anchor{};
    // Played, skipped or consumed in this wait.
    bool spent{};
    // Starts of a delayed triggered cue, oldest first.
    std::vector<TimePoint> delayed{};
    // The voice this cue started, 0 for none.
    CueVoiceId voice{};
    std::optional<CueRetarget> retarget{};
  };

  // What an early cue counts down to, from one snapshot.
  struct Wait {
    std::uint64_t id{};
    TimePoint began{};
    TimePoint anchor{};
  };

  struct Voice {
    CueStart command;
    std::string asset;
    // Certainly silent by then.
    TimePoint gone{};
  };

  [[nodiscard]] static std::optional<Wait> wait_for(const Cue &cue, const CooldownState &state);
  [[nodiscard]] static const CooldownEvents &events_for(const Cue &cue,
                                                        const CooldownState &state) noexcept;
  void load(std::span<const CooldownDefinition> cooldowns);
  void follow_wait(Cue &cue, const CooldownState &state, TimePoint now, bool silent);
  void follow_events(Cue &cue, const CooldownState &state, TimePoint now, bool silent);
  void follow_delayed(Cue &cue, TimePoint now, bool silent);
  void start(Cue &cue, TimePoint begins, std::optional<TimePoint> anchor, TimePoint latest,
             TimePoint now);
  // Lets go of the cue's voice; it stops unless an identical cue shares it.
  void release(Cue &cue);
  void apply_retargets(TimePoint now);
  void wake_at(TimePoint time);

  std::vector<Cue> cues_;
  std::vector<Voice> voices_;
  CueUpdate update_;
  std::optional<TimePoint> next_deadline_{};
  std::uint64_t revision_{};
  CueVoiceId voice_space_{};
  std::uint32_t last_voice_{};
  bool seeded_{};
  bool audible_{};
};

} // namespace layerc::core
