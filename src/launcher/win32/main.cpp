// layerc.exe: the per-user installer and launch-time updater.
//
//   layerc.exe                 update if possible, start layerd, exit
//   layerc.exe --offline       start the installed build without the network
//   layerc.exe --install       (re)register this copy under %LOCALAPPDATA%\Programs
//   layerc.exe --uninstall     remove the program, optionally the profiles
//   layerc.exe --rollback      switch to the kept previous build and start it
//   layerc.exe --autostart=on|off
//
// The launcher is the only LayerC program that uses the network. It checks
// once per launch, starts layerd, and exits, so no update code stays resident.
//
// The installed copy is what the shortcut, autostart and uninstall entry start.
// It is never replaced: it hands each launch to the launcher of the active
// build and does the work itself only when that one cannot run.
//
// A copy in a winget package folder only starts the layerd beside it: winget
// owns that folder, so the launcher never installs, updates or removes there.

#include "bootstrap.hpp"
#include "install.hpp"
#include "release_client.hpp"
#include "uninstall.hpp"

#include "layerc/launcher/release_key.hpp"
#include "layerc/launcher/update_engine.hpp"
#include "layerc/platform/winget_package.hpp"

#include <windows.h>

#include <shellapi.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace launcher = layerc::launcher;
namespace win32 = layerc::launcher::win32;

constexpr wchar_t daemon_mutex[] = L"Local\\LayerC.LayerD.SingleInstance";
constexpr wchar_t launcher_mutex[] = L"Local\\LayerC.Launcher.SingleInstance";
constexpr wchar_t title[] = L"LayerC";

struct Options {
  bool offline{};
  bool install{};
  bool uninstall{};
  bool rollback{};
  std::optional<bool> autostart;
  // Internal: this is the temporary copy that removes the program after the
  // uninstalling launcher has exited; both handles are inherited from it.
  bool finish_uninstall{};
  layerc::platform::OwnedHandle uninstalling_launcher;
  layerc::platform::OwnedHandle instance;
};

std::optional<Options> parse_options() {
  int count = 0;
  LPWSTR *arguments = CommandLineToArgvW(GetCommandLineW(), &count);
  if (arguments == nullptr) return std::nullopt;
  Options options;
  bool valid = true;
  for (int index = 1; index < count && valid; ++index) {
    const std::wstring_view argument = arguments[index];
    if (argument == L"--offline")
      options.offline = true;
    else if (argument == L"--install")
      options.install = true;
    else if (argument == L"--uninstall")
      options.uninstall = true;
    else if (argument == L"--rollback")
      options.rollback = true;
    else if (argument == L"--autostart=on")
      options.autostart = true;
    else if (argument == L"--autostart=off")
      options.autostart = false;
    else if (argument == win32::finish_uninstall_option && index + 2 < count) {
      options.finish_uninstall = true;
      options.uninstalling_launcher = win32::parse_inherited_handle(arguments[++index]);
      options.instance = win32::parse_inherited_handle(arguments[++index]);
    } else
      valid = false;
  }
  LocalFree(arguments);
  return valid ? std::optional(std::move(options)) : std::nullopt;
}

std::wstring widen(const std::string_view text) {
  if (text.empty()) return {};
  const int size =
      MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  std::wstring wide(static_cast<std::size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
  return wide;
}

fs::path module_path() {
  std::vector<wchar_t> buffer(32'768);
  const DWORD length =
      GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || length >= buffer.size()) return {};
  return fs::path(std::wstring_view(buffer.data(), length));
}

std::optional<fs::path> temp_folder() {
  wchar_t buffer[MAX_PATH + 2]{};
  const DWORD length = GetTempPathW(MAX_PATH + 1, buffer);
  if (length == 0 || length > MAX_PATH + 1) return std::nullopt;
  return fs::path(buffer);
}

// The shortcut starts the launcher in the install folder, which could then not
// be renamed by an uninstall while this process or its child runs.
void leave_install_folder() {
  wchar_t system[MAX_PATH + 1]{};
  const UINT length = GetSystemDirectoryW(system, MAX_PATH + 1);
  if (length != 0 && length <= MAX_PATH) SetCurrentDirectoryW(system);
}

// One line per launch in %LOCALAPPDATA%\LayerC\logs\launcher.log; the time is
// wall-clock only because it is shown to people.
void log_line(const win32::InstallPaths &paths, const std::string &message) {
  std::error_code error;
  const auto directory = paths.data_root / L"logs";
  fs::create_directories(directory, error);
  SYSTEMTIME now{};
  GetLocalTime(&now);
  char stamp[32]{};
  std::snprintf(stamp, sizeof(stamp), "%04u-%02u-%02u %02u:%02u:%02u ", now.wYear, now.wMonth,
                now.wDay, now.wHour, now.wMinute, now.wSecond);
  std::ofstream(directory / L"launcher.log", std::ios::app) << stamp << message << "\n";
}

void show_error(const std::wstring &message) {
  MessageBoxW(nullptr, message.c_str(), title, MB_OK | MB_ICONERROR);
}

int show_usage() {
  show_error(L"Usage: layerc.exe [--offline] [--install] [--uninstall] [--rollback] "
             L"[--autostart=on|off]");
  return 64;
}

bool instance_running(const wchar_t *name) {
  const HANDLE mutex = OpenMutexW(SYNCHRONIZE, FALSE, name);
  if (mutex == nullptr) return false;
  CloseHandle(mutex);
  return true;
}

bool start_process(const fs::path &image, const std::wstring &arguments = {}) {
  std::wstring command = win32::quoted(image);
  if (!arguments.empty()) command += L" " + arguments;
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  const auto directory = image.parent_path().wstring();
  if (!CreateProcessW(image.c_str(), command.data(), nullptr, nullptr, FALSE,
                      CREATE_DEFAULT_ERROR_MODE, nullptr, directory.c_str(), &startup, &process))
    return false;
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return true;
}

// The daemon of the active build. A second launch that is about to end can hold
// the install lock for a moment while it looks for the build's launcher.
std::optional<fs::path> active_daemon(const launcher::InstallLayout &layout) {
  for (int attempt = 0;; ++attempt) {
    auto daemon = launcher::active_file(layout, "layerd.exe");
    std::error_code error;
    if (daemon || attempt == 9 || !fs::exists(layout.activation_file(), error)) return daemon;
    Sleep(100);
  }
}

bool register_program(const win32::RegistryKeys &keys, const win32::InstallPaths &paths,
                      const std::wstring &version) {
  std::error_code error;
  return win32::write_uninstall_entry(keys, paths, version, win32::directory_size(paths.root)) &&
         (fs::exists(paths.shortcut, error) ||
          win32::create_shortcut(paths.shortcut, paths.launcher,
                                 L"Start the LayerC cooldown overlay"));
}

// Copies this executable and its runtime files into the install folder when no
// launcher is installed yet, so the Start menu entry points at a stable one.
bool install_self(const win32::InstallPaths &paths) {
  const auto self = module_path();
  if (self.empty()) return false;
  const auto result = win32::copy_launcher(self, paths.launcher);
  if (result.outcome == win32::LauncherCopy::copied) return true;
  log_line(paths, "launcher not installed: " + result.message);
  return false;
}

std::string update(const launcher::InstallLayout &layout) {
  const auto key = launcher::parse_p256_public_key_hex(launcher::release_public_key_hex);
  if (!key) return "updates unavailable: this launcher has no release key built in";
  win32::GitHubReleaseSource source(std::wstring(launcher::release_repository),
                                    std::wstring(launcher::release_tag), {});
  win32::BcryptSignatureVerifier verifier(*key);
  const auto result = launcher::apply_update(layout, launcher::release_channel, source, verifier);
  if (const auto *failure = std::get_if<launcher::UpdateError>(&result)) {
    auto message = "update skipped at " + std::string(launcher::stage_name(failure->stage)) + ": " +
                   failure->message;
    if (!source.last_error().empty()) message += " (" + source.last_error() + ")";
    return message;
  }
  const auto &report = std::get<launcher::UpdateReport>(result);
  if (report.result == launcher::UpdateResult::up_to_date)
    return "up to date at " + report.build_id;
  return "installed " + report.build_id + ": " + std::to_string(report.downloaded_files) +
         " downloaded (" + std::to_string(report.downloaded_bytes) + " bytes), " +
         std::to_string(report.reused_files) + " reused";
}

int launch(const Options &options, const win32::RegistryKeys &keys,
           const win32::InstallPaths &paths, const std::string &bootstrap_note) {
  launcher::InstallLayout layout{paths.root, {}};
  if (const auto self = module_path(); win32::inside_folder(self, layout.app_directory()))
    layout.running_launcher = self;
  if (!bootstrap_note.empty()) log_line(paths, bootstrap_note);
  std::string outcome;
  const bool running = instance_running(daemon_mutex);
  if (running) {
    // The running daemon uses the active build, so it is never switched.
    outcome = options.rollback ? "LayerC is running; exit it before rolling back"
                               : "LayerC is already running; update check skipped";
  } else if (options.rollback) {
    const auto failure = launcher::rollback(layout);
    outcome = failure ? "rollback failed: " + failure->message : "rolled back";
  } else if (options.offline || !win32::updates_enabled(keys)) {
    outcome = "update check turned off";
  } else {
    outcome = update(layout);
  }
  log_line(paths, outcome);

  const auto installed = launcher::read_installed_build(layout);
  if (const auto *build = std::get_if<std::optional<launcher::InstalledBuild>>(&installed);
      build != nullptr && build->has_value())
    (void)register_program(keys, paths, widen((*build)->id));

  if (running) return 0;

  const auto daemon = active_daemon(layout);
  if (!daemon) {
    show_error(L"LayerC is not installed yet and could not be downloaded.\n\n" + widen(outcome));
    return 1;
  }
  if (!start_process(*daemon)) {
    show_error(L"LayerC could not be started from " + daemon->wstring());
    return 1;
  }
  return 0;
}

// Touches neither the network nor the per-user install, which may exist beside
// the winget package and is not this copy's to change.
int launch_winget_copy(const fs::path &self) {
  const auto options = parse_options();
  if (!options) return show_usage();
  if (options->install || options->uninstall || options->rollback || options->autostart) {
    show_error(L"winget manages this copy of LayerC, so this option is not available.\n\n"
               L"To update or remove LayerC, use winget upgrade or winget uninstall.");
    return 1;
  }
  if (instance_running(daemon_mutex)) return 0;
  const auto daemon = self.parent_path() / L"layerd.exe";
  if (start_process(daemon)) return 0;
  show_error(L"LayerC could not be started from " + daemon.wstring());
  return 1;
}

int uninstall(const win32::RegistryKeys &keys, const win32::InstallPaths &paths,
              layerc::platform::OwnedHandle &guard) {
  if (instance_running(daemon_mutex)) {
    show_error(L"Exit LayerC from its tray icon, then uninstall again.");
    return 1;
  }
  if (MessageBoxW(nullptr, L"Remove LayerC from this computer?", title,
                  MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
    return 1;
  const bool purge =
      MessageBoxW(nullptr,
                  (L"Also delete your profiles and settings?\n\n" + paths.data_root.wstring() +
                   L"\n\nChoose No to keep them for a later install.")
                      .c_str(),
                  title, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;

  // Nothing may be logged from here on: the log lies in the purged folder.
  const auto steps = win32::remove_user_entries(keys, paths, purge);
  // Said even if another step failed: a retry finds the link already gone.
  if (const auto links = win32::items_with(steps, win32::StepOutcome::link_removed); !links.empty())
    show_error(L"These were links to another location. Only the links were removed; the files "
               L"they point to are still there:\n\n" +
               links);
  const auto remaining = win32::items_with(steps, win32::StepOutcome::failed);
  if (!remaining.empty()) {
    show_error(L"LayerC was not uninstalled, because these items could not be removed:\n\n" +
               remaining +
               L"\n\nClose LayerC's windows and uninstall it again from Windows Settings.");
    return 1;
  }

  const auto self = module_path();
  if (!win32::inside_folder(self, paths.root)) {
    const auto removal = win32::remove_program(std::move(guard), keys, paths);
    if (removal.complete()) return 0;
    show_error(win32::describe(removal, paths));
    return 1;
  }
  const auto temp = temp_folder();
  if (temp && win32::start_uninstall_helper(self, *temp, guard.get())) return 0;
  show_error(L"The program files were not removed, because the uninstaller could not start:\n" +
             paths.root.wstring() + L"\n\nUninstall LayerC again from Windows Settings.");
  return 1;
}

// Runs from %TEMP%. Removes only the fixed per-user install folder, never a
// path taken from the command line, and then its own temporary folder.
int finish_uninstall(Options &options, const win32::RegistryKeys &keys,
                     const win32::InstallPaths &paths) {
  const auto removal = win32::finish_uninstall(std::move(options.uninstalling_launcher),
                                               std::move(options.instance), keys, paths);
  if (!removal.complete()) show_error(win32::describe(removal, paths));
  if (const auto temp = temp_folder())
    (void)win32::retire_helper_folder(module_path().parent_path(), *temp);
  return removal.complete() ? 0 : 1;
}

} // namespace

int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPWSTR tail, _In_ int) {
  SetErrorMode(0); // a delegating launcher passes on its own mode
  leave_install_folder();
  if (const auto self = module_path(); layerc::platform::managed_by_winget(self))
    return launch_winget_copy(self);
  const auto paths = win32::default_install_paths();

  // Before anything else, options included: the active build's launcher may be
  // newer and know more of them. A launcher that is already running ends this
  // launch below, and must not find the install lock taken.
  std::string bootstrap_note;
  if (paths && !instance_running(launcher_mutex)) {
    if (const auto target = win32::delegation_target(
            module_path(), launcher::InstallLayout{paths->root, {}}, *paths)) {
      if (const auto status = win32::run_delegated(*target, tail)) return static_cast<int>(*status);
      bootstrap_note = "the active build's launcher failed; the installed one took over";
    }
  }

  auto options = parse_options();
  if (!options) return show_usage();
  if (!paths) {
    show_error(L"The per-user program folders could not be found.");
    return 1;
  }
  const win32::RegistryKeys keys;
  if (options->finish_uninstall) return finish_uninstall(*options, keys, *paths);

  // Two launches at once (a double click) would race on the install tree.
  // Whether the name exists decides, so closing the handle ends the ownership.
  layerc::platform::OwnedHandle guard(CreateMutexW(nullptr, TRUE, launcher_mutex));
  if (!guard.valid() || GetLastError() == ERROR_ALREADY_EXISTS) return 0;

  win32::reap_detached_roots(paths->root);
  win32::remove_launcher_leftovers(paths->launcher);

  if (options->uninstall) return uninstall(keys, *paths, guard);
  if (options->autostart)
    return win32::set_autostart(keys, *options->autostart, paths->launcher) ? 0 : 1;

  std::error_code error;
  const bool installed = fs::exists(paths->launcher, error);
  if (installed && !win32::inside_folder(module_path(), paths->root)) {
    // An older download must not replace the installed launcher; hand the
    // launch to the installed copy. A launcher inside the install folder never
    // does: it is the installed one or was started by it.
    std::wstring arguments;
    if (options->offline) arguments += L"--offline ";
    if (options->rollback) arguments += L"--rollback ";
    guard.reset();
    if (start_process(paths->launcher, arguments)) return 0;
    show_error(L"The installed LayerC could not be started:\n" + paths->launcher.wstring() +
               L"\n\nIf that file is damaged, delete it and start this download again. "
               L"Your profiles and the installed version are kept.");
    return 1;
  }
  if (!installed && !install_self(*paths)) {
    show_error(L"LayerC could not be copied to " + paths->root.wstring());
    return 1;
  }
  return launch(*options, keys, *paths, bootstrap_note);
}
