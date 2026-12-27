#pragma once

#include "overlay_preview_draw.hpp"
#include "platform/overlay_preview.hpp"

#include "layerc/core/panel_geometry.hpp"

#include <FL/Fl_Widget.H>

#include <optional>
#include <utility>

namespace layerc::editor {

// The painter's scale for a panel at the size LayerD draws it: the editor's
// text zoom enlarges the preview's units, but never the overlay.
[[nodiscard]] double actual_size_scale();

// Offset the actual-size panel inside a viewport, centring a selected item on
// overflowing axes without exposing space beyond either edge. The panel and
// the focus are in overlay units; `scale` brings them to the viewport's.
[[nodiscard]] std::pair<int, int> preview_offset(int width, int height, int panel_width,
                                                 int panel_height, double scale, double anchor_x,
                                                 double anchor_y,
                                                 std::optional<core::PanelRect> focus);

// One static image of the edited panel, painted by the shared overlay
// painter at actual size and clipped to the widget. The dialog owns the paint
// list and refreshes it when fields or its Show/Backdrop choices change
// (see panel_item_dialog.cpp). A panel larger than the well is framed on
// the focus rectangle (the item being edited) instead of its anchor.
class ItemPreview final : public Fl_Widget {
public:
  ItemPreview(int x, int y, int width, int height);
  void set_paint(OverlayPreviewPaint paint, int geometry_width, int geometry_height,
                 double anchor_x, double anchor_y,
                 std::optional<core::PanelRect> focus = std::nullopt);
  // Widget coordinates of the panel's top-left corner as drawn.
  [[nodiscard]] std::pair<int, int> paint_origin() const;
  void set_backdrop(PreviewBackdropKind kind) {
    backdrop_ = kind;
    redraw();
  }
  [[nodiscard]] PreviewBackdropKind backdrop() const { return backdrop_; }
  [[nodiscard]] const OverlayPreviewPaint &paint() const { return paint_; }
  void draw() override;

private:
  OverlayPreviewPaint paint_;
  PreviewBackdropKind backdrop_{PreviewBackdropKind::dark};
  int geometry_width_{};
  int geometry_height_{};
  double anchor_x_{0.5};
  double anchor_y_{0.5};
  std::optional<core::PanelRect> focus_;
};

} // namespace layerc::editor
