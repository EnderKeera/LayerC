// LayerD's input display on Linux: which events may light a row, what clears it,
// and that status output cannot tell. The same sessions also show which ones may
// play sound cues. Synthetic scans and events, no display and no audio device.
#include "daemon_host.hpp"
#include "session_engine.hpp"
#include "session_registry.hpp"

#include "layerc/core/input_display.hpp"
#include "layerc/core/panel_presentation.hpp"
#include "layerc/platform/profile_store_linux.hpp"
#include "layerc/runtime/daemon_kernel.hpp"

#include "cue_test_support.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <unistd.h>

namespace {

namespace core = layerc::core;
namespace daemon = layerc::daemon;
namespace platform = layerc::platform;
namespace runtime = layerc::runtime;
using layerc::test::expect;

constexpr core::InputToken key_a{core::InputDevice::keyboard, 0x1E, 0};
constexpr core::InputToken key_b{core::InputDevice::keyboard, 0x30, 0};

class FakeDisplay final : public daemon::DisplaySource,
                          public daemon::PassiveInputSource,
                          public daemon::OverlayBackend {
public:
  platform::WindowScan scan;
  daemon::PassiveInputPoll next;
  bool opened{};
  // Whether the last frame drew any input row lit, and how many panels show.
  bool lit{};
  std::map<std::string, bool, std::less<>> panels;

  bool has_windows() const override { return true; }
  platform::WindowScan windows() const override { return scan; }
  bool has_monitors() const override { return true; }
  platform::MonitorScan monitors() const override { return {}; }
  daemon::OverlayBackend *overlay() override { return this; }
  daemon::PassiveInputSource *input() override { return this; }
  bool input_available() const noexcept override { return true; }
  std::string_view input_name() const noexcept override { return "fake"; }
  bool open_input(std::string &) override { return opened = true; }
  void close_input() noexcept override { opened = false; }
  bool input_open() const noexcept override { return opened; }
  std::vector<std::string> input_unavailable(daemon::InputDeviceNeeds) const override { return {}; }
  runtime::RuntimeResourceStats input_resources() const noexcept override { return {}; }
  daemon::PassiveInputPoll poll_input(std::span<const int>) override {
    return std::exchange(next, {});
  }
  bool show(const std::string_view key, const platform::OverlayFrame &frame) override {
    panels[std::string(key)] = true;
    lit = std::ranges::any_of(frame.bars, [](const platform::OverlayBar &bar) {
      return bar.presentation && bar.presentation->kind == core::OverlayItemKind::input &&
             core::row_lit(*bar.presentation);
    });
    return true;
  }
  void hide(const std::string_view key) noexcept override {
    if (const auto found = panels.find(key); found != panels.end()) panels.erase(found);
    lit = false;
  }
  void retain(std::span<const std::string> keys) noexcept override {
    std::erase_if(panels, [&](const auto &entry) {
      return std::ranges::find(keys, entry.first) == keys.end();
    });
    if (panels.empty()) lit = false;
  }
  std::vector<std::string> unavailable() const override { return {}; }
};

// Outlives the output, which the player's thread owns.
struct Speaker {
  std::mutex mutex;
  std::condition_variable changed;
  bool woken{};
  bool open{};
  bool heard{};

  [[nodiscard]] bool sounded() {
    const std::scoped_lock lock(mutex);
    return heard;
  }
};

class FakeOutput final : public layerc::audio::AudioOutput {
public:
  explicit FakeOutput(std::shared_ptr<Speaker> speaker) : speaker_(std::move(speaker)) {}

  void wake() noexcept override {
    const std::scoped_lock lock(speaker_->mutex);
    speaker_->woken = true;
    speaker_->changed.notify_all();
  }
  std::optional<layerc::audio::AudioFault> open() noexcept override {
    const std::scoped_lock lock(speaker_->mutex);
    speaker_->open = true;
    return std::nullopt;
  }
  layerc::audio::AudioEvent wait(const core::Milliseconds timeout) noexcept override {
    std::unique_lock lock(speaker_->mutex);
    const auto limit = speaker_->open ? std::min(timeout, core::Milliseconds{2}) : timeout;
    speaker_->changed.wait_for(lock, limit, [&] { return speaker_->woken; });
    speaker_->woken = false;
    return speaker_->open ? layerc::audio::AudioEvent::ready : layerc::audio::AudioEvent::none;
  }
  std::uint32_t sample_rate() const noexcept override { return 48'000; }
  std::optional<layerc::audio::AudioSpace> space(const core::TimePoint now) noexcept override {
    std::ranges::fill(block_, 0.0F);
    return layerc::audio::AudioSpace{.frames = block_, .first = now};
  }
  bool submit() noexcept override {
    const std::scoped_lock lock(speaker_->mutex);
    speaker_->heard |= std::ranges::any_of(block_, [](const float frame) { return frame != 0.0F; });
    return true;
  }
  std::string_view fault() const noexcept override { return "test_lost"; }
  void close() noexcept override {
    const std::scoped_lock lock(speaker_->mutex);
    speaker_->open = false;
  }

private:
  std::shared_ptr<Speaker> speaker_;
  std::vector<float> block_ = std::vector<float>(96);
};

core::GameProfile display_profile(const bool shown) {
  core::GameProfile profile;
  profile.id = "display";
  profile.name = "Display";
  profile.game.executable_name = "game";
  profile.cooldowns.push_back(
      {.id = "spell", .name = "Spell", .duration = core::Milliseconds{1000}});
  profile.bindings.push_back({.cooldown_id = "spell", .chord = {{key_a}}});
  core::Panel panel;
  panel.id = "keys";
  panel.name = "Keys";
  panel.bar.hide_when_ready = false;
  panel.items.emplace();
  panel.items->push_back({.id = "cooldown", .content = core::CooldownItem{"spell"}});
  if (shown) panel.items->push_back({.id = "a", .content = core::InputItem{"spell"}});
  profile.panels.push_back(std::move(panel));
  return profile;
}

struct Fixture {
  layerc::test::TempDirectory temp{"layerc-input-display"};
  layerc::test::ScopedEnvironment config{"XDG_CONFIG_HOME", temp.path() / "config"};
  layerc::test::ScopedEnvironment data{"XDG_DATA_HOME", temp.path() / "data"};
  std::vector<platform::StoredProfile> stored;
  FakeDisplay display;
  daemon::SessionEngine engine;
  runtime::DaemonKernel kernel{engine.runtime_services()};
  daemon::LinuxStatusSnapshot status;

  explicit Fixture(core::GameProfile profile = display_profile(true),
                   daemon::CueService::OutputFactory sound = layerc::audio::make_audio_output)
      : engine(std::move(sound)) {
    stored.push_back({temp.path() / "config" / "display.json", std::move(profile)});
    platform::WindowSnapshot window;
    window.window = 9;
    window.executable_name = "game";
    window.width = 800;
    window.height = 600;
    window.active = true;
    display.scan.authoritative = true;
    display.scan.windows.push_back(window);
    display.scan.active = 9;
    refresh(true);
  }
  ~Fixture() {
    kernel.quiesce();
    engine.stop_sessions(core::MonotonicClock::now());
  }
  void refresh(const bool configure) {
    const daemon::DisplayRoute route{.windows = &display,
                                     .monitors = &display,
                                     .overlay = &display,
                                     .capture = {},
                                     .inputs = {&display}};
    std::vector<std::string> diagnostics;
    engine.refresh(stored, configure, route, kernel, status, diagnostics);
    render();
  }
  void focus(const bool active) {
    display.scan.windows.front().active = active;
    display.scan.active = active ? 9 : 1;
    refresh(false);
  }
  void render(const core::Milliseconds later = {}) {
    (void)engine.render(core::MonotonicClock::now() + later);
  }
  void send(const core::InputToken token, const bool pressed, const bool devices_changed = false) {
    display.next = {.events = {{token, pressed}}, .devices_changed = devices_changed};
    (void)engine.poll_input({});
    render();
  }
  void tap_until_ready() {
    send(key_a, true);
    send(key_a, false);
  }
  [[nodiscard]] std::string last_match() const {
    const auto rows = engine.session_diagnostics();
    return rows.empty() ? std::string{} : rows.front().last_input_match;
  }
};

void only_a_seen_press_lights_a_row() {
  Fixture fixture;
  expect(fixture.engine.shows_input(), "a window session with an input row tracks its keys");
  fixture.send(key_a, true);
  expect(!fixture.display.lit, "the first press may be the repeat of a key already held");
  fixture.send(key_a, false);
  fixture.send(key_b, true);
  expect(!fixture.display.lit, "an unbound key lights nothing");
  fixture.send(key_a, true);
  expect(fixture.display.lit, "a press after a seen release lights the row");
  fixture.send(key_a, false);
  expect(fixture.display.lit &&
             fixture.engine.next_deadline(core::MonotonicClock::now()).has_value(),
         "a short tap stays lit with one deadline armed");
  fixture.render(core::min_input_lit_time);
  expect(!fixture.display.lit, "the deadline ends it");
}

void interruptions_clear_the_display() {
  const auto clears = [](const std::string_view what, const auto &interrupt) {
    Fixture fixture;
    fixture.tap_until_ready();
    fixture.send(key_a, true);
    if (!expect(fixture.display.lit && !fixture.last_match().empty(), "the row is lit first"))
      return;
    interrupt(fixture);
    fixture.render();
    expect(!fixture.display.lit && fixture.last_match().empty(),
           std::string(what) + " ends the row at once and forgets the last match");
    fixture.send(key_a, true);
    expect(!fixture.display.lit, std::string(what) + " keeps a still-held key dark");
    fixture.send(key_a, false);
    fixture.send(key_a, true);
    expect(fixture.display.lit, std::string(what) + " lets the next real press light it");
  };
  clears("focus loss", [](Fixture &fixture) {
    fixture.focus(false);
    fixture.focus(true);
  });
  clears("a lock and unlock or a sleep", [](Fixture &fixture) {
    fixture.engine.interrupt_input(true);
    fixture.engine.interrupt_input(false);
  });
  clears("a device change", [](Fixture &fixture) {
    fixture.display.next.devices_changed = true;
    (void)fixture.engine.poll_input({});
  });
  clears("an unchanged reload", [](Fixture &fixture) { fixture.refresh(true); });
}

void nothing_lights_while_locked() {
  Fixture fixture;
  fixture.tap_until_ready();
  fixture.engine.interrupt_input(true);
  fixture.send(key_a, false);
  fixture.send(key_a, true);
  expect(!fixture.display.lit && fixture.last_match().empty(),
         "keys typed at a lock screen light nothing and stay out of diagnostics");
  fixture.refresh(true);
  fixture.send(key_a, false);
  fixture.send(key_a, true);
  expect(!fixture.display.lit, "a reload does not end the lock by itself");
}

void global_sessions_have_no_input_display() {
  auto profile = display_profile(true);
  profile.game = {};
  profile.game.global = true;
  Fixture fixture(std::move(profile));
  fixture.tap_until_ready();
  fixture.send(key_a, true);
  expect(!fixture.engine.shows_input() && !fixture.display.lit,
         "a global session holds no input state and shows none");
}

void status_and_demand_never_tell() {
  // The same events, with and without the row, lit and dark.
  const auto run = [](const bool shown, const bool hold) {
    Fixture fixture(display_profile(shown));
    fixture.tap_until_ready();
    fixture.send(key_a, true);
    if (!hold) fixture.render(core::min_input_lit_time);
    fixture.engine.refresh_status(fixture.kernel, fixture.status);
    auto rows = fixture.engine.session_diagnostics();
    for (auto &row : rows) row.source_key.clear();
    const auto needs = fixture.engine.input_needs();
    std::vector<std::uint64_t> demand;
    for (std::size_t index = 0; index < runtime::capability_count; ++index)
      demand.push_back(fixture.kernel.demand().consumers(static_cast<runtime::Capability>(index)));
    return std::tuple{rows,
                      fixture.status.capabilities,
                      fixture.status.overlay_faults,
                      needs.keyboard,
                      needs.mouse,
                      needs.gamepad,
                      demand,
                      fixture.display.panels.size()};
  };
  const auto with = run(true, true);
  expect(with == run(false, true),
         "sessions, capabilities, faults, demand and devices match a profile without the row");
  expect(with == run(true, false), "and they are the same whether the row is lit or not");
}

void only_the_foreground_session_plays_cues() {
  constexpr core::Milliseconds duration{300};
  // Starts a cooldown in front, interrupts it, and lets its ready time pass.
  const auto sounds = [&](const bool global, const auto &interrupt) {
    auto profile = display_profile(false);
    profile.cooldowns.front().duration = duration;
    profile.cooldowns.front().cues = {
        layerc::test::cue_at(core::CueAnchor::ready, {}, core::Milliseconds{200})};
    if (global) {
      profile.game = {};
      profile.game.global = true;
    }
    // Its cooldown never starts, but it keeps the sound service in demand, so
    // a silent game is one that was skipped.
    core::GameProfile other;
    other.id = "other";
    other.name = "Other";
    other.game.global = true;
    other.cooldowns = profile.cooldowns;
    // A profile without a binding, panel or module gets no session.
    other.bindings = profile.bindings;
    other.bindings.front().chord.tokens = {key_b};
    const auto speaker = std::make_shared<Speaker>();
    Fixture fixture(std::move(profile),
                    [speaker] { return std::make_unique<FakeOutput>(speaker); });
    fixture.stored.push_back({fixture.temp.path() / "config" / "other.json", std::move(other)});
    fixture.refresh(true);
    expect(fixture.engine.session_diagnostics().size() == 2, "both profiles have a session");
    fixture.tap_until_ready();
    fixture.send(key_a, true);
    expect(!fixture.last_match().empty(), "the press starts the cooldown");
    interrupt(fixture);
    const auto end = core::MonotonicClock::now() + 3 * duration;
    while (core::MonotonicClock::now() < end) {
      fixture.render();
      std::this_thread::sleep_for(core::Milliseconds{5});
    }
    return speaker->sounded();
  };
  const auto nothing = [](Fixture &) {};
  const auto layerc_in_front = [](Fixture &fixture) {
    fixture.display.scan.windows.front().pid = static_cast<std::uint32_t>(::getpid());
    fixture.refresh(false);
  };
  expect(sounds(false, nothing), "a game in front plays its ready cue");
  expect(!sounds(false, [](Fixture &fixture) { fixture.focus(false); }),
         "a game in the background stays silent");
  expect(!sounds(false, [](Fixture &fixture) { fixture.engine.interrupt_input(true); }),
         "a locked session stays silent");
  expect(sounds(true, nothing), "a global profile plays its ready cue");
  expect(!sounds(true, layerc_in_front), "but not while a LayerC window is in front");
}

void a_layerc_window_in_front_is_noticed() {
  daemon::SessionRegistry registry;
  platform::WindowScan scan;
  scan.authoritative = true;
  platform::WindowSnapshot window;
  window.window = 9;
  window.pid = static_cast<std::uint32_t>(::getpid());
  window.active = true;
  scan.windows.push_back(window);
  registry.refresh(scan, core::MonotonicClock::now(), nullptr);
  expect(registry.layerc_in_front(), "a LayerC window with the focus counts");
  scan.windows.front().active = false;
  registry.refresh(scan, core::MonotonicClock::now(), nullptr);
  expect(!registry.layerc_in_front(), "one in the background does not");
  scan.windows.front().active = true;
  scan.windows.front().pid.reset();
  scan.windows.front().executable_name = "layere";
  scan.windows.front().executable_path = "/elsewhere/layere";
  registry.refresh(scan, core::MonotonicClock::now(), nullptr);
  expect(!registry.layerc_in_front(), "another program of the same name does not");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(only_a_seen_press_lights_a_row),
                 LAYERC_TEST_CASE(interruptions_clear_the_display),
                 LAYERC_TEST_CASE(nothing_lights_while_locked),
                 LAYERC_TEST_CASE(global_sessions_have_no_input_display),
                 LAYERC_TEST_CASE(status_and_demand_never_tell),
                 LAYERC_TEST_CASE(only_the_foreground_session_plays_cues),
                 LAYERC_TEST_CASE(a_layerc_window_in_front_is_noticed))
