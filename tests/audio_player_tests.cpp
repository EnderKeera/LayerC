// The player with its real thread and a fake device.

#include "audio_test_cases.hpp"
#include "test_support.hpp"

#include "layerc/audio/cue_player.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace layerc::test {
namespace {

using namespace layerc::audio;
using namespace std::chrono_literals;
using core::Milliseconds;

// Outlives the output, which the player owns.
struct Device {
  std::mutex mutex;
  std::condition_variable changed;
  bool woken{};
  bool is_open{};
  bool hang_on_open{};
  bool let_go{};
  int opens{};
  int closes{};
  std::vector<std::thread::id> callers;
  std::atomic<bool> destroyed{};

  template <typename Predicate>
  [[nodiscard]] bool reaches(Predicate predicate) {
    std::unique_lock lock(mutex);
    return changed.wait_for(lock, 10s, predicate);
  }
};

class ThreadedOutput final : public AudioOutput {
public:
  explicit ThreadedOutput(std::shared_ptr<Device> device) : device_(std::move(device)) {}
  ~ThreadedOutput() override { device_->destroyed = true; }

  void wake() noexcept override {
    const std::scoped_lock lock(device_->mutex);
    device_->woken = true;
    device_->changed.notify_all();
  }
  std::optional<AudioFault> open() noexcept override {
    std::unique_lock lock(device_->mutex);
    note();
    ++device_->opens;
    device_->is_open = true;
    device_->changed.notify_all();
    if (device_->hang_on_open) device_->changed.wait(lock, [&] { return device_->let_go; });
    return std::nullopt;
  }
  AudioEvent wait(const Milliseconds timeout) noexcept override {
    std::unique_lock lock(device_->mutex);
    note();
    const auto limit = device_->is_open ? std::min(timeout, Milliseconds{2}) : timeout;
    device_->changed.wait_for(lock, limit, [&] { return device_->woken; });
    device_->woken = false;
    return device_->is_open ? AudioEvent::ready : AudioEvent::none;
  }
  std::uint32_t sample_rate() const noexcept override { return 48'000; }
  std::optional<AudioSpace> space(const core::TimePoint now) noexcept override {
    return AudioSpace{.frames = block_, .first = now};
  }
  bool submit() noexcept override { return true; }
  std::string_view fault() const noexcept override { return "test_lost"; }
  void close() noexcept override {
    const std::scoped_lock lock(device_->mutex);
    note();
    ++device_->closes;
    device_->is_open = false;
    device_->changed.notify_all();
  }

private:
  void note() {
    if (std::ranges::find(device_->callers, std::this_thread::get_id()) == device_->callers.end())
      device_->callers.push_back(std::this_thread::get_id());
  }

  std::shared_ptr<Device> device_;
  std::vector<float> block_ = std::vector<float>(96);
};

[[nodiscard]] core::CueUpdate one_cue(const core::CueSound sound = core::CueSound::sine) {
  core::CueUpdate result;
  core::CueStart start;
  start.voice = 1;
  start.shape.sound = sound;
  start.start = core::MonotonicClock::now();
  start.latest_start = start.start + 1h;
  start.length = 50ms;
  result.starts.push_back(start);
  return result;
}

} // namespace

void audio_player_touches_the_device_on_its_own_thread() {
  const auto device = std::make_shared<Device>();
  CuePlayer player(std::make_unique<ThreadedOutput>(device));
  player.set_volume(70, false);
  player.apply(one_cue());
  expect(device->reaches([&] { return device->is_open; }), "a cue opens the device");
  expect(player.shutdown(10s), "the player stops in time");
  const std::scoped_lock lock(device->mutex);
  expect(!device->is_open && device->closes >= 1, "stopping closes the device");
  expect(device->callers.size() == 1 && device->callers[0] != std::this_thread::get_id(),
         "every device call is made on the one audio thread");
}

void audio_player_starts_no_thread_without_a_cue() {
  const auto device = std::make_shared<Device>();
  CuePlayer player(std::make_unique<ThreadedOutput>(device));
  player.set_volume(70, false);
  player.expect(std::nullopt);
  player.apply({});
  player.release_all();
  player.set_volume(70, true);
  player.expect(core::MonotonicClock::now());
  player.apply(one_cue());
  std::this_thread::sleep_for(50ms);
  expect(player.shutdown(), "an unused player stops at once");
  const std::scoped_lock lock(device->mutex);
  expect(device->callers.empty(), "without an audible cue nothing runs");
}

void audio_player_reports_a_missing_output() {
  CuePlayer player(nullptr);
  player.set_volume(70, false);
  player.apply(one_cue());
  player.expect(core::MonotonicClock::now());
  player.release_all();
  const auto status = player.status();
  expect(status.state == AudioState::unavailable && !status.reason.empty(),
         "a player without an output says so");
  expect(player.shutdown(), "and stops at once");
}

void audio_player_reports_status_changes() {
  const auto device = std::make_shared<Device>();
  std::atomic<int> changes{};
  std::atomic<bool> stopped{};
  std::atomic<bool> late{};
  CuePlayer player(std::make_unique<ThreadedOutput>(device), [&] {
    ++changes;
    if (stopped) late = true;
  });
  expect(player.status() == AudioStatus{}, "a new player is closed");
  player.apply(one_cue());
  const auto deadline = std::chrono::steady_clock::now() + 10s;
  while (player.status().state != AudioState::open && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(1ms);
  expect(player.status().state == AudioState::open && changes >= 2,
         "opening and open are both reported");
  expect(player.shutdown(10s), "the player stops in time");
  stopped = true;
  std::this_thread::sleep_for(20ms);
  expect(!late && player.status().state == AudioState::closed, "nothing is reported afterwards");
}

void audio_player_shuts_down_in_bounds() {
  const auto device = std::make_shared<Device>();
  {
    CuePlayer player(std::make_unique<ThreadedOutput>(device));
    // The thread sleeps for a long time and has to be woken.
    player.expect(core::MonotonicClock::now() + 1h);
    expect(device->reaches([&] { return !device->callers.empty(); }), "the audio thread waits");
    const auto asked = std::chrono::steady_clock::now();
    expect(player.shutdown(10s) && std::chrono::steady_clock::now() - asked < 5s,
           "a sleeping thread stops when asked");
    expect(player.shutdown(0ms), "stopping twice is fine");
    player.apply(one_cue());
    player.expect(core::MonotonicClock::now());
  }
  const std::scoped_lock lock(device->mutex);
  expect(device->opens == 0 && device->destroyed, "a stopped player opens nothing");
}

void audio_player_reports_a_missed_shutdown() {
  const auto device = std::make_shared<Device>();
  device->hang_on_open = true;
  {
    CuePlayer player(std::make_unique<ThreadedOutput>(device));
    player.apply(one_cue());
    expect(device->reaches([&] { return device->is_open; }), "the device is asked to open");
    const auto asked = std::chrono::steady_clock::now();
    expect(!player.shutdown(50ms), "a stuck device is reported");
    expect(std::chrono::steady_clock::now() - asked < 5s, "and does not hold up the caller");
    expect(player.has_thread() && !device->destroyed, "the player still owns its thread");
    {
      const std::scoped_lock lock(device->mutex);
      device->let_go = true;
      device->changed.notify_all();
    }
    expect(player.shutdown(10s) && !player.has_thread(), "the owner joins after recovery");
  }
  expect(device->destroyed && !device->is_open, "the joined player releases the device");
}

void audio_player_leaves_a_stuck_thread_behind() {
  const auto device = std::make_shared<Device>();
  device->hang_on_open = true;
  const auto asked = std::chrono::steady_clock::now();
  {
    CuePlayer player(std::make_unique<ThreadedOutput>(device));
    player.apply(one_cue());
    expect(device->reaches([&] { return device->is_open; }), "the device is asked to open");
    player.begin_stop();
    expect(player.has_thread(), "asking to stop does not wait");
  }
  expect(std::chrono::steady_clock::now() - asked < 9s, "a hung driver cannot hold the owner");
  expect(!device->destroyed, "the stuck thread keeps the output it uses");
  {
    const std::scoped_lock lock(device->mutex);
    device->let_go = true;
    device->changed.notify_all();
  }
  const auto deadline = std::chrono::steady_clock::now() + 10s;
  while (!device->destroyed && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(1ms);
  expect(device->destroyed && !device->is_open, "and releases it once the call returns");
}

void audio_player_looks_up_only_file_sounds() {
  CuePlayer player(std::make_unique<ThreadedOutput>(std::make_shared<Device>()));
  int lookups{};
  const auto lookup = [&](const core::CueStart &) {
    ++lookups;
    return CuePlayer::Clip{};
  };
  player.apply(one_cue(), lookup);
  expect(lookups == 0, "a built-in sound needs no file");
  player.apply(one_cue(core::CueSound::file), lookup);
  expect(lookups == 1, "a file sound is looked up before it is queued");
}

} // namespace layerc::test
