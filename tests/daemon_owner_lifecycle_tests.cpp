#include "daemon_owner_fixture.hpp"
#include "daemon_owner_tests.hpp"

#include "isolated_visual_worker.hpp"

namespace layerc::daemon {

// A helper that has started and then never reports progress. No process runs.
struct IsolatedVisualWorkerTestAccess {
  static std::unique_ptr<IsolatedVisualWorker> stalled() {
    auto worker = std::make_unique<IsolatedVisualWorker>(nullptr);
    ULONGLONG awake{}; // the worker's own clock, in 100 ns units
    (void)QueryUnbiasedInterruptTime(&awake);
    worker->last_progress_ms_.store(awake / 10'000U);
    worker->running_.store(true);
    return worker;
  }
};

struct VisualCaptureRuntimeTestAccess {
  static void add(VisualCaptureRuntime &captures, const HWND target,
                  std::unique_ptr<VisualCaptureHost> host) {
    captures.captures_.emplace(target, std::move(host));
  }
};

} // namespace layerc::daemon

namespace layerc::test::daemon_owner {
namespace {

// Receives the messages of a real menu opened the way DaemonApp opens its own.
struct MenuHost {
  static constexpr UINT_PTR maintenance_id = 1;
  static constexpr UINT_PTR close_id = 2;
  static constexpr UINT exit_command = WM_APP + 1;

  std::function<void()> maintain;
  std::vector<std::chrono::steady_clock::time_point> passes;
  bool open{};
  bool exited{};

  static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto *host = reinterpret_cast<MenuHost *>(GetWindowLongPtrW(window, GWLP_USERDATA));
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

// The editor stops answering, or disconnects, while the tray menu is open.
void open_menu_beside(const bool disconnects) {
  using layerc::core::LiveMessage;
  using Type = layerc::core::LiveMessageType;
  using layerc::platform::NamedPipeEditorDaemonChannel;
  using namespace std::chrono_literals;
  const auto pipe = disposable_pipe_name();
  OwnerFixture fixture(pipe, GetCurrentProcessId());
  if (!expect(fixture.live.reconcile({}).status == ServiceReconcileStatus::ok,
              "the control owner listens on its disposable pipe"))
    return;
  auto client = std::make_unique<NamedPipeEditorDaemonChannel>(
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
  profile.panels.push_back({.id = "spell-bar",
                            .name = "Spell",
                            .style = layerc::core::PanelStyle::bar,
                            .cooldown_ids = {"spell"}});
  begin.profile_json = layerc::core::serialize_profile_json(profile);
  if (!expect(pump([&] { return client->connected() && fixture.live.connected(); }) &&
                  client->send(handshake) && pump([&] { return fixture.live.authenticated(); }) &&
                  client->send(begin) &&
                  pump([&] { return fixture.live.edit_session() != nullptr; }),
              "an edit session is running before the menu opens"))
    return;

  MenuHost host;
  const MessageWindow owner;
  const HMENU menu = CreatePopupMenu();
  bool ended_while_open{};
  bool left_while_open{};
  bool stall_seen_while_open{};
  host.maintain = [&] {
    if (disconnects) {
      // Only the disconnect may end the session, not its lease.
      LiveEditHostTestAccess::renew_lease(fixture.live);
      client.reset();
    }
    // One right-click can ask for the menu twice.
    if (host.open)
      track_menu(menu, TPM_RIGHTBUTTON, {}, owner.handle, MenuHost::maintenance_id, host.open);
    fixture.captures.maintain();
    fixture.live.poll();
    if (!host.open) return;
    ended_while_open |= fixture.live.edit_session() == nullptr;
    left_while_open |= !fixture.live.connected();
    for (const auto &[target, worker] : fixture.captures.captures())
      stall_seen_while_open |= worker->status().last_error.find("no progress") != std::string::npos;
  };
  if (!expect(owner.handle && menu && AppendMenuW(menu, MF_STRING, 1, L"Exit") != FALSE,
              "the menu fixture exists"))
    return;
  SetWindowLongPtrW(owner.handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&host));
  SetWindowLongPtrW(owner.handle, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&MenuHost::proc));
  VisualCaptureRuntimeTestAccess::add(fixture.captures, GetDesktopWindow(),
                                      IsolatedVisualWorkerTestAccess::stalled());
  // Longer than the edit lease and the helper watchdog.
  SetTimer(owner.handle, MenuHost::close_id, 3'000, nullptr);
  const auto opened = std::chrono::steady_clock::now();
  track_menu(menu, TPM_RIGHTBUTTON, {}, owner.handle, MenuHost::maintenance_id, host.open);
  const auto closed = std::chrono::steady_clock::now();
  KillTimer(owner.handle, MenuHost::close_id);
  DestroyMenu(menu);
  if (!expect(closed - opened >= 2'800ms, "the menu stays open past both deadlines")) return;
  auto longest = std::chrono::steady_clock::duration{};
  auto previous = opened;
  for (const auto pass : host.passes) {
    longest = std::max(longest, pass - previous);
    previous = pass;
  }
  longest = std::max(longest, closed - previous);
  expect(host.passes.size() >= 4 && longest < 1s,
         "maintenance keeps its pace inside the menu's own message loop");
  expect(ended_while_open && left_while_open == disconnects,
         disconnects ? "a disconnected editor's session ends while the menu is open"
                     : "the edit lease expires while the menu is still open");
  expect(stall_seen_while_open, "a helper without progress is ended while the menu is open");

  // The menu's timer is gone, and commands posted by it still arrive.
  const auto passes = host.passes.size();
  PostMessageW(owner.handle, MenuHost::exit_command, 0, 0);
  const auto until = std::chrono::steady_clock::now() + 600ms;
  host.open = true;
  while (std::chrono::steady_clock::now() < until) {
    MSG message{};
    while (PeekMessageW(&message, owner.handle, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    Sleep(5);
  }
  host.open = false;
  expect(host.exited && host.passes.size() == passes,
         "closing the menu ends its maintenance timer and delivers Exit");
}

layerc::core::GameProfile stored_profile(const std::string &id) {
  layerc::core::GameProfile profile;
  profile.id = id;
  profile.name = id;
  profile.game.global = true;
  return layerc::test::storable_profile(std::move(profile));
}

// Persists 10 when its session stops.
layerc::core::AutomationProfile stopping_automation(const std::string &id) {
  using layerc::core::AutomationEventKind;
  using layerc::core::AutomationValue;
  layerc::core::AutomationProfile profile;
  profile.profile_id = id;
  profile.variables.push_back({.id = "count",
                               .type = layerc::core::AutomationValueType::integer,
                               .default_value = AutomationValue(std::int64_t{0}),
                               .persistent = true});
  layerc::core::AutomationAction action;
  action.kind = layerc::core::AutomationActionKind::set_variable;
  action.target = "count";
  action.value = layerc::core::expr::literal(AutomationValue(std::int64_t{10}));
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
}

} // namespace

void open_menu_keeps_maintenance_running() {
  open_menu_beside(false);
  open_menu_beside(true);
}

// A deleted profile's session still runs its stopping rules when the profiles
// are reloaded. Their values must neither come back as a file nor reach a
// profile that takes over the path.
void retired_profiles_take_their_state_along() {
  using layerc::core::AutomationValue;
  using layerc::core::MonotonicClock;
  TempDirectory temp("LayerC-owner-retired");
  const ScopedEnvironment store_root("LAYERC_PROFILE_DIR", temp.path());
  if (!expect(store_root.applied(), "retired profiles use a disposable store")) return;
  const auto path = temp.path() / "reused.json";
  const auto state = layerc::platform::automation_state_path(path);

  const auto store = [&](const std::string &id) {
    return expect(layerc::platform::write_profile_bundle(path, stored_profile(id), std::nullopt,
                                                         stopping_automation(id))
                      .ok(),
                  "the profile and its stopping rule are stored");
  };

  for (const bool replaced : {false, true}) {
    OwnerFixture fixture;
    SessionCoordinator coordinator(fixture.sessions, fixture.live, fixture.overlays, fixture.input,
                                   fixture.captures, fixture.automation, fixture.companion,
                                   fixture);
    const auto reload = [&] {
      coordinator.reload_profiles();
      (void)fixture.automation.reconcile({});
    };
    const auto count = [&]() -> std::optional<AutomationValue> {
      if (fixture.sessions.sessions.size() != 1) return std::nullopt;
      const auto *runtime = fixture.sessions.sessions.front()->automation.runtime();
      if (runtime == nullptr) return std::nullopt;
      return runtime->snapshot().variables.at("count");
    };
    if (!store("first-owner")) return;
    reload();
    if (!expect(count() == AutomationValue(std::int64_t{0}),
                "the first owner runs without stored values") ||
        !expect(layerc::platform::commit_profile_transaction(
                    temp.path(),
                    [&](std::vector<layerc::platform::ProfileFileMutation> &mutations) {
                      return layerc::platform::plan_profile_deletion(path, mutations);
                    })
                    .ok(),
                "the first owner is deleted"))
      return;
    if (replaced &&
        (!store("second-owner") || !expect(layerc::platform::write_automation_state(
                                               path, stopping_automation("second-owner"),
                                               {{"count", AutomationValue(std::int64_t{40})}})
                                               .ok(),
                                           "the second owner has state of its own")))
      return;

    reload();
    auto &persistence = fixture.automation.persistence();
    expect(
        persistence.pending_count() == 0 && persistence.diagnostics().empty() &&
            persistence.checkpoint(MonotonicClock::now() + layerc::core::Milliseconds{10'000}, true)
                .empty(),
        "the stopped session leaves nothing to write or retry");
    if (!replaced) {
      expect(fixture.sessions.sessions.empty() && !std::filesystem::exists(state),
             "the deleted profile's state does not come back");
      continue;
    }
    const auto stored =
        layerc::platform::load_automation_state(path, stopping_automation("second-owner"));
    expect(count() == AutomationValue(std::int64_t{40}) && !stored.error &&
               stored.values.at("count") == AutomationValue(std::int64_t{40}),
           "the second owner starts from its own state and keeps it");
  }
}

// A stopping session's last rules reach every other session, so none may be
// missing from the list while the others retire.
void several_profiles_retire_in_one_reload() {
  TempDirectory temp("LayerC-owner-several");
  const ScopedEnvironment store_root("LAYERC_PROFILE_DIR", temp.path());
  if (!expect(store_root.applied(), "several profiles use a disposable store")) return;
  const auto path_of = [&](const std::string &id) { return temp.path() / (id + ".json"); };
  for (const std::string id : {"first", "kept", "last"})
    if (!expect(layerc::platform::write_profile_bundle(path_of(id), stored_profile(id),
                                                       std::nullopt, stopping_automation(id))
                    .ok(),
                "a profile with a stopping rule is stored"))
      return;
  OwnerFixture fixture;
  SessionCoordinator coordinator(fixture.sessions, fixture.live, fixture.overlays, fixture.input,
                                 fixture.captures, fixture.automation, fixture.companion, fixture);
  coordinator.reload_profiles();
  (void)fixture.automation.reconcile({});
  if (!expect(fixture.sessions.sessions.size() == 3, "every profile runs")) return;
  for (const std::string id : {"first", "last"})
    expect(layerc::platform::commit_profile_transaction(
               temp.path(),
               [&](std::vector<layerc::platform::ProfileFileMutation> &mutations) {
                 return layerc::platform::plan_profile_deletion(path_of(id), mutations);
               })
               .ok(),
           "a profile on each side of the kept one is deleted");
  coordinator.reload_profiles();
  expect(fixture.sessions.sessions.size() == 1 &&
             fixture.sessions.sessions.front()->automation.profile().id == "kept",
         "only the kept profile goes on");
}

namespace {

// The profile is deleted and stored again before the daemon reloads, so the
// reload finds the same id at the same path. An editor save names a profile that
// the daemon has not scanned yet by its case-folded key.
void recreated_profile_starts_over(const bool first_seen_by_save) {
  using layerc::core::AutomationValue;
  TempDirectory temp("LayerC-owner-recreated");
  const ScopedEnvironment store_root("LAYERC_PROFILE_DIR", temp.path());
  if (!expect(store_root.applied(), "recreated profiles use a disposable store")) return;
  const auto path = temp.path() / "recreated.json";
  const auto automation = stopping_automation("recreated");
  const auto store = [&] {
    return expect(layerc::platform::write_profile_bundle(path, stored_profile("recreated"),
                                                         std::nullopt, automation)
                      .ok(),
                  "the profile is stored");
  };
  OwnerFixture fixture;
  SessionCoordinator coordinator(fixture.sessions, fixture.live, fixture.overlays, fixture.input,
                                 fixture.captures, fixture.automation, fixture.companion, fixture);
  const auto count_is = [&](const std::int64_t value) {
    if (fixture.sessions.sessions.size() != 1) return false;
    const auto *runtime = fixture.sessions.sessions.front()->automation.runtime();
    return runtime != nullptr &&
           runtime->snapshot().variables.at("count") == AutomationValue(value);
  };
  if (!store() || !expect(layerc::platform::write_automation_state(
                              path, automation, {{"count", AutomationValue(std::int64_t{40})}})
                              .ok(),
                          "the profile has stored state"))
    return;
  if (first_seen_by_save)
    coordinator.apply_profile_update(layerc::platform::canonical_profile_key(path),
                                     stored_profile("recreated"), {});
  else
    coordinator.reload_profiles();
  (void)fixture.automation.reconcile({});
  if (!expect(count_is(40), "the session starts from the stored state") ||
      !expect(layerc::platform::commit_profile_transaction(
                  temp.path(),
                  [&](std::vector<layerc::platform::ProfileFileMutation> &mutations) {
                    return layerc::platform::plan_profile_deletion(path, mutations);
                  })
                  .ok(),
              "the profile is deleted") ||
      !store())
    return;
  coordinator.reload_profiles();
  (void)fixture.automation.reconcile({});
  expect(count_is(0) && fixture.automation.persistence().pending_count() == 0 &&
             !std::filesystem::exists(layerc::platform::automation_state_path(path)),
         "the new profile does not get the deleted values");
}

} // namespace

void recreated_profiles_start_over() {
  recreated_profile_starts_over(false);
  recreated_profile_starts_over(true);
}

} // namespace layerc::test::daemon_owner
