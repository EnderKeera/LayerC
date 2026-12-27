// LayerD's session-only attach on Windows, against windows of this process.
#include "daemon_owner_fixture.hpp"
#include "daemon_owner_tests.hpp"

#include "layerc/core/session_attach.hpp"
#include "layerc/platform/text.hpp"

namespace layerc::test::daemon_owner {
namespace {

using layerc::core::AttachError;
using layerc::core::AttachWindow;

// A visible top-level window that never takes focus.
class GameWindow final {
public:
  explicit GameWindow(const wchar_t *title)
      : handle(CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", title,
                               WS_OVERLAPPEDWINDOW, 40, 40, 320, 240, nullptr, nullptr, nullptr,
                               nullptr)) {
    if (handle) ShowWindow(handle, SW_SHOWNOACTIVATE);
  }
  ~GameWindow() { close(); }
  GameWindow(const GameWindow &) = delete;
  GameWindow &operator=(const GameWindow &) = delete;
  void close() {
    if (handle) DestroyWindow(std::exchange(handle, nullptr));
  }
  [[nodiscard]] AttachWindow target() const {
    return {reinterpret_cast<std::uintptr_t>(handle), GetCurrentProcessId()};
  }
  HWND handle;
};

// A stored profile whose matcher finds the "LayerC attach matched" window.
struct AttachFixture {
  TempDirectory store{"LayerC-attach"};
  ScopedEnvironment root{"LAYERC_PROFILE_DIR", store.path()};
  std::filesystem::path path{store.path() / "game.json"};
  layerc::core::GameProfile profile{matching_profile()};
  GameWindow matched{L"LayerC attach matched"};
  GameWindow chosen{L"LayerC attach chosen"};
  OwnerFixture owners;
  // The test's own windows stand in for a game, so LayerD must be another process.
  SessionCoordinator coordinator{owners.sessions,  owners.live,     owners.overlays,
                                 owners.input,     owners.captures, owners.automation,
                                 owners.companion, owners,          GetCurrentProcessId() + 1};

  static layerc::core::GameProfile matching_profile() {
    layerc::core::GameProfile profile;
    profile.id = "game";
    profile.name = "Game";
    std::wstring module(32'768, L'\0');
    (void)GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    profile.game.executable_name =
        layerc::platform::wide_to_utf8(std::filesystem::path(module.c_str()).filename().wstring());
    profile.game.window_title = "LayerC attach matched";
    return layerc::test::storable_profile(std::move(profile));
  }
  [[nodiscard]] bool ready() const {
    return expect(root.applied() && matched.handle && chosen.handle,
                  "the attach fixture has a private store and two windows");
  }
  [[nodiscard]] bool save() {
    return expect(
        layerc::platform::write_profile_bundle(path, profile, std::nullopt, std::nullopt).ok(),
        "the profile is stored");
  }
  [[nodiscard]] std::string key() const { return layerc::platform::canonical_profile_key(path); }
  [[nodiscard]] HWND running_on() const {
    const auto &sessions = owners.sessions.sessions;
    return sessions.size() == 1 ? sessions.front()->game_window : nullptr;
  }
  [[nodiscard]] bool attached() const { return !owners.sessions.attachments.empty(); }
};

} // namespace

void attach_overrides_matching_and_the_store() {
  AttachFixture fixture;
  if (!fixture.ready() || !fixture.save()) return;
  const auto stored_files = [&] {
    std::vector<std::pair<std::filesystem::path, std::optional<std::string>>> files;
    for (const auto &entry : std::filesystem::recursive_directory_iterator(fixture.store.path()))
      if (entry.is_regular_file())
        files.emplace_back(entry.path(), layerc::test::read_file(entry.path()));
    std::ranges::sort(files);
    return files;
  };
  const auto before = stored_files();
  auto &coordinator = fixture.coordinator;
  coordinator.reload_profiles();
  if (!expect(fixture.running_on() == fixture.matched.handle, "the profile runs on its match"))
    return;
  expect(!coordinator.attach_session(fixture.key(), fixture.chosen.target()) &&
             fixture.running_on() == fixture.chosen.handle,
         "an attached profile runs on the chosen window only");
  coordinator.reload_profiles();
  expect(fixture.running_on() == fixture.chosen.handle, "a reload keeps the attachment");
  fixture.profile.name = "Renamed";
  coordinator.apply_profile_update(fixture.key(), fixture.profile, 1);
  expect(fixture.running_on() == fixture.chosen.handle, "a save keeps the attachment");
  expect(!coordinator.attach_session(fixture.key(), fixture.matched.target()) &&
             fixture.owners.sessions.attachments.all().size() == 1 &&
             fixture.running_on() == fixture.matched.handle,
         "attaching again moves the profile");
  (void)coordinator.attach_session(fixture.key(), fixture.chosen.target());
  coordinator.detach_session(fixture.key());
  coordinator.detach_session(fixture.key());
  expect(!fixture.attached() && fixture.running_on() == fixture.matched.handle,
         "a detached profile returns to its matcher");
  expect(!before.empty() && stored_files() == before,
         "attach, reload, save and detach leave every stored file as it was");
}

void attachment_lifetime_follows_its_window() {
  AttachFixture fixture;
  if (!fixture.ready() || !fixture.save()) return;
  auto &coordinator = fixture.coordinator;
  coordinator.reload_profiles();
  if (!expect(!coordinator.attach_session(fixture.key(), fixture.chosen.target()),
              "the window is attached"))
    return;
  ShowWindow(fixture.chosen.handle, SW_SHOWMINNOACTIVE);
  coordinator.refresh_game_windows();
  expect(IsIconic(fixture.chosen.handle) && fixture.attached() &&
             fixture.owners.sessions.sessions.empty(),
         "a minimized window has no session, and the matcher does not step in");
  ShowWindow(fixture.chosen.handle, SW_SHOWNOACTIVATE);
  coordinator.refresh_game_windows();
  expect(fixture.running_on() == fixture.chosen.handle, "restoring the window resumes the profile");
  ShowWindow(fixture.chosen.handle, SW_HIDE);
  coordinator.refresh_game_windows();
  expect(fixture.attached() && fixture.owners.sessions.sessions.empty(),
         "a hidden window stays attached without a session");

  auto reused = fixture.chosen.target();
  ++reused.pid;
  fixture.owners.sessions.attachments.attach(fixture.key(), fixture.profile.id, reused);
  coordinator.refresh_game_windows();
  expect(!fixture.attached() && fixture.running_on() == fixture.matched.handle,
         "the same window under another process does not inherit the attachment");

  ShowWindow(fixture.chosen.handle, SW_SHOWNOACTIVATE);
  if (!expect(!coordinator.attach_session(fixture.key(), fixture.chosen.target()),
              "the window is attached again"))
    return;
  fixture.chosen.close();
  coordinator.refresh_game_windows();
  expect(!fixture.attached() && fixture.running_on() == fixture.matched.handle,
         "closing the window ends the attachment");
}

void attachment_ends_with_its_profile() {
  const auto ends = [](const std::string_view what, auto change) {
    AttachFixture fixture;
    if (!fixture.ready() || !fixture.save()) return;
    fixture.coordinator.reload_profiles();
    if (!expect(!fixture.coordinator.attach_session(fixture.key(), fixture.chosen.target()),
                "the window is attached"))
      return;
    if (!change(fixture)) return;
    fixture.coordinator.reload_profiles();
    expect(!fixture.attached(), std::string(what) + " ends the attachment");
  };
  ends("disabling the profile", [](AttachFixture &fixture) {
    fixture.profile.enabled = false;
    return fixture.save();
  });
  ends("making it global", [](AttachFixture &fixture) {
    fixture.profile.game = {};
    fixture.profile.game.global = true;
    return fixture.save();
  });
  ends("removing it", [](AttachFixture &fixture) {
    std::error_code error;
    return expect(std::filesystem::remove(fixture.path, error), "the profile file is removed");
  });
}

void unreadable_store_keeps_the_attachment() {
  AttachFixture fixture;
  if (!fixture.ready() || !fixture.save()) return;
  auto &coordinator = fixture.coordinator;
  coordinator.reload_profiles();
  if (!expect(!coordinator.attach_session(fixture.key(), fixture.chosen.target()),
              "the window is attached"))
    return;
  const auto bytes = layerc::test::read_file(fixture.path).value_or("");
  const auto waits = [&] { return fixture.attached() && fixture.owners.sessions.sessions.empty(); };
  // Two files with one id make the whole store unreadable.
  const auto copy = fixture.store.path() / "copy.json";
  std::error_code error;
  if (!expect(layerc::test::write_file(copy, bytes), "a second file repeats the id")) return;
  coordinator.reload_profiles();
  expect(waits(), "a store that cannot be read stops the profile but keeps its attachment");
  auto other = fixture.profile;
  other.id = "other";
  coordinator.apply_profile_update(
      layerc::platform::canonical_profile_key(fixture.store.path() / "other.json"), other, 1);
  expect(fixture.attached(), "a save of another profile does not end it");
  std::filesystem::remove(copy, error);
  coordinator.reload_profiles();
  expect(fixture.running_on() == fixture.chosen.handle, "the next good read resumes it");
  if (!expect(layerc::test::write_file(fixture.path, "{"), "the profile file is damaged")) return;
  coordinator.reload_profiles();
  expect(waits(), "one unreadable profile file keeps its attachment");
  if (!expect(layerc::test::write_file(fixture.path, bytes), "the profile file is repaired"))
    return;
  coordinator.reload_profiles();
  expect(fixture.running_on() == fixture.chosen.handle, "the repaired file resumes it");
  std::filesystem::remove(fixture.path, error);
  coordinator.reload_profiles();
  expect(!fixture.attached(), "a good read without the profile ends the attachment");
}

void attach_refusals_name_their_reason() {
  AttachFixture fixture;
  if (!fixture.ready() || !fixture.save()) return;
  auto &coordinator = fixture.coordinator;
  coordinator.reload_profiles();
  const auto refuses = [&](const AttachError expected, const std::string_view key,
                           const AttachWindow target, const std::string_view what) {
    expect(coordinator.attach_session(key, target) == expected && !fixture.attached(), what);
  };
  const auto target = fixture.chosen.target();
  refuses(AttachError::invalid_request, "", target, "a profile is required");
  refuses(AttachError::invalid_request, fixture.key(), {0, target.pid}, "a window is required");
  refuses(AttachError::invalid_request, fixture.key(), {target.window, 0}, "a process is required");
  refuses(AttachError::unknown_profile, "missing.json", target, "an unknown profile is refused");
  refuses(AttachError::pid_mismatch, fixture.key(), {target.window, target.pid + 1},
          "a window of another process is refused");
  {
    GameWindow closed(L"LayerC attach closed");
    const auto gone = closed.target();
    closed.close();
    refuses(AttachError::window_not_found, fixture.key(), gone, "a closed window is refused");
  }
  ShowWindow(fixture.chosen.handle, SW_HIDE);
  refuses(AttachError::window_not_found, fixture.key(), target, "a hidden window is refused");
  ShowWindow(fixture.chosen.handle, SW_SHOWNOACTIVATE);

  SessionCoordinator own(fixture.owners.sessions, fixture.owners.live, fixture.owners.overlays,
                         fixture.owners.input, fixture.owners.captures, fixture.owners.automation,
                         fixture.owners.companion, fixture.owners);
  expect(own.attach_session(fixture.key(), target) == AttachError::own_window &&
             !fixture.attached(),
         "LayerD's own window is refused");

  fixture.profile.enabled = false;
  coordinator.apply_profile_update(fixture.key(), fixture.profile, 1);
  refuses(AttachError::profile_disabled, fixture.key(), target, "a disabled profile is refused");
  fixture.profile.enabled = true;
  fixture.profile.game = {};
  fixture.profile.game.global = true;
  coordinator.apply_profile_update(fixture.key(), fixture.profile, 2);
  refuses(AttachError::profile_global, fixture.key(), target, "a global profile is refused");
}

void live_owner_answers_attach_requests() {
  using layerc::core::LiveMessage;
  using Type = layerc::core::LiveMessageType;
  using layerc::platform::NamedPipeEditorDaemonChannel;
  const auto pipe = disposable_pipe_name();
  OwnerFixture fixture(pipe, GetCurrentProcessId());
  if (!expect(fixture.live.reconcile({}).status == ServiceReconcileStatus::ok,
              "the control owner listens on its disposable pipe"))
    return;
  const auto client = std::make_unique<NamedPipeEditorDaemonChannel>(
      NamedPipeEditorDaemonChannel::Role::client, pipe, GetCurrentProcessId());
  std::vector<LiveMessage> received;
  const auto pump = [&](const auto &done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    for (;;) {
      fixture.live.poll();
      for (auto &result : client->poll())
        if (auto *message = std::get_if<LiveMessage>(&result))
          received.push_back(std::move(*message));
      if (done() || std::chrono::steady_clock::now() >= deadline) return done();
      Sleep(1);
    }
  };
  const auto exchange = [&](const LiveMessage &request) -> std::optional<LiveMessage> {
    received.clear();
    const auto reply = [&] {
      return std::ranges::find(received, request.revision, &LiveMessage::revision);
    };
    if (!client->send(request) || !pump([&] { return reply() != received.end(); }))
      return std::nullopt;
    return *reply();
  };
  if (!expect(pump([&] { return client->connected() && fixture.live.connected(); }),
              "an editor connects to the control owner") ||
      !expect(exchange({.type = Type::handshake,
                        .revision = 1,
                        .text = layerc::core::package_identity("LayerE")})
                  .has_value(),
              "the editor authenticates"))
    return;

  LiveMessage attach{.type = Type::attach_session,
                     .revision = 2,
                     .target_window = 0x1234,
                     .target_process = 77,
                     .profile_key = "game.json"};
  auto reply = exchange(attach);
  expect(reply && reply->type == Type::acknowledgement &&
             reply->text == layerc::core::attached_text && fixture.attached_key == "game.json" &&
             fixture.attached_to == AttachWindow{0x1234, 77},
         "an accepted attach names the profile, window and process and is confirmed");
  fixture.attach_refusal = AttachError::pid_mismatch;
  attach.revision = 3;
  reply = exchange(attach);
  expect(reply && reply->type == Type::error &&
             reply->text == layerc::core::attach_error_text(AttachError::pid_mismatch),
         "a refusal is answered with its reason");
  reply = exchange({.type = Type::detach_session, .revision = 4, .profile_key = "game.json"});
  expect(reply && reply->type == Type::acknowledgement &&
             reply->text == layerc::core::detached_text && fixture.attached_key.empty() &&
             fixture.live.authenticated() && fixture.updates == 0,
         "detach is confirmed on the same connection, without a profile update");
}

} // namespace layerc::test::daemon_owner
