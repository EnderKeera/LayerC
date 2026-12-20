#include "item_preview.hpp"

#include "accessible_widgets.hpp"
#include "overlay_preview_draw.hpp"

#include <FL/fl_draw.H>

#include <algorithm>
#include <utility>

namespace layerc::editor {

ItemPreview::ItemPreview(int x, int y, int width, int height)
    : Fl_Widget(x, y, width, height, "Overlay item preview") {
  // A noninteractive image for screen readers (UIA Image, AT-SPI image),
  // unlike the draggable main-window canvas; the accessible description
  // names the item and its state.
  accessibility::set_accessible_role(*this, a11y::Role::image);
}

void ItemPreview::set_paint(OverlayPreviewPaint paint, int geometry_width,
                            int geometry_height, double anchor_x,
                            double anchor_y,
                            std::optional<core::PanelRect> focus) {
  paint_ = std::move(paint);
  geometry_width_ = geometry_width;
  geometry_height_ = geometry_height;
  anchor_x_ = anchor_x;
  anchor_y_ = anchor_y;
  focus_ = focus;
  redraw();
}

namespace {
// The panel's offset along one axis. A panel that fits sits at its anchor.
// A larger one centres the focus span in the well, clamped so the panel
// still covers the well (no empty band past either edge).
[[nodiscard]] int axis_offset(const int well, const int extent,
                              const double anchor, const int focus_begin,
                              const int focus_end, const bool has_focus) {
  const int spare = well - extent;
  if (spare >= 0) return static_cast<int>(anchor * spare);
  if (!has_focus) return 0;
  const int centred = well / 2 - (focus_begin + focus_end) / 2;
  return std::clamp(centred, spare, 0);
}
} // namespace

std::pair<int, int> preview_offset(int width, int height, int panel_width,
                                   int panel_height, double anchor_x, double anchor_y,
                                   std::optional<core::PanelRect> focus) {
  const auto rect = focus.value_or(core::PanelRect{});
  return {axis_offset(width, panel_width, anchor_x, rect.left, rect.right, focus.has_value()),
          axis_offset(height, panel_height, anchor_y, rect.top, rect.bottom, focus.has_value())};
}

std::pair<int, int> ItemPreview::paint_origin() const {
  const auto [dx, dy] = preview_offset(w(), h(), geometry_width_, geometry_height_,
                                       anchor_x_, anchor_y_, focus_);
  return {x() + dx, y() + dy};
}

void ItemPreview::draw() {
  fl_push_clip(x(), y(), w(), h());
  // The chosen preview backdrop stands in for a game; the item paints
  // through the one shared drawing.
  draw_preview_backdrop(backdrop_, x(), y(), w(), h());
  const auto [left, top] = paint_origin();
  draw_overlay_paint(paint_, left, top, 1.0);
  fl_pop_clip();
}

} // namespace layerc::editor
