#pragma once

#include "layerc/platform/win32_handle.hpp"

#include <chrono>
#include <string>

#include <windows.h>

namespace layerc::platform {

inline constexpr char editor_fltk_window_class[] = "LayerC.LayerE.FLTK";

[[nodiscard]] std::wstring editor_single_instance_name();

using EditorImageMatch = bool (*)(DWORD, const wchar_t *);
[[nodiscard]] HWND raise_existing_editor(EditorImageMatch matches_image);
// False when no editor window beside this program was found: it may still be
// starting, or belong to a LayerC copy in another folder.
bool raise_existing_editor();

enum class RunningEditor { raised, ended, not_found };
// For a start that found `guard` taken. The owner may not have shown its window
// yet, or may be closing: raises its window, or takes the guard when it ends.
[[nodiscard]] RunningEditor join_running_editor(SingleInstanceGuard &guard,
                                                EditorImageMatch matches_image,
                                                std::chrono::milliseconds patience);
[[nodiscard]] RunningEditor join_running_editor(SingleInstanceGuard &guard);

} // namespace layerc::platform
