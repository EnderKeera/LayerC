#pragma once

// Turns cue voices into mono float frames. Everything is fixed-size: rendering
// allocates nothing, takes no lock and does no I/O, so it can run on an audio
// thread. A mixer belongs to one thread; it is not synchronized.

#include "layerc/core/cue.hpp"
#include "layerc/core/cue_tracker.hpp"
#include "layerc/core/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace layerc::core {

inline constexpr std::size_t max_cue_voices = 16;
// The fastest any level changes from silence to full, so no edge clicks.
inline constexpr Milliseconds min_cue_fade{3};

// A decoded user sound: mono at its own rate, played at that rate whatever the
// mixer's is. The owner keeps the frames alive while the mixer uses() them.
struct CueSamples {
  std::span<const std::int16_t> frames{};
  std::uint32_t sample_rate{};
};

class CueMixer {
public:
  // Rates below 8 kHz are treated as 8 kHz.
  explicit CueMixer(std::uint32_t sample_rate) noexcept;

  // Queues a voice for its start time. A file cue without samples plays the
  // default sine. At max_cue_voices a fixed-length voice makes room first,
  // then the oldest. False when no room could be made; the start is dropped.
  bool start(const CueStart &command, CueSamples samples = {}) noexcept;
  void retarget(const CueRetarget &command) noexcept;
  void stop(CueVoiceId voice) noexcept;
  void release_all() noexcept;
  // 0 to 1, reached without a click.
  void set_volume(double volume) noexcept;

  // Overwrites `frames`; every sample is within -1 and 1. `first` is when the
  // first frame is heard. Voices start, and sustained ones release, at the
  // frame their own time falls on.
  void render(std::span<float> frames, TimePoint first) noexcept;

  // Voices waiting, sounding or fading out.
  [[nodiscard]] std::size_t active_voices() const noexcept;
  [[nodiscard]] bool idle() const noexcept { return active_voices() == 0; }
  // Whether a voice still reads these frames, so their owner must keep them.
  [[nodiscard]] bool uses(CueSamples samples) const noexcept;

private:
  struct Voice {
    enum class Phase : std::uint8_t { empty, waiting, sounding, releasing };
    Phase phase{Phase::empty};
    // Making room for a newer voice: fades at once and no longer counts.
    bool evicted{};
    CueVoiceId id{};
    std::uint64_t order{};
    CueShape shape{};
    CueSamples samples{};
    TimePoint start{};
    TimePoint latest_start{};
    std::optional<TimePoint> anchor{};
    // Frames from the first one to the release, for a fixed length.
    std::uint64_t length{};

    std::uint64_t played{};
    // Position in the waveform, the pulse and the file.
    double phase_turns{};
    double pulse_turns{};
    double sample_position{};
    std::uint32_t noise{};
    // Smoothed gain and pulse, then the two edges, both 0 to 1.
    double level{};
    double attack{};
    double release{1.0};
    double release_step{};
  };

  [[nodiscard]] std::uint64_t frames_in(Milliseconds time) const noexcept;
  [[nodiscard]] double frames_until(TimePoint time, TimePoint first) const noexcept;
  [[nodiscard]] Voice *find(CueVoiceId voice) noexcept;
  [[nodiscard]] Voice *make_room() noexcept;
  void begin_release(Voice &voice, Milliseconds fade) noexcept;
  void render_voice(Voice &voice, std::span<float> frames, TimePoint first) noexcept;
  [[nodiscard]] double oscillate(Voice &voice, double pitch) const noexcept;
  [[nodiscard]] double read_file(Voice &voice) const noexcept;

  // Evicted voices fade in the spare half.
  std::array<Voice, max_cue_voices * 2> voices_{};
  double rate_{};
  // The largest level change in one frame.
  double slew_{};
  double volume_{1.0};
  double volume_target_{1.0};
  std::uint64_t next_order_{};
};

} // namespace layerc::core
