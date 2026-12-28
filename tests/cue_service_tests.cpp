// The daemon's sound cue service: sessions in, one shared player out. The
// player and its thread are real; the device is a fake.

#include "cue_service.hpp"
#include "cue_test_support.hpp"
#include "test_support.hpp"
#ifndef _WIN32
#include "display_adapters.hpp"
#endif

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using namespace layerc;
using namespace std::chrono_literals;
using daemon::CueService;
using daemon::CueSource;
using runtime::ServiceReconcileStatus;
using test::expect;

// Keeps the sound settings of this test away from the user's own.
class SettingsSandbox {
public:
  SettingsSandbox()
      :
#ifdef _WIN32
        key_(L"Software\\LayerC.CueServiceTests." + temp_.path().filename().native()),
        settings_("LAYERC_SETTINGS_KEY", key_)
#else
        home_("HOME", temp_.path()), config_("XDG_CONFIG_HOME", temp_.path() / "config"),
        data_("XDG_DATA_HOME", temp_.path() / "data"), store_("LAYERC_STORE_ROOT", std::nullopt),
        profiles_("LAYERC_PROFILE_DIR", std::nullopt)
#endif
  {
  }
#ifdef _WIN32
  ~SettingsSandbox() {
    const auto result = RegDeleteTreeW(HKEY_CURRENT_USER, key_.c_str());
    expect(result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND,
           "the temporary settings key was removed");
  }
#endif

  [[nodiscard]] std::filesystem::path profile() const { return temp_.path() / "game.json"; }

private:
  test::TempDirectory temp_{"cue-service"};
#ifdef _WIN32
  std::wstring key_;
  test::ScopedEnvironment settings_;
#else
  test::ScopedEnvironment home_, config_, data_, store_, profiles_;
#endif
};

// Outlives the output, which the player owns.
struct Device {
  std::mutex mutex;
  std::condition_variable changed;
  bool woken{};
  bool is_open{};
  bool destroyed{};
  bool hang_on_open{};
  int created{};
  int opens{};
  int sounding_blocks{};

  template <typename Predicate>
  [[nodiscard]] bool reaches(Predicate predicate) {
    std::unique_lock lock(mutex);
    return changed.wait_for(lock, 10s, predicate);
  }
  [[nodiscard]] int open_count() {
    const std::scoped_lock lock(mutex);
    return opens;
  }
};

class FakeOutput final : public audio::AudioOutput {
public:
  explicit FakeOutput(std::shared_ptr<Device> device) : device_(std::move(device)) {
    const std::scoped_lock lock(device_->mutex);
    ++device_->created;
    device_->destroyed = false;
  }
  ~FakeOutput() override {
    const std::scoped_lock lock(device_->mutex);
    device_->destroyed = true;
  }

  void wake() noexcept override {
    const std::scoped_lock lock(device_->mutex);
    device_->woken = true;
    device_->changed.notify_all();
  }
  std::optional<audio::AudioFault> open() noexcept override {
    std::unique_lock lock(device_->mutex);
    ++device_->opens;
    device_->is_open = true;
    device_->changed.notify_all();
    device_->changed.wait(lock, [&] { return !device_->hang_on_open; });
    return std::nullopt;
  }
  audio::AudioEvent wait(const core::Milliseconds timeout) noexcept override {
    std::unique_lock lock(device_->mutex);
    const auto limit = device_->is_open ? std::min(timeout, core::Milliseconds{2}) : timeout;
    device_->changed.wait_for(lock, limit, [&] { return device_->woken; });
    device_->woken = false;
    return device_->is_open ? audio::AudioEvent::ready : audio::AudioEvent::none;
  }
  std::uint32_t sample_rate() const noexcept override { return 48'000; }
  std::optional<audio::AudioSpace> space(const core::TimePoint now) noexcept override {
    std::ranges::fill(block_, 0.0F);
    return audio::AudioSpace{.frames = block_, .first = now};
  }
  bool submit() noexcept override {
    if (std::ranges::any_of(block_, [](const float frame) { return frame != 0.0F; })) {
      const std::scoped_lock lock(device_->mutex);
      ++device_->sounding_blocks;
      device_->changed.notify_all();
    }
    return true;
  }
  std::string_view fault() const noexcept override { return "test_lost"; }
  void close() noexcept override {
    const std::scoped_lock lock(device_->mutex);
    device_->is_open = false;
    device_->changed.notify_all();
  }

private:
  std::shared_ptr<Device> device_;
  std::vector<float> block_ = std::vector<float>(96);
};

[[nodiscard]] CueService::OutputFactory output_of(const std::shared_ptr<Device> &device) {
  return [device] { return std::make_unique<FakeOutput>(device); };
}

[[nodiscard]] core::GameProfile profile_with(const core::Milliseconds duration,
                                             std::vector<core::CueDefinition> cues) {
  core::GameProfile profile;
  profile.cooldowns.push_back(test::cue_cooldown("dash", duration));
  profile.cooldowns.back().cues = std::move(cues);
  return profile;
}

[[nodiscard]] core::CueDefinition ready_cue() {
  return test::cue_at(core::CueAnchor::ready, 0ms, 500ms);
}

// A matched game as both daemons hold one.
struct Session {
  explicit Session(core::GameProfile profile) : automation(std::move(profile)) {
    source.configure(automation.profile());
  }
  core::AutomationSession automation;
  CueSource source;
};

// The passes the daemon loop makes at the service's deadlines.
template <typename Predicate>
[[nodiscard]] bool passes_until(CueService &service, Predicate done) {
  const auto deadline = std::chrono::steady_clock::now() + 10s;
  while (!done()) {
    if (std::chrono::steady_clock::now() > deadline) return false;
    std::this_thread::sleep_for(1ms);
    service.finish(core::MonotonicClock::now());
  }
  return true;
}

void a_profile_without_cues_costs_nothing() {
  const SettingsSandbox sandbox;
  const auto device = std::make_shared<Device>();
  CueService service(output_of(device));
  Session session(profile_with(200ms, {}));
  expect(!session.source.identity, "a profile without cues is no cue source");

  const auto now = core::MonotonicClock::now();
  service.visit(session.source, session.automation, sandbox.profile(), now);
  service.finish(now);
  service.reload_settings();
  expect(!service.active() && device->created == 0 && service.fault().empty(),
         "nothing is created before the service is asked for");

  expect(service.reconcile({}).status == ServiceReconcileStatus::ok, "the service starts");
  expect(service.reconcile({}).status == ServiceReconcileStatus::ok && device->created == 1,
         "asking again keeps the player");
  expect(session.automation.cooldowns().trigger("dash", now), "start the cooldown");
  service.visit(session.source, session.automation, sandbox.profile(), now);
  service.finish(now);
  expect(!service.next_deadline() && service.resources().threads == 0 && device->open_count() == 0,
         "no cue means no deadline, no audio thread and no device");
}

void a_cooldown_sounds_when_it_is_ready() {
  const SettingsSandbox sandbox;
  const auto device = std::make_shared<Device>();
  CueService service(output_of(device));
  Session session(profile_with(300ms, {ready_cue()}));
  expect(session.source.identity != nullptr, "a profile with cues is a cue source");
  expect(service.reconcile({}).status == ServiceReconcileStatus::ok, "the service starts");

  const auto begin = core::MonotonicClock::now();
  const auto pass = [&](const core::TimePoint now) {
    service.visit(session.source, session.automation, sandbox.profile(), now);
    service.finish(now);
  };
  pass(begin);
  expect(!service.next_deadline() && service.resources().threads == 0,
         "loading a ready cooldown plays nothing");

  expect(session.automation.cooldowns().trigger("dash", begin), "start the cooldown");
  pass(begin);
  expect(service.next_deadline() == begin + 300ms, "the daemon wakes when the cooldown is ready");
  pass(begin + 100ms);
  expect(service.next_deadline() == begin + 300ms, "a pass in between keeps the deadline");

  pass(begin + 300ms);
  expect(!service.next_deadline(), "a cue that started is not due again");
  expect(device->reaches([&] { return device->sounding_blocks > 0; }),
         "the device receives the sound of the cue");
  expect(service.resources().threads == 1, "a sounding service owns one thread");

  service.quiesce();
  expect(passes_until(service, [&] { return !service.active(); }), "the service stops");
  expect(!service.next_deadline() && service.resources().threads == 0 && service.fault().empty(),
         "stopping leaves nothing behind");
  const std::scoped_lock lock(device->mutex);
  expect(!device->is_open && device->destroyed, "stopping closes and releases the device");
}

void muting_silences_the_daemon_and_unmuting_plays_no_backlog() {
  const SettingsSandbox sandbox;
  expect(platform::write_cue_audio_settings({.volume_percent = 70, .muted = true}),
         "store the mute setting");
  const auto device = std::make_shared<Device>();
  CueService service(output_of(device));
  Session session(profile_with(300ms, {ready_cue()}));
  expect(service.reconcile({}).status == ServiceReconcileStatus::ok, "the service starts muted");

  const auto begin = core::MonotonicClock::now();
  const auto pass = [&](const core::TimePoint now) {
    service.visit(session.source, session.automation, sandbox.profile(), now);
    service.finish(now);
  };
  pass(begin);
  expect(session.automation.cooldowns().trigger("dash", begin), "start the cooldown");
  pass(begin);
  pass(begin + 300ms);
  expect(!service.next_deadline() && service.resources().threads == 0 && device->open_count() == 0,
         "a muted cue neither wakes the daemon nor opens the device");

  expect(platform::write_cue_audio_settings({.volume_percent = 70, .muted = false}), "unmute");
  service.reload_settings();
  pass(begin + 310ms);
  expect(!service.next_deadline() && device->open_count() == 0,
         "a cue that was due while muted is not played later");

  expect(session.automation.cooldowns().trigger("dash", begin + 320ms), "use it again");
  pass(begin + 320ms);
  expect(service.next_deadline() == begin + 620ms, "the next cue is planned after unmuting");

  expect(platform::write_cue_audio_settings({.volume_percent = 0, .muted = false}),
         "turn the volume down");
  service.reload_settings();
  pass(begin + 330ms);
  expect(!service.next_deadline(), "zero volume plans no cue");
}

void sessions_come_and_go() {
  const SettingsSandbox sandbox;
  const auto device = std::make_shared<Device>();
  CueService service(output_of(device));
  Session late(profile_with(60s, {ready_cue()}));
  Session early(profile_with(30s, {ready_cue()}));
  expect(late.source.identity != early.source.identity, "every session is its own source");
  expect(service.reconcile({}).status == ServiceReconcileStatus::ok, "the service starts");

  const auto begin = core::MonotonicClock::now();
  for (auto *session : {&late, &early}) {
    expect(session->automation.cooldowns().trigger("dash", begin), "start both cooldowns");
    service.visit(session->source, session->automation, sandbox.profile(), begin);
  }
  service.finish(begin);
  expect(service.next_deadline() == begin + 30s, "the earliest session sets the deadline");

  service.visit(late.source, late.automation, sandbox.profile(), begin + 1s);
  service.finish(begin + 1s);
  expect(service.next_deadline() == begin + 60s,
         "a session in the background no longer wakes the daemon");

  // The daemon reuses the object for a changed profile.
  late.automation = core::AutomationSession(profile_with(60s, {ready_cue()}));
  late.source.configure(late.automation.profile());
  service.visit(late.source, late.automation, sandbox.profile(), begin + 2s);
  service.finish(begin + 2s);
  expect(!service.next_deadline(), "a reloaded profile starts without the old plan");

  service.finish(begin + 3s);
  expect(!service.next_deadline() && service.active(), "the service outlives its last session");
}

void faults_reach_the_diagnostics() {
  const SettingsSandbox sandbox;
  const auto device = std::make_shared<Device>();
  CueService service(output_of(device));
  auto cue = ready_cue();
  cue.shape.sound = core::CueSound::file;
  cue.asset = std::string(64, 'a');
  Session session(profile_with(300ms, {cue}));
  expect(service.reconcile({}).status == ServiceReconcileStatus::ok, "the service starts");

  const auto now = core::MonotonicClock::now();
  service.visit(session.source, session.automation, sandbox.profile(), now);
  service.finish(now);
  const auto missing = service.reconcile({});
  expect(missing.status == ServiceReconcileStatus::degraded && !missing.reason.empty() &&
             missing.reason == service.fault(),
         "a missing sound file is reported");
  service.finish(now);
  expect(service.reconcile({}).status == ServiceReconcileStatus::ok,
         "the report ends with the session");

  CueService silent([] { return std::unique_ptr<audio::AudioOutput>(); });
  const auto unavailable = silent.reconcile({});
  expect(unavailable.status == ServiceReconcileStatus::degraded && !unavailable.reason.empty(),
         "a system without audio output is reported");
}

void a_hung_device_holds_up_neither_the_daemon_nor_a_restart() {
  const SettingsSandbox sandbox;
  const auto device = std::make_shared<Device>();
  device->hang_on_open = true;
  CueService service(output_of(device));
  Session session(profile_with(300ms, {ready_cue()}));
  expect(service.reconcile({}).status == ServiceReconcileStatus::ok, "the service starts");
  const auto begin = core::MonotonicClock::now();
  service.visit(session.source, session.automation, sandbox.profile(), begin);
  expect(session.automation.cooldowns().trigger("dash", begin), "start the cooldown");
  service.visit(session.source, session.automation, sandbox.profile(), begin);
  service.finish(begin);
  expect(device->reaches([&] { return device->opens == 1; }), "the device is asked to open");

  const auto asked = std::chrono::steady_clock::now();
  service.quiesce();
  expect(std::chrono::steady_clock::now() - asked < 1s, "losing focus does not wait for it");
  expect(service.active() && service.next_deadline() && service.resources().threads == 1,
         "the stopping thread stays owned and is checked again");
  expect(service.reconcile({}).status == ServiceReconcileStatus::ok && device->created == 1,
         "no second player starts next to it");
  expect(passes_until(service, [&] { return !service.fault().empty(); }),
         "a missed stop is reported");
  expect(service.reconcile({}).status == ServiceReconcileStatus::degraded &&
             service.next_deadline() > core::MonotonicClock::now() - 1s,
         "the service says so and keeps a deadline");

  {
    const std::scoped_lock lock(device->mutex);
    device->hang_on_open = false;
    device->changed.notify_all();
  }
  const auto created = [&] {
    const std::scoped_lock lock(device->mutex);
    return device->created;
  };
  expect(passes_until(service, [&] { return created() == 2; }),
         "a new player starts once the device let go");
  expect(service.fault().empty() && service.reconcile({}).status == ServiceReconcileStatus::ok,
         "and the report ends");
}

// Windows has no daemon without a display.
void a_player_that_outlives_the_display_does_not_spin_the_loop() {
#ifndef _WIN32
  const SettingsSandbox sandbox;
  const auto device = std::make_shared<Device>();
  device->hang_on_open = true;
  // Never started, so no display is connected.
  daemon::DisplayAdapters adapters(output_of(device));
  auto *service = dynamic_cast<CueService *>(
      adapters.runtime_services()[static_cast<std::size_t>(runtime::Capability::sound)]);
  if (!expect(service != nullptr, "the adapters own the cue service")) return;
  Session session(profile_with(300ms, {ready_cue()}));
  expect(service->reconcile({}).status == ServiceReconcileStatus::ok, "the service starts");
  const auto begin = core::MonotonicClock::now();
  service->visit(session.source, session.automation, sandbox.profile(), begin);
  expect(session.automation.cooldowns().trigger("dash", begin), "start the cooldown");
  service->visit(session.source, session.automation, sandbox.profile(), begin);
  service->finish(begin);
  expect(device->reaches([&] { return device->opens == 1; }), "the device is asked to open");

  service->quiesce();
  for (int pass = 0; pass < 3; ++pass) {
    const auto due = adapters.next_deadline(core::MonotonicClock::now());
    if (!expect(due.has_value(), "the stopping player is due again")) break;
    std::this_thread::sleep_until(*due);
    const auto now = core::MonotonicClock::now();
    expect(!adapters.render(now), "polling it changes no demand");
    const auto next = adapters.next_deadline(now);
    expect(next && *next > now, "a served deadline moves into the future");
  }

  {
    const std::scoped_lock lock(device->mutex);
    device->hang_on_open = false;
    device->changed.notify_all();
  }
  const auto limit = std::chrono::steady_clock::now() + 10s;
  while (service->active() && std::chrono::steady_clock::now() < limit) {
    std::this_thread::sleep_for(5ms);
    (void)adapters.render(core::MonotonicClock::now());
  }
  expect(!service->active() && !adapters.next_deadline(core::MonotonicClock::now()),
         "the daemon blocks again once the thread ended");
#endif
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(a_player_that_outlives_the_display_does_not_spin_the_loop),
                 LAYERC_TEST_CASE(a_profile_without_cues_costs_nothing),
                 LAYERC_TEST_CASE(a_cooldown_sounds_when_it_is_ready),
                 LAYERC_TEST_CASE(muting_silences_the_daemon_and_unmuting_plays_no_backlog),
                 LAYERC_TEST_CASE(sessions_come_and_go),
                 LAYERC_TEST_CASE(faults_reach_the_diagnostics),
                 LAYERC_TEST_CASE(a_hung_device_holds_up_neither_the_daemon_nor_a_restart))
