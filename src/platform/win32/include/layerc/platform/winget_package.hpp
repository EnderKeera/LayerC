#pragma once

// Header-only, so layerc.exe can use it without linking the platform layer.

#include <cstddef>
#include <filesystem>
#include <system_error>
#include <vector>

#include <windows.h>

namespace layerc::platform {

// Whether `program` lies in a package folder of winget, which then owns its
// updates and removal: <root>\WinGet\Packages\<package>\..., the per-user and
// the all-users default. Links are followed first. A package root the user
// moved elsewhere in winget's settings is not recognized.
[[nodiscard]] inline bool managed_by_winget(const std::filesystem::path &program) {
  std::error_code error;
  const auto resolved = std::filesystem::canonical(program, error);
  const auto folder = (error ? program : resolved).parent_path();
  const std::vector<std::filesystem::path> parts(folder.begin(), folder.end());
  const auto named = [](const std::filesystem::path &part, const wchar_t *name) {
    return CompareStringOrdinal(part.c_str(), -1, name, -1, TRUE) == CSTR_EQUAL;
  };
  // The package's own folder must follow, so index + 2 has to exist.
  for (std::size_t index = 0; index + 2 < parts.size(); ++index)
    if (named(parts[index], L"WinGet") && named(parts[index + 1], L"Packages")) return true;
  return false;
}

} // namespace layerc::platform
