#pragma once

#include <cstddef>
#include <string>

#include "platform/overlay_preview.hpp"

namespace layerc::editor {

// The two editor-preview backdrops (DesignSystem "Editor preview"): preview
// constants, not editor tokens. Slice B2 adds the Backdrop choice; the
// overlay item dialog's well uses Dark until then.
enum class PreviewBackdropKind { dark, bright };

void draw_preview_backdrop(PreviewBackdropKind kind, int x, int y, int w, int h);

// The one overlay drawing, shared by the main-window preview and the item
// dialog's well: the renderer's display list at the given placement/scale.
// Never a second drawing of the overlay.
void draw_overlay_paint(const OverlayPreviewPaint &paint, int left, int top,
                        double scale);

// The text the shared painter draws for one text op in a box w wide: the
// full string for clip (the painter pushes the box clip), end-ellipsized
// for ellipsis. Test seam for the bounding behaviour.
struct OverlayPreviewTextPlan {
  std::string text;
  bool clipped{};
  // The text does not fit the box whole (ellipsized or clipped away).
  bool cut{};
};

[[nodiscard]] OverlayPreviewTextPlan preview_text_plan(
    OverlayPreviewTextBound bound, const std::string &text, int w);

// Whether the painter would cut this text op down at the given scale,
// using the same face, size and full-rect box as the draw itself.
[[nodiscard]] bool preview_text_is_cut(const OverlayPreviewPaint &paint,
                                       const OverlayPreviewOp &op,
                                       double scale);

// Test seam: how many times the shared drawing has run.
[[nodiscard]] std::size_t overlay_paint_draw_call_count();

} // namespace layerc::editor
