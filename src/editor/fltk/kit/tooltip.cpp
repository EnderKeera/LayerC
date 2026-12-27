#include "kit/tooltip.hpp"

#include "editor_appearance.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"

#include <FL/Fl_Tooltip.H>

namespace layerc::editor::kit {

void apply_tooltip_style() {
  // A new body size changes both the font and the logical margins. Screen-only
  // zoom scales the toolkit's window on top of these logical pixels.
  [[maybe_unused]] static const auto subscription = subscribe_metrics_changed(apply_tooltip_style);
  const auto ink = control_ink(EditorRole::toolbar);
  Fl_Tooltip::color(fl_of(ink.fill));
  Fl_Tooltip::textcolor(fl_of(ink.text));
  Fl_Tooltip::size(FL_NORMAL_SIZE);

  // The existing 8 px and 3 px metrics match the tooltip preview's padding.
  const int margin = metric(Metric::gap_dialog);
  Fl_Tooltip::margin_width(margin);
  Fl_Tooltip::margin_height(metric(Metric::accent_rail));
  // FLTK's wrap width is for the text alone, not the outer window.
  Fl_Tooltip::wrap_width(metric(Metric::tooltip_max) - 2 * margin);
}

} // namespace layerc::editor::kit
