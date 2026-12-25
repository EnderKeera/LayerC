#pragma once

#include "kit/text_scale.hpp"

namespace layerc::editor {

void restore_windows_screen_text_scale(int screen);
void load_startup_text_scale();
void set_editor_capture_exclusion(bool enabled);

using WindowsTextScaleShortcuts = kit::TextScaleShortcuts;

} // namespace layerc::editor
