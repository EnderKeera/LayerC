// PipeWire playback for sound cues. Every wait is a poll on two descriptors:
// it never touches the library, and works the same while closed. libpipewire
// is loaded on the first open().

#include "layerc/audio/audio_output.hpp"
#include "pipewire_stream.h"
#include "sleep_watch.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <limits>
#include <new>
#include <vector>

#include <poll.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

namespace layerc::audio {
namespace {

// An eventfd: written from any thread, read by the audio thread.
class Signal {
public:
  Signal() noexcept : fd_(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) {}
  Signal(const Signal &) = delete;
  Signal &operator=(const Signal &) = delete;
  ~Signal() {
    if (fd_ >= 0) ::close(fd_);
  }

  [[nodiscard]] int fd() const noexcept { return fd_; }
  void set() const noexcept { (void)!eventfd_write(fd_, 1); }
  void clear() const noexcept {
    eventfd_t count{};
    (void)!eventfd_read(fd_, &count);
  }

private:
  int fd_;
};

[[nodiscard]] core::Milliseconds clock_time(const clockid_t clock) noexcept {
  timespec time{};
  clock_gettime(clock, &time);
  return core::Milliseconds(static_cast<std::int64_t>(time.tv_sec) * 1'000 +
                            time.tv_nsec / 1'000'000);
}

class PipeWireOutput final : public AudioOutput {
public:
  PipeWireOutput() = default;
  // The audio thread closed the stream before it ended.
  ~PipeWireOutput() override = default;

  void wake() noexcept override { wake_.set(); }

  std::optional<AudioFault> open() noexcept override {
    close();
    if (wake_.fd() < 0 || stream_event_.fd() < 0) return AudioFault{"audio_device_failed"};
    const char *reason{};
    int permanent{};
    stream_ = layerc_pw_playback_new(stream_event_.fd(), &reason, &permanent);
    if (stream_ == nullptr) return AudioFault{reason, permanent != 0};
    return std::nullopt;
  }

  AudioEvent wait(const core::Milliseconds timeout) noexcept override {
    std::array<pollfd, 2> descriptors{{{wake_.fd(), POLLIN, 0}, {stream_event_.fd(), POLLIN, 0}}};
    const auto limit =
        std::clamp<core::Milliseconds::rep>(timeout.count(), 0, std::numeric_limits<int>::max());
    // A failed or interrupted poll looks like a wake. Its descriptors are
    // checked in open(), and a negative one is skipped and just waits.
    const auto count = poll(descriptors.data(), descriptors.size(), static_cast<int>(limit));
    if (sleep_watch_.resumed(clock_time(CLOCK_BOOTTIME), clock_time(CLOCK_MONOTONIC)))
      return AudioEvent::resumed;
    if (count <= 0) return AudioEvent::none;
    if (descriptors[0].revents != 0) wake_.clear();
    if (descriptors[1].revents == 0) return AudioEvent::none;
    stream_event_.clear();
    if (stream_ == nullptr) return AudioEvent::none;
    if (const auto *const lost = layerc_pw_playback_lost(stream_)) {
      fault_ = lost;
      return AudioEvent::lost;
    }
    return layerc_pw_playback_wanted(stream_) > 0 ? AudioEvent::ready : AudioEvent::none;
  }

  std::uint32_t sample_rate() const noexcept override { return LAYERC_PW_PLAYBACK_RATE; }

  std::optional<AudioSpace> space(core::TimePoint) noexcept override {
    try {
      frames_.resize(layerc_pw_playback_wanted(stream_));
    } catch (const std::bad_alloc &) {
      fault_ = "audio_device_failed";
      return std::nullopt;
    }
    // MonotonicClock and PipeWire both count CLOCK_MONOTONIC.
    const std::chrono::nanoseconds heard(layerc_pw_playback_heard_at(stream_));
    return AudioSpace{
        .frames = frames_,
        .first = core::TimePoint(std::chrono::duration_cast<core::TimePoint::duration>(heard))};
  }

  bool submit() noexcept override {
    layerc_pw_playback_write(stream_, frames_.data(), frames_.size());
    return true;
  }

  std::string_view fault() const noexcept override { return fault_; }

  void close() noexcept override {
    layerc_pw_playback_destroy(stream_);
    stream_ = nullptr;
    std::vector<float>().swap(frames_);
    stream_event_.clear();
  }

private:
  Signal wake_;
  Signal stream_event_;
  layerc_pw_playback *stream_{};
  std::vector<float> frames_;
  std::string_view fault_;
  SleepWatch sleep_watch_;
};

} // namespace

std::unique_ptr<AudioOutput> make_audio_output() { return std::make_unique<PipeWireOutput>(); }

std::string_view audio_unavailable_reason() noexcept { return {}; }

} // namespace layerc::audio
