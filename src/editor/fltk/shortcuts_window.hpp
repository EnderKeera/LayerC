#pragma once

#include "editor_appearance.hpp"

#include <array>

class Fl_Window;

namespace layerc::editor {

inline constexpr std::array shortcuts_painted_text{
    PaintedText{FixedInk::secondary, PaintedGround::beneath, PaintedPurpose::shortcut_separator,
                false},
    PaintedText{FixedInk::subtext, PaintedGround::beneath, PaintedPurpose::shortcut_hint, false},
};

// Read-only shortcut reference derived from the running editor's commands.
void show_shortcuts_dialog(Fl_Window &owner);

} // namespace layerc::editor
