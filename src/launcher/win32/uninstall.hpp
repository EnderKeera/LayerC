#pragma once

#include "install.hpp"

#include "layerc/platform/win32_handle.hpp"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace layerc::launcher::win32 {

// Uninstalling happens in two parts. The shortcut, autostart and, on request,
// profiles and settings go first; only if all of them are gone is the program
// removed. Until then the Apps & Features entry and the program stay, so the
// user can run the uninstall again.

// link_removed: the item was a link; what it points to is kept.
enum class StepOutcome { done, already_absent, link_removed, failed };

struct UninstallStep {
  std::wstring what; // shown to the user when something is left
  StepOutcome outcome{StepOutcome::failed};
};

// Files can stay in use for a moment (a scanner, a process that is exiting).
struct RetryPolicy {
  int attempts{20};
  DWORD delay_ms{500};
  std::function<void()> waiting{}; // test seam, called before each wait
};

// Removes the shortcut and autostart, and with `purge` the data folder and the
// settings key. Each step runs even if an earlier one failed and counts as
// done only when the item is really gone. Without `purge` neither is touched.
[[nodiscard]] std::vector<UninstallStep>
remove_user_entries(const RegistryKeys &keys, const InstallPaths &paths, bool purge,
                    const RetryPolicy &retry = {3, 200, {}});

// The steps with `outcome`, one per line; empty when there are none.
[[nodiscard]] std::wstring items_with(const std::vector<UninstallStep> &steps,
                                      StepOutcome outcome);

struct ProgramRemoval {
  bool owner_confirmed{true}; // false: the uninstalling launcher may still run
  StepOutcome detached{StepOutcome::failed};
  StepOutcome entry{StepOutcome::failed};
  StepOutcome files{StepOutcome::failed};
  std::filesystem::path leftover; // the renamed folder when `files` failed

  [[nodiscard]] bool complete() const noexcept {
    return owner_confirmed && detached != StepOutcome::failed &&
           entry != StepOutcome::failed && files != StepOutcome::failed;
  }
};

// Removes the program while `instance`, the launcher's single-instance mutex,
// keeps other launchers out: renames the install folder to a unique sibling,
// removes the uninstall entry, closes `instance`, and only then deletes the
// renamed folder. An installation that starts afterwards is never touched. If
// the folder cannot be renamed, nothing is removed.
[[nodiscard]] ProgramRemoval remove_program(platform::OwnedHandle instance,
                                            const RegistryKeys &keys,
                                            const InstallPaths &paths,
                                            const RetryPolicy &retry = {});

// What is left after an incomplete removal and what the user can do.
[[nodiscard]] std::wstring describe(const ProgramRemoval &removal, const InstallPaths &paths);

// Deletes folders that an earlier remove_program renamed but could not delete.
// Only real directories whose name it could have chosen are considered.
void reap_detached_roots(const std::filesystem::path &root);

// A launcher inside the install folder cannot delete itself. It starts a copy
// from a new folder below `temp_root`, which inherits this process and
// `instance` as handles, so the single-instance name has no gap and a reused
// process id cannot matter. The folder is removed again if the copy fails to
// start.
[[nodiscard]] bool start_uninstall_helper(const std::filesystem::path &self,
                                          const std::filesystem::path &temp_root,
                                          HANDLE instance);

// The helper's command line: this option, then the two inherited handles.
inline constexpr std::wstring_view finish_uninstall_option = L"--finish-uninstall";
[[nodiscard]] platform::OwnedHandle parse_inherited_handle(const std::wstring &text);

// Runs in the helper: waits for `parent` to exit, then removes the program.
// Without proof that it exited, nothing is removed.
[[nodiscard]] ProgramRemoval finish_uninstall(platform::OwnedHandle parent,
                                              platform::OwnedHandle instance,
                                              const RegistryKeys &keys,
                                              const InstallPaths &paths,
                                              DWORD parent_timeout_ms = 30'000,
                                              const RetryPolicy &retry = {});

// Has cmd.exe delete the helper's own `folder` once the helper has exited.
// Refuses any folder that start_uninstall_helper could not have created below
// `temp_root`.
[[nodiscard]] bool retire_helper_folder(const std::filesystem::path &folder,
                                        const std::filesystem::path &temp_root);

} // namespace layerc::launcher::win32
