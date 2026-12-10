#pragma once

#include <cstddef>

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

// Test seam: how many times the shared drawing has run.
[[nodiscard]] std::size_t overlay_paint_draw_call_count();

} // namespace layerc::editor
