#include "platform/product_text.hpp"
#include "platform/services.hpp"

#include "layerc/core/utf8.hpp"
#include "layerc/platform/profile_store.hpp"

#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <cstring>
#include <iterator>

namespace layerc::editor {

std::uint32_t current_process_id() noexcept {
  return static_cast<std::uint32_t>(GetCurrentProcessId());
}

std::string keyboard_key_name(const std::uint16_t scan_code) {
  const LONG key_data = static_cast<LONG>((scan_code & 0x00FFU) << 16U) |
                        ((scan_code & 0xE000U) != 0 ? (1L << 24) : 0L);
  wchar_t name[128]{};
  const int length = GetKeyNameTextW(key_data, name, static_cast<int>(std::size(name)));
  if (length <= 0) return {};
  return core::try_wide_to_utf8(std::wstring(name, static_cast<std::size_t>(length)))
      .value_or(std::string{});
}

std::string file_chooser_start_directory() {
  PWSTR native_path{};
  if (FAILED(SHGetKnownFolderPath(FOLDERID_Profile, KF_FLAG_DEFAULT, nullptr,
                                 &native_path))) {
    return {};
  }
  const std::wstring path(native_path);
  CoTaskMemFree(native_path);
  const auto utf8 = core::try_wide_to_utf8(path);
  return utf8.value_or(std::string{});
}

std::string profile_directory_unavailable_reason() {
  return "The Windows profile directory is unavailable.";
}

std::string_view folder_opener_name() noexcept { return "Explorer"; }

std::string_view editor_product_line() noexcept { return "Windows editor"; }

std::string editor_system_details() {
  // GetVersionEx reports the version the manifest claims, not the real one.
  using RtlGetVersion = LONG(WINAPI *)(OSVERSIONINFOEXW *);
  const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  const FARPROC procedure = ntdll ? GetProcAddress(ntdll, "RtlGetVersion") : nullptr;
  if (procedure == nullptr) return {};
  RtlGetVersion get_version{};
  static_assert(sizeof(get_version) == sizeof(procedure));
  std::memcpy(&get_version, &procedure, sizeof(get_version));
  OSVERSIONINFOEXW version{};
  version.dwOSVersionInfoSize = sizeof(version);
  if (get_version(&version) != 0) return {};
  return "Windows " + std::to_string(version.dwMajorVersion) + "." +
         std::to_string(version.dwMinorVersion) + " build " +
         std::to_string(version.dwBuildNumber);
}

const char *editor_options_text() noexcept { return nullptr; }

const char *visual_tab_note() noexcept {
  return "Calibrate a matching target in Visual trigger calibrates visual recognition. Game Bar companion data are preserved.";
}

const char *placement_drag_note() noexcept {
  return "drag bars in the preview. Save to apply the placement.";
}

} // namespace layerc::editor
