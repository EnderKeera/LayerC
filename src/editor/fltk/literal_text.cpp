#include "literal_text.hpp"

#include "accessible_widgets.hpp"

#include "layerc/core/json.hpp"

#include <FL/Fl_Widget.H>

#include <algorithm>
#include <ranges>

namespace layerc::editor {

std::string review_text(const std::string &value) {
  // Do not let a line break or an embedded NUL change the visible destination.
  if (std::ranges::any_of(value, [](unsigned char ch) { return ch < 32; })) {
    std::string quoted;
    core::json::append_quoted(quoted, value);
    return quoted;
  }
  return value;
}

void literal_label(Fl_Widget &widget, const std::string &text) {
  // FLTK's normal labels interpret @ as symbol syntax. The accessible name
  // is the same literal text, not that syntax or a profile-supplied mnemonic.
  std::string label;
  for (const char ch : text) {
    if (ch == '@') label += '@';
    label += ch;
  }
  widget.shortcut_label(0);
  widget.copy_label(label.c_str());
  accessibility::set_accessible_name(widget, text);
}

} // namespace layerc::editor
