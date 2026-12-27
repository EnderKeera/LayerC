#pragma once

#include <optional>

class Fl_Widget;

#include "editor_geometry.hpp"

namespace layerc::editor {

// FLTK logical geometry clipped by parent scroll viewports and windows.
[[nodiscard]] std::optional<EditorBounds> visible_bounds(const Fl_Widget &widget);
[[nodiscard]] std::optional<EditorBounds> visible_bounds(const Fl_Widget &widget,
                                                         EditorBounds bounds);

} // namespace layerc::editor
