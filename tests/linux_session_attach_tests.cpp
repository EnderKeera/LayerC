// LayerD's session-only attach on Linux, with synthetic scans and no display.
#include "control_channel.hpp"
#include "daemon_host.hpp"
#include "session_engine.hpp"
#include "session_registry.hpp"

#include "layerc/core/session_attach.hpp"
#include "layerc/platform/profile_store_linux.hpp"
#include "layerc/runtime/daemon_kernel.hpp"
#include "layerc/runtime/diagnostics.hpp"

#include "storable_profile.hpp"
#include "test_support.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

namespace core = layerc::core;
namespace platform = layerc::platform;
using core::AttachError;
using core::AttachWindow;
using layerc::test::expect;

constexpr std::uint64_t matched_window = 0x100;
constexpr std::uint64_t chosen_window = 0x200;
constexpr std::uint32_t matched_pid = 4100;
constexpr std::uint32_t chosen_pid = 4200;
constexpr AttachWindow chosen{chosen_window, chosen_pid};

platform::WindowSnapshot window(const std::uint64_t id, const std::uint32_t pid,
                                const std::string &title) {
  platform::WindowSnapshot result;
  result.window = id;
  result.pid = pid;
  result.title = title;
  result.executable_name = "game";
  result.width = 640;
  result.height = 480;
  return result;
}

platform::WindowScan both_windows() {
  platform::WindowScan scan;
  scan.authoritative = true;
  scan.windows = {window(matched_window, matched_pid, "Matched"),
                  window(chosen_window, chosen_pid, "Chosen")};
  return scan;
}

void remove_window(platform::WindowScan &scan, const std::uint64_t id) {
  std::erase_if(scan.windows, [&](const auto &item) { return item.window == id; });
}

core::GameProfile matching_profile(const std::string &id) {
  core::GameProfile profile;
  profile.id = id;
  profile.name = id;
  profile.game.executable_name = "game";
  profile.game.window_title = "Matched";
  return layerc::test::storable_profile(std::move(profile));
}

// One stored profile whose matcher finds the "Matched" window.
struct Fixture {
  layerc::test::TempDirectory temp{"layerc-attach"};
  layerc::test::ScopedEnvironment config{"XDG_CONFIG_HOME", temp.path() / "config"};
  layerc::test::ScopedEnvironment data{"XDG_DATA_HOME", temp.path() / "data"};
  std::vector<platform::StoredProfile> stored{
      {temp.path() / "config" / "game.json", matching_profile("game")}};
  std::string key{platform::canonical_profile_key(stored.front().path)};
  platform::WindowScan scan{both_windows()};
  layerc::daemon::SessionRegistry registry;

  Fixture() { reload(); }

  // What LayerD does after it read the store.
  void reload() {
    platform::ProfileDirectoryScan store;
    store.profiles = stored;
    registry.retain_attachments(store);
    registry.configure(stored);
    registry.refresh(scan);
  }
  [[nodiscard]] std::optional<AttachError> attach(const AttachWindow target = chosen) {
    const auto refused = registry.attach(key, target, stored, scan);
    registry.refresh(scan);
    return refused;
  }
  [[nodiscard]] std::uint64_t running_on() const {
    return registry.session_count() == 1 ? registry.sessions().front().window : 0;
  }
  [[nodiscard]] bool attached() const { return !registry.attachments().empty(); }
};

void attach_replaces_the_matcher() {
  Fixture fixture;
  if (!expect(fixture.running_on() == matched_window, "the profile first runs on its match"))
    return;
  expect(!fixture.attach() && fixture.running_on() == chosen_window,
         "an attached profile runs on the chosen window only");
  fixture.scan.active = matched_window;
  fixture.scan.windows.front().active = true;
  fixture.registry.refresh(fixture.scan);
  expect(fixture.running_on() == chosen_window, "a focused match does not take the profile back");
  expect(!fixture.attach({matched_window, matched_pid}) &&
             fixture.registry.attachments().size() == 1 && fixture.running_on() == matched_window,
         "attaching again moves the profile to the new window");
  expect(!fixture.attach() && fixture.registry.detach(fixture.key), "detach ends it");
  fixture.registry.refresh(fixture.scan);
  expect(!fixture.attached() && fixture.running_on() == matched_window,
         "a detached profile returns to its matcher");
}

void attach_keeps_the_store_unchanged() {
  Fixture fixture;
  const auto roots = platform::profile_store_roots();
  if (!expect(fixture.config.applied() && fixture.data.applied() &&
                  platform::ensure_profile_store_roots(roots),
              "the private store exists"))
    return;
  fixture.stored.front().path = roots.config_profiles / "game.json";
  fixture.key = platform::canonical_profile_key(fixture.stored.front().path);
  if (!expect(platform::write_profile_bundle(fixture.stored.front().path,
                                             fixture.stored.front().profile, std::nullopt,
                                             std::nullopt)
                  .ok(),
              "the profile is stored"))
    return;
  const auto listing = [&] {
    std::vector<std::pair<std::string, std::string>> files;
    for (const auto &entry : std::filesystem::recursive_directory_iterator(fixture.temp.path()))
      if (entry.is_regular_file())
        files.emplace_back(entry.path().string(),
                           layerc::test::read_file(entry.path()).value_or("unreadable"));
    std::ranges::sort(files);
    return files;
  };
  const auto before = listing();
  fixture.reload();
  expect(!fixture.attach() && fixture.running_on() == chosen_window, "the stored profile attaches");
  fixture.reload();
  (void)fixture.registry.detach(fixture.key);
  fixture.registry.refresh(fixture.scan);
  fixture.registry.stop_sessions(core::MonotonicClock::now());
  expect(!before.empty() && listing() == before,
         "attach, reload and detach add no file and change no byte");
}

void attachment_ends_with_its_window() {
  {
    Fixture fixture;
    if (!expect(!fixture.attach(), "the window is attached")) return;
    remove_window(fixture.scan, chosen_window);
    fixture.registry.refresh(fixture.scan);
    expect(!fixture.attached() && fixture.running_on() == matched_window,
           "closing the window ends the attachment and the matcher applies again");
  }
  {
    Fixture fixture;
    if (!expect(!fixture.attach(), "the window is attached")) return;
    fixture.scan.windows.back().pid = chosen_pid + 1;
    fixture.registry.refresh(fixture.scan);
    expect(!fixture.attached() && fixture.running_on() == matched_window,
           "the same window id with another process does not inherit the attachment");
  }
}

void minimized_window_stays_attached() {
  Fixture fixture;
  if (!expect(!fixture.attach(), "the window is attached")) return;
  const auto open = fixture.scan;
  remove_window(fixture.scan, chosen_window);
  fixture.scan.unmapped = {chosen_window};
  fixture.registry.refresh(fixture.scan);
  expect(fixture.attached() && fixture.registry.session_count() == 0,
         "an unmapped window has no session, and the matcher does not step in");
  expect(fixture.registry.attach(fixture.key, chosen, fixture.stored, fixture.scan) ==
             AttachError::window_not_found,
         "an unmapped window is not offered as a target");
  fixture.registry.refresh(open);
  expect(fixture.running_on() == chosen_window, "restoring the window resumes the profile");

  fixture.registry.refresh(fixture.scan);
  auto reused = open;
  reused.windows.back().pid = chosen_pid + 1;
  fixture.registry.refresh(reused);
  expect(!fixture.attached() && fixture.running_on() == matched_window,
         "a window that comes back under another process ends the attachment");

  core::GameMatch match;
  match.window_title = "Chosen";
  expect(platform::match_window(fixture.scan, match) == nullptr,
         "an unmapped window never matches a profile");
}

void inconclusive_scans_keep_the_attachment() {
  const auto keeps = [](const std::string_view what, auto change) {
    Fixture fixture;
    if (!expect(!fixture.attach(), "the window is attached")) return;
    const auto open = fixture.scan;
    auto scan = fixture.scan;
    remove_window(scan, chosen_window);
    change(scan);
    fixture.registry.refresh(scan);
    expect(fixture.attached() && fixture.registry.session_count() == 0,
           std::string(what) + " keeps the attachment and shows nothing");
    fixture.registry.refresh(open);
    expect(fixture.running_on() == chosen_window, std::string(what) + " lets a later scan resume");
  };
  keeps("a non-authoritative scan", [](auto &scan) { scan.authoritative = false; });
  keeps("a truncated scan", [](auto &scan) { scan.truncated = 1; });
  keeps("a scan with a failed query", [](auto &scan) { scan.warning = "a window changed"; });
  keeps("a lost window source", [](auto &scan) { scan = {}; });
  keeps("a window whose process id could not be read", [](auto &scan) {
    scan.windows.push_back(window(chosen_window, chosen_pid, "Chosen"));
    scan.windows.back().pid.reset();
  });
}

void attachment_follows_the_stored_profile() {
  Fixture fixture;
  if (!expect(!fixture.attach(), "the window is attached")) return;
  fixture.stored.front().profile.name = "Renamed";
  fixture.reload();
  expect(fixture.attached() && fixture.running_on() == chosen_window,
         "a save and reload keep the attachment");

  // A live draft changes the running profile, never the stored one.
  auto draft = fixture.stored;
  draft.front().profile.enabled = false;
  fixture.registry.configure(draft);
  fixture.registry.refresh(fixture.scan);
  expect(fixture.attached() && fixture.registry.session_count() == 0,
         "a draft that disables the profile stops it without ending the attachment");
  fixture.reload();
  expect(fixture.running_on() == chosen_window, "ending the draft resumes the attached window");

  const auto ends = [&](const std::string_view what, auto change) {
    Fixture ending;
    if (!expect(!ending.attach(), "the window is attached")) return;
    change(ending.stored);
    ending.reload();
    expect(!ending.attached(), std::string(what) + " ends the attachment");
  };
  ends("disabling the profile", [](auto &stored) { stored.front().profile.enabled = false; });
  ends("making it global", [](auto &stored) { stored.front().profile.game.global = true; });
  ends("replacing it by another profile", [](auto &stored) { stored.front().profile.id = "new"; });
  ends("removing it", [](auto &stored) { stored.clear(); });
}

// The store as LayerD reads it from disk.
void unreadable_store_keeps_the_attachment() {
  Fixture fixture;
  const auto directory = platform::profile_directory();
  if (!expect(fixture.config.applied() && fixture.data.applied() &&
                  platform::ensure_profile_store_roots(platform::profile_store_roots()),
              "the private store exists"))
    return;
  fixture.stored.front().path = directory / "game.json";
  fixture.key = platform::canonical_profile_key(fixture.stored.front().path);
  const auto &path = fixture.stored.front().path;
  if (!expect(platform::write_profile_bundle(path, fixture.stored.front().profile, std::nullopt,
                                             std::nullopt)
                  .ok(),
              "the profile is stored"))
    return;
  const auto bytes = layerc::test::read_file(path).value_or("");
  const auto load = [&] {
    std::string warning;
    const auto store = layerc::daemon::load_profiles(warning);
    fixture.registry.retain_attachments(store);
    fixture.registry.configure(store.profiles);
    fixture.registry.refresh(fixture.scan);
    return store.error.empty();
  };
  if (!expect(load() && !fixture.attach() && fixture.running_on() == chosen_window,
              "the stored profile attaches"))
    return;

  // Two files with one id make the whole store unreadable.
  const auto copy = directory / "copy.json";
  expect(layerc::test::write_file(copy, bytes) && !load() && fixture.attached() &&
             fixture.registry.session_count() == 0,
         "a store that cannot be read stops the profile but keeps its attachment");
  std::filesystem::remove(copy);
  expect(load() && fixture.running_on() == chosen_window, "the next good read resumes it");
  expect(layerc::test::write_file(path, "{") && load() && fixture.attached() &&
             fixture.registry.session_count() == 0,
         "one unreadable profile file keeps its attachment");
  expect(layerc::test::write_file(path, bytes) && load() && fixture.running_on() == chosen_window,
         "the repaired file resumes it");
  std::filesystem::remove(path);
  expect(load() && !fixture.attached(), "a good read without the profile ends the attachment");
}

void wayland_windows_match_by_xid() {
  Fixture fixture;
  fixture.scan.windows.back().window = 0x9000;
  fixture.scan.windows.back().x11_window = chosen_window;
  expect(!fixture.attach() && fixture.running_on() == 0x9000,
         "an XID finds the window a Wayland provider tracks under its own id");
  expect(!fixture.attach({0x9000, chosen_pid}) && fixture.running_on() == 0x9000,
         "the provider's own id works too");
}

void refusals_leave_the_profile_alone() {
  Fixture fixture;
  const auto refuses = [&](const AttachError expected, const std::string_view key,
                           const AttachWindow target, const std::string_view what) {
    expect(fixture.registry.attach(key, target, fixture.stored, fixture.scan) == expected &&
               !fixture.attached(),
           what);
  };
  refuses(AttachError::invalid_request, "", chosen, "a profile is required");
  refuses(AttachError::invalid_request, fixture.key, {0, chosen_pid}, "a window is required");
  refuses(AttachError::invalid_request, fixture.key, {chosen_window, 0}, "a process is required");
  refuses(AttachError::unknown_profile, "missing.json", chosen, "an unknown profile is refused");
  refuses(AttachError::window_not_found, fixture.key, {0x999, chosen_pid},
          "a window that is not open is refused");
  refuses(AttachError::pid_mismatch, fixture.key, {chosen_window, matched_pid},
          "a window of another process is refused");

  const auto self = static_cast<std::uint32_t>(::getpid());
  fixture.scan.windows.back().pid = self;
  refuses(AttachError::own_window, fixture.key, {chosen_window, self},
          "LayerD's own window is refused");
  auto &editor = fixture.scan.windows.back();
  editor.pid = chosen_pid;
  editor.executable_name = "layere";
  editor.executable_path =
      (std::filesystem::path(platform::process_executable_path(self)).parent_path() / "layere")
          .string();
  refuses(AttachError::own_window, fixture.key, chosen, "the editor beside LayerD is refused");
  editor.executable_path = "/opt/other/layere";
  expect(!fixture.registry.attach(fixture.key, chosen, fixture.stored, fixture.scan) &&
             fixture.registry.detach(fixture.key),
         "another program with that name is an ordinary window");

  fixture.stored.front().profile.enabled = false;
  refuses(AttachError::profile_disabled, fixture.key, chosen, "a disabled profile is refused");
  fixture.stored.front().profile.enabled = true;
  fixture.stored.front().profile.game.global = true;
  refuses(AttachError::profile_global, fixture.key, chosen, "a global profile is refused");
  fixture.stored.front().profile.game.global = false;
  fixture.scan = {};
  refuses(AttachError::unavailable, fixture.key, chosen, "attach needs a window source");
}

void refused_attach_keeps_the_previous_window() {
  Fixture fixture;
  expect(!fixture.attach() &&
             fixture.attach({0x999, chosen_pid}) == AttachError::window_not_found &&
             fixture.running_on() == chosen_window,
         "a refused change leaves the attached window in place");
}

class FixedWindows final : public layerc::daemon::DisplaySource {
public:
  platform::WindowScan scan{both_windows()};
  bool x11_ids{true};
  std::vector<std::uint64_t> foreign;
  std::vector<std::uint64_t> closed;
  mutable std::vector<std::uint64_t> asked;
  bool supplies_x11_ids() const override { return x11_ids; }
  bool knows_window_id(const std::uint64_t id) const noexcept override {
    return std::ranges::find(foreign, id) == foreign.end();
  }
  bool window_closed(const std::uint64_t id) const override {
    asked.push_back(id);
    return std::ranges::find(closed, id) != closed.end();
  }
  bool has_windows() const override { return true; }
  platform::WindowScan windows() const override { return scan; }
  bool has_monitors() const override { return false; }
  platform::MonitorScan monitors() const override { return {}; }
  layerc::daemon::OverlayBackend *overlay() override { return nullptr; }
};

void unsettled_window_is_asked_about_directly() {
  Fixture fixture;
  FixedWindows source;
  const auto refresh = [&] {
    source.asked.clear();
    fixture.registry.refresh(source.scan, core::MonotonicClock::now(), &source);
  };
  if (!expect(!fixture.attach(), "the window is attached")) return;
  refresh();
  expect(source.asked.empty(), "a listed window needs no question");
  source.scan.windows.clear();
  source.scan.unmapped = {chosen_window};
  refresh();
  expect(source.asked.empty() && fixture.attached(), "neither does a minimized one");

  // Without any window the X11 client list is empty and proves nothing.
  source.scan = {};
  refresh();
  expect(source.asked == std::vector<std::uint64_t>{chosen_window} && fixture.attached(),
         "only the unsettled window is asked about, and no answer keeps the attachment");
  source.foreign = {chosen_window};
  source.scan = both_windows();
  remove_window(source.scan, chosen_window);
  refresh();
  expect(source.asked.empty() && fixture.attached(),
         "a source that cannot know the id does not settle it");
  source.foreign.clear();
  source.scan = {};
  source.closed = {chosen_window};
  refresh();
  expect(!fixture.attached(), "a closed answer ends the attachment");
}

void source_without_x11_ids_needs_one_window_of_the_process() {
  constexpr std::uint64_t own_id = 0x9000'0000'0000'0001ULL;
  constexpr AttachWindow requested{0x1200003, chosen_pid};
  Fixture fixture;
  FixedWindows source;
  source.x11_ids = false;
  source.scan.windows.back().window = own_id;
  const auto attach = [&] {
    (void)fixture.registry.detach(fixture.key);
    const auto refused =
        fixture.registry.attach(fixture.key, requested, fixture.stored, source.scan, &source);
    fixture.registry.refresh(source.scan, core::MonotonicClock::now(), &source);
    return refused;
  };
  expect(!attach() && fixture.running_on() == own_id &&
             fixture.registry.attachments().front().target == AttachWindow{own_id, chosen_pid},
         "the process's only window is attached under the source's own id");

  source.scan.windows.front().window = requested.window;
  expect(!attach() && fixture.running_on() == own_id,
         "a window whose own id happens to equal the XID is not taken for it");
  source.scan = both_windows();
  source.scan.windows.back().window = own_id;

  source.scan.windows.push_back(window(own_id + 1, chosen_pid, "Second"));
  expect(attach() == AttachError::window_unidentified && !fixture.attached(),
         "several windows of the process are refused");
  source.scan.windows.pop_back();
  source.scan.truncated = 1;
  expect(attach() == AttachError::window_unidentified,
         "an incomplete list cannot show that it is the only one");
  source.scan.truncated = 0;
  source.scan.windows.pop_back();
  expect(attach() == AttachError::window_unidentified && !fixture.attached(),
         "no window of the process is refused");

  source.scan = both_windows();
  source.scan.windows.back().window = own_id;
  source.x11_ids = true;
  expect(attach() == AttachError::window_not_found && !fixture.attached(),
         "a source with X11 ids never falls back to the process");
  source.x11_ids = false;
  source.scan.windows.front().x11_window = matched_window;
  expect(attach() == AttachError::window_not_found,
         "nor does a list in which any window carries one");
}

// The control command through the engine to the status report.
void control_command_reaches_the_report() {
  Fixture fixture;
  layerc::daemon::SessionEngine engine;
  layerc::runtime::DaemonKernel kernel(engine.runtime_services());
  FixedWindows source;
  layerc::daemon::DisplayRoute route;
  route.windows = &source;
  layerc::daemon::LinuxStatusSnapshot status;
  std::vector<std::string> diagnostics;
  const auto refresh = [&](const bool configure) {
    engine.refresh(fixture.stored, configure, route, kernel, status, diagnostics);
    status.sessions = engine.session_diagnostics();
    status.attachments = engine.attachment_diagnostics();
  };
  refresh(true);
  const auto send = [&](const std::string_view payload) {
    const auto reply = layerc::daemon::handle_control_request(
        platform::encode_control_request(platform::ControlCommand::attach, payload), kernel, status,
        {}, {}, [&](const core::AttachRequest &request) {
          return engine.attach_request(request, fixture.stored, &source);
        });
    refresh(false);
    return platform::decode_control_response(reply.response);
  };
  const auto report = [&] {
    const auto parsed = layerc::runtime::parse_runtime_diagnostics_json(
        layerc::daemon::status_payload_json(kernel, status));
    const auto *value = std::get_if<layerc::runtime::RuntimeDiagnostics>(&parsed);
    return value == nullptr ? std::nullopt : std::optional(*value);
  };

  const auto accepted = send(core::serialize_attach_request({fixture.key, chosen}));
  auto shown = report();
  expect(accepted && accepted->ok && shown && shown->attachments.size() == 1 &&
             shown->attachments.front().profile_id == "game" &&
             shown->attachments.front().source_key == fixture.key &&
             shown->attachments.front().window == chosen_window &&
             shown->attachments.front().pid == chosen_pid && shown->sessions.size() == 1 &&
             shown->sessions.front().window == chosen_window,
         "an accepted attach runs there and is reported");
  const auto refused = send(core::serialize_attach_request({fixture.key, AttachWindow{0x999, 1}}));
  expect(refused && !refused->ok && refused->code == "window-not-found" &&
             refused->error == core::attach_error_text(AttachError::window_not_found),
         "a refusal carries its code and sentence");
  const auto malformed = send("{}");
  expect(malformed && !malformed->ok && malformed->code == "invalid-request",
         "a malformed payload is refused with a code");
  const auto detached = send(core::serialize_attach_request({fixture.key, std::nullopt}));
  shown = report();
  expect(detached && detached->ok && shown && shown->attachments.empty() &&
             shown->sessions.size() == 1 && shown->sessions.front().window == matched_window,
         "detach returns to the matcher and clears the report");
  const auto repeated = send(core::serialize_attach_request({fixture.key, std::nullopt}));
  expect(repeated && repeated->ok, "detaching twice is harmless");

  const auto without_handler = platform::decode_control_response(
      layerc::daemon::handle_control_request(
          platform::encode_control_request(platform::ControlCommand::attach,
                                           core::serialize_attach_request({fixture.key, chosen})),
          kernel)
          .response);
  expect(without_handler && !without_handler->ok && without_handler->code == "unavailable",
         "a host without window tracking says so");
  const auto unknown = platform::decode_control_response(
      layerc::daemon::handle_control_request(
          R"({"proto":"LayerC.Control","v":1,"cmd":"from-the-future","payload":{}})", kernel)
          .response);
  expect(unknown && !unknown->ok && unknown->code.empty() &&
             unknown->error == platform::control_invalid_request,
         "an unknown command is one readable error without a code");
  kernel.quiesce();
  engine.stop_sessions(core::MonotonicClock::now());
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(attach_replaces_the_matcher),
                 LAYERC_TEST_CASE(attach_keeps_the_store_unchanged),
                 LAYERC_TEST_CASE(attachment_ends_with_its_window),
                 LAYERC_TEST_CASE(minimized_window_stays_attached),
                 LAYERC_TEST_CASE(inconclusive_scans_keep_the_attachment),
                 LAYERC_TEST_CASE(attachment_follows_the_stored_profile),
                 LAYERC_TEST_CASE(unreadable_store_keeps_the_attachment),
                 LAYERC_TEST_CASE(wayland_windows_match_by_xid),
                 LAYERC_TEST_CASE(unsettled_window_is_asked_about_directly),
                 LAYERC_TEST_CASE(source_without_x11_ids_needs_one_window_of_the_process),
                 LAYERC_TEST_CASE(refusals_leave_the_profile_alone),
                 LAYERC_TEST_CASE(refused_attach_keeps_the_previous_window),
                 LAYERC_TEST_CASE(control_command_reaches_the_report))
