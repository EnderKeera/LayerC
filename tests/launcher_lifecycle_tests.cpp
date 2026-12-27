// How the installed launcher hands over to the active build, and how an
// uninstall removes both. Everything happens in disposable folders and registry
// keys. The built layerc.exe is only read and copied, never started: it would
// act on the real install.

#include "bootstrap.hpp"
#include "uninstall.hpp"

#include "../src/launcher/update_engine_internal.hpp"
#include "launcher_fake_release.hpp"
#include "launcher_win_support.hpp"
#include "test_support.hpp"

#include <windows.h>

#include <sddl.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace layerc;
using layerc::platform::OwnedHandle;
using layerc::test::expect;
namespace fs = std::filesystem;
namespace win32 = layerc::launcher::win32;

namespace {

using win32::StepOutcome;

const std::string &built_launcher() {
  static const std::string bytes =
      test::read_file(LAYERC_TEST_LAUNCHER_PATH).value_or(std::string{});
  return bytes;
}

fs::path system_file(const wchar_t *name) {
  wchar_t folder[MAX_PATH + 1]{};
  if (GetSystemDirectoryW(folder, MAX_PATH) == 0) return {};
  return fs::path(folder) / name;
}

fs::path this_program() {
  std::wstring buffer(32'768, L'\0');
  buffer.resize(
      GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size())));
  return buffer;
}

win32::InstallPaths paths_in(const fs::path &base) {
  const auto root = base / L"Programs" / L"LayerC";
  return {root, root / L"layerc.exe", base / L"StartMenu" / L"LayerC.lnk", base / L"Data"};
}

bool instance_exists(const std::wstring &name) {
  return OwnedHandle(OpenMutexW(SYNCHRONIZE, FALSE, name.c_str())).valid();
}

std::vector<fs::path> entries(const fs::path &folder) {
  std::vector<fs::path> names;
  for (const auto &entry : fs::directory_iterator(folder))
    names.push_back(entry.path().filename());
  std::sort(names.begin(), names.end());
  return names;
}

template <typename Condition>
bool eventually(const std::chrono::seconds limit, const Condition &condition) {
  const auto deadline = std::chrono::steady_clock::now() + limit;
  while (!condition()) {
    if (std::chrono::steady_clock::now() > deadline) return false;
    Sleep(50);
  }
  return true;
}

// ---- Bootstrap ----

using Files = std::map<std::string, std::string>;

// Trailing bytes keep the program and its resources loadable but make each
// version a different file.
Files build_files(const std::string &version) {
  return {{"layerc.exe", built_launcher() + version},
          {"vcruntime140.dll", "runtime " + version},
          {"layerd.exe", "daemon " + version}};
}

struct Installation {
  test::TempDirectory directory{"layerc-bootstrap"};
  win32::InstallPaths paths = paths_in(directory.path());
  launcher::InstallLayout layout{paths.root, {}};
  test::FakeRelease release;
  test::FakeVerifier verifier;

  Installation() { test::write_file(paths.launcher, built_launcher() + "installed"); }

  bool update(const std::uint64_t sequence, const char commit, const Files &files) {
    release.publish(sequence, commit, files);
    return std::holds_alternative<launcher::UpdateReport>(
        launcher::apply_update(layout, "rolling", release, verifier));
  }
  std::optional<fs::path> target() const {
    return win32::delegation_target(paths.launcher, layout, paths);
  }
};

void only_marked_launchers_take_over() {
  if (!expect(!built_launcher().empty(), "the built launcher can be read")) return;
  test::TempDirectory directory("layerc-marker");
  const auto text = directory.path() / L"layerc.exe";
  test::write_file(text, "not a program");
  expect(win32::supports_delegation(LAYERC_TEST_LAUNCHER_PATH),
         "the built launcher carries the delegation marker");
  expect(!win32::supports_delegation(system_file(L"version.dll")) &&
             !win32::supports_delegation(text) &&
             !win32::supports_delegation(directory.path() / L"missing.exe"),
         "programs without the marker, damaged and missing files do not");
}

void the_installed_launcher_picks_its_successor() {
  Installation install;
  expect(!install.target(), "without an active build the installed launcher does the work");

  expect(install.update(10, 'a', build_files("v1")), "a first build is installed");
  const auto first = install.target();
  expect(first && test::read_file(*first) == built_launcher() + "v1",
         "the active build's launcher takes over");
  if (first) {
    expect(!win32::delegation_target(*first, install.layout, install.paths),
           "a launcher that took over does not delegate again");
    expect(win32::inside_folder(*first, install.paths.root) &&
               !win32::inside_folder(install.paths.shortcut, install.paths.root),
           "a build's launcher counts as part of the install");
  }
  const auto download = install.directory.path() / L"layerc.exe";
  test::write_file(download, "download");
  expect(!win32::delegation_target(download, install.layout, install.paths),
         "a launcher outside the install does not delegate");

  auto same = build_files("v2");
  same["layerc.exe"] = built_launcher() + "installed";
  expect(install.update(11, 'b', same) && !install.target(),
         "an identical launcher is not started a second time");

  // Launchers without the marker hand every launch back to the installed one.
  auto earlier = build_files("v3");
  earlier["layerc.exe"] =
      test::read_file(system_file(L"version.dll")).value_or(std::string{});
  expect(install.update(12, 'c', earlier) && !install.target(),
         "a build from before delegation leaves the work to the installed launcher");
  auto broken = build_files("v4");
  broken["layerc.exe"] = "damaged";
  expect(install.update(13, 'd', broken) && !install.target(),
         "an unusable launcher leaves the work to the installed one");
  expect(!launcher::rollback(install.layout) && !install.target(),
         "a rollback to an earlier launcher does not delegate either");
}

void delegated_launches_report_or_fall_back() {
  const auto shell = system_file(L"cmd.exe");
  expect(win32::run_delegated(shell, L"/d /c if \"a  b\"==\"a  b\" exit 7") == DWORD{7},
         "the command line is passed on unchanged and the exit code returned");
  // STATUS_DLL_NOT_FOUND, as the loader reports it.
  expect(!win32::run_delegated(shell, L"/d /c exit -1073741515"),
         "a launcher that ends with an error status is replaced by the caller");
  test::TempDirectory directory("layerc-delegate");
  const auto text = directory.path() / L"layerc.exe";
  test::write_file(text, "not a program");
  expect(!win32::run_delegated(text, L"--offline") &&
             !win32::run_delegated(directory.path() / L"missing.exe", {}),
         "a launcher that cannot start is replaced by the caller");
}

struct Interrupted {};

// Stops the update before or after each durable operation, as a power loss would.
class InterruptingDurability final : public launcher::UpdateDurability {
  void point() {
    if (step_++ == stop_) throw Interrupted{};
  }
  template <typename Operation> auto step(const Operation &operation) {
    point();
    const auto result = operation();
    point();
    return result;
  }

public:
  explicit InterruptingDurability(const int stop) : stop_(stop) {}

  bool flush_file(const fs::path &path) override {
    return step([&] { return UpdateDurability::flush_file(path); });
  }
  bool flush_directory(const fs::path &path) override {
    return step([&] { return UpdateDurability::flush_directory(path); });
  }
  platform::DurablePublishOutcome publish_directory(const fs::path &from,
                                                    const fs::path &to) override {
    return step([&] { return UpdateDurability::publish_directory(from, to); });
  }
  launcher::ActivationOutcome publish_activation(const launcher::InstallLayout &layout,
                                                 const std::string_view record) override {
    return step([&] { return UpdateDurability::publish_activation(layout, record); });
  }

private:
  int stop_;
  int step_{};
};

// Interrupts an update to `files` at every point. The installed launcher must
// stay as it is and find a whole old or new build without any other source.
void interrupt_everywhere(const std::uint64_t sequence, const char commit, const Files &files,
                          const bool damage_active_build) {
  const auto installed = built_launcher() + "installed";
  const auto old_files = build_files("v1");
  Installation baseline;
  expect(baseline.update(10, 'a', old_files), "the old build is installed");
  if (damage_active_build)
    test::write_file(baseline.layout.build_directory("10-aaaaaaaaaaaa") / "layerd.exe",
                     "damaged");
  bool finished = false;
  int stop = 0;
  for (; !finished && stop < 200; ++stop) {
    Installation install;
    fs::copy(baseline.paths.root, install.paths.root,
             fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    install.release.publish(sequence, commit, files);
    InterruptingDurability durability(stop);
    try {
      finished = std::holds_alternative<launcher::UpdateReport>(launcher::apply_update_impl(
          install.layout, "rolling", install.release, install.verifier, durability));
      expect(finished, "an update that is not interrupted succeeds");
      if (!finished) return;
    } catch (const Interrupted &) {
    }

    const auto at = ", at point " + std::to_string(stop);
    expect(test::read_file(install.paths.launcher) == installed,
           "the installed launcher is there and unchanged" + at);
    const auto target = install.target();
    if (!expect(target.has_value(), "the installed launcher finds a build to start" + at))
      return;
    const auto whole = [&](const Files &expected) {
      return std::all_of(expected.begin(), expected.end(), [&](const auto &file) {
        return test::read_file(target->parent_path() / file.first) == file.second ||
               (damage_active_build && file.first == "layerd.exe");
      });
    };
    expect(whole(files) || (!finished && whole(old_files)),
           "launcher and runtime come from one build" + at);
  }
  expect(finished && stop > 10, "every point of the update was interrupted");
}

void interrupted_updates_keep_a_working_entry_point() {
  interrupt_everywhere(11, 'b', build_files("v2"), false);
  // Repairing the active build replaces its folder.
  interrupt_everywhere(10, 'a', build_files("v1"), true);
}

// ---- Uninstall ----

struct Uninstall {
  test::TestKeys keys;
  test::TempDirectory directory{"layerc-uninstall"};
  win32::InstallPaths paths = paths_in(directory.path());
  std::wstring instance_name =
      L"Local\\LayerC.LauncherTests." + std::to_wstring(GetCurrentProcessId());
  win32::RetryPolicy quick{3, 10, {}};

  Uninstall() {
    test::write_file(paths.launcher, "old launcher");
    test::write_file(paths.root / L"app" / L"1-a" / L"layerd.exe", "old daemon");
    test::write_file(paths.shortcut, "link");
    test::write_file(paths.data_root / L"profiles" / L"a.json", "{}");
    test::write_file(paths.data_root / L"logs" / L"launcher.log", "log");
    expect(win32::write_uninstall_entry(keys.keys, paths, L"1", 1) &&
               win32::set_autostart(keys.keys, true, paths.launcher) &&
               RegSetKeyValueW(HKEY_CURRENT_USER, keys.keys.settings.c_str(), L"Updates",
                               REG_SZ, L"x", 2 * sizeof(wchar_t)) == ERROR_SUCCESS,
           "the disposable registration is written");
  }

  OwnedHandle instance() const {
    return OwnedHandle(CreateMutexW(nullptr, TRUE, instance_name.c_str()));
  }
  bool registered() const {
    return win32::read_string(keys.keys.uninstall, L"DisplayName").has_value();
  }
  bool settings_exist() const {
    return win32::read_string(keys.keys.settings, L"Updates").has_value();
  }
  bool program_is_whole() const {
    return registered() && test::read_file(paths.launcher) == "old launcher" &&
           test::read_file(paths.root / L"app" / L"1-a" / L"layerd.exe") == "old daemon";
  }
  std::vector<StepOutcome> remove_entries(const bool purge) const {
    std::vector<StepOutcome> outcomes;
    for (const auto &step : win32::remove_user_entries(keys.keys, paths, purge, quick))
      outcomes.push_back(step.outcome);
    return outcomes;
  }
};

constexpr auto done = StepOutcome::done;
constexpr auto absent = StepOutcome::already_absent;
constexpr auto failed = StepOutcome::failed;
constexpr auto link_removed = StepOutcome::link_removed;
using Outcomes = std::vector<StepOutcome>;

bool make_junction(const fs::path &link, const fs::path &target) {
  return win32::run_delegated(system_file(L"cmd.exe"),
                              L"/d /c mklink /J " + win32::quoted(link) + L" " +
                                  win32::quoted(target) + L" >nul") == DWORD{0};
}

void linked_data_is_kept_and_reported() {
  Uninstall fixture;
  const auto &data = fixture.paths.data_root;
  const auto outside = fixture.directory.path() / L"moved data";
  fs::rename(data, outside);
  if (!expect(make_junction(data, outside), "the data folder is a junction")) return;
  const auto steps =
      win32::remove_user_entries(fixture.keys.keys, fixture.paths, true, fixture.quick);
  expect(steps.size() == 4 && steps[2].outcome == link_removed && !fs::exists(data) &&
             test::read_file(outside / L"profiles" / L"a.json") == "{}",
         "a purge removes only the link to moved data");
  expect(win32::items_with(steps, link_removed).find(data.wstring()) != std::wstring::npos &&
             win32::items_with(steps, failed).empty(),
         "the kept data is named and does not stop the uninstall");
}

void a_locked_data_file_is_reported() {
  Uninstall fixture;
  auto held = test::open_for_reading(fixture.paths.data_root / L"profiles" / L"a.json",
                                     FILE_SHARE_READ);
  const auto steps =
      win32::remove_user_entries(fixture.keys.keys, fixture.paths, true, fixture.quick);
  expect(held.valid() && steps.size() == 4 && steps[2].outcome == failed &&
             std::count_if(steps.begin(), steps.end(),
                           [](const auto &step) { return step.outcome == done; }) == 3,
         "a purge that leaves a file behind fails, and the other steps still run");
  const auto remaining = win32::items_with(steps, failed);
  expect(remaining.find(fixture.paths.data_root.wstring()) != std::wstring::npos &&
             remaining.find(L'\n') == std::wstring::npos,
         "only the data folder is named as left over");
  expect(fixture.program_is_whole(), "the program and its uninstall entry stay for a retry");

  held.reset();
  expect(fixture.remove_entries(true) == Outcomes{absent, absent, done, absent} &&
             !fs::exists(fixture.paths.data_root),
         "running it again finishes the purge");
  expect(fixture.remove_entries(true) == Outcomes{absent, absent, absent, absent},
         "items that are already gone are not failures");
}

bool set_key_access(const std::wstring &path, const wchar_t *sddl) {
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &descriptor,
                                                           nullptr) == FALSE)
    return false;
  HKEY key = nullptr;
  bool set = false;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, WRITE_DAC, &key) == ERROR_SUCCESS) {
    set = RegSetKeySecurity(key, DACL_SECURITY_INFORMATION, descriptor) == ERROR_SUCCESS;
    RegCloseKey(key);
  }
  LocalFree(descriptor);
  return set;
}

void settings_that_cannot_be_deleted_are_reported() {
  Uninstall fixture;
  const auto &settings = fixture.keys.keys.settings;
  expect(set_key_access(settings, L"D:P(A;;KR;;;WD)"), "the settings key is made read-only");
  expect(fixture.remove_entries(true) == Outcomes{done, done, done, failed} &&
             fixture.settings_exist() && fixture.program_is_whole(),
         "a settings key that stays is a failure");
  expect(set_key_access(settings, L"D:P(A;;KA;;;WD)") &&
             fixture.remove_entries(true) == Outcomes{absent, absent, absent, done} &&
             !fixture.settings_exist(),
         "running it again removes the settings");
}

void kept_data_is_not_touched() {
  Uninstall fixture;
  expect(fixture.remove_entries(false) == Outcomes{done, done} &&
             !fs::exists(fixture.paths.shortcut) &&
             !win32::autostart_enabled(fixture.keys.keys),
         "the shortcut and autostart are removed");
  const auto removal = win32::remove_program(fixture.instance(), fixture.keys.keys,
                                             fixture.paths, fixture.quick);
  expect(removal.complete() && !fixture.registered() && !fs::exists(fixture.paths.root),
         "the program and its uninstall entry are removed");
  expect(fixture.settings_exist() &&
             test::read_file(fixture.paths.data_root / L"profiles" / L"a.json") == "{}" &&
             test::read_file(fixture.paths.data_root / L"logs" / L"launcher.log") == "log",
         "profiles, logs and settings are kept");
}

void a_new_install_survives_the_old_cleanup() {
  Uninstall fixture;
  // A mapped image, like a running program, lets its folder be renamed but
  // refuses to be deleted.
  const auto busy = fixture.paths.root / L"app" / L"1-a" / L"busy.dll";
  fs::copy_file(system_file(L"version.dll"), busy);
  HMODULE image = LoadLibraryExW(busy.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
  if (!expect(image != nullptr, "an old program file is in use")) return;

  auto retry = fixture.quick;
  retry.waiting = [&] {
    if (image == nullptr) return;
    expect(!fs::exists(fixture.paths.root) && !fixture.registered() &&
               !instance_exists(fixture.instance_name),
           "the install folder, entry and instance are free before anything is deleted");
    test::write_file(fixture.paths.launcher, "new launcher");
    expect(win32::write_uninstall_entry(fixture.keys.keys, fixture.paths, L"2", 1),
           "a new installation registers itself");
    FreeLibrary(image);
    image = nullptr;
  };
  const auto removal =
      win32::remove_program(fixture.instance(), fixture.keys.keys, fixture.paths, retry);
  expect(image == nullptr && removal.complete(), "the old program is deleted on a retry");
  if (image != nullptr) FreeLibrary(image);
  expect(test::read_file(fixture.paths.launcher) == "new launcher" &&
             entries(fixture.paths.root).size() == 1 &&
             win32::read_string(fixture.keys.keys.uninstall, L"DisplayVersion") == L"2",
         "the new installation is untouched");
  expect(entries(fixture.paths.root.parent_path()).size() == 1,
         "nothing of the old program is left beside it");
}

void a_program_in_use_is_not_removed() {
  Uninstall fixture;
  auto held = test::open_for_reading(fixture.paths.launcher, FILE_SHARE_READ);
  int waits = 0;
  auto retry = fixture.quick;
  retry.waiting = [&] {
    ++waits;
    expect(instance_exists(fixture.instance_name),
           "no other launcher can start while the folder is still being detached");
  };
  const auto removal =
      win32::remove_program(fixture.instance(), fixture.keys.keys, fixture.paths, retry);
  expect(held.valid() && waits == 2 && !removal.complete() && removal.detached == failed &&
             fixture.program_is_whole() &&
             win32::describe(removal, fixture.paths).find(fixture.paths.root.wstring()) !=
                 std::wstring::npos,
         "a folder that cannot be detached stays whole, registered and is named");
  held.reset();
  expect(win32::remove_program(fixture.instance(), fixture.keys.keys, fixture.paths,
                               fixture.quick)
             .complete(),
         "running it again removes the program");
}

void undeleted_folders_are_reaped_later() {
  Uninstall fixture;
  const auto busy = fixture.paths.root / L"busy.dll";
  fs::copy_file(system_file(L"version.dll"), busy);
  const HMODULE image = LoadLibraryExW(busy.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
  const auto removal = win32::remove_program(fixture.instance(), fixture.keys.keys,
                                             fixture.paths, fixture.quick);
  expect(image != nullptr && removal.detached == done && removal.files == failed &&
             fs::exists(removal.leftover) &&
             win32::describe(removal, fixture.paths).find(removal.leftover.wstring()) !=
                 std::wstring::npos,
         "a detached folder that is still in use is named");
  if (image != nullptr) FreeLibrary(image);

  const auto programs = fixture.paths.root.parent_path();
  const auto outside = fixture.directory.path() / L"outside";
  const auto link = programs / L"LayerC.removed-0123456789abcdef";
  test::write_file(outside / L"keep.txt", "keep");
  expect(make_junction(link, outside), "a junction with a matching name is made");
  for (const auto *name :
       {L"LayerC", L"LayerC.removed-", L"LayerC.removed-0123456789ABCDEF",
        L"LayerC.removed-0123456789abcdef0", L"Other.removed-0123456789abcdef"})
    fs::create_directories(programs / name);
  test::write_file(programs / L"LayerC.removed-00000000000000ff", "a file");
  const auto before = entries(programs).size();
  win32::reap_detached_roots(fixture.paths.root);
  expect(!fs::exists(removal.leftover) && entries(programs).size() == before - 1 &&
             test::read_file(outside / L"keep.txt") == "keep",
         "the next launch deletes that folder and nothing else");
  RemoveDirectoryW(link.c_str());
}

void an_uncertain_handoff_removes_nothing() {
  Uninstall fixture;
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  std::wstring command = L"cmd.exe";
  // Suspended, so it cannot exit before the test ends it.
  if (!expect(CreateProcessW(system_file(L"cmd.exe").c_str(), command.data(), nullptr, nullptr,
                             FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr,
                             &startup, &process) != FALSE,
              "a stand-in for the uninstalling launcher starts"))
    return;
  const OwnedHandle thread(process.hThread);
  const OwnedHandle parent(process.hProcess);
  const auto parent_copy = [&] {
    HANDLE copy = nullptr;
    (void)DuplicateHandle(GetCurrentProcess(), parent.get(), GetCurrentProcess(), &copy, 0,
                          FALSE, DUPLICATE_SAME_ACCESS);
    return OwnedHandle(copy);
  };
  const auto finish = [&](OwnedHandle owner, OwnedHandle instance) {
    return win32::finish_uninstall(std::move(owner), std::move(instance), fixture.keys.keys,
                                   fixture.paths, 50, fixture.quick);
  };
  const auto refused = [&](const win32::ProgramRemoval &removal) {
    return !removal.owner_confirmed && !removal.complete() && fixture.program_is_whole() &&
           !win32::describe(removal, fixture.paths).empty();
  };
  expect(refused(finish(parent_copy(), fixture.instance())),
         "a launcher that is still running keeps the program");
  expect(refused(finish(win32::parse_inherited_handle(L"12x"), fixture.instance())),
         "an unreadable process handle keeps the program");
  expect(refused(finish(fixture.instance(), fixture.instance())),
         "a handle that is not a process keeps the program");

  TerminateProcess(parent.get(), 0);
  WaitForSingleObject(parent.get(), INFINITE);
  expect(refused(finish(parent_copy(), OwnedHandle{})),
         "without the instance the program is kept");
  expect(finish(parent_copy(), fixture.instance()).complete() &&
             !fs::exists(fixture.paths.root),
         "once the launcher has exited the program is removed");
}

// ---- The real handoff between processes ----

constexpr wchar_t start_uninstall_argument[] = L"--start-uninstall";
constexpr char base_variable[] = "LAYERC_TEST_BASE";
constexpr char keys_variable[] = "LAYERC_TEST_KEYS";
constexpr char temp_variable[] = "LAYERC_TEST_TEMP";
constexpr char instance_variable[] = "LAYERC_TEST_INSTANCE";

std::wstring environment(const std::string &name) {
  std::wstring buffer(32'768, L'\0');
  buffer.resize(GetEnvironmentVariableW(std::wstring(name.begin(), name.end()).c_str(),
                                        buffer.data(), static_cast<DWORD>(buffer.size())));
  return buffer;
}

// This program also plays the uninstalling launcher and its temporary copy. It
// refuses to without the disposable locations of the test that started it.
std::optional<int> run_as_child() {
  int count = 0;
  LPWSTR *raw = CommandLineToArgvW(GetCommandLineW(), &count);
  if (raw == nullptr) return std::nullopt;
  const std::vector<std::wstring> arguments(raw, raw + count);
  LocalFree(raw);
  if (arguments.size() < 2) return std::nullopt;
  const auto base = environment(base_variable);
  const auto keys = environment(keys_variable);
  const auto temp = environment(temp_variable);
  const auto instance = environment(instance_variable);
  if (base.empty() || keys.empty() || temp.empty() || instance.empty()) return 2;
  if (arguments[1] == start_uninstall_argument) {
    const OwnedHandle guard(CreateMutexW(nullptr, TRUE, instance.c_str()));
    return guard.valid() && win32::start_uninstall_helper(this_program(), temp, guard.get())
               ? 0
               : 1;
  }
  if (arguments[1] == win32::finish_uninstall_option && arguments.size() == 4) {
    const auto removal = win32::finish_uninstall(
        win32::parse_inherited_handle(arguments[2]),
        win32::parse_inherited_handle(arguments[3]), test::registry_keys(keys), paths_in(base));
    const bool retired = win32::retire_helper_folder(this_program().parent_path(), temp);
    return removal.complete() && retired ? 0 : 1;
  }
  return 2;
}

void the_helper_takes_over_without_a_gap() {
  Uninstall fixture;
  // Characters that cmd.exe would act on if the path were part of its command.
  const auto temp = fixture.directory.path() / L"te mp & %PATH% ^!x!";
  test::write_file(temp / L"layerc-uninstall-other" / L"keep.txt", "keep");
  const test::ScopedEnvironment base(base_variable, fixture.directory.path());
  const test::ScopedEnvironment keys(keys_variable, fs::path(fixture.keys.base));
  const test::ScopedEnvironment temp_root(temp_variable, temp);
  const test::ScopedEnvironment instance(instance_variable, fs::path(fixture.instance_name));

  auto held = test::open_for_reading(fixture.paths.launcher, FILE_SHARE_READ);
  expect(held.valid() &&
             win32::run_delegated(this_program(), start_uninstall_argument) == DWORD{0},
         "the uninstalling launcher starts its helper and exits");
  bool gap = false;
  for (int check = 0; check < 100; ++check) {
    gap = gap || !instance_exists(fixture.instance_name);
    Sleep(10);
  }
  expect(!gap && fixture.program_is_whole() && entries(temp).size() == 2,
         "the helper holds the instance while the program is still in use");

  held.reset();
  expect(eventually(std::chrono::seconds(20),
                    [&] {
                      return !instance_exists(fixture.instance_name) && !fixture.registered() &&
                             entries(fixture.paths.root.parent_path()).empty();
                    }),
         "the helper removes the program and its entry, then lets go of the instance");
  expect(eventually(std::chrono::seconds(20), [&] { return entries(temp).size() == 1; }) &&
             test::read_file(temp / L"layerc-uninstall-other" / L"keep.txt") == "keep",
         "the helper's folder disappears after it exits, its neighbours stay");
}

void helper_folders_are_retired_strictly() {
  Uninstall fixture;
  const auto temp = fixture.directory.path() / L"temp";
  fs::create_directories(temp);
  const auto guard = fixture.instance();
  // The launcher's own mode, in which Windows would show a dialog and wait.
  const UINT mode = SetErrorMode(0);
  expect(!win32::start_uninstall_helper(fixture.paths.launcher, temp, guard.get()) &&
             fs::is_empty(temp),
         "a helper that cannot start leaves no folder and asks nothing");
  SetErrorMode(mode);

  const auto foreign = temp / L"layerc-uninstall-123";
  const auto elsewhere = fixture.directory.path() / L"layerc-uninstall-0123456789abcdef";
  fs::create_directories(foreign);
  fs::create_directories(elsewhere);
  expect(!win32::retire_helper_folder(foreign, temp) &&
             !win32::retire_helper_folder(elsewhere, temp) &&
             !win32::retire_helper_folder(temp / L"layerc-uninstall-0123456789abcdef", temp) &&
             fs::exists(foreign) && fs::exists(elsewhere),
         "a folder with another name or place is never deleted");
}

} // namespace

int main() {
  if (const auto status = run_as_child()) return *status;
  return test::run({LAYERC_TEST_CASE(only_marked_launchers_take_over),
                    LAYERC_TEST_CASE(the_installed_launcher_picks_its_successor),
                    LAYERC_TEST_CASE(delegated_launches_report_or_fall_back),
                    LAYERC_TEST_CASE(interrupted_updates_keep_a_working_entry_point),
                    LAYERC_TEST_CASE(a_locked_data_file_is_reported),
                    LAYERC_TEST_CASE(linked_data_is_kept_and_reported),
                    LAYERC_TEST_CASE(settings_that_cannot_be_deleted_are_reported),
                    LAYERC_TEST_CASE(kept_data_is_not_touched),
                    LAYERC_TEST_CASE(a_new_install_survives_the_old_cleanup),
                    LAYERC_TEST_CASE(a_program_in_use_is_not_removed),
                    LAYERC_TEST_CASE(undeleted_folders_are_reaped_later),
                    LAYERC_TEST_CASE(an_uncertain_handoff_removes_nothing),
                    LAYERC_TEST_CASE(the_helper_takes_over_without_a_gap),
                    LAYERC_TEST_CASE(helper_folders_are_retired_strictly)});
}
