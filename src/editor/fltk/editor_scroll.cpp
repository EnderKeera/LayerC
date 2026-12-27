#include "editor_scroll.hpp"

#include <FL/Fl.H>
#include <algorithm>

namespace layerc::editor {

EditorScroll::EditorScroll(int x, int y, int width, int height, const char *label)
    : Fl_Scroll(x, y, width, height, label),
      metrics_changed_(kit::subscribe_metrics_changed([this] { redraw(); })) {
  Fl::add_check(follow_focus, this);
}

EditorScroll::~EditorScroll() {
  Fl::remove_check(follow_focus, this);
  kit::unsubscribe_metrics_changed(metrics_changed_);
}

EditorBounds EditorScroll::viewport() const {
  EditorBounds bounds;
  bbox(bounds.x, bounds.y, bounds.width, bounds.height);
  return bounds;
}

int EditorScroll::handle(const int event) {
  scrollbar_chrome_.observe(event, *this, scrollbar, hscrollbar);
  return Fl_Scroll::handle(event);
}

void EditorScroll::draw() {
  Fl_Scroll::draw();
  scrollbar_chrome_.paint(scrollbar, hscrollbar);
}

void EditorScroll::follow_focus(void *data) {
  auto &self = *static_cast<EditorScroll *>(data);
  auto *focus = Fl::focus();
  if (self.focus_ && self.focus_->widget() == focus) return;
  self.focus_ = focus ? std::make_unique<Fl_Widget_Tracker>(focus) : nullptr;
  if (focus && self.contains(focus) && focus != &self && focus != &self.scrollbar &&
      focus != &self.hscrollbar)
    self.reveal(*focus);
}

void EditorScroll::reveal(Fl_Widget &widget) {
  if (!widget.visible_r() || !contains(&widget)) return;
  const auto view = viewport();
  const auto shift = [](int position, int size, int start, int available) {
    if (position < start || size > available) return position - start;
    return std::max(0, position + size - start - available);
  };
  scroll_to(xposition() + shift(widget.x(), widget.w(), view.x, view.width),
            yposition() + shift(widget.y(), widget.h(), view.y, view.height));
}

} // namespace layerc::editor
