#include "bootstrap.hpp"

#include "layerc/platform/win32_handle.hpp"

#include <system_error>

namespace layerc::launcher::win32 {

namespace fs = std::filesystem;

bool supports_delegation(const fs::path &launcher) {
  // Maps the file for its resources only; none of its code runs.
  const HMODULE image = LoadLibraryExW(launcher.c_str(), nullptr,
                                       LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
  if (image == nullptr) return false;
  // MAKEINTRESOURCEW(10) is RT_RCDATA, spelled out for non-UNICODE headers.
  const bool marked =
      FindResourceW(image, L"LAYERC_DELEGATED_LAUNCHER", MAKEINTRESOURCEW(10)) != nullptr;
  FreeLibrary(image);
  return marked;
}

std::optional<fs::path> delegation_target(const fs::path &self, const InstallLayout &layout,
                                          const InstallPaths &paths) {
  std::error_code error;
  if (!fs::equivalent(self, paths.launcher, error)) return std::nullopt;
  auto shipped = active_file(layout, "layerc.exe");
  if (!shipped || same_contents(self, *shipped) || !supports_delegation(*shipped))
    return std::nullopt;
  return shipped;
}

std::optional<DWORD> run_delegated(const fs::path &launcher, const std::wstring_view tail) {
  std::wstring command = quoted(launcher);
  if (!tail.empty()) command.append(L" ").append(tail);
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  // The child inherits this mode: a missing library then ends it with a status
  // instead of a dialog, and the caller takes over.
  const UINT mode = SetErrorMode(SEM_FAILCRITICALERRORS);
  const bool started = CreateProcessW(launcher.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                                      nullptr, nullptr, &startup, &process) != FALSE;
  SetErrorMode(mode);
  if (!started) return std::nullopt;
  const platform::OwnedHandle thread(process.hThread);
  const platform::OwnedHandle child(process.hProcess);
  DWORD status = 0;
  if (WaitForSingleObject(child.get(), INFINITE) != WAIT_OBJECT_0 ||
      GetExitCodeProcess(child.get(), &status) == FALSE || status >= 0xC0000000UL)
    return std::nullopt;
  return status;
}

bool inside_folder(const fs::path &file, const fs::path &folder) {
  for (auto parent = file.parent_path(); !parent.empty(); parent = parent.parent_path()) {
    std::error_code error;
    if (fs::equivalent(parent, folder, error)) return true;
    if (parent == parent.parent_path()) break;
  }
  return false;
}

} // namespace layerc::launcher::win32
