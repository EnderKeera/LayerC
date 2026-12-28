#pragma once

// Everything the audio thread decides: when to open and close the device, when
// to try again, and what to write. Runs on one thread with the time passed in,
// so tests drive it without a device or a clock.

#include "cue_mailbox.hpp"
#include "layerc/audio/audio_output.hpp"
#include "layerc/audio/cue_player.hpp"
#include "layerc/core/cue_synth.hpp"

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace layerc::audio {

// The device opens this long before a cue that can be predicted, and stays
// wanted this long after it in case the tracker is late.
inline constexpr core::Milliseconds audio_open_lead{2'000};
inline constexpr core::Milliseconds audio_open_grace = core::max_timed_cue_lateness;
inline constexpr core::Milliseconds audio_close_delay{5'000};
// A device that has not asked for frames for this long has failed.
inline constexpr core::Milliseconds audio_stream_timeout{2'000};
inline constexpr core::Milliseconds audio_first_retry{1'000};
inline constexpr core::Milliseconds audio_last_retry{60'000};
// Streaming this long forgives earlier failures.
inline constexpr core::Milliseconds audio_healthy_after{5'000};
inline constexpr core::Milliseconds audio_stop_fade{100};
inline constexpr core::Milliseconds audio_open_wait{100};
inline constexpr core::Milliseconds audio_closed_wait{60'000};

struct PumpStatus {
  AudioState state{AudioState::closed};
  std::string_view reason;

  bool operator==(const PumpStatus &) const = default;
};

class CuePump {
public:
  CuePump(AudioOutput &output, CueMailbox &mailbox) noexcept
      : output_(output), mailbox_(mailbox) {}

  // Handles what the last wait returned. False once stopped and closed.
  [[nodiscard]] bool step(AudioEvent event, core::TimePoint now);
  // How long the next wait may last. Never zero, never unbounded.
  [[nodiscard]] core::Milliseconds wait_time(core::TimePoint now) const noexcept;
  [[nodiscard]] PumpStatus status() const noexcept;

private:
  enum class Stream : std::uint8_t { closed, opening, open };

  void begin_stream(core::TimePoint now);
  void open(core::TimePoint now);
  void close() noexcept;
  void fail(std::string_view reason, bool permanent, core::TimePoint now);
  void apply_commands();
  void write_frames(core::TimePoint now);
  [[nodiscard]] bool wanted(core::TimePoint now) const noexcept;
  [[nodiscard]] bool finish_stopping(AudioEvent event, core::TimePoint now);

  AudioOutput &output_;
  CueMailbox &mailbox_;
  CueCommands commands_;
  std::optional<core::CueMixer> mixer_;
  // Clips the mixer may still read.
  std::vector<std::shared_ptr<const core::CueClip>> clips_;
  Stream stream_{Stream::closed};
  bool unavailable_{};
  // Why the last attempt failed; empty again once a device streams.
  std::string_view fault_;
  // When this attempt began, then when the stream did.
  core::TimePoint since_{};
  core::TimePoint last_ready_{};
  core::TimePoint last_needed_{};
  core::TimePoint retry_at_{core::TimePoint::min()};
  core::Milliseconds retry_delay_{audio_first_retry};
  std::optional<core::TimePoint> stop_by_;
};

} // namespace layerc::audio
