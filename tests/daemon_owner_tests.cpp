#include "daemon_owner_tests.hpp"

#include "daemon_state.hpp"
#include "session_coordinator.hpp"
#include "storable_profile.hpp"
#include "test_support.hpp"

#include "layerc/core/live_edit.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/live_channel.hpp"
#include "layerc/platform/profile_deletion.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/profile_transaction.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <windows.h>

namespace layerc::daemon {

struct OverlayWindowTestAccess {
  static HWND hwnd(const OverlayWindow &overlay) { return overlay.window_; }
};

struct LiveEditHostTestAccess {
  static void observe(LiveEditHost &host,
                      std::function<void(const layerc::core::LiveMessage &)> observer) {
    host.reply_observer_ = std::move(observer);
  }
  static void expire_lease(LiveEditHost &host) {
    host.session_->last_heartbeat = layerc::core::MonotonicClock::now() -
        layerc::core::live_edit_lease - layerc::core::Milliseconds{1};
  }
  static auto &channel(LiveEditHost &host) { return *host.channel_; }
};

// Reaches the private presentation-timer owner with a caller-supplied
// message-only window; no transport, package resource or input is involved.
struct CompanionHostTestAccess {
  static void schedule(CompanionHost &host,
                       const std::optional<layerc::core::TimePoint> next,
                       const layerc::core::TimePoint now) {
    host.schedule_publication(next, now);
  }
};

} // namespace layerc::daemon

namespace layerc::test::daemon_owner {
namespace {

using namespace layerc::daemon;
using layerc::runtime::IRuntimeService;
using layerc::runtime::RuntimeResourceStats;
using layerc::runtime::ServiceReconcileStatus;

static_assert(std::is_base_of_v<IRuntimeService, InputRuntime>);
static_assert(std::is_base_of_v<IRuntimeService, HidRuntime>);
static_assert(std::is_base_of_v<IRuntimeService, VisualCaptureRuntime>);
static_assert(std::is_base_of_v<IRuntimeService, IsolatedVisualCaptureService>);
static_assert(std::is_base_of_v<IRuntimeService, AutomationRuntimeHost>);
static_assert(std::is_base_of_v<IRuntimeService, OverlayRuntime>);
static_assert(std::is_base_of_v<IRuntimeService, LiveEditHost>);
static_assert(std::is_base_of_v<IRuntimeService, CompanionHost>);

std::wstring disposable_pipe_name() {
  static unsigned sequence{};
  return L"\\\\.\\pipe\\LayerC.OwnerTest." +
         std::to_wstring(GetCurrentProcessId()) + L"." +
         std::to_wstring(++sequence);
}

// Real service owners, independently composed with narrow fake ports.
// No DaemonApp, product store, production pipe, input synthesis, or package
// transport is used. Binding references to later peers is inert; service calls
// begin only after this complete graph has been constructed.
class OwnerFixture final : public SessionControl,
                           public SessionQueries,
                           public RuntimeNotifications,
                           public RuntimeDiagnosticsSource,
                           public OverlayEventSink {
public:
  explicit OwnerFixture(std::wstring pipe = disposable_pipe_name(),
                        const DWORD expected_editor = 0)
      : live(sessions, *this, overlays, captures, automation, *this, *this,
             std::move(pipe), expected_editor),
        overlays(*this, sessions, live, window, *this, companion, captures),
        input(sessions, window, hid, automation, overlays, *this),
        hid(sessions, window, input, automation, *this),
        captures(sessions, live, overlays, automation, *this),
        isolated(captures), automation(sessions, live, overlays, window),
        companion(sessions, *this, *this, window) {}

  ~OwnerFixture() {
    live.quiesce();
    automation.quiesce();
    isolated.quiesce();
    captures.quiesce();
    overlays.quiesce();
    input.quiesce();
    hid.quiesce();
    companion.quiesce();
  }

  void reload_profiles() override { ++reloads; }
  void apply_profile_update(std::string, layerc::core::GameProfile,
                            layerc::core::ProfileRevision) override {
    ++updates;
  }
  void refresh_game_windows() override { ++refreshes; }
  [[nodiscard]] std::vector<Session *> foreground_sessions() const override {
    return foreground;
  }
  void sync_foreground_state() override { ++foreground_syncs; }
  void reconcile_runtime_services() override { ++reconciliations; }
  void update_tooltip(const std::wstring &value) override { tooltip = value; }
  [[nodiscard]] std::string runtime_diagnostics_json() const override {
    return "{\"ownerTest\":true}";
  }
  void on_overlay_event(DWORD, HWND) override {}

  TempDirectory sandbox{"LayerC-owner-test"};
  HWND window{};
  SessionRegistry sessions;
  LiveEditHost live;
  OverlayRuntime overlays;
  InputRuntime input;
  HidRuntime hid;
  VisualCaptureRuntime captures;
  IsolatedVisualCaptureService isolated;
  AutomationRuntimeHost automation;
  CompanionHost companion;

  std::vector<Session *> foreground;
  std::wstring tooltip;
  unsigned reloads{};
  unsigned updates{};
  unsigned refreshes{};
  unsigned foreground_syncs{};
  unsigned reconciliations{};
};

layerc::core::GameProfile input_profile() {
  layerc::core::GameProfile profile;
  profile.id = "owner-test";
  profile.game.global = true;
  layerc::core::CooldownDefinition cooldown;
  cooldown.id = "spell";
  cooldown.name = "Spell";
  cooldown.duration = layerc::core::Milliseconds{1000};
  profile.cooldowns.push_back(std::move(cooldown));
  layerc::core::InputBinding binding;
  binding.cooldown_id = "spell";
  binding.chord.tokens.push_back({layerc::core::InputDevice::keyboard, 0x1E});
  profile.bindings.push_back(std::move(binding));
  return profile;
}

Session &add_session(OwnerFixture &fixture,
                     layerc::core::GameProfile profile) {
  SessionInit init;
  init.profile = std::move(profile);
  init.source_key = "owner-source";
  fixture.sessions.sessions.push_back(
      std::make_unique<Session>(std::move(init)));
  return *fixture.sessions.sessions.back();
}

} // namespace

void input_owner_dispatches_without_a_daemon_app() {
  OwnerFixture fixture;
  auto &session = add_session(fixture, input_profile());
  session.clear_input_state();
  fixture.sessions.active_inputs.push_back(&session);
  fixture.input.process_input(
      session, {{layerc::core::InputDevice::keyboard, 0x1E}, true});
  const auto states =
      session.automation.snapshot(layerc::core::MonotonicClock::now());
  expect(states.size() == 1 && states.front().available_charges == 0,
         "the input owner dispatches the binding to its session engine");
  expect(session.last_input_match == "keyboard:30:press" &&
             fixture.tooltip == L"LayerD - triggered spell",
         "input match and trigger notification belong to the owner");
  expect(fixture.input.resources() == RuntimeResourceStats{},
         "code-authored input dispatch does not register or synthesize input");
  fixture.input.process_input(
      session, {{layerc::core::InputDevice::keyboard, 0x1E}, false});
  expect(session.last_input_match == "keyboard:30:press" &&
             session.automation.snapshot(
                 layerc::core::MonotonicClock::now()).front().available_charges ==
                 0,
         "release does not synthesize a second trigger or erase the last match");
}

void dormant_owners_do_not_recreate_resources() {
  OwnerFixture fixture;
  expect(fixture.captures.reconcile({}).status == ServiceReconcileStatus::ok &&
             fixture.isolated.reconcile({}).status ==
                 ServiceReconcileStatus::ok,
         "capture owners accept empty demand without creating a worker");
  fixture.captures.poll();
  fixture.captures.maintain();
  fixture.captures.retry();
  expect(fixture.captures.captures().empty() &&
             fixture.captures.snapshot_event() == nullptr &&
             !fixture.captures.needs_maintenance(),
         "capture polling and retry are inert when there are no consumers");
  fixture.captures.quiesce();
  fixture.isolated.quiesce();
  fixture.overlays.quiesce();
  fixture.overlays.mark_dirty();
  fixture.overlays.flush();
  fixture.companion.quiesce();
  fixture.companion.publish_snapshot(layerc::core::MonotonicClock::now());
  fixture.companion.poll();
  fixture.input.quiesce();
  fixture.hid.quiesce();
  fixture.automation.quiesce();

  expect(fixture.captures.resources() == RuntimeResourceStats{} &&
             fixture.isolated.resources() == RuntimeResourceStats{} &&
             fixture.overlays.resources() == RuntimeResourceStats{} &&
             fixture.companion.resources() == RuntimeResourceStats{} &&
             fixture.companion.resources().timers == 0 &&
             fixture.input.resources() == RuntimeResourceStats{} &&
             fixture.hid.resources() == RuntimeResourceStats{} &&
             fixture.automation.resources() == RuntimeResourceStats{},
         "quiesced owners release resources and a late dirty flush stays idle");
  expect(fixture.live.edit_session() == nullptr &&
             !fixture.live.authenticated() &&
             !fixture.live.send_authenticated(
                 {.type = layerc::core::LiveMessageType::runtime_status}),
         "the control owner cannot publish to an unauthenticated peer");
}

void automation_owner_controls_runtime_and_trace() {
  OwnerFixture fixture;
  auto base = input_profile();
  layerc::core::AutomationProfile profile;
  profile.profile_id = base.id;
  profile.variables.push_back(
      {.id = "started",
       .type = layerc::core::AutomationValueType::boolean,
       .default_value = layerc::core::AutomationValue{false}});
  layerc::core::AutomationDefinition definition;
  definition.id = "startup";
  definition.name = "Startup";
  layerc::core::AutomationRule rule;
  rule.id = "started";
  rule.event = layerc::core::AutomationEventKind::session_started;
  layerc::core::AutomationAction action;
  action.kind = layerc::core::AutomationActionKind::set_variable;
  action.target = "started";
  action.value = layerc::core::expr::literal(
      layerc::core::AutomationValue{true});
  rule.actions.push_back(std::move(action));
  definition.rules.push_back(std::move(rule));
  profile.automations.push_back(std::move(definition));

  ProfileSource source;
  source.key = "owner-source";
  source.path = fixture.sandbox.path() / L"owner.json";
  source.profile = base;
  source.modules.get<layerc::core::AutomationModule>().profile = profile;
  source.modules.get<layerc::core::AutomationModule>().mark_edited();
  auto init = source.to_session_init(false);
  fixture.sessions.sources.push_back(std::move(source));
  fixture.sessions.sessions.push_back(
      std::make_unique<Session>(std::move(init)));
  auto &session = *fixture.sessions.sessions.back();

  fixture.automation.set_trace_subscribed(true);
  expect(fixture.automation.reconcile({}).status ==
             ServiceReconcileStatus::ok &&
             session.automation.runtime() != nullptr,
         "the automation owner starts its matching session runtime");
  if (session.automation.runtime() != nullptr) {
    const auto &variables = session.automation.runtime()->snapshot().variables;
    const auto started = variables.find("started");
    expect(started != variables.end() &&
               started->second == layerc::core::AutomationValue{true},
           "the owner evaluates session-started effects without the shell");
    expect(fixture.automation.retry("owner-source", "started"),
           "automation retry is an owner operation");
  }
  expect(!fixture.automation.retry("other-source", "started"),
         "an unrelated source cannot retry this owner session");
  fixture.automation.set_trace_subscribed(false);
  expect(!fixture.automation.trace_subscribed(),
         "trace subscription is controlled and cleared by its owner");
  fixture.automation.quiesce();
  expect(session.automation.runtime() == nullptr &&
             fixture.automation.resources() == RuntimeResourceStats{},
         "quiescence stops runtimes and releases the owner's active resources");
}

void live_owner_owns_control_resources_and_faults() {
  {
    OwnerFixture fixture;
    expect(fixture.live.reconcile({}).status == ServiceReconcileStatus::ok,
           "the mandatory control owner starts its disposable pipe");
    expect(fixture.live.resources().handles == 4,
           "the control owner accounts the pipe and three I/O events");
    std::array<HANDLE, 3> handles{};
    expect(fixture.live.wait_handles(handles) != 0,
           "the owner exposes its pending control wait handle");
    fixture.live.poll();
    expect(!fixture.live.authenticated() &&
               fixture.live.edit_session() == nullptr &&
               fixture.updates == 0 && fixture.reloads == 0,
           "a listening pipe alone cannot authenticate or mutate profiles");
    fixture.live.quiesce();
    expect(fixture.live.resources() == RuntimeResourceStats{} &&
               fixture.live.wait_handles(handles) == 0 &&
               fixture.live.peer_process_id() == 0,
           "control quiescence drains I/O and releases every owned handle");
    fixture.live.poll();
    expect(fixture.live.resources() == RuntimeResourceStats{},
           "a late poll cannot restart a quiesced control owner");
    expect(fixture.live.reconcile({}).status == ServiceReconcileStatus::ok,
           "an explicit reconcile can restart the stopped owner");
  }
  {
    OwnerFixture fixture(L"not-a-named-pipe");
    const auto result = fixture.live.reconcile({});
    expect(result.status == ServiceReconcileStatus::failed &&
               !result.reason.empty() &&
               fixture.live.resources() == RuntimeResourceStats{},
           "control startup faults stay visible and release partial resources");
  }
}

// layer57 L57-01: LayerD answers an editor's Direct drag off request with the
// request's session and revision once it is applied. An on request and a
// stale off get no such answer, so an editor never takes either as confirmed.
void live_owner_confirms_direct_drag_off() {
  using layerc::core::LiveMessage;
  using Type = layerc::core::LiveMessageType;
  using layerc::platform::NamedPipeEditorDaemonChannel;
  constexpr layerc::core::EditSessionId id = 7;
  std::vector<HWND> watched;
  std::optional<LiveMessage> ended;
  bool released_at_reply{};
  const auto pipe = disposable_pipe_name();
  // Both ends trust this test process instead of the LayerD/LayerE images.
  OwnerFixture fixture(pipe, GetCurrentProcessId());
  if (!expect(fixture.live.reconcile({}).status == ServiceReconcileStatus::ok,
              "the control owner listens on its disposable pipe"))
    return;
  // The channel holds its 64 KiB read buffer inline; keep it off the case's
  // stack so the frame stays bounded under /analyze (C6262).
  const auto channel = std::make_unique<NamedPipeEditorDaemonChannel>(
      NamedPipeEditorDaemonChannel::Role::client, pipe, GetCurrentProcessId());
  auto &client = *channel;
  std::vector<LiveMessage> received;
  const auto pump = [&](const auto &done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    for (;;) {
      fixture.live.poll();
      for (auto &result : client.poll())
        if (auto *message = std::get_if<LiveMessage>(&result))
          received.push_back(std::move(*message));
      if (done() || std::chrono::steady_clock::now() >= deadline) return done();
      Sleep(1);
    }
  };
  const auto replies = [&](const Type type, const layerc::core::ProfileRevision revision,
                           const layerc::core::EditSessionId session) {
    return std::ranges::count_if(received, [&](const LiveMessage &message) {
      return message.type == type && message.revision == revision &&
             message.edit_session == session;
    });
  };
  const auto drag = [](const layerc::core::EditSessionId session,
                       const layerc::core::ProfileRevision revision, const bool enabled) {
    return LiveMessage{.type = Type::set_direct_drag, .revision = revision,
                       .edit_session = session, .direct_drag = enabled};
  };
  const auto direct_drag_on = [&] {
    return fixture.live.edit_session() != nullptr && fixture.live.edit_session()->direct_drag;
  };

  LiveMessage handshake;
  handshake.revision = 1;
  handshake.text = layerc::core::package_identity("LayerE");
  if (!expect(pump([&] { return client.connected() && fixture.live.connected(); }),
              "an editor connects to the control owner") ||
      !expect(client.send(handshake) &&
                  pump([&] { return replies(Type::acknowledgement, 1, 0) == 1; }) &&
                  fixture.live.authenticated(),
              "the editor authenticates"))
    return;
  const auto handshake_ack = std::ranges::find_if(received, [](const LiveMessage &message) {
    return message.type == Type::acknowledgement && message.revision == 1;
  });
  expect(handshake_ack != received.end() && handshake_ack->text.ends_with(
             "," + std::string(layerc::core::live_release_proof_capability)),
         "the LayerD handshake advertises the release-proof capability");

  // One bound cooldown and two bars to check every overlay. The bars
  // live only in this test process and close when the session ends.
  LiveMessage begin;
  begin.type = Type::begin_edit;
  begin.revision = 2;
  begin.edit_session = id;
  begin.target_window = reinterpret_cast<std::uintptr_t>(GetDesktopWindow());
  begin.profile_key = "owner-source";
  layerc::core::GameProfile profile;
  profile.id = "owner-edit";
  profile.name = "Owner edit";
  profile.game.executable_name = "owner-edit.exe";
  profile.cooldowns.push_back({.id = "spell", .name = "Spell",
                               .duration = layerc::core::Milliseconds{1000}});
  profile.panels.push_back({.id = "spell-bar", .name = "Spell",
                            .style = layerc::core::PanelStyle::bar,
                            .cooldown_ids = {"spell"}});
  profile.panels.push_back({.id = "spell-bar-2", .name = "Spell again",
                            .style = layerc::core::PanelStyle::bar,
                            .cooldown_ids = {"spell"}});
  profile.bindings.push_back(
      {.cooldown_id = "spell",
       .chord = {{{layerc::core::InputDevice::keyboard, 0x1E, 0}}}});
  begin.profile_json = layerc::core::serialize_profile_json(profile);
  if (!expect(client.send(begin) &&
                  pump([&] { return replies(Type::acknowledgement, 2, id) == 1; }) &&
                  fixture.live.edit_session() != nullptr,
              "LayerD starts the edit session"))
    return;

  const auto overlays_are_click_through = [&](bool transparent) {
    const auto *session = fixture.live.edit_session();
    return session && session->overlays.window_count() == profile.panels.size() &&
           std::ranges::all_of(profile.panels, [&](const auto &panel) {
             const auto *overlay = session->overlays.find(panel.id);
             const auto window = overlay ? OverlayWindowTestAccess::hwnd(*overlay) : nullptr;
             return window && IsWindow(window) &&
                    ((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0) == transparent;
           });
  };
  expect(client.send(drag(id, 3, true)) && pump(direct_drag_on), "Direct drag turns on");
  expect(overlays_are_click_through(false), "each session overlay loses WS_EX_TRANSPARENT for Direct drag");
  expect(client.send(drag(id, 4, false)) && pump([&] { return replies(Type::acknowledgement, 4, id) == 1; }),
         "LayerD answers the off request");
  expect(overlays_are_click_through(true),
         "every session overlay has WS_EX_TRANSPARENT when the off acknowledgement arrives");
  const auto answer = std::ranges::find_if(received, [](const LiveMessage &message) {
    return message.type == Type::acknowledgement && message.revision == 4;
  });
  expect(answer != received.end() && answer->text == layerc::core::live_direct_drag_off_ack &&
             fixture.live.edit_session() != nullptr && !direct_drag_on() &&
             replies(Type::acknowledgement, 3, id) == 0,
         "the answer names the applied off; the on request had none");

  expect(client.send(drag(id, 3, false)) && pump([&] { return replies(Type::error, 3, id) == 1; }) &&
             replies(Type::acknowledgement, 3, id) == 0,
         "a stale off is refused, never confirmed");

  LiveEditHostTestAccess::observe(fixture.live, [&](const LiveMessage &reply) {
    if (reply.type != Type::end_edit) return;
    ended = reply;
    released_at_reply = fixture.live.edit_session() == nullptr &&
        std::ranges::none_of(watched, [](HWND window) {
          return IsWindow(window) && IsWindowVisible(window);
        });
  });
  const auto watch_armed_overlays = [&] {
    watched.clear();
    if (!overlays_are_click_through(false)) return false;
    for (const auto &panel : profile.panels) {
      const auto *overlay = fixture.live.edit_session()->overlays.find(panel.id);
      const auto window = OverlayWindowTestAccess::hwnd(*overlay);
      if (!IsWindowVisible(window)) return false;
      watched.push_back(window);
    }
    return true;
  };
  if (!expect(client.send(drag(id, 5, true)) && pump(direct_drag_on) &&
                  watch_armed_overlays(),
              "the editor-end case starts with two visible mouse-taking overlays")) return;
  expect(client.send({.type = Type::end_edit, .revision = 6, .edit_session = id}) &&
             pump([&] { return replies(Type::end_edit, 5, id) == 1; }) &&
             ended && ended->revision == 5 && ended->edit_session == id &&
             ended->profile_key == begin.profile_key && ended->text == "editor ended session" &&
             released_at_reply,
         "at the editor end_edit reply every session overlay is already released");

  expect(client.send(drag(id, 7, true)) &&
             pump([&] { return replies(Type::error, 7, id) == 1; }),
         "a drag request for the ended session is rejected");
  const auto inactive = std::ranges::find_if(received, [](const LiveMessage &message) {
    return message.type == Type::error && message.revision == 7;
  });
  expect(inactive != received.end() && inactive->text == layerc::core::live_edit_session_inactive,
         "the ended-session error uses the shared not-active text");

  const auto start_armed = [&](const layerc::core::EditSessionId session) {
    begin.edit_session = session;
    begin.revision = 8;
    return client.send(begin) &&
           pump([&] { return replies(Type::acknowledgement, 8, session) == 1; }) &&
           client.send(drag(session, 9, true)) && pump(direct_drag_on) &&
           watch_armed_overlays();
  };
  if (!expect(start_armed(8), "the lease case starts with two visible mouse-taking overlays")) return;
  ended.reset();
  released_at_reply = false;
  LiveEditHostTestAccess::expire_lease(fixture.live);
  expect(pump([&] { return replies(Type::end_edit, 9, 8) == 1; }) &&
             ended && ended->revision == 9 && ended->edit_session == 8 &&
             ended->profile_key == begin.profile_key && ended->text == "edit lease expired" &&
             released_at_reply,
         "at the lease expiry end_edit reply every session overlay is already released");

  if (!expect(start_armed(9) &&
                  client.send({.type = Type::automation_trace_subscribe, .revision = 10}) &&
                  pump([&] { return replies(Type::acknowledgement, 10, 0) == 1; }) &&
                  fixture.automation.trace_subscribed(),
              "the old connection owns visible overlays and a trace subscription")) return;
  ended.reset();
  begin.edit_session = 10;
  begin.revision = 11;
  std::array<HANDLE, 3> events{};
  if (!expect(fixture.live.wait_handles(events) == 1 &&
                  client.send(handshake) && client.send(begin) &&
                  client.send(drag(10, 12, true)) &&
                  WaitForSingleObject(events.front(), 2000) == WAIT_OBJECT_0,
              "the old client leaves a completed read and buffered frame traffic")) return;
  client.reset_connection();

  auto &server = LiveEditHostTestAccess::channel(fixture.live);
  expect(server.poll().empty(), "the old connection's buffered frames are discarded");
  auto next = std::make_unique<NamedPipeEditorDaemonChannel>(
      NamedPipeEditorDaemonChannel::Role::client, pipe, GetCurrentProcessId());
  (void)next->poll();
  const auto reconnect_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!server.connected() && std::chrono::steady_clock::now() < reconnect_deadline) {
    (void)server.poll();
    Sleep(1);
  }
  if (!expect(server.connected() && next->connected() && direct_drag_on() &&
                  fixture.automation.trace_subscribed(),
              "the new transport connects before the owner sees the change")) return;
  fixture.live.poll();
  expect(fixture.live.connected() && !fixture.live.authenticated() && !ended &&
             fixture.live.edit_session() == nullptr && !fixture.automation.trace_subscribed() &&
             std::ranges::none_of(watched, [](HWND window) { return IsWindow(window); }),
         "a coalesced reconnect destroys the old session without replying to the new peer");
  if (!expect(next->send(handshake), "the fresh client can send its own handshake")) return;
  const auto authentication_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!fixture.live.authenticated() && std::chrono::steady_clock::now() < authentication_deadline) {
    fixture.live.poll();
    Sleep(1);
  }
  expect(fixture.live.authenticated() && fixture.live.edit_session() == nullptr,
         "the new handshake cannot start or arm a session from the old frames");
}

void companion_owner_timer_lifecycle() {
  OwnerFixture fixture;
  const HWND messages = CreateWindowExW(0, L"STATIC", L"LayerC owner timer", 0, 0,
                                        0, 0, 0, HWND_MESSAGE, nullptr, nullptr,
                                        nullptr);
  if (!expect(messages != nullptr,
              "the owner timer fixture creates a message-only window"))
    return;
  // CompanionHost holds a reference to the fixture's window member.
  fixture.window = messages;
  const auto now = layerc::core::MonotonicClock::now();
  const auto first = now + layerc::core::Milliseconds{125};
  layerc::daemon::CompanionHostTestAccess::schedule(fixture.companion, first, now);
  expect(fixture.companion.resources().timers == 1,
         "a 125 ms scheduled publication owns exactly one timer");
  layerc::daemon::CompanionHostTestAccess::schedule(
      fixture.companion, now + layerc::core::Milliseconds{250}, now);
  expect(fixture.companion.resources().timers == 1,
         "replacing the deadline still owns exactly one timer");
  layerc::daemon::CompanionHostTestAccess::schedule(fixture.companion, std::nullopt,
                                                    now);
  expect(fixture.companion.resources().timers == 0,
         "a null deadline cancels the owner timer");
  layerc::daemon::CompanionHostTestAccess::schedule(fixture.companion, first, now);
  expect(fixture.companion.resources().timers == 1,
         "a new deadline re-arms the single owner timer");
  fixture.overlays.quiesce();
  fixture.companion.quiesce();
  expect(fixture.companion.resources().timers == 0 &&
             fixture.overlays.resources() == RuntimeResourceStats{},
         "quiescence removes the owner timer and keeps native overlays released");
  fixture.companion.publish_snapshot(layerc::core::MonotonicClock::now());
  expect(fixture.companion.resources().timers == 0,
         "a stale publication cannot recreate the quiesced owner timer");
  fixture.window = nullptr;
  DestroyWindow(messages);
}

namespace {

// Replaces the native calls InputRuntime uses, one refusal at a time.
struct ScriptedInput {
  static inline bool refuse_keyboard{};
  static inline bool refuse_mouse{};
  static inline bool refuse_timer{};
  static inline int keyboard_calls{};
  static inline int mouse_calls{};

  static void reset() {
    refuse_keyboard = refuse_mouse = refuse_timer = false;
    keyboard_calls = mouse_calls = 0;
  }
  static BOOL WINAPI register_raw_input(PCRAWINPUTDEVICE devices, UINT, UINT) {
    const bool keyboard = devices->usUsage == 0x06;
    ++(keyboard ? keyboard_calls : mouse_calls);
    if (!(keyboard ? refuse_keyboard : refuse_mouse)) return TRUE;
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
  }
  static UINT_PTR WINAPI set_timer(HWND window, UINT_PTR id, UINT period,
                                   TIMERPROC callback) {
    if (!refuse_timer) return SetTimer(window, id, period, callback);
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return 0;
  }
};

bool has_text(const std::string &text, const std::string_view part) {
  return text.find(part) != std::string::npos;
}

class MessageWindow final {
public:
  MessageWindow()
      : handle(CreateWindowExW(0, L"STATIC", L"LayerC owner test", 0, 0, 0, 0, 0,
                               HWND_MESSAGE, nullptr, nullptr, nullptr)) {}
  ~MessageWindow() { if (handle) DestroyWindow(handle); }
  MessageWindow(const MessageWindow &) = delete;
  MessageWindow &operator=(const MessageWindow &) = delete;
  HWND handle;
};

} // namespace

void refused_raw_input_keeps_its_owner_and_retries() {
  ScriptedInput::reset();
  OwnerFixture fixture;
  InputRuntime input(fixture.sessions, fixture.window, fixture.hid,
                     fixture.automation, fixture.overlays, fixture,
                     {.register_raw_input = &ScriptedInput::register_raw_input,
                      .set_timer = &ScriptedInput::set_timer});
  auto profile = input_profile();
  profile.game.global = false;
  auto &session = add_session(fixture, std::move(profile));
  session.uses_raw_keyboard = session.uses_raw_mouse = true;
  fixture.sessions.active_inputs.push_back(&session);

  // Each device fails on its own; the other one keeps working untouched.
  ScriptedInput::refuse_keyboard = true;
  const auto refused = input.reconcile({});
  expect(refused.status == ServiceReconcileStatus::degraded &&
             has_text(refused.reason, "keyboard Raw Input could not start") &&
             !has_text(refused.reason, "mouse"),
         "a refused keyboard registration is named with its error");
  expect(ScriptedInput::keyboard_calls == 1 && ScriptedInput::mouse_calls == 1,
         "the mouse still registers after the keyboard is refused");
  ScriptedInput::refuse_keyboard = false;
  expect(input.reconcile({}).status == ServiceReconcileStatus::ok &&
             input.fault().empty() && ScriptedInput::keyboard_calls == 2 &&
             ScriptedInput::mouse_calls == 1,
         "the next reconcile retries only the refused keyboard");

  // A refused removal keeps the ownership, so it is asked for again.
  ScriptedInput::refuse_mouse = true;
  session.uses_raw_mouse = false;
  const auto kept = input.reconcile({});
  expect(kept.status == ServiceReconcileStatus::degraded &&
             has_text(kept.reason, "mouse Raw Input could not stop") &&
             ScriptedInput::mouse_calls == 2 && ScriptedInput::keyboard_calls == 2,
         "a refused mouse removal is reported and leaves the keyboard alone");
  input.quiesce();
  expect(ScriptedInput::keyboard_calls == 3 && ScriptedInput::mouse_calls == 3 &&
             has_text(input.fault(), "mouse Raw Input could not stop"),
         "quiescence retries the removal and keeps the fault visible");
  input.maintain();
  expect(ScriptedInput::mouse_calls == 4 && !input.fault().empty(),
         "maintenance keeps retrying after the last consumer left");
  ScriptedInput::refuse_mouse = false;
  input.maintain();
  expect(ScriptedInput::mouse_calls == 5 && input.fault().empty(),
         "a later removal clears the fault");
  input.maintain();
  expect(ScriptedInput::mouse_calls == 5 && ScriptedInput::keyboard_calls == 3,
         "nothing is left to retry");
}

void refused_timers_fall_back_to_the_daemon_loop() {
  using layerc::core::Milliseconds;
  using namespace std::chrono_literals;
  ScriptedInput::reset();
  const MessageWindow messages;
  if (!expect(messages.handle != nullptr, "the timer test has a message window"))
    return;

  // The store scan and input polling share this owner.
  WindowTimer scan(game_scan_timer, 1000ms, &ScriptedInput::set_timer);
  auto now = layerc::core::TimePoint{} + 1h;
  expect(!scan.fallback_wait(now) && !scan.take_fallback(now),
         "a stopped timer asks for no wake-up");
  ScriptedInput::refuse_timer = true;
  scan.start(messages.handle, now);
  expect(scan.wanted() && !scan.running() &&
             scan.error() == ERROR_NOT_ENOUGH_MEMORY &&
             scan.fallback_wait(now) == Milliseconds{1000},
         "a refused timer reports why and bounds the wait instead");
  expect(!scan.take_fallback(now + 999ms) && scan.take_fallback(now + 1000ms) &&
             !scan.take_fallback(now + 1001ms),
         "the fallback runs once a period");
  now += 1000ms;
  expect(scan.fallback_wait(now + 5s) == Milliseconds{0},
         "an overdue fallback is due at once");
  ScriptedInput::refuse_timer = false;
  expect(scan.take_fallback(now + 1000ms) && scan.running() &&
             scan.error() == ERROR_SUCCESS && !scan.fallback_wait(now + 1000ms) &&
             !scan.take_fallback(now + 5s),
         "the fallback hands over once Windows grants the timer");
  scan.stop();
  expect(!scan.wanted() && !scan.running(), "a stopped timer is released");

  OwnerFixture fixture;
  fixture.window = messages.handle;
  {
    InputRuntime input(fixture.sessions, fixture.window, fixture.hid,
                       fixture.automation, fixture.overlays, fixture,
                       {.register_raw_input = &ScriptedInput::register_raw_input,
                        .set_timer = &ScriptedInput::set_timer});
    auto &session = add_session(fixture, input_profile());
    session.uses_controller = true;
    fixture.sessions.active_inputs.push_back(&session);
    ScriptedInput::refuse_timer = true;
    const auto refused = input.reconcile({});
    expect(refused.status == ServiceReconcileStatus::degraded &&
               has_text(refused.reason, "input polling timer could not start") &&
               input.resources().timers == 0,
           "a refused polling timer is reported and not counted");
    const auto later = layerc::core::MonotonicClock::now() + 16ms;
    expect(input.poll_timer().take_fallback(later) && input.resources().timers == 0,
           "polling is due on the loop's own deadline meanwhile");
    ScriptedInput::refuse_timer = false;
    expect(input.poll_timer().take_fallback(later + 16ms) &&
               input.resources().timers == 1 && input.fault().empty(),
           "polling returns to its timer and the fault clears");
    input.quiesce();
    expect(input.resources().timers == 0, "quiescence releases the polling timer");
  }
  fixture.window = nullptr;
}

namespace {

// The same wiring DaemonApp uses for its tray menu, around a real menu.
struct MenuHost {
  static constexpr UINT_PTR maintenance_id = 1;
  static constexpr UINT_PTR close_id = 2;
  static constexpr UINT exit_command = WM_APP + 1;

  std::function<void()> maintain;
  std::vector<std::chrono::steady_clock::time_point> passes;
  bool open{};
  bool exited{};

  static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wparam,
                               LPARAM lparam) {
    auto *host = reinterpret_cast<MenuHost *>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (host && message == WM_TIMER && wparam == maintenance_id) {
      if (host->open) host->passes.push_back(std::chrono::steady_clock::now());
      host->maintain();
      return 0;
    }
    if (host && message == WM_TIMER && wparam == close_id) {
      EndMenu();
      return 0;
    }
    if (host && message == exit_command) {
      host->exited = true;
      return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
  }
};

} // namespace

// The editor stops answering while the tray menu is open for longer than the
// edit lease and the helper watchdog.
void open_menu_keeps_maintenance_running() {
  using layerc::core::LiveMessage;
  using Type = layerc::core::LiveMessageType;
  using layerc::platform::NamedPipeEditorDaemonChannel;
  using namespace std::chrono_literals;
  const auto pipe = disposable_pipe_name();
  OwnerFixture fixture(pipe, GetCurrentProcessId());
  if (!expect(fixture.live.reconcile({}).status == ServiceReconcileStatus::ok,
              "the control owner listens on its disposable pipe"))
    return;
  const auto client = std::make_unique<NamedPipeEditorDaemonChannel>(
      NamedPipeEditorDaemonChannel::Role::client, pipe, GetCurrentProcessId());
  const auto pump = [&](const auto &done) {
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!done() && std::chrono::steady_clock::now() < deadline) {
      fixture.live.poll();
      (void)client->poll();
      Sleep(1);
    }
    return done();
  };
  LiveMessage handshake;
  handshake.revision = 1;
  handshake.text = layerc::core::package_identity("LayerE");
  LiveMessage begin;
  begin.type = Type::begin_edit;
  begin.revision = 2;
  begin.edit_session = 7;
  begin.target_window = reinterpret_cast<std::uintptr_t>(GetDesktopWindow());
  begin.profile_key = "owner-source";
  auto profile = input_profile();
  profile.name = "Owner menu";
  profile.game = {};
  profile.game.executable_name = "owner-menu.exe";
  profile.panels.push_back({.id = "spell-bar", .name = "Spell",
                            .style = layerc::core::PanelStyle::bar,
                            .cooldown_ids = {"spell"}});
  begin.profile_json = layerc::core::serialize_profile_json(profile);
  if (!expect(pump([&] { return client->connected() && fixture.live.connected(); }) &&
                  client->send(handshake) &&
                  pump([&] { return fixture.live.authenticated(); }) &&
                  client->send(begin) &&
                  pump([&] { return fixture.live.edit_session() != nullptr; }),
              "an edit session is running before the menu opens"))
    return;

  MenuHost host;
  bool ended_while_open{};
  host.maintain = [&] {
    fixture.captures.maintain();
    fixture.live.poll();
    if (host.open && fixture.live.edit_session() == nullptr)
      ended_while_open = true;
  };
  const MessageWindow owner;
  const HMENU menu = CreatePopupMenu();
  if (!expect(owner.handle && menu &&
                  AppendMenuW(menu, MF_STRING, 1, L"Exit") != FALSE,
              "the menu fixture exists"))
    return;
  SetWindowLongPtrW(owner.handle, GWLP_USERDATA,
                    reinterpret_cast<LONG_PTR>(&host));
  SetWindowLongPtrW(owner.handle, GWLP_WNDPROC,
                    reinterpret_cast<LONG_PTR>(&MenuHost::proc));
  SetTimer(owner.handle, MenuHost::close_id, 2'500, nullptr);
  const auto opened = std::chrono::steady_clock::now();
  {
    const ModalMaintenance maintenance(owner.handle, MenuHost::maintenance_id);
    host.open = true;
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, 0, 0, 0, owner.handle, nullptr);
    host.open = false;
  }
  const auto closed = std::chrono::steady_clock::now();
  KillTimer(owner.handle, MenuHost::close_id);
  DestroyMenu(menu);
  if (!expect(closed - opened >= 2'300ms, "the menu stays open past both deadlines"))
    return;
  auto longest = std::chrono::steady_clock::duration{};
  auto previous = opened;
  for (const auto pass : host.passes) {
    longest = std::max(longest, pass - previous);
    previous = pass;
  }
  longest = std::max(longest, closed - previous);
  expect(host.passes.size() >= 4 && longest < 1s,
         "maintenance keeps its pace inside the menu's own message loop");
  expect(ended_while_open, "the edit lease expires while the menu is still open");

  // The menu's timer is gone, and commands posted by it still arrive.
  const auto passes = host.passes.size();
  PostMessageW(owner.handle, MenuHost::exit_command, 0, 0);
  const auto until = std::chrono::steady_clock::now() + 600ms;
  host.open = true;
  while (std::chrono::steady_clock::now() < until) {
    MSG message{};
    while (PeekMessageW(&message, owner.handle, 0, 0, PM_REMOVE))
      DispatchMessageW(&message);
    Sleep(5);
  }
  host.open = false;
  expect(host.exited && host.passes.size() == passes,
         "closing the menu ends its maintenance timer and delivers Exit");
}

// A deleted profile's session still runs its stopping rules when the profiles
// are reloaded. Their values must neither come back as a file nor reach a
// profile that takes over the path.
void retired_profiles_take_their_state_along() {
  using layerc::core::AutomationEventKind;
  using layerc::core::AutomationValue;
  using layerc::core::MonotonicClock;
  TempDirectory temp("LayerC-owner-retired");
  const ScopedEnvironment store_root("LAYERC_PROFILE_DIR", temp.path());
  if (!expect(store_root.applied(), "retired profiles use a disposable store"))
    return;
  const auto path = temp.path() / "reused.json";
  const auto state = layerc::platform::automation_state_path(path);

  const auto base = [](const std::string &id) {
    layerc::core::GameProfile profile;
    profile.id = id;
    profile.name = id;
    profile.game.global = true;
    return layerc::test::storable_profile(std::move(profile));
  };
  // Persists 10 when its session stops.
  const auto stopping_automation = [](const std::string &id) {
    layerc::core::AutomationProfile profile;
    profile.profile_id = id;
    profile.variables.push_back(
        {.id = "count",
         .type = layerc::core::AutomationValueType::integer,
         .default_value = AutomationValue(std::int64_t{0}),
         .persistent = true});
    layerc::core::AutomationAction action;
    action.kind = layerc::core::AutomationActionKind::set_variable;
    action.target = "count";
    action.value =
        layerc::core::expr::literal(AutomationValue(std::int64_t{10}));
    layerc::core::AutomationRule rule;
    rule.id = "stopping";
    rule.event = AutomationEventKind::session_stopping;
    rule.actions.push_back(std::move(action));
    layerc::core::AutomationDefinition definition;
    definition.id = "counter";
    definition.name = "Counter";
    definition.rules.push_back(std::move(rule));
    profile.automations.push_back(std::move(definition));
    return profile;
  };
  const auto store = [&](const std::string &id) {
    return expect(layerc::platform::write_profile_bundle(
                      path, base(id), std::nullopt, stopping_automation(id))
                      .ok(),
                  "the profile and its stopping rule are stored");
  };

  for (const bool replaced : {false, true}) {
    OwnerFixture fixture;
    SessionCoordinator coordinator(
        fixture.sessions, fixture.live, fixture.overlays, fixture.input,
        fixture.captures, fixture.automation, fixture.companion, fixture);
    const auto reload = [&] {
      coordinator.reload_profiles();
      (void)fixture.automation.reconcile({});
    };
    const auto count = [&]() -> std::optional<AutomationValue> {
      if (fixture.sessions.sessions.size() != 1) return std::nullopt;
      const auto *runtime =
          fixture.sessions.sessions.front()->automation.runtime();
      if (runtime == nullptr) return std::nullopt;
      return runtime->snapshot().variables.at("count");
    };
    if (!store("first-owner")) return;
    reload();
    if (!expect(count() == AutomationValue(std::int64_t{0}),
                "the first owner runs without stored values") ||
        !expect(layerc::platform::commit_profile_transaction(
                    temp.path(),
                    [&](std::vector<layerc::platform::ProfileFileMutation>
                            &mutations) {
                      return layerc::platform::plan_profile_deletion(path,
                                                                     mutations);
                    })
                    .ok(),
                "the first owner is deleted"))
      return;
    if (replaced &&
        (!store("second-owner") ||
         !expect(layerc::platform::write_automation_state(
                     path, stopping_automation("second-owner"),
                     {{"count", AutomationValue(std::int64_t{40})}})
                     .ok(),
                 "the second owner has state of its own")))
      return;

    reload();
    auto &persistence = fixture.automation.persistence();
    expect(persistence.pending_count() == 0 &&
               persistence.diagnostics().empty() &&
               persistence.checkpoint(MonotonicClock::now() +
                                          layerc::core::Milliseconds{10'000},
                                      true)
                   .empty(),
           "the stopped session leaves nothing to write or retry");
    if (!replaced) {
      expect(fixture.sessions.sessions.empty() &&
                 !std::filesystem::exists(state),
             "the deleted profile's state does not come back");
      continue;
    }
    const auto stored = layerc::platform::load_automation_state(
        path, stopping_automation("second-owner"));
    expect(count() == AutomationValue(std::int64_t{40}) && !stored.error &&
               stored.values.at("count") == AutomationValue(std::int64_t{40}),
           "the second owner starts from its own state and keeps it");
  }
}

} // namespace layerc::test::daemon_owner
