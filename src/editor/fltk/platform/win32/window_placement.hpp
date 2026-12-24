#pragma once

#include <windows.h>

namespace layerc::editor {

// The main window's place and maximized state between runs, in the settings
// value earlier LayerE releases also use.
void save_window_placement(HWND window);

// False, leaving the window alone, when nothing usable is stored or the place
// is on no current monitor. A window started minimized stays minimized and
// restores to the stored state.
[[nodiscard]] bool restore_window_placement(HWND window);

} // namespace layerc::editor
