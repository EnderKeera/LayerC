#pragma once

#include "layerc/platform/editor_instance.hpp"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include <windows.h>

class Fl_Window;

namespace layerc::editor {

// Centres a shown window at main_opening_size, or at the work area if smaller.
void fit_initial_window(Fl_Window &window);

[[nodiscard]] std::optional<std::string>
recover_startup_profiles(const std::filesystem::path &directory);

using JoinRunningEditor = std::function<platform::RunningEditor(platform::SingleInstanceGuard &)>;
using StartupAlert = std::function<void(const char *)>;
// The exit code when this start must end because of the single-instance guard,
// or nothing when the editor may start and holds the guard.
[[nodiscard]] std::optional<int> single_instance_exit(platform::SingleInstanceGuard &guard, bool smoke,
                                                      const JoinRunningEditor &join,
                                                      const StartupAlert &alert);

[[nodiscard]] int run_windows_editor(HINSTANCE instance,
                                     std::wstring_view command_line);

} // namespace layerc::editor
