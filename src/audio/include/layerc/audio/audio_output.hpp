#pragma once

// One audio device stream as the cue player sees it. An implementation belongs
// to the audio thread: every call but wake() is made there, and none of them
// waits longer than it is told to.

#include "layerc/core/types.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace layerc::audio {

enum class AudioEvent : std::uint8_t {
  // The time ran out, or wake() was called.
  none,
  // Frames can be written.
  ready,
  // The stream broke or its device went away; fault() says why.
  lost,
  // The system came back from sleep.
  resumed,
};

// Reasons are static text in the style of other service faults.
struct AudioFault {
  std::string_view reason;
  // Trying again in this process cannot help.
  bool permanent{};
};

// Mono frames to fill, each heard one sample after the one before.
struct AudioSpace {
  std::span<float> frames;
  core::TimePoint first{};
};

class AudioOutput {
public:
  AudioOutput() = default;
  AudioOutput(const AudioOutput &) = delete;
  AudioOutput &operator=(const AudioOutput &) = delete;
  virtual ~AudioOutput() = default;

  // Ends the current wait, or the next one when none is running. Any thread.
  virtual void wake() noexcept = 0;

  // Starts opening the default device and returns without waiting for it. The
  // first `ready` says it streams. Nothing audio-related is loaded before.
  [[nodiscard]] virtual std::optional<AudioFault> open() noexcept = 0;
  // Also works while closed, as a plain timed wait.
  [[nodiscard]] virtual AudioEvent wait(core::Milliseconds timeout) noexcept = 0;
  // Valid after the first `ready`.
  [[nodiscard]] virtual std::uint32_t sample_rate() const noexcept = 0;
  // After `ready`: where to write now. Empty frames mean nothing fits yet;
  // nullopt means the stream is lost. submit() must follow non-empty frames.
  [[nodiscard]] virtual std::optional<AudioSpace> space(core::TimePoint now) noexcept = 0;
  [[nodiscard]] virtual bool submit() noexcept = 0;
  // Why the stream was lost.
  [[nodiscard]] virtual std::string_view fault() const noexcept = 0;
  // Safe in every state.
  virtual void close() noexcept = 0;
};

// The platform's output, or null when this build has none. Creating it loads
// nothing and touches no device.
[[nodiscard]] std::unique_ptr<AudioOutput> make_audio_output();
// Why make_audio_output() returns null; empty when it does not.
[[nodiscard]] std::string_view audio_unavailable_reason() noexcept;

} // namespace layerc::audio
