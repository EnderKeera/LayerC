#include "overlay_preview_draw.hpp"

#include "editor_color.hpp"
#include "editor_geometry.hpp"
#include "kit/painters.hpp"

#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <cmath>

namespace layerc::editor {
namespace {

Fl_Color rgb(const std::uint32_t value) {
  return fl_rgb_color(static_cast<unsigned char>((value >> 16U) & 0xFFU),
                      static_cast<unsigned char>((value >> 8U) & 0xFFU),
                      static_cast<unsigned char>(value & 0xFFU));
}

std::size_t draw_calls = 0;

constexpr int smallest_preview_text = 5;

std::array<std::uint32_t, 3> backdrop_stops(const PreviewBackdropKind kind) {
  return kind == PreviewBackdropKind::bright ? preview_backdrop_bright
                                             : preview_backdrop_dark;
}

unsigned char blend(const unsigned from, const unsigned to, const double at) {
  const auto value = static_cast<long>(
      std::lround(static_cast<double>(from) +
                  (static_cast<double>(to) - static_cast<double>(from)) * at));
  return static_cast<unsigned char>(std::clamp(value, 0L, 255L));
}

Fl_Color backdrop_color(const PreviewBackdropKind kind, const double at) {
  const auto stops = backdrop_stops(kind);
  const unsigned segment = at >= 0.5 ? 1U : 0U;
  const double local = segment == 0U ? at * 2.0 : (at - 0.5) * 2.0;
  const unsigned from = stops[segment];
  const unsigned to = stops[segment + 1];
  return fl_rgb_color(blend((from >> 16U) & 0xFFU, (to >> 16U) & 0xFFU, local),
                      blend((from >> 8U) & 0xFFU, (to >> 8U) & 0xFFU, local),
                      blend(from & 0xFFU, to & 0xFFU, local));
}

} // namespace

void draw_preview_backdrop(const PreviewBackdropKind kind, const int x,
                           const int y, const int w, const int h) {
  if (w <= 0 || h <= 0) return;
  for (int row = 0; row < h; ++row) {
    const double at = h == 1 ? 0.0 : static_cast<double>(row) / (h - 1);
    fl_rectf(x, y + row, w, 1, backdrop_color(kind, at));
  }
}

OverlayPreviewTextPlan preview_text_plan(const OverlayPreviewTextBound bound,
                                         const std::string &text,
                                         const int w) {
  OverlayPreviewTextPlan plan;
  if (bound == OverlayPreviewTextBound::clip || fl_width(text.c_str()) <= w) {
    plan.text = text;
    plan.clipped = bound == OverlayPreviewTextBound::clip;
    plan.cut = fl_width(text.c_str()) > w;
    return plan;
  }
  // DT_END_ELLIPSIS (overlay_render.cpp:38-41): the longest prefix that
  // still fits with "..." appended, on one line.
  const std::string ellipsis = "...";
  if (fl_width(ellipsis.c_str()) > w) {
    plan.cut = !text.empty();
    return plan;
  }
  std::size_t count = text.size();
  while (count > 0 &&
         fl_width((text.substr(0, count) + ellipsis).c_str()) > w)
    --count;
  while (count > 0 && count < text.size() &&
         (static_cast<unsigned char>(text[count]) & 0xC0U) == 0x80U)
    --count;
  // Only text wider than the box reaches here, so it is always cut.
  plan.text = text.substr(0, count) + ellipsis;
  plan.cut = true;
  return plan;
}

bool preview_text_is_cut(const OverlayPreviewPaint &paint,
                         const OverlayPreviewOp &op, const double scale) {
  const Fl_Font face = paint.face == OverlayPreviewFace::monospace
                           ? FL_COURIER
                           : FL_HELVETICA_BOLD;
  fl_font(face, std::max(smallest_preview_text, static_cast<int>(op.font_px * scale)));
  return preview_text_plan(paint.text_bound, op.text,
                           std::max(op.width, 1))
      .cut;
}

void draw_overlay_paint(const OverlayPreviewPaint &paint, const int left,
                        const int top, const double scale) {
  ++draw_calls;
  const Fl_Font face = paint.face == OverlayPreviewFace::monospace
                           ? FL_COURIER
                           : FL_HELVETICA_BOLD;
  for (const auto &op : paint.ops) {
    const int op_left = left + static_cast<int>(op.x * scale);
    const int op_top = top + static_cast<int>(op.y * scale);
    const int width = std::max(1, static_cast<int>(op.width * scale));
    const int height = std::max(1, static_cast<int>(op.height * scale));
    const int radius = op.radius > 0
        ? std::min({std::max(1, static_cast<int>(std::lround(op.radius * scale))),
                    width / 2, height / 2})
        : 0;
    fl_color(rgb(op.rgb));
    switch (op.kind) {
    case OverlayPreviewOp::Kind::fill:
      if (radius > 0) fl_rounded_rectf(op_left, op_top, width, height, radius);
      else fl_rectf(op_left, op_top, width, height);
      break;
    case OverlayPreviewOp::Kind::stroke:
      if (radius > 0) fl_rounded_rect(op_left, op_top, width, height, radius);
      else kit::paint_rect({op_left, op_top, width, height}, op.rgb);
      break;
    case OverlayPreviewOp::Kind::text: {
      // Text shrinks with its bar. Below a readable size it would only smear
      // over the bar; the Actual size strip shows it whole.
      const int size = static_cast<int>(op.font_px * scale);
      if (size < smallest_preview_text) break;
      fl_font(face, size);
      // Both overlays bound text at the full text rectangle (DrawTextW's
      // RECT, the X11/Wayland clip). Centring in it matches the previous
      // inset box, so text that fits draws unchanged.
      const int box_w = std::max(width, 1);
      const int box_h = std::max(height, 1);
      const auto plan = preview_text_plan(paint.text_bound, op.text, box_w);
      if (plan.clipped) fl_push_clip(op_left, op_top, box_w, box_h);
      fl_draw(plan.text.c_str(), op_left, op_top, box_w, box_h,
              FL_ALIGN_INSIDE | FL_ALIGN_CENTER);
      if (plan.clipped) fl_pop_clip();
      break;
    }
    }
  }
}

std::size_t overlay_paint_draw_call_count() { return draw_calls; }

} // namespace layerc::editor
