#include "kit/color_button.hpp"

#include "accessible_widgets.hpp"
#include "editor_appearance.hpp"
#include "editor_geometry.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"
#include "kit/pointer_state.hpp"
#include "profile_mutations.hpp"

#include <FL/Fl.H>

#include <algorithm>

namespace layerc::editor::kit {
namespace {

int swatch_size(const int height) {
  return std::min(metric(Metric::swatch), std::max(8, height - 10));
}

} // namespace

int color_button_label_padding(const int height) {
  const int inset = metric(Metric::swatch_inset);
  return swatch_size(height) + 3 * inset;
}

EditorBounds paint_color_swatch(const EditorBounds &button, const std::uint32_t color,
                                const bool enabled, const ControlInk &ink) {
  const int size = swatch_size(button.height);
  const EditorBounds box{button.x + metric(Metric::swatch_inset),
                         button.y + (button.height - size) / 2, size, size};
  paint_control_box(box, color, enabled ? ink.border : ink.disabled);
  return box;
}

void ColorButton::swatch(const std::uint32_t color) {
  if (swatch_ == color) return;
  swatch_ = color;
  redraw();
}

void ColorButton::draw() {
  const EditorBounds box{x(), y(), w(), h()};
  const bool enabled = active_r() != 0;
  const auto ink = control_ink(EditorRole::button, rgb_of(color()));
  paint_button(box, {.enabled = enabled, .hot = hot_widget() == this, .pressed = value() != 0},
               ink);
  const auto chip = paint_color_swatch(box, swatch_, enabled, ink);
  const int inset = metric(Metric::swatch_inset);
  const int left = chip.x + chip.width + inset;
  Fl_Widget::draw_label(left, y(), std::max(0, w() - (left - x()) - inset), h(),
                        FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
  if (enabled && Fl::focus() == this && visible_focus() && Fl::visible_focus())
    paint_focus_ring(box, ink.accent);
}

void set_color_button(ColorButton &button, const std::string_view label,
                      const std::uint32_t color) {
  accessibility::set_accessible_name(button,
                                     accessibility::color_button_name(label, format_rgb(color)));
  button.swatch(color);
}

} // namespace layerc::editor::kit
