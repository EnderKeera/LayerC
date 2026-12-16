#pragma once

// Painting the editor in an appearance, and the text/surface pairs that
// painting produces. Internal to the FLTK editor; appearance_window.cpp owns
// the dialog and the public entry points.

#include "editor_appearance.hpp"

#include <algorithm>
#include <vector>

class Fl_Widget;
class Fl_Window;

namespace layerc::editor {

struct PairScope {
  const Fl_Widget *sidebar{};
  const Fl_Widget *preview{};
  bool preset{};
  std::vector<PaintedTextPair> pairs;
  void add(const PaintedTextPair &pair) {
    if (std::find(pairs.begin(), pairs.end(), pair) == pairs.end()) pairs.push_back(pair);
  }
  void add(const EditorRole text, const TextInk ink, const PaintedSurface ground) {
    add({text, ink, ground});
  }
  void add(const PaintedText &text, const PaintedSurface ground) {
    add({ground.role, TextInk::role_text, ground, text.ink, text.purpose, false});
    if (text.dimmed_variant)
      add({ground.role, TextInk::role_text, ground, text.ink, text.purpose, true});
  }
};

// `ground` is the painted surface this widget sits on.
void collect_pairs(Fl_Widget &widget, PairScope &scope, PaintedSurface ground);

// What the System theme measures each role against.
[[nodiscard]] SystemRoleColors system_role_set();

[[nodiscard]] bool appearance_document_window(const Fl_Window &window);

// Install the appearance's global palette and tooltip style.
void set_appearance_palette(const EditorAppearance &appearance);

// Repaint one window's widget tree in the appearance.
void paint_appearance_window(const EditorAppearance &appearance, Fl_Window &root,
                             const Fl_Widget *sidebar, const Fl_Widget *preview);

} // namespace layerc::editor
