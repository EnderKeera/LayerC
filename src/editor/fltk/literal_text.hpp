#pragma once

#include <string>

class Fl_Widget;

namespace layerc::editor {

// Profile-supplied text may contain control characters. Quote the whole
// value when it does, so a line break or embedded NUL cannot change what
// the reader sees.
[[nodiscard]] std::string review_text(const std::string &value);

// Sets a literal widget label: FLTK reads '@' as symbol syntax (doubled
// here to draw one '@') and '&' would claim an access key, so the widget's
// shortcut is cleared. The accessible name is the literal text.
void literal_label(Fl_Widget &widget, const std::string &text);

} // namespace layerc::editor
