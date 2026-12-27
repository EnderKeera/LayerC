#include "kit/check_box.hpp"

#include "editor_appearance.hpp"
#include "editor_color.hpp"
#include "kit/disabled_ink.hpp"
#include "kit/layout.hpp"
#include "kit/metrics.hpp"
#include "kit/pointer_state.hpp"

#include <FL/Fl.H>
#include <FL/fl_draw.H>

#include <algorithm>

namespace layerc::editor::kit {
namespace {

void draw_check(const Fl_Light_Button &button, const bool radio) {
  const auto align = (button.align() & ~(FL_ALIGN_LEFT | FL_ALIGN_RIGHT)) | FL_ALIGN_LEFT |
                     FL_ALIGN_INSIDE | FL_ALIGN_CLIP;
  const int offset = check_label_offset();
  const int label_width = std::max(0, button.w() - offset);
  int width = (align & FL_ALIGN_WRAP) ? label_width : 0;
  int height = 0;
  fl_font(button.labelfont(), button.labelsize());
  const auto shortcut = fl_draw_shortcut;
  fl_draw_shortcut = button.shortcut_label() != 0;
  fl_measure(button.labeltype() == FL_NO_LABEL ? nullptr : button.label(), width, height);
  fl_draw_shortcut = shortcut;
  const int line_height = fl_height();
  const bool multiline = height > line_height;
  const EditorBounds row{button.x(), button.y() + (multiline ? (button.h() - height) / 2 : 0),
                         button.w(), multiline ? line_height : button.h()};
  const CheckState state{
      .checked = button.value() != 0,
      .enabled = button.active_r() != 0,
      .hot = hot_widget() == &button,
      .pressed = pressed_widget() == &button && Fl::event_inside(&button),
      .focused = Fl::focus() == &button && button.active_r() && button.visible_focus() &&
                 Fl::visible_focus(),
      .radio = radio,
  };
  const auto ink = control_ink(EditorRole::checkbox, rgb_of(button.color()));
  paint_check_box(row, state, ink);
  note_disabled_label_role(&button, EditorRole::checkbox);
  button.Fl_Widget::draw_label(button.x() + offset, button.y(), label_width, button.h(), align);
  if (state.focused)
    paint_focus_ring({button.x(), button.y(),
                      std::min(button.w(), offset + width + check_ring_margin()), button.h()},
                     ink.accent);
}

} // namespace

EditorBounds paint_check_box(const EditorBounds &row, const CheckState state,
                             const ControlInk &ink) {
  const int size = std::min(metric(Metric::checkbox), row.height);
  const EditorBounds box{row.x, row.y + (row.height - size) / 2, size, size};
  if (size <= 0) return box;
  const bool filled = state.checked && !state.radio;
  auto fill = ink.input;
  auto outline = ink.border;
  if (!state.enabled) {
    fill = filled ? ink.divider : ink.fill;
    outline = ink.divider;
  } else if (filled) {
    fill = ink.state_outline ? ink.accent
           : state.pressed   ? rgb_blend(ink.accent, ink.fill, 60)
           : state.hot       ? rgb_blend(ink.accent, ink.text, 40)
                             : ink.accent;
    outline = fill;
  } else if (state.pressed || state.hot) {
    if (ink.state_outline) {
      outline = ink.accent;
      if (!state.pressed && ink.hover_override) fill = ink.hover;
    } else if (state.pressed) {
      fill = ink.pressed;
    } else {
      fill = ink.hover;
      outline = ink.text;
    }
  }

  if (state.radio) {
    fl_push_clip(box.x, box.y, size, size);
    fl_color(fl_of(fill));
    fl_pie(box.x, box.y, size, size, 0, 360);
    fl_color(fl_of(outline));
    fl_line_style(FL_SOLID, metric(Metric::outline));
    fl_arc(box.x, box.y, size, size, 0, 360);
    fl_line_style(0);
    if (state.checked) {
      const int dot = metric(Metric::gap_dialog);
      const int x = box.x + (size - dot) / 2;
      const int y = box.y + (size - dot) / 2;
      fl_push_clip(x, y, dot, dot);
      fl_color(fl_of(state.enabled ? ink.accent : ink.disabled));
      fl_pie(x, y, dot, dot, 0, 360);
      fl_pop_clip();
    }
    fl_pop_clip();
  } else {
    paint_control_box(box, fill, outline);
    if (filled) paint_tick(box, state.enabled ? ink.on_accent : ink.disabled);
  }
  return box;
}

void paint_tick(const EditorBounds &square, const std::uint32_t color) {
  const int size = std::min(square.width, square.height);
  if (size <= 0) return;
  fl_color(fl_of(color));
  fl_line_style(FL_SOLID | FL_CAP_FLAT | FL_JOIN_MITER, std::max(2, metric(Metric::focus_width)));
  fl_line(square.x + size * 4 / 16, square.y + size * 9 / 16, square.x + size * 7 / 16,
          square.y + size * 12 / 16, square.x + size * 12 / 16, square.y + size * 5 / 16);
  fl_line_style(0);
}

void CheckBox::draw() {
  if (box() != FL_NO_BOX) draw_box(box(), color());
  draw_check(*this, false);
}

void RadioButton::draw() {
  if (box() != FL_NO_BOX) draw_box(box(), color());
  draw_check(*this, true);
}

} // namespace layerc::editor::kit
