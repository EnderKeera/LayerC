#include "uninstall.hpp"

#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <optional>
#include <system_error>
#include <utility>

namespace layerc::launcher::win32 {
namespace {

namespace fs = std::filesystem;

constexpr std::wstring_view detached_marker = L".removed-";
constexpr std::wstring_view helper_prefix = L"layerc-uninstall-";
constexpr std::size_t unique_length = 16;
constexpr wchar_t cleanup_variable[] = L"LAYERC_UNINSTALL_FOLDER";

[[nodiscard]] bool missing(const LSTATUS status) {
  return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}

[[nodiscard]] bool path_absent(const fs::path &path) {
  return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES &&
         missing(static_cast<LSTATUS>(GetLastError()));
}

[[nodiscard]] bool real_directory(const fs::path &path) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

// Deletes a file or folder; of a junction only the link, never its target.
[[nodiscard]] bool remove_tree(const fs::path &path) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES) {
    std::error_code ignored;
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) fs::remove_all(path, ignored);
    else if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) RemoveDirectoryW(path.c_str());
    else DeleteFileW(path.c_str());
  }
  return path_absent(path);
}

template <typename Action>
[[nodiscard]] bool with_retry(const RetryPolicy &retry, const Action &action) {
  for (int attempt = 1;; ++attempt) {
    if (action()) return true;
    if (attempt >= retry.attempts) return false;
    if (retry.waiting) retry.waiting();
    Sleep(retry.delay_ms);
  }
}

[[nodiscard]] StepOutcome remove_path(const fs::path &path, const RetryPolicy &retry) {
  if (path_absent(path)) return StepOutcome::already_absent;
  const DWORD attributes = GetFileAttributesW(path.c_str());
  const bool link = attributes != INVALID_FILE_ATTRIBUTES &&
                    (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
  if (!with_retry(retry, [&] { return remove_tree(path); })) return StepOutcome::failed;
  return link ? StepOutcome::link_removed : StepOutcome::done;
}

[[nodiscard]] StepOutcome remove_registry_tree(const std::wstring &path) {
  const auto gone = [&] {
    HKEY key = nullptr;
    const auto status = RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_READ, &key);
    if (status == ERROR_SUCCESS) RegCloseKey(key);
    return missing(status);
  };
  if (gone()) return StepOutcome::already_absent;
  (void)RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
  return gone() ? StepOutcome::done : StepOutcome::failed;
}

[[nodiscard]] StepOutcome remove_registry_value(const std::wstring &path,
                                                const std::wstring &value) {
  const auto gone = [&] {
    return missing(RegGetValueW(HKEY_CURRENT_USER, path.c_str(), value.c_str(), RRF_RT_ANY,
                                nullptr, nullptr, nullptr));
  };
  if (gone()) return StepOutcome::already_absent;
  (void)RegDeleteKeyValueW(HKEY_CURRENT_USER, path.c_str(), value.c_str());
  return gone() ? StepOutcome::done : StepOutcome::failed;
}

// 16 lowercase hex digits; empty when the system has no random numbers.
[[nodiscard]] std::wstring unique_name() {
  std::array<UCHAR, unique_length / 2> bytes{};
  if (!BCRYPT_SUCCESS(BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
                                      BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
    return {};
  constexpr std::wstring_view digits = L"0123456789abcdef";
  std::wstring name;
  for (const UCHAR byte : bytes) {
    name.push_back(digits[byte >> 4U]);
    name.push_back(digits[byte & 0x0FU]);
  }
  return name;
}

[[nodiscard]] bool unique_name_after(const std::wstring_view name,
                                     const std::wstring_view prefix) {
  return name.size() == prefix.size() + unique_length && name.starts_with(prefix) &&
         name.find_first_not_of(L"0123456789abcdef", prefix.size()) == std::wstring_view::npos;
}

[[nodiscard]] StepOutcome detach_root(const fs::path &root, const RetryPolicy &retry,
                                      fs::path &detached) {
  if (path_absent(root)) return StepOutcome::already_absent;
  const auto unique = unique_name();
  if (unique.empty()) return StepOutcome::failed;
  auto target = root;
  target += detached_marker;
  target += unique;
  if (!with_retry(retry, [&] {
        return MoveFileExW(root.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;
      }))
    return StepOutcome::failed;
  detached = std::move(target);
  return StepOutcome::done;
}

[[nodiscard]] fs::path system_folder() {
  std::array<wchar_t, MAX_PATH + 1> buffer{};
  const UINT length = GetSystemDirectoryW(buffer.data(), static_cast<UINT>(buffer.size()));
  if (length == 0 || length >= buffer.size()) return {};
  return fs::path(std::wstring_view(buffer.data(), length));
}

[[nodiscard]] std::wstring handle_text(const HANDLE handle) {
  return std::to_wstring(reinterpret_cast<std::uintptr_t>(handle));
}

[[nodiscard]] platform::OwnedHandle inheritable_copy(const HANDLE source, const DWORD access,
                                                     const DWORD options) {
  HANDLE copy = nullptr;
  if (DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), &copy, access, TRUE,
                      options) == FALSE)
    return {};
  return platform::OwnedHandle(copy);
}

// Starts `image` in the system folder, so it does not keep its own or the
// install folder in use. It inherits exactly `handles`.
[[nodiscard]] bool start_detached(const fs::path &image, std::wstring command,
                                  std::vector<HANDLE> handles, const DWORD flags) {
  const auto folder = system_folder();
  if (folder.empty()) return false;
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  std::vector<std::byte> storage;
  if (!handles.empty()) {
    SIZE_T size = 0;
    (void)InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (size == 0) return false;
    storage.resize(size);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size) == FALSE)
      return false;
    if (UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                  handles.data(), handles.size() * sizeof(HANDLE), nullptr,
                                  nullptr) == FALSE) {
      DeleteProcThreadAttributeList(startup.lpAttributeList);
      return false;
    }
  }
  PROCESS_INFORMATION process{};
  // Without this mode a program that cannot start opens a dialog and waits. The
  // new process gets the default mode, not this one.
  const UINT mode = SetErrorMode(SEM_FAILCRITICALERRORS);
  const bool started =
      CreateProcessW(image.c_str(), command.data(), nullptr, nullptr, !handles.empty(),
                     flags | EXTENDED_STARTUPINFO_PRESENT | CREATE_DEFAULT_ERROR_MODE, nullptr,
                     folder.c_str(), &startup.StartupInfo, &process) != FALSE;
  SetErrorMode(mode);
  if (startup.lpAttributeList != nullptr) DeleteProcThreadAttributeList(startup.lpAttributeList);
  if (!started) return false;
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return true;
}

} // namespace

std::vector<UninstallStep> remove_user_entries(const RegistryKeys &keys,
                                               const InstallPaths &paths, const bool purge,
                                               const RetryPolicy &retry) {
  std::vector<UninstallStep> steps;
  steps.push_back({L"Start menu shortcut: " + paths.shortcut.wstring(),
                   remove_path(paths.shortcut, retry)});
  steps.push_back({L"Automatic start with Windows",
                   remove_registry_value(keys.run, keys.run_value)});
  if (purge) {
    steps.push_back({L"Profiles and data: " + paths.data_root.wstring(),
                     remove_path(paths.data_root, retry)});
    steps.push_back({L"Settings: HKEY_CURRENT_USER\\" + keys.settings,
                     remove_registry_tree(keys.settings)});
  }
  return steps;
}

std::wstring items_with(const std::vector<UninstallStep> &steps, const StepOutcome outcome) {
  std::wstring text;
  for (const auto &step : steps) {
    if (step.outcome != outcome) continue;
    if (!text.empty()) text += L"\n";
    text += step.what;
  }
  return text;
}

ProgramRemoval remove_program(platform::OwnedHandle instance, const RegistryKeys &keys,
                              const InstallPaths &paths, const RetryPolicy &retry) {
  ProgramRemoval result;
  fs::path detached;
  result.detached = detach_root(paths.root, retry, detached);
  if (result.detached == StepOutcome::failed) return result;
  result.entry = remove_registry_tree(keys.uninstall);
  // From here on a new installation may use the install folder again.
  if (instance.valid()) (void)ReleaseMutex(instance.get());
  instance.reset();
  result.files =
      detached.empty() ? StepOutcome::already_absent : remove_path(detached, retry);
  if (result.files == StepOutcome::failed) result.leftover = std::move(detached);
  return result;
}

std::wstring describe(const ProgramRemoval &removal, const InstallPaths &paths) {
  if (!removal.owner_confirmed)
    return L"The program files were not removed, because the uninstaller could not take over "
           L"from the launcher.\n\nUninstall LayerC again from Windows Settings.";
  if (removal.detached == StepOutcome::failed)
    return L"The program files were not removed, because they are in use:\n" +
           paths.root.wstring() +
           L"\n\nClose LayerC's windows and uninstall it again from Windows Settings.";
  std::wstring text;
  if (removal.entry == StepOutcome::failed)
    text = L"LayerC was removed, but its entry in the list of installed apps could not be.";
  if (removal.files == StepOutcome::failed) {
    if (!text.empty()) text += L"\n\n";
    text += L"LayerC was removed, but some of its files are still in use. "
            L"You can delete this folder later:\n" +
            removal.leftover.wstring();
  }
  return text;
}

void reap_detached_roots(const fs::path &root) {
  auto prefix = root.filename().wstring();
  prefix += detached_marker;
  std::vector<fs::path> stale;
  std::error_code error;
  for (fs::directory_iterator it(root.parent_path(), error), end; !error && it != end;
       it.increment(error))
    if (unique_name_after(it->path().filename().wstring(), prefix) &&
        real_directory(it->path()))
      stale.push_back(it->path());
  for (const auto &folder : stale) (void)remove_tree(folder);
}

bool start_uninstall_helper(const fs::path &self, const fs::path &temp_root,
                            const HANDLE instance) {
  const auto unique = unique_name();
  if (unique.empty()) return false;
  // The copy loads the runtime files beside it, so it gets a new folder of its
  // own instead of loading a library some other program left in %TEMP%.
  auto folder = temp_root / helper_prefix;
  folder += unique;
  std::error_code error;
  if (!fs::create_directory(folder, error)) return false;
  const auto helper = folder / L"layerc.exe";
  const auto mutex = inheritable_copy(instance, 0, DUPLICATE_SAME_ACCESS);
  const auto parent = inheritable_copy(GetCurrentProcess(),
                                       SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, 0);
  if (mutex.valid() && parent.valid() &&
      copy_launcher(self, helper).outcome == LauncherCopy::copied) {
    auto command = quoted(helper) + L" ";
    command.append(finish_uninstall_option);
    command += L" " + handle_text(parent.get()) + L" " + handle_text(mutex.get());
    if (start_detached(helper, std::move(command), {parent.get(), mutex.get()}, 0)) return true;
  }
  (void)remove_tree(folder);
  return false;
}

platform::OwnedHandle parse_inherited_handle(const std::wstring &text) {
  if (text.empty() || text.find_first_not_of(L"0123456789") != std::wstring::npos) return {};
  return platform::OwnedHandle(reinterpret_cast<HANDLE>(
      static_cast<std::uintptr_t>(std::wcstoull(text.c_str(), nullptr, 10))));
}

ProgramRemoval finish_uninstall(platform::OwnedHandle parent, platform::OwnedHandle instance,
                                const RegistryKeys &keys, const InstallPaths &paths,
                                const DWORD parent_timeout_ms, const RetryPolicy &retry) {
  const auto owns = [](const DWORD wait) {
    return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
  };
  // The mutex is free or abandoned once its owner is gone.
  if (!parent.valid() || !instance.valid() || GetProcessId(parent.get()) == 0 ||
      WaitForSingleObject(parent.get(), parent_timeout_ms) != WAIT_OBJECT_0 ||
      !owns(WaitForSingleObject(instance.get(), parent_timeout_ms))) {
    ProgramRemoval refused;
    refused.owner_confirmed = false;
    return refused;
  }
  return remove_program(std::move(instance), keys, paths, retry);
}

bool retire_helper_folder(const fs::path &folder, const fs::path &temp_root) {
  std::error_code error;
  const auto system = system_folder();
  if (system.empty() || !unique_name_after(folder.filename().wstring(), helper_prefix) ||
      !real_directory(folder) || !fs::equivalent(folder.parent_path(), temp_root, error))
    return false;
  // The path travels in a variable that cmd expands after parsing (/v:on), so
  // no character in it can be read as a command. Half a minute of attempts is
  // far more than this process needs to exit.
  const auto shell = system / L"cmd.exe";
  const auto pause = quoted(system / L"timeout.exe") + L" /t 1 /nobreak >nul";
  const std::wstring variable = std::wstring(L"\"!") + cleanup_variable + L"!\"";
  const auto command = quoted(shell) + L" /d /v:on /s /c \"for /l %i in (1,1,30) do @(rmdir /s /q " +
                       variable + L" 2>nul & if not exist " + variable + L" (exit 0) else (" +
                       pause + L"))\"";
  if (SetEnvironmentVariableW(cleanup_variable, folder.c_str()) == FALSE) return false;
  const bool started = start_detached(shell, command, {}, CREATE_NO_WINDOW);
  SetEnvironmentVariableW(cleanup_variable, nullptr);
  return started;
}

} // namespace layerc::launcher::win32
