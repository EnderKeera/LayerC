#pragma once

#include "install.hpp"

#include "layerc/platform/win32_handle.hpp"

#include <windows.h>

#include <filesystem>
#include <string>
#include <utility>

namespace layerc::test {

// Every registry write goes to a per-process key under HKCU\Software that is
// deleted afterwards; the real Uninstall and Run keys are never touched.
inline launcher::win32::RegistryKeys registry_keys(const std::wstring &base) {
  return {base + L"\\Uninstall\\LayerC", base + L"\\Run", L"LayerC", base + L"\\Settings"};
}

struct TestKeys {
  std::wstring base = L"Software\\LayerC.LauncherTests\\" + std::to_wstring(GetCurrentProcessId());
  launcher::win32::RegistryKeys keys = registry_keys(base);
  TestKeys() = default;
  ~TestKeys() { RegDeleteTreeW(HKEY_CURRENT_USER, base.c_str()); }
  TestKeys(const TestKeys &) = delete;
  TestKeys &operator=(const TestKeys &) = delete;
};

inline platform::OwnedHandle open_for_reading(const std::filesystem::path &path,
                                              const DWORD share) {
  return platform::OwnedHandle(CreateFileW(path.c_str(), GENERIC_READ, share, nullptr,
                                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
}

} // namespace layerc::test
