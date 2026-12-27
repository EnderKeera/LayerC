#pragma once

#include "install.hpp"

#include "layerc/launcher/update_engine.hpp"

#include <windows.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace layerc::launcher::win32 {

// The installed layerc.exe is never replaced. It starts the launcher of the
// active build instead, so one activation record switches the launcher, its
// runtime files and the programs together.

// True for a layerc.exe that carries the delegation marker resource. Launchers
// without it hand a launch back to the installed copy, which would loop.
[[nodiscard]] bool supports_delegation(const std::filesystem::path &launcher);

// The launcher of the active build when `self` is the installed copy and should
// hand its launch over; nullopt when `self` must do the work: it runs from
// elsewhere, both are the same program, or the build has no usable launcher.
[[nodiscard]] std::optional<std::filesystem::path>
delegation_target(const std::filesystem::path &self, const InstallLayout &layout,
                  const InstallPaths &paths);

// Runs `launcher` with the command line `tail` unchanged and returns its exit
// code. nullopt when it could not start or ended with an error NTSTATUS (a
// missing library, a crash), so the caller can still repair the install.
[[nodiscard]] std::optional<DWORD> run_delegated(const std::filesystem::path &launcher,
                                                 std::wstring_view tail);

// Whether `file` lies in `folder` or below it, by file identity.
[[nodiscard]] bool inside_folder(const std::filesystem::path &file,
                                 const std::filesystem::path &folder);

} // namespace layerc::launcher::win32
