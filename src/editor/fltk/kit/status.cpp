#include "kit/status.hpp"

#include "editor_style.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"

#include <FL/fl_draw.H>

namespace layerc::editor::kit {

void paint_status_glyph(const StatusKind kind, const int x, const int y) {
  if (kind == StatusKind::none) return;
  const int size = metric(Metric::status_glyph);
  const auto tokens = current_editor_tokens();
  const auto color = [&] {
    switch (kind) {
    case StatusKind::failure: return tokens.no;
    case StatusKind::warning: return tokens.warning;
    case StatusKind::success: return tokens.yes;
    default: return tokens.accent_2;
    }
  }();
  // The glyph itself is colored ink, not a tinted message background.
  const int unit = size / 6;
  fl_color(fl_of(color));
  fl_line_style(FL_SOLID, unit);
  const int left = x + unit, right = x + size - unit;
  const int top = y + unit, bottom = y + size - unit;
  const int middle = y + size / 2;
  switch (kind) {
  case StatusKind::success:
    // A tick: down to the low point, then up to the right shoulder.
    fl_line(left, middle, x + size / 2, bottom);
    fl_line(x + size / 2, bottom, right, top + unit / 2);
    break;
  case StatusKind::failure:
    fl_line(left, top, right, bottom);
    fl_line(left, bottom, right, top);
    break;
  case StatusKind::warning:
    // An exclamation: the stem, then its dot.
    fl_line(x + size / 2, top, x + size / 2, bottom - unit * 2);
    fl_rectf(x + size / 2 - unit / 2, bottom - unit, unit, unit);
    break;
  default:
    // Information: three dots.
    for (int dot = 0; dot < 3; ++dot)
      fl_rectf(x + unit + dot * (size - 2 * unit) / 2 - unit / 2, middle - unit / 2,
               unit, unit);
    break;
  }
  fl_line_style(FL_SOLID, 0);
}

} // namespace layerc::editor::kit
