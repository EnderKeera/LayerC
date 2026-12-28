// LayerD's input display on Windows: which events may light a row, what clears
// it, and that no other surface can tell. Key states are scripted; no real
// keyboard, mouse or controller is read.
#include "daemon_owner_fixture.hpp"
#include "daemon_owner_tests.hpp"

#include "input_demand.hpp"
#include "layerc/core/input_display.hpp"
#include "layerc/core/panel_presentation.hpp"

#include <set>

namespace layerc::test::daemon_owner {
namespace {

using layerc::core::InputDevice;
using layerc::core::InputToken;
using layerc::core::MonotonicClock;

constexpr InputToken key_a{InputDevice::keyboard, 0x1E, 0};
constexpr InputToken key_b{InputDevice::keyboard, 0x30, 0};
constexpr InputToken pad_a{InputDevice::controller, 13, 0};

struct ScriptedKeys {
  static inline std::set<int> down;
  static inline bool input_desktop{true};
  static inline bool pad_connected{};
  static inline WORD pad_buttons{};
  static void reset() {
    down.clear();
    input_desktop = true;
    pad_connected = false;
    pad_buttons = 0;
  }
  static SHORT WINAPI key_state(const int key) {
    return down.contains(key) ? static_cast<SHORT>(0x8000) : SHORT{0};
  }
  static bool on_input_desktop() { return input_desktop; }
  static DWORD WINAPI controller(const DWORD index, XINPUT_STATE *state) noexcept {
    if (index != 0 || !pad_connected) return ERROR_DEVICE_NOT_CONNECTED;
    *state = {};
    state->Gamepad.wButtons = pad_buttons;
    return ERROR_SUCCESS;
  }
  static InputPlatform platform() {
    InputPlatform result;
    result.key_state = &key_state;
    result.controller_state = &controller;
    result.on_input_desktop = &on_input_desktop;
    return result;
  }
};

// The "spell" cooldown on A and "guard" on the controller's A button, one input
// row for each. `shown` false gives the same profile without the rows.
layerc::core::GameProfile display_profile(const bool shown = true) {
  auto profile = input_profile();
  profile.game = {};
  profile.game.executable_name = "game.exe";
  profile.cooldowns.push_back(
      {.id = "guard", .name = "Guard", .duration = layerc::core::Milliseconds{1000}});
  profile.bindings.push_back({.cooldown_id = "guard", .chord = {{pad_a}}});
  layerc::core::Panel panel;
  panel.id = "keys";
  panel.name = "Keys";
  panel.items.emplace();
  panel.items->push_back({.id = "cooldown", .content = layerc::core::CooldownItem{"spell"}});
  if (shown) {
    panel.items->push_back({.id = "a", .content = layerc::core::InputItem{"spell"}});
    panel.items->push_back({.id = "pad", .content = layerc::core::InputItem{"guard"}});
  }
  profile.panels.push_back(std::move(panel));
  return profile;
}

struct DisplayFixture {
  OwnerFixture owners;
  InputRuntime input{owners.sessions,         owners.window,   owners.hid,
                     owners.automation,       owners.overlays, owners,
                     ScriptedKeys::platform()};
  Session *session{};

  explicit DisplayFixture(layerc::core::GameProfile profile = display_profile()) {
    ScriptedKeys::reset();
    session = &add_session(owners, std::move(profile));
    owners.sessions.active_inputs.push_back(session);
    input.observe_released_input(*session);
  }
  void send(const InputToken token, const bool pressed) {
    input.process_input(*session, {.token = token, .pressed = pressed});
  }
  [[nodiscard]] bool lit(const std::string_view cooldown = "spell") const {
    return session->held.lit(cooldown);
  }
};

} // namespace

void input_display_lights_only_for_presses_it_saw() {
  DisplayFixture fixture;
  auto &session = *fixture.session;
  fixture.send(key_b, true);
  expect(!fixture.lit() && session.last_input_match.empty(), "an unbound key lights nothing");
  fixture.send(key_a, true);
  expect(fixture.lit() && !fixture.lit("guard"), "a bound press lights its own row only");

  // A key that is already down when the session starts to receive input.
  DisplayFixture held;
  ScriptedKeys::down = {'A'};
  (void)held.session->clear_shown_input();
  held.input.observe_released_input(*held.session);
  held.send(key_a, true);
  expect(!held.lit(), "a key that was already down does not light through its repeat");
  held.send(key_a, false);
  held.send(key_a, true);
  expect(held.lit(), "it lights after its release was seen");

  // The matcher's own seeding never reaches the display.
  DisplayFixture seeded;
  seeded.session->input.seed(key_a, true);
  expect(!seeded.lit() && !seeded.session->held.next_deadline(), "a seeded key lights nothing");

  // Another session's events, or a session that is not active.
  DisplayFixture background;
  background.owners.sessions.active_inputs.clear();
  background.send(key_a, true);
  expect(!background.lit(), "an inactive session lights nothing");
}

void input_display_clears_when_input_was_interrupted() {
  const auto clears = [](const std::string_view what, const auto &interrupt) {
    DisplayFixture fixture;
    fixture.send(key_a, true);
    if (!expect(fixture.lit() && !fixture.session->last_input_match.empty(),
                "the row is lit before the interruption"))
      return;
    ScriptedKeys::down = {'A'};
    interrupt(fixture);
    expect(!fixture.lit() && fixture.session->last_input_match.empty() &&
               !fixture.session->held.next_deadline(),
           std::string(what) + " ends the row at once and forgets the last match");
    fixture.send(key_a, true);
    expect(!fixture.lit(), std::string(what) + " keeps a still-held key dark");
    fixture.send(key_a, false);
    fixture.send(key_a, true);
    expect(fixture.lit(), std::string(what) + " lets the next real press light it");
  };
  clears("focus loss", [](DisplayFixture &fixture) { fixture.session->clear_input_state(); });
  clears("a desktop switch, lock or sleep",
         [](DisplayFixture &fixture) { fixture.input.interrupt_input(); });
  clears("a device change", [](DisplayFixture &fixture) { fixture.input.clear_shown_input(); });
  clears("a reload", [](DisplayFixture &fixture) { fixture.session->rebuild_shown_input(); });

  // On UAC's desktop every key reads as up, which proves nothing.
  DisplayFixture secure;
  secure.send(key_a, true);
  ScriptedKeys::input_desktop = false;
  secure.input.interrupt_input();
  secure.send(key_a, true);
  expect(!secure.lit(), "a key is not believed to be up while another desktop has the keyboard");

  DisplayFixture locked;
  locked.owners.sessions.shown_input_suspended = true;
  locked.send(key_a, true);
  expect(!locked.lit() && locked.session->last_input_match.empty(),
         "a locked session neither lights a row nor records the key in diagnostics");
}

void desktop_switch_forgets_a_missed_release() {
  DisplayFixture fixture;
  const layerc::core::InputEvent press{key_b, true};
  expect(fixture.session->input.changes_state(press) &&
             !fixture.session->input.changes_state(press),
         "a repeat is one press for automation");
  // The release happens on the secure desktop and is never seen.
  fixture.input.interrupt_input();
  expect(fixture.session->input.changes_state(press),
         "after a desktop switch the next press is new, not a stale repeat");
}

void input_display_waits_for_a_connecting_controller() {
  DisplayFixture fixture;
  fixture.input.seed_controller_states();
  ScriptedKeys::pad_connected = true;
  ScriptedKeys::pad_buttons = XINPUT_GAMEPAD_A;
  fixture.owners.sessions.input_foreground = GetAncestor(GetForegroundWindow(), GA_ROOT);
  fixture.input.poll_input_devices();
  expect(!fixture.lit("guard"), "a button held while its controller connects lights nothing");
  ScriptedKeys::pad_buttons = 0;
  fixture.input.poll_input_devices();
  ScriptedKeys::pad_buttons = XINPUT_GAMEPAD_A;
  fixture.input.poll_input_devices();
  expect(fixture.lit("guard"), "a later press of it does");
}

void global_sessions_have_no_input_display() {
  auto profile = display_profile();
  profile.game = {};
  profile.game.global = true;
  DisplayFixture fixture(std::move(profile));
  fixture.send(key_a, false);
  fixture.send(key_a, true);
  expect(!fixture.session->held.tracking() && !fixture.lit(),
         "a global session holds no input state at all");
}

void input_display_reaches_no_other_surface() {
  const MessageWindow messages;
  if (!expect(messages.handle != nullptr, "the publication test has a message window")) return;
  DisplayFixture fixture;
  fixture.owners.window = messages.handle;
  fixture.owners.overlays.flush();
  const auto now = MonotonicClock::now();
  // publish_snapshot() always resets this timer, so it proves a publication.
  const auto arm = [&] {
    CompanionHostTestAccess::schedule(fixture.owners.companion, now + std::chrono::hours{1}, now);
  };
  const auto armed = [&] { return fixture.owners.companion.resources().timers == 1; };
  arm();
  fixture.owners.overlays.mark_shown_input_dirty();
  fixture.owners.overlays.flush();
  expect(armed(), "a change of a shown key publishes no Game Bar snapshot");
  fixture.owners.overlays.mark_dirty();
  fixture.owners.overlays.flush();
  expect(!armed(), "an ordinary overlay change still does");

  // The same input with and without the rows.
  const auto run = [](const bool shown) {
    DisplayFixture run_fixture(display_profile(shown));
    run_fixture.send(key_b, true);
    run_fixture.send(key_a, true);
    const auto &profile = run_fixture.session->automation.profile();
    return std::tuple{run_fixture.session->last_input_match, run_fixture.owners.tooltip,
                      input_device_demand(profile, nullptr),
                      layerc::core::overlay_item_diagnostics(profile, nullptr, {})};
  };
  expect(run(true) == run(false),
         "diagnostics, tray text and requested devices are the same with and without the rows");
}

} // namespace layerc::test::daemon_owner
