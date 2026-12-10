#pragma once

#include "overlay_preview_draw.hpp"
#include "platform/overlay_preview.hpp"

#include <FL/Fl_Widget.H>

namespace layerc::editor {

// One static image of the edited panel, painted by the shared overlay
// painter at 1:1 and clipped to the widget. The dialog owns the paint
// list and refreshes it when fields or its Show/Backdrop choices change
// (see panel_item_dialog.cpp).
class ItemPreview final : public Fl_Widget {
public:
  ItemPreview(int x, int y, int width, int height);
  void set_paint(OverlayPreviewPaint paint, int geometry_width,
                 int geometry_height, double anchor_x, double anchor_y);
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
};

} // namespace layerc::editor
