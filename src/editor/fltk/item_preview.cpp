#include "item_preview.hpp"

#include "accessible_widgets.hpp"
#include "overlay_preview_draw.hpp"

#include <FL/fl_draw.H>

#include <algorithm>
#include <utility>

namespace layerc::editor {

ItemPreview::ItemPreview(int x, int y, int width, int height)
    : Fl_Widget(x, y, width, height, "Overlay item preview") {
  // One image for screen readers, the same canvas role the main-window
  // preview uses; the accessible description names the item and its state.
  accessibility::set_accessible_role(*this, a11y::Role::canvas);
}

void ItemPreview::set_paint(OverlayPreviewPaint paint, int geometry_width,
                            int geometry_height, double anchor_x,
                            double anchor_y) {
  paint_ = std::move(paint);
  geometry_width_ = geometry_width;
  geometry_height_ = geometry_height;
  anchor_x_ = anchor_x;
  anchor_y_ = anchor_y;
  redraw();
}

void ItemPreview::draw() {
  fl_push_clip(x(), y(), w(), h());
  // The Dark preview backdrop stands in for a game (slice B2 adds the
  // Backdrop choice); the item paints through the one shared drawing.
  draw_preview_backdrop(PreviewBackdropKind::dark, x(), y(), w(), h());
  const int left =
      x() + static_cast<int>(anchor_x_ * std::max(w() - geometry_width_, 0));
  const int top =
      y() + static_cast<int>(anchor_y_ * std::max(h() - geometry_height_, 0));
  draw_overlay_paint(paint_, left, top, 1.0);
  fl_pop_clip();
}

} // namespace layerc::editor
