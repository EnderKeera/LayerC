#pragma once

#include "platform/overlay_preview.hpp"

#include <FL/Fl_Widget.H>

namespace layerc::editor {

// One static image of the edited panel, painted by the shared overlay
// painter at 1:1 and clipped to the widget. The dialog owns the paint
// list. Slice B2's Show state will refresh it with live session values;
// until then the dialog feeds a static presentation (see
// panel_item_dialog.cpp).
class ItemPreview final : public Fl_Widget {
public:
  ItemPreview(int x, int y, int width, int height);
  void set_paint(OverlayPreviewPaint paint, int geometry_width,
                 int geometry_height, double anchor_x, double anchor_y);
  [[nodiscard]] const OverlayPreviewPaint &paint() const { return paint_; }
  void draw() override;

private:
  OverlayPreviewPaint paint_;
  int geometry_width_{};
  int geometry_height_{};
  double anchor_x_{0.5};
  double anchor_y_{0.5};
};

} // namespace layerc::editor
