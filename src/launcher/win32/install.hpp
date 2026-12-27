#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace layerc::launcher::win32 {

// Per-user install locations. Nothing here needs administrator rights.
struct InstallPaths {
  std::filesystem::path root;      // %LOCALAPPDATA%\Programs\LayerC
  std::filesystem::path launcher;  // root\layerc.exe
  std::filesystem::path shortcut;  // Start menu\Programs\LayerC.lnk
  std::filesystem::path data_root; // %LOCALAPPDATA%\LayerC (profiles, logs)
};

[[nodiscard]] std::optional<InstallPaths> default_install_paths();

// Whether `program` lies in a package folder of winget, which then owns its
// updates and removal: <root>\WinGet\Packages\<package>\..., the per-user and
// the all-users default. Links are followed first. A package root the user
// moved elsewhere in winget's settings is not recognized.
[[nodiscard]] bool managed_by_winget(const std::filesystem::path &program);

// `path` in double quotes, for a command line.
[[nodiscard]] std::wstring quoted(const std::filesystem::path &path);

// Whether both files can be read and hold the same bytes.
[[nodiscard]] bool same_contents(const std::filesystem::path &left,
                                 const std::filesystem::path &right);

// The Visual C++ runtime that packages carry. Windows looks for it beside the
// program, so every copy of layerc.exe needs its own. The same files as
// LAYERC_MSVC_RUNTIME_DLLS in CMakeLists.txt, which
// tools/tests/test_windows_package_check.py compares.
inline constexpr std::array<std::wstring_view, 3> launcher_runtime_files{
    L"msvcp140.dll", L"vcruntime140.dll", L"vcruntime140_1.dll"};

enum class LauncherCopy { unchanged, copied, failed };

struct LauncherCopyResult {
  LauncherCopy outcome{};
  std::string message; // only for `failed`
};

// Interruption seam for tests, called before each rename; false stops there
// without cleaning up, as a crash would. Production passes none.
using LauncherCopyCheckpoint = std::function<bool()>;

// Installs `source` and the runtime files beside it where no `launcher` stands
// yet. An existing launcher is what the shortcut, autostart and uninstall entry
// start, so it and its runtime files are never replaced: `unchanged` if it is
// the same program, else `failed`. Runtime files without a launcher come from
// an interrupted copy and are replaced, renamed to *.old while in use. One that
// `source` lacks (a developer build) is left as it is. The launcher is put in
// place last, so it never stands beside an incomplete runtime; a failure puts
// the earlier files back.
[[nodiscard]] LauncherCopyResult copy_launcher(const std::filesystem::path &source,
                                               const std::filesystem::path &launcher,
                                               const LauncherCopyCheckpoint &checkpoint = {});

// Deletes what copy_launcher, or an earlier version replacing the launcher, left
// behind: files that were still in use, or a copy that was interrupted.
void remove_launcher_leftovers(const std::filesystem::path &launcher);

// Registry locations under HKEY_CURRENT_USER. Tests pass their own
// disposable subkeys so they never touch the real entries.
struct RegistryKeys {
  std::wstring uninstall{L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LayerC"};
  std::wstring run{L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"};
  std::wstring run_value{L"LayerC"};
  std::wstring settings{L"Software\\LayerC"};
};

// Writes the Apps & Features entry; its uninstall command runs the launcher.
[[nodiscard]] bool write_uninstall_entry(const RegistryKeys &keys, const InstallPaths &paths,
                                         std::wstring_view display_version,
                                         std::uint64_t size_bytes);
[[nodiscard]] bool remove_uninstall_entry(const RegistryKeys &keys);

[[nodiscard]] bool set_autostart(const RegistryKeys &keys, bool enabled,
                                 const std::filesystem::path &launcher);
[[nodiscard]] bool autostart_enabled(const RegistryKeys &keys);

// Updates stay off unless HKCU\<settings>\Updates is a readable, nonzero DWORD.
[[nodiscard]] bool updates_enabled(const RegistryKeys &keys);

[[nodiscard]] bool create_shortcut(const std::filesystem::path &shortcut,
                                   const std::filesystem::path &target,
                                   std::wstring_view description);

// Reads a REG_SZ value; used by tests and to show the installed version.
[[nodiscard]] std::optional<std::wstring> read_string(const std::wstring &key,
                                                      const wchar_t *value);

// Total bytes of regular files under `root`, for EstimatedSize.
[[nodiscard]] std::uint64_t directory_size(const std::filesystem::path &root);

} // namespace layerc::launcher::win32
