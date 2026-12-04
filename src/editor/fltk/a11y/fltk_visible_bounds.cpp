#include "fltk_visible_bounds.hpp"

#include <FL/Fl_Scroll.H>
#include <FL/Fl_Window.H>
#include <algorithm>

namespace layerc::editor {
namespace {

EditorBounds intersect(EditorBounds a, const EditorBounds &b) {
  const int right = std::min(a.x + a.width, b.x + b.width);
  const int bottom = std::min(a.y + a.height, b.y + b.height);
  a.x = std::max(a.x, b.x);
  a.y = std::max(a.y, b.y);
  a.width = std::max(0, right - a.x);
  a.height = std::max(0, bottom - a.y);
  return a;
}

struct ScrollViewport : Fl_Scroll {
  static EditorBounds bounds(const Fl_Scroll &scroll) {
    // Use FLTK's calculated viewport, even before the first draw; no downcast
    // or dependency here on the frontend's styled scroll host.
    constexpr auto viewport = &ScrollViewport::bbox;
    EditorBounds box;
    (scroll.*viewport)(box.x, box.y, box.width, box.height);
    return box;
  }
};

} // namespace

std::optional<EditorBounds> visible_bounds(const Fl_Widget &widget, EditorBounds bounds) {
  if (!widget.visible_r()) return std::nullopt;
  const Fl_Widget *child = &widget;
  for (auto *parent = widget.parent(); parent; child = parent, parent = parent->parent()) {
    if (const auto *scroll = dynamic_cast<const Fl_Scroll *>(parent);
        scroll && child != &scroll->scrollbar && child != &scroll->hscrollbar)
      bounds = intersect(bounds, ScrollViewport::bounds(*scroll));
    if (const auto *window = dynamic_cast<const Fl_Window *>(parent))
      bounds = intersect(bounds, {0, 0, window->w(), window->h()});
  }
  if (bounds.width <= 0 || bounds.height <= 0) return std::nullopt;
  return bounds;
}

std::optional<EditorBounds> visible_bounds(const Fl_Widget &widget) {
  return visible_bounds(widget, {widget.x(), widget.y(), widget.w(), widget.h()});
}

} // namespace layerc::editor
