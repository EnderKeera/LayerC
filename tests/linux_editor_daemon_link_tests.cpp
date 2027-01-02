#include "control_channel.hpp"
#include "daemon_host.hpp"
#include "daemon_link.hpp"
#include "live_draft_client.hpp"
#include "live_draft.hpp"
#include "platform/linux/display_backend.hpp"
#include "profile_edit.hpp"
#include "layerc/core/profile.hpp"
#include "test_support.hpp"

#include "layerc/core/frame.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/runtime/daemon_kernel.hpp"

#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <array>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
namespace control = layerc::platform;
using layerc::editor::ReloadState;
using layerc::test::expect;

// A private runtime directory; the user's control socket is never reached.
class PrivateRuntime {
public:
  PrivateRuntime()
      : temp_("layerc-editor-link"), runtime_("XDG_RUNTIME_DIR", temp_.path() / "runtime") {
    std::filesystem::create_directories(temp_.path() / "runtime");
    (void)::chmod((temp_.path() / "runtime").c_str(), 0700);
  }

private:
  layerc::test::TempDirectory temp_;
  layerc::test::ScopedEnvironment runtime_;
};

// Serves LayerC.Control requests on the private socket until destroyed.
class FakeDaemon {
public:
  using Reply = std::function<std::optional<std::string>(std::string_view)>;

  explicit FakeDaemon(Reply reply) : reply_(std::move(reply)) {
    std::string error;
    std::string warning;
    listener_ = control::ControlListener::open(error, warning);
    expect(listener_.has_value(), "the fixture daemon listens: " + error);
    if (listener_) thread_ = std::jthread([this](const std::stop_token stop) { serve(stop); });
  }

private:
  void serve(const std::stop_token stop) {
    while (!stop.stop_requested()) {
      pollfd listening{listener_->fd(), POLLIN, 0};
      if (::poll(&listening, 1, 50) <= 0) continue;
      const auto accepted = listener_->accept();
      if (accepted.state != control::ControlAcceptResult::State::accepted) continue;
      layerc::core::FrameDecoder decoder{control::control_frame_limit,
                                         control::control_buffer_limit};
      std::optional<std::string> request;
      char chunk[4096];
      for (int waits = 0; !request && waits < 40; ++waits) {
        pollfd client{accepted.fd, POLLIN, 0};
        if (::poll(&client, 1, 50) <= 0) continue;
        const auto received = ::read(accepted.fd, chunk, sizeof(chunk));
        if (received <= 0) break;
        decoder.feed(
            layerc::core::text_bytes(std::string_view{chunk, static_cast<std::size_t>(received)}));
        request = decoder.next_frame();
      }
      std::string error;
      if (request) {
        if (const auto reply = reply_(*request))
          (void)control::control_send_frame(accepted.fd, *reply, error);
      }
      (void)::close(accepted.fd);
    }
  }

  Reply reply_;
  std::optional<control::ControlListener> listener_;
  std::jthread thread_;
};

std::string kernel_reply(const std::string_view request) {
  layerc::runtime::DaemonKernel kernel;
  (void)kernel.reconcile(kernel.demand());
  return layerc::daemon::handle_control_request(request, kernel).response;
}

void offline_contracts() {
  const PrivateRuntime runtime;
  const auto status = layerc::editor::query_daemon_status();
  expect(!status.running && !status.error.empty() && !status.attachments &&
             status.summary().starts_with("LayerD is not running"),
         "no daemon is reported as not running with its reason");
  const auto reload = layerc::editor::request_daemon_reload();
  expect(reload.state == ReloadState::daemon_unavailable,
         "a reload without a daemon is an offline save, not a failure");
  const layerc::editor::CommitOutcome saved{};
  expect(layerc::editor::save_report_text(saved, reload) ==
             "Saved. LayerD is not running; the change applies when it starts.",
         "an offline save names the pending runtime application");
}

void running_contracts() {
  const PrivateRuntime runtime;
  const FakeDaemon daemon(kernel_reply);
  const auto status = layerc::editor::query_daemon_status();
  expect(status.running && status.error.empty() && !status.version.empty(),
         "a running daemon reports its version: " + status.error);
  expect(status.attachments && status.attachments->empty(),
         "a running daemon says that nothing is attached");
  expect(status.summary().starts_with("LayerD " + status.version),
         "the summary names the daemon version");
  const auto reload = layerc::editor::request_daemon_reload();
  expect(reload.state == ReloadState::acknowledged,
         "a running daemon acknowledges the reload: " + reload.error);
  expect(layerc::editor::save_report_text({}, reload) ==
             "Saved \u2014 LayerD acknowledged the reload request.",
         "persistence and reload acknowledgement are distinct from runtime application");
}

void wayland_status_and_scope_notes() {
  namespace runtime = layerc::runtime;
  layerc::editor::DaemonStatus status;
  status.running = true;
  status.version = "2.7.0";
  status.x11_connected = true;
  status.sessions = 1;
  status.display = runtime::DisplayStatusSnapshot{};
  status.display->session = runtime::DisplaySession::x11;
  expect(status.summary() == "LayerD 2.7.0 \u2014 X11 connected, 1 session" &&
             layerc::editor::wayland_scope_note(status, false).empty(),
         "an X11 session keeps the V2.6 summary and adds no scope note");
  status.display->session = runtime::DisplaySession::wayland;
  status.display->compositor = runtime::DisplayCompositor::wlroots;
  status.display->providers.windows = {
      "x11_ewmh", runtime::DisplayProviderState::degraded, {"xwayland_windows_only"}};
  expect(status.summary() == "LayerD 2.7.0 \u2014 Wayland (wlroots), XWayland connected, 1 session",
         "a Wayland session names the compositor and the XWayland connection");
  const auto note = layerc::editor::wayland_scope_note(status, false);
  expect(note.starts_with("Wayland session: only XWayland windows are listed (degraded)") &&
             note.ends_with("LayerD tracks windows with x11_ewmh: degraded "
                            "(xwayland_windows_only)."),
         "the scope note names the degraded scan and LayerD's window provider: " + note);
  layerc::editor::DaemonStatus offline;
  const auto unknown = layerc::editor::wayland_scope_note(offline, true);
  expect(unknown.find("only XWayland windows") != std::string::npos &&
             unknown.ends_with("LayerD is not running, so its window provider is unknown."),
         "a Wayland editor environment reports the degraded scan without a daemon");
  // The provider sentence reads the daemon's report, not the editor session kind.
  layerc::editor::DaemonStatus x11_daemon = status;
  x11_daemon.display->session = runtime::DisplaySession::x11;
  x11_daemon.display->compositor = runtime::DisplayCompositor::unknown;
  const auto reported = layerc::editor::wayland_scope_note(x11_daemon, true);
  expect(reported.ends_with("LayerD tracks windows with x11_ewmh: degraded "
                            "(xwayland_windows_only)."),
         "a Wayland editor environment still names an X11 daemon's provider: " + reported);
  layerc::editor::DaemonStatus running_without_display;
  running_without_display.running = true;
  const auto unreported = layerc::editor::wayland_scope_note(running_without_display, true);
  expect(unreported.ends_with("LayerD did not report a window provider."),
         "a running daemon without display diagnostics says it did not report one: " + unreported);
}

void display_backend_choice() {
  using layerc::editor::choose_display_backend;
  using Environment = layerc::editor::DisplayEnvironment;
  const auto chosen = [](const Environment &environment, const bool native) {
    const auto choice = choose_display_backend(environment, native);
    return choice.error.empty() ? "[" + choice.backend + "]" : choice.error;
  };
  const auto refuses = [&](const Environment &environment, const bool native, const char *why) {
    return chosen(environment, native).find(why) != std::string::npos;
  };
  expect(chosen({"", true, true}, true) == "[x11]" && chosen({"", true, false}, true) == "[x11]",
         "X11 or XWayland is the default, even beside a Wayland compositor");
  expect(chosen({"x11", true, true}, true) == "[x11]" &&
             chosen({"wayland", true, true}, true) == "[wayland]" &&
             chosen({"wayland", false, true}, true) == "[wayland]",
         "an explicit backend is honoured, and native Wayland needs no X11 display");
  expect(chosen({"", true, true}, false) == "[x11]",
         "an X11-only build never opens a Wayland window");
  expect(refuses({"", false, true}, true, "Set FLTK_BACKEND=wayland"),
         "without XWayland the native preview is offered, not entered silently");
  const auto offers_native = [&](const Environment &environment, const bool native) {
    return refuses(environment, native, "FLTK_BACKEND=wayland");
  };
  expect(!offers_native({"", false, false}, true) && !offers_native({"", false, true}, false) &&
             !offers_native({"x11", false, true}, true),
         "the native preview is offered only where it could open and X11 was not requested");
  expect(refuses({"wayland", true, true}, false, "X11 only") &&
             refuses({"wayland", true, false}, true, "no Wayland display") &&
             refuses({"x11", false, true}, true, "DISPLAY is not set") &&
             refuses({"", false, true}, false, "DISPLAY is not set") &&
             refuses({"", false, false}, true, "DISPLAY is not set") &&
             refuses({"cocoa", true, true}, true, "'cocoa'"),
         "a backend that cannot work is refused with its reason, never replaced");
}

void wayland_desktop_is_not_any_compositor() {
  using layerc::editor::wayland_desktop;
  using Environment = layerc::editor::DisplayEnvironment;
  const Environment nested{.requested = "x11", .x11 = true, .wayland = true};
  expect(!wayland_desktop(nested, "x11"),
         "a compositor listening beside an X11 session does not make it a Wayland one");
  expect(wayland_desktop(nested, "wayland") && wayland_desktop(nested, ""),
         "XWayland in a Wayland session is one, as is an unnamed session with a compositor");
  expect(wayland_desktop({.requested = "wayland"}, "") &&
             wayland_desktop({.requested = "wayland"}, "x11"),
         "a native editor stays one after libwayland consumes WAYLAND_SOCKET");
  expect(wayland_desktop({.requested = "x11", .wayland = true, .wayland_named = true}, "x11"),
         "a named compositor is this process's own");
  expect(!wayland_desktop({.requested = "x11", .x11 = true}, ""), "plain X11 is not Wayland");
}

void gtk_bridge_opt_out_is_temporary() {
  using Value = std::optional<std::string>;
  const auto current = [] {
    const char *value = std::getenv("NO_AT_BRIDGE");
    return value ? Value{value} : Value{};
  };
  for (const Value &user : {Value{}, Value{""}, Value{"0"}, Value{"1"}}) {
    const layerc::test::ScopedEnvironment scoped{
        "NO_AT_BRIDGE", user ? std::optional<std::filesystem::path>{*user} : std::nullopt};
    if (!expect(scoped.applied(), "the user's NO_AT_BRIDGE is set up")) return;
    Value during;
    layerc::editor::without_gtk_accessibility_bridge([&] { during = current(); });
    expect(during == Value{"1"}, "GTK is opted out while the display opens");
    expect(current() == user, "LayerE's bridge and started programs see the user's own value");
    try {
      layerc::editor::without_gtk_accessibility_bridge([] { throw 1; });
    } catch (int) {
    }
    expect(current() == user, "a failed display open restores it too");
  }
}

// Every CommitResult/ReloadState phrase is derived from the typed save mode, so
// autosave wording never rewrites a manual string.
void save_mode_text_contracts() {
  namespace editor = layerc::editor;
  using editor::save_report_text;
  using editor::SaveMode;
  struct Case {
    const char *manual;
    const char *autosave;
    editor::CommitOutcome commit;
    std::optional<editor::ReloadResult> reload;
  };
  editor::CommitOutcome invalid{};
  invalid.result = editor::CommitResult::invalid_profile;
  editor::CommitOutcome declined{};
  declined.result = editor::CommitResult::upgrade_declined;
  editor::CommitOutcome blocked{};
  blocked.result = editor::CommitResult::blocked_by_sidecar;
  editor::CommitOutcome failed{};
  failed.result = editor::CommitResult::write_failed;
  failed.write_error = layerc::platform::ProfileWriteError::io_failed;
  editor::CommitOutcome unconfirmed{};
  unconfirmed.result = editor::CommitResult::write_failed;
  unconfirmed.write_error = layerc::platform::ProfileWriteError::durability_unconfirmed;
  editor::CommitOutcome saved{};
  const editor::ReloadResult acknowledged{editor::ReloadState::acknowledged, {}};
  const editor::ReloadResult unavailable{editor::ReloadState::daemon_unavailable, {}};
  const editor::ReloadResult failed_reload{editor::ReloadState::failed, {}};
  const editor::ReloadResult starting{editor::ReloadState::starting, {}};
  const editor::ReloadResult start_failed{editor::ReloadState::start_failed, {}};
  const std::array<Case, 11> cases{{
      {"Saved.", "Autosaved.", saved, std::nullopt},
      {"Not saved: finish the invalid field first.",
       "Not autosaved: finish the invalid field first.", invalid, std::nullopt},
      {"Not saved: the profile format upgrade was declined.",
       "Autosave paused \u2014 use Save to approve the profile format upgrade.", declined,
       std::nullopt},
      {"Not saved: repair the invalid visual or automation settings first.",
       "Not autosaved: repair the invalid visual or automation settings first.", blocked,
       std::nullopt},
      {"Saved. LayerD is not running; the change applies when it starts.",
       "Autosaved. LayerD is not running; the change applies when it starts.", saved, unavailable},
      {"Saved; LayerD's reload could not be confirmed.",
       "Autosaved; LayerD's reload could not be confirmed.", saved, failed_reload},
      {"Saved. LayerD is starting and will load the change.",
       "Autosaved. LayerD is starting and will load the change.", saved, starting},
      {"Saved. LayerD could not be started; start it to use the change.",
       "Autosaved. LayerD could not be started; start it to use the change.", saved, start_failed},
      {"Not saved. Profile write failed: profile store I/O failed.",
       "Not autosaved. Profile write failed: profile store I/O failed.", failed, std::nullopt},
      {"Save unconfirmed: the files may already be on disk, but their durability "
       "could not be confirmed. These edits are kept; Save again.",
       "Autosave unconfirmed: the files may already be on disk, but their durability "
       "could not be confirmed. These edits are kept; Save again.",
       unconfirmed, std::nullopt},
      {"Saved \u2014 LayerD acknowledged the reload request.",
       "Autosaved \u2014 LayerD acknowledged the reload request.", saved, acknowledged},
  }};
  for (const auto &item : cases) {
    const auto manual = save_report_text(item.commit, item.reload, SaveMode::manual);
    const auto autosave = save_report_text(item.commit, item.reload, SaveMode::autosave);
    expect(manual == item.manual, "the manual save text is byte-stable: " + manual);
    expect(autosave == item.autosave, "the autosave text is derived from the mode: " + autosave);
  }
  expect(save_report_text(failed, std::nullopt) ==
             save_report_text(failed, std::nullopt, SaveMode::manual),
         "the manual default keeps every existing caller byte-identical");
}

void refused_contracts() {
  const PrivateRuntime runtime;
  const FakeDaemon daemon([](std::string_view) {
    return control::encode_control_response(false, "fixture refused", {});
  });
  const auto reload = layerc::editor::request_daemon_reload();
  expect(reload.state == ReloadState::failed,
         "a refused reload after a save is a distinct failure");
  const auto text = layerc::editor::save_report_text({}, reload);
  expect(text.starts_with("Saved; LayerD's reload could not be confirmed"),
         "a failed reload never hides the successful save: " + text);
}

void lost_acknowledgement_is_uncertain() {
  const PrivateRuntime runtime;
  std::atomic<bool> requested{};
  const FakeDaemon daemon([&](const std::string_view request) -> std::optional<std::string> {
    layerc::runtime::DaemonKernel kernel;
    const auto reply = layerc::daemon::handle_control_request(request, kernel);
    requested.store(reply.reload_requested);
    return std::nullopt; // Request accepted; close without delivering its ACK.
  });
  const auto reload = layerc::editor::request_daemon_reload();
  const auto text = layerc::editor::save_report_text({}, reload);
  expect(requested.load() && reload.state == ReloadState::failed &&
             text.starts_with("Saved; LayerD's reload could not be confirmed"),
         "lost acknowledgement cannot prove that runtime reload did not occur");
}

void inspection_errors_are_not_offline() {
  const PrivateRuntime runtime;
  std::string warning;
  const auto path = control::control_socket_path(warning);
  expect(path.has_value(), "the private control path resolves");
  if (!path) return;
  std::filesystem::create_directories(std::filesystem::path(*path).parent_path());
  expect(::chmod(std::filesystem::path(*path).parent_path().c_str(), 0700) == 0,
         "the malformed socket fixture stays private");
  // ELOOP is deterministic even when tests run as root, unlike EACCES.
  std::filesystem::create_symlink(std::filesystem::path(*path).filename(), *path);
  const auto status = layerc::editor::query_daemon_status();
  expect(!status.running && !status.socket_missing && !status.error.empty() &&
             status.summary().starts_with("LayerD status unavailable"),
         "an inspection failure retains unavailable status and its cause");
  expect(!status.unanswered, "a failure that comes back at once is not a busy LayerD");
  const auto reload = layerc::editor::request_daemon_reload();
  expect(reload.state == ReloadState::failed && !reload.error.empty() &&
             layerc::editor::save_report_text({}, reload)
                 .starts_with("Saved; LayerD's reload could not be confirmed"),
         "an uninspectable socket never masquerades as an offline save");
}

void invalid_runtime_path_is_not_offline() {
  const PrivateRuntime runtime;
  std::string warning;
  const auto path = control::control_socket_path(warning);
  expect(path.has_value(), "the malformed runtime fixture path resolves");
  if (!path) return;
  expect(layerc::test::write_file(std::filesystem::path(*path).parent_path(), "not a directory"),
         "create a private non-directory path component");
  const auto status = layerc::editor::query_daemon_status();
  const auto reload = layerc::editor::request_daemon_reload();
  expect(!status.socket_missing && !status.error.empty() &&
             status.summary().starts_with("LayerD status unavailable") &&
             reload.state == ReloadState::failed,
         "ENOTDIR must remain a path fault, not become an offline save");
}

void full_queue_is_bounded_and_not_unlinked() {
  using Clock = std::chrono::steady_clock;
  const PrivateRuntime runtime;
  std::string error, warning;
  auto listener = control::ControlListener::open(error, warning);
  expect(listener.has_value(), "the backlog fixture listens: " + error);
  if (!listener) return;
  struct Clients {
    std::vector<int> fds;
    ~Clients() {
      for (const auto fd : fds) (void)::close(fd);
    }
  } clients;
  const auto socket_path = control::control_socket_path(warning);
  ::sockaddr_un address{};
  expect(socket_path && socket_path->size() < sizeof(address.sun_path),
         "the backlog fixture has a bounded private socket path");
  if (!socket_path || socket_path->size() >= sizeof(address.sun_path)) return;
  address.sun_family = AF_UNIX;
  std::memcpy(address.sun_path, socket_path->data(), socket_path->size());
  bool full = false;
  for (int count = 0; count < 256; ++count) {
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    expect(fd >= 0, "create an owned backlog fixture client");
    if (fd < 0) return;
    if (::connect(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) {
      full = errno == EAGAIN || errno == EWOULDBLOCK;
      (void)::close(fd);
      break;
    }
    clients.fds.push_back(fd);
  }
  expect(full, "the fixture fills its private listen queue");
  if (!full) return;
  auto begin = Clock::now();
  const auto blocked = control::control_connect(error, begin + std::chrono::milliseconds(50));
  expect(!blocked && error == "control connection timed out" &&
             Clock::now() - begin < std::chrono::seconds(1),
         "a full listen queue cannot indefinitely block the client");
  if (blocked) (void)::close(*blocked);
  const auto status = layerc::editor::query_daemon_status();
  expect(!status.running && status.unanswered && !status.socket_missing,
         "a LayerD that does not answer in time is busy, not gone");
  const auto path = control::control_socket_path(warning);
  struct stat before{}, after{};
  expect(path && ::lstat(path->c_str(), &before) == 0, "the live socket inode is recorded");
  begin = Clock::now();
  const auto second = control::ControlListener::open(error, warning);
  expect(!second && Clock::now() - begin < std::chrono::seconds(2) &&
             error.find("leaving it intact") != std::string::npos,
         "a bounded stale probe refuses an uncertain live socket");
  expect(path && ::lstat(path->c_str(), &after) == 0 && before.st_dev == after.st_dev &&
             before.st_ino == after.st_ino,
         "a full queue never causes live-socket unlink/replacement");
}

void commit_failure_text_contracts() {
  using layerc::editor::CommitResult;
  const auto failed = layerc::editor::save_report_text(
      {CommitResult::write_failed, layerc::platform::ProfileWriteError::lock_busy}, std::nullopt);
  expect(failed == "Not saved. Profile write failed: profile store is busy.",
         "a write failure names the store reason: " + failed);
  const auto unconfirmed = layerc::editor::save_report_text(
      {CommitResult::write_failed, layerc::platform::ProfileWriteError::durability_unconfirmed},
      std::nullopt);
  expect(unconfirmed.starts_with("Save unconfirmed") &&
             unconfirmed.find("Not saved") == std::string::npos,
         "an unconfirmed durable publication is never reported as not saved: " + unconfirmed);
  expect(layerc::editor::save_report_text({CommitResult::blocked_by_sidecar, std::nullopt},
                                          layerc::editor::ReloadResult{})
             .starts_with("Not saved"),
         "a blocked commit never reports a reload");
}

std::optional<layerc::editor::LiveDraftUpdate> wait_draft(layerc::editor::LiveDraftClient &client) {
  const auto until = layerc::core::MonotonicClock::now() + std::chrono::seconds(2);
  while (layerc::core::MonotonicClock::now() < until) {
    if (auto update = client.take_update()) return update;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return std::nullopt;
}
void live_draft_client_lease_and_ownership() {
  const PrivateRuntime runtime;
  auto profile = layerc::editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  auto other = layerc::editor::make_new_profile();
  other.id = "other-profile";
  other.game.executable_name = "other.exe";
  const std::vector<control::StoredProfile> stored{{"fixture.json", profile},
                                                   {"other.json", other}};
  layerc::daemon::LiveDraftHost host; // used only by FakeDaemon's worker
  std::atomic<unsigned> ends{};
  std::atomic<bool> applied{};
  const FakeDaemon daemon([&](const std::string_view wire) {
    layerc::runtime::DaemonKernel kernel;
    return layerc::daemon::handle_control_request(
               wire, kernel, {}, {},
               [&](const layerc::core::LiveDraftRequest &request)
                   -> layerc::daemon::DraftControlResult {
                 bool changed{};
                 auto result =
                     host.handle(request, stored, layerc::core::MonotonicClock::now(), changed);
                 applied.store(host.active());
                 if (request.operation == layerc::core::LiveDraftOperation::end) ++ends;
                 return result;
               })
        .response;
  });
  {
    layerc::editor::LiveDraftClient client;
    client.publish(profile.id, layerc::core::serialize_profile_json(profile));
    pollfd ready{client.notify_fd(), POLLIN, 0};
    expect(::poll(&ready, 1, 2000) == 1 && (ready.revents & POLLIN),
           "a publish reply wakes the UI descriptor instead of requiring a poll timer");
    const auto first = wait_draft(client);
    ready.revents = 0;
    expect(::poll(&ready, 1, 0) == 0, "taking the update drains the UI descriptor");
    expect(first && first->reply && first->reply->revision == 1 && applied.load(),
           "the authenticated worker publishes revision one without writing the store");
    {
      layerc::editor::LiveDraftClient second;
      second.publish(profile.id, layerc::core::serialize_profile_json(profile));
      const auto refused = wait_draft(second);
      expect(refused && !refused->reply &&
                 refused->error.find("another editor owns") != std::string::npos,
             "a refused second owner retains the daemon's reason");
    }
    expect(applied.load(), "the second client's End never clears the first owner's lease");
    const auto renewed = wait_draft(client);
    expect(renewed && renewed->reply &&
               renewed->reply->state == layerc::core::LiveDraftState::renewed,
           "the active worker renews its lease on a monotonic deadline");
    profile.name = "Later edit";
    client.publish(profile.id, layerc::core::serialize_profile_json(profile));
    const auto later = wait_draft(client);
    expect(later && later->reply && later->reply->revision == 2,
           "the next edit advances the client revision");
    // A profile switch ends the first lease before publishing the second.
    client.publish(other.id, layerc::core::serialize_profile_json(other));
    auto switched = wait_draft(client);
    // A silent renewal may still sit in the update slot; wait for the publish.
    for (int i = 0; i < 3 && switched && switched->reply && switched->reply->revision != 3; ++i)
      switched = wait_draft(client);
    expect(switched && switched->reply && switched->reply->revision == 3 && ends.load() == 2 &&
               host.describe() == other.id + " r3",
           "the same worker ends the old profile's lease, then owns the new one");
    // end() only queues: the UI thread never waits for the daemon.
    const auto before_end = layerc::core::MonotonicClock::now();
    client.end();
    expect(layerc::core::MonotonicClock::now() - before_end < std::chrono::milliseconds(50),
           "ending a draft returns without a control roundtrip");
    for (int i = 0; i < 100 && applied.load(); ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    expect(!applied.load() && ends.load() == 3, "the queued end reaches LayerD from the worker");
    pollfd quiet{client.notify_fd(), POLLIN, 0};
    expect(::poll(&quiet, 1, 1200) == 0, "an idle ended worker neither renews nor wakes the UI");
  }
  expect(!applied.load() && ends.load() == 3,
         "both clients ended only their own leases; an ended worker sends nothing at shutdown");
}
void live_draft_client_invalid_ack_is_idle() {
  const PrivateRuntime runtime;
  std::atomic<unsigned> requests{};
  const FakeDaemon daemon([&](std::string_view) {
    ++requests;
    return control::encode_control_response(
        true, {},
        layerc::core::serialize_live_draft_reply({999, layerc::core::LiveDraftState::applied}));
  });
  layerc::editor::LiveDraftClient client;
  const auto sequence = client.publish("fixture", "{}");
  const auto update = wait_draft(client);
  expect(update && !update->reply &&
             update->error.find("invalid live draft acknowledgement") != std::string::npos,
         "a mismatched revision cannot falsely acknowledge a draft");
  expect(sequence != 0 && update && update->sequence == sequence,
         "a failure names its publish, so the UI can ignore stale results");
  const auto count = requests.load();
  std::this_thread::sleep_for(std::chrono::milliseconds(350));
  expect(requests.load() == count, "a failed worker blocks instead of retry-spinning");
}
void live_draft_client_shutdown_is_bounded() {
  const PrivateRuntime runtime;
  std::string error, warning;
  const auto listener = control::ControlListener::open(error, warning);
  expect(listener.has_value(), "a private stalled listener opens");
  if (!listener) return;
  const auto start = layerc::core::MonotonicClock::now();
  {
    layerc::editor::LiveDraftClient client;
    client.publish("fixture", "{}");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    // Neither publish nor End is serviced: each has its own 300 ms deadline.
  }
  expect(layerc::core::MonotonicClock::now() - start < std::chrono::seconds(1),
         "close joins a stalled worker within the two bounded control roundtrips");
}
void display_name_contracts() {
  layerc::editor::DaemonStatus status;
  status.error = "the LayerC daemon is not reachable: No such file or directory";
  expect(status.summary().find("the LayerD is not reachable: No such file or directory") !=
                 std::string::npos &&
             status.error == "the LayerC daemon is not reachable: No such file or directory",
         "summary names LayerD without altering the transport diagnostic");
  status.error = "LayerC daemon: permission denied";
  expect(status.summary().find("LayerD: permission denied") != std::string::npos,
         "summary replaces the unprefixed compatibility name");
  status.error = "/home/user/LayerC daemon/socket: permission denied";
  expect(status.summary().find(status.error) != std::string::npos,
         "summary preserves literal runtime paths");
  status.running = true;
  status.error = "the LayerC daemon returned an invalid status";
  expect(status.summary().find("the LayerD returned an invalid status") != std::string::npos,
         "running summaries also use the product name");
}
void attach_contracts() {
  using enum layerc::editor::DaemonCommandState;
  namespace core = layerc::core;
  const PrivateRuntime runtime;
  const std::filesystem::path profile = "/tmp/layerc-attach-fixture/game.json";
  const layerc::editor::AttachTarget target{0x1200003, 4242};
  expect(layerc::editor::request_attach(profile, target).state == daemon_unavailable,
         "attach without LayerD is unavailable");
  expect(layerc::editor::request_attach(profile, layerc::editor::AttachTarget{}).state == refused,
         "an empty target is refused before it is sent");
  {
    std::vector<core::AttachRequest> requests;
    std::optional<core::AttachError> answer;
    const FakeDaemon daemon([&](const std::string_view request) {
      const layerc::runtime::DaemonKernel kernel;
      return layerc::daemon::handle_control_request(request, kernel, {}, {}, {},
                                                    [&](const core::AttachRequest &attach) {
                                                      requests.push_back(attach);
                                                      return answer;
                                                    })
          .response;
    });
    const auto attached = layerc::editor::request_attach(profile, target);
    const auto detached = layerc::editor::request_attach(profile, std::nullopt);
    answer = core::AttachError::pid_mismatch;
    const auto denied = layerc::editor::request_attach(profile, target);
    expect(attached.state == acknowledged && attached.text == core::attached_text &&
               detached.state == acknowledged && detached.text == core::detached_text,
           "LayerD confirms attach and detach");
    expect(denied.state == refused && denied.text == core::attach_error_text(*answer),
           "a refusal keeps LayerD's reason");
    expect(requests.size() == 3 &&
               requests[0].profile_key == control::canonical_profile_key(profile) &&
               requests[0].target == core::AttachWindow{target.window, target.pid} &&
               !requests[1].target,
           "the request names the canonical profile, the window and its process");
  }
  // The exact answer of a LayerD that does not know the command.
  const FakeDaemon older([](const std::string_view) {
    return std::string(
        R"({"proto":"LayerC.Control","v":1,"ok":false,"error":"invalid LayerC.Control request"})");
  });
  expect(layerc::editor::request_attach(profile, target).state == unsupported,
         "an older LayerD does not support attach");
}

void short_state_contracts() {
  layerc::editor::DaemonStatus status;
  expect(status.short_state() == "LayerD: status unavailable",
         "a failed query is not 'not running'");
  status.socket_missing = true;
  expect(status.short_state() == "LayerD: not running", "an absent socket says so");
  status = {};
  status.running = status.x11_connected = true;
  expect(status.short_state() == "LayerD: connected", "a healthy LayerD is connected");
  layerc::editor::CapabilityLine fault;
  fault.availability = layerc::runtime::CapabilityAvailability::unavailable;
  status.capabilities.push_back(fault);
  expect(status.short_state() == "LayerD: connected, limited",
         "a missing capability shows in the short state");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(display_name_contracts), LAYERC_TEST_CASE(short_state_contracts),
                 LAYERC_TEST_CASE(attach_contracts), LAYERC_TEST_CASE(offline_contracts),
                 LAYERC_TEST_CASE(running_contracts),
                 LAYERC_TEST_CASE(wayland_status_and_scope_notes),
                 LAYERC_TEST_CASE(display_backend_choice),
                 LAYERC_TEST_CASE(wayland_desktop_is_not_any_compositor),
                 LAYERC_TEST_CASE(gtk_bridge_opt_out_is_temporary),
                 LAYERC_TEST_CASE(save_mode_text_contracts), LAYERC_TEST_CASE(refused_contracts),
                 LAYERC_TEST_CASE(lost_acknowledgement_is_uncertain),
                 LAYERC_TEST_CASE(inspection_errors_are_not_offline),
                 LAYERC_TEST_CASE(invalid_runtime_path_is_not_offline),
                 LAYERC_TEST_CASE(full_queue_is_bounded_and_not_unlinked),
                 LAYERC_TEST_CASE(commit_failure_text_contracts),
                 LAYERC_TEST_CASE(live_draft_client_lease_and_ownership),
                 LAYERC_TEST_CASE(live_draft_client_invalid_ack_is_idle),
                 LAYERC_TEST_CASE(live_draft_client_shutdown_is_bounded))
