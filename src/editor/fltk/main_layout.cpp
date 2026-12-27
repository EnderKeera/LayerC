#include "main_layout.hpp"

#include "accessible_widgets.hpp"
#include "editor_app.hpp"
#include "editor_layout_rules.hpp"
#include "editor_pages.hpp"
#include "editor_scroll.hpp"
#include "kit/color_button.hpp"
#include "kit/layout.hpp"
#include "kit/metrics.hpp"
#include "kit/number_field.hpp"
#include "visual_editor.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Widget.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <utility>

namespace layerc::editor {
namespace {

bool shown(const Fl_Widget *widget) noexcept {
  return widget != nullptr && widget->visible() != 0;
}

// A check box draws its own label after the box; it takes no label column.
bool inline_label(const Fl_Widget *widget) noexcept {
  return dynamic_cast<const Fl_Check_Button *>(widget) != nullptr;
}

// Whether FLTK draws the widget's own label. A list under a section heading
// keeps its label for screen readers only.
bool draws_label(const Fl_Widget *widget) {
  return widget != nullptr && widget->label() != nullptr && widget->label()[0] != '\0' &&
         widget->labeltype() != FL_NO_LABEL;
}

// The caption that names a field on screen, or null when FLTK draws the
// field's own label (see FormBuilder::caption).
kit::RowLabel *caption_of(const Fl_Widget *field) {
  return field == nullptr
             ? nullptr
             : dynamic_cast<kit::RowLabel *>(accessibility::accessible_label(*field));
}

void place_caption(kit::RowLabel &caption, const Fl_Widget &field, const int x, const int y,
                   const int w, const int h) {
  caption.labelsize(field.labelsize());
  caption.show();
  caption.resize(x, y, std::max(0, w), h);
}

void hide_caption(const Fl_Widget *field) {
  if (auto *caption = caption_of(field)) caption->hide();
}

int measured_label_width(const Fl_Widget *widget) {
  if (const auto *caption = caption_of(widget)) return kit::text_width(caption->label());
  if (!draws_label(widget)) return 0;
  fl_font(widget->labelfont(), widget->labelsize());
  int width = 0;
  int height = 0;
  fl_measure(widget->label(), width, height, 0);
  return width;
}

int measured_button_width(const Fl_Widget &button) {
  const int padding =
      dynamic_cast<const kit::ColorButton *>(&button) != nullptr
          ? kit::color_button_label_padding(kit::metric(kit::Metric::control_height))
          : Fl::box_dw(button.box()) + kit::metric(kit::Metric::button_text_pad) * 2;
  const int padded = measured_label_width(&button) + padding;
  return std::max(padded, kit::metric(kit::Metric::button_min_width));
}

// The usual label column of a pair's right field, in logical pixels.
constexpr int pair_label_width = 56;

// Reserve the text area used by paint_dropdown for every selection, not
// just the current one: changing the choice must not move the buttons.
int choice_width(const Fl_Choice &choice) {
  fl_font(choice.textfont(), choice.textsize());
  int widest = 0;
  for (int i = 0; i < choice.size(); ++i) {
    if (const char *text = choice.text(i))
      widest = std::max(widest, static_cast<int>(fl_width(text) + 0.5));
  }
  return widest + kit::metric(kit::Metric::swatch_inset) +
         kit::metric(kit::Metric::chevron_zone);
}

} // namespace

MainOpeningSize main_opening_size() {
  return {main_three_slot_width(kit::metric(kit::Metric::margin),
                                kit::metric(kit::Metric::sidebar_max),
                                kit::metric(kit::Metric::gap_main),
                                kit::scaled(main_opening_slot_width)),
          kit::scaled(800)};
}

int label_reserve(const Fl_Widget *widget) {
  if (const auto *caption = caption_of(widget)) widget = caption;
  if (!draws_label(widget)) return 0;
  fl_font(widget->labelfont(), widget->labelsize());
  return kit::caption_height();
}

int text_line_height(const Fl_Widget *widget) {
  if (widget == nullptr)
    return 0;
  const auto *browser = dynamic_cast<const Fl_Browser *>(widget);
  if (browser != nullptr)
    fl_font(browser->textfont(), browser->textsize());
  else
    fl_font(widget->labelfont(), widget->labelsize());
  return fl_height();
}

int wrapped_widget_text_height(const Fl_Widget *widget, const int width) {
  return widget == nullptr ? 0 : wrapped_text_height(widget, widget->label(), width);
}

int wrapped_text_height(const Fl_Widget *widget, const char *text, const int width) {
  if (widget == nullptr || text == nullptr)
    return 0;
  fl_font(widget->labelfont(), widget->labelsize());
  int w = std::max(1, width - Fl::box_dw(widget->box()));
  int h = 0;
  fl_measure(text, w, h, FL_ALIGN_WRAP);
  return h + Fl::box_dh(widget->box());
}

RowFlow::RowFlow(const int x, const int y, const int width, const bool commit)
    : x_(x), y_(y), width_(width), commit_(commit) {}

void RowFlow::label_column(const std::initializer_list<Fl_Widget *> fields, const int minimum) {
  int widest = 0;
  for (const Fl_Widget *field : fields)
    if (shown(field))
      widest = std::max(widest, measured_label_width(field));
  label_col_ = widest > 0 ? std::min(width_ / 2, std::max(minimum, widest + kit::metric(
                                                                         kit::Metric::gap_dialog)))
                          : 0;
}

void RowFlow::right_labels(const std::initializer_list<Fl_Widget *> fields) {
  right_label_col_ = 0;
  for (const Fl_Widget *field : fields)
    if (shown(field))
      right_label_col_ = std::max(right_label_col_, measured_label_width(field) +
                                                        kit::metric(kit::Metric::gap_dialog));
}

void RowFlow::heading(Fl_Widget *widget) {
  if (!shown(widget)) return;
  place(widget, x_, y_, width_, kit::scaled(20));
  y_ += kit::metric(kit::Metric::heading_pitch);
}

void RowFlow::put(Fl_Widget *field, const int label_x, const int px, const int py, const int pw,
                  const bool above) {
  if (!commit_) return;
  const int height = field_height(field);
  if (inline_label(field)) {
    field->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  } else if (auto *caption = caption_of(field)) {
    const int reserve = label_reserve(field);
    if (above)
      place_caption(*caption, *field, px, py - reserve, width_ - (px - x_),
                    reserve - kit::caption_gap());
    else
      place_caption(*caption, *field, label_x, py,
                    px - label_x - kit::metric(kit::Metric::gap_dialog), height);
  } else if (above) {
    kit::caption_above(*field);
  } else {
    field->align(FL_ALIGN_LEFT);
    field->vertical_label_margin(0);
  }
  field->resize(px, py, pw, height);
}

int RowFlow::field_height(const Fl_Widget *widget) const {
  return dynamic_cast<const Fl_Choice *>(widget) != nullptr
             ? kit::metric(kit::Metric::combo_height)
             : kit::metric(kit::Metric::control_height);
}

int RowFlow::label_reserve(const Fl_Widget *widget) const {
  return ::layerc::editor::label_reserve(widget);
}

void RowFlow::place(Fl_Widget *widget, const int px, const int py, const int pw, const int ph) {
  if (shown(widget)) required_width_ = std::max(required_width_, px - x_ + pw);
  if (commit_ && widget != nullptr) {
    // A check box draws its own label inside the widget; never let the
    // parent group draw it again outside.
    if (inline_label(widget))
      widget->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    widget->resize(px, py, pw, ph);
  }
}

void RowFlow::skip(const int dy) {
  y_ += dy;
}

namespace {
void place_field_error_line(Fl_Widget *field, const int width = 0) {
  if (auto *number = dynamic_cast<kit::NumberField *>(field))
    number->place_error_line(width);
}

// The space a row_pitch advance leaves below a field of this height.
int row_clearance(const int height) {
  return kit::metric(kit::Metric::row_pitch) - height;
}
} // namespace

int RowFlow::error_reserve(const Fl_Widget *field, const int clearance) const {
  const auto *number = messages_ ? dynamic_cast<const kit::NumberField *>(field) : nullptr;
  return number ? std::max(0, number->error_height() - clearance) : 0;
}

void RowFlow::row(Fl_Widget *field, const int field_w) {
  if (!shown(field)) {
    if (commit_) hide_caption(field);
    return;
  }
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int label_w = measured_label_width(field);
  if (inline_label(field)) {
    const int available = width_ - label_col_;
    const int w = field_w > 0 ? std::min(field_w, available)
                              : std::min(available, kit::check_label_offset() + label_w);
    if (commit_) {
      field->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      field->resize(x_ + label_col_, y_, w, kit::metric(kit::Metric::control_height));
    }
    y_ += kit::metric(kit::Metric::row_pitch);
    return;
  }
  const auto *choice = dynamic_cast<const Fl_Choice *>(field);
  if ((label_w > 0 && label_w + gap > label_col_) ||
      (choice && choice_width(*choice) > width_ - label_col_)) {
    // Leave the full row for a choice when its longest entry needs it.
    const int reserve = label_reserve(field);
    const int w = field_w > 0 ? std::min(field_w, width_)
                              : std::min(width_, kit::metric(kit::Metric::field_cap));
    put(field, x_, x_, y_ + reserve, w, true);
    if (commit_) place_field_error_line(field, width_);
    y_ += reserve + field_height(field) + gap + error_reserve(field, gap);
    return;
  }
  const int available = width_ - label_col_;
  const int w = field_w > 0 ? std::min(field_w, available)
                            : std::min(available, kit::metric(kit::Metric::field_cap));
  put(field, x_, x_ + label_col_, y_, w, false);
  if (commit_) place_field_error_line(field, available);
  y_ += kit::metric(kit::Metric::row_pitch) +
        error_reserve(field, row_clearance(field_height(field)));
}

void RowFlow::row_with_buttons(Fl_Widget *field,
                               const std::initializer_list<std::pair<Fl_Widget *, int>> buttons) {
  if (!shown(field)) {
    if (commit_) hide_caption(field);
    return;
  }
  const int gap = kit::metric(kit::Metric::gap_dialog);
  int buttons_w = 0;
  int count = 0;
  for (const auto &[button, button_w] : buttons) {
    if (!shown(button))
      continue;
    buttons_w += (button_w > 0 ? button_w : measured_button_width(*button)) + gap;
    ++count;
  }
  if (count > 0)
    buttons_w -= gap;
  const int field_w = std::max(0, width_ - label_col_ - buttons_w - (count > 0 ? gap : 0));
  const int height = field_height(field);
  const int label_w = measured_label_width(field);
  const auto *choice = dynamic_cast<const Fl_Choice *>(field);
  const int minimum = choice ? choice_width(*choice) : kit::scaled(binding_field_floor);
  required_width_ = std::max({required_width_, buttons_w, minimum});
  const bool above = (label_w > 0 && label_w + gap > label_col_) ||
                     width_ - label_col_ < minimum;
  const bool wrap = count > 0 && (above || field_w < minimum);
  const int indent = above ? 0 : label_col_;
  if (above)
    y_ += label_reserve(field);
  put(field, x_, x_ + indent, y_, wrap || above ? width_ - indent : field_w, above);
  if (commit_) place_field_error_line(field);
  if (wrap)
    y_ += height + gap;
  if (commit_) {
    int bx = wrap ? x_ + (buttons_w <= width_ - indent ? indent : 0)
                  : x_ + indent + field_w + gap;
    for (const auto &[button, button_w] : buttons) {
      if (!shown(button))
        continue;
      const int bw = button_w > 0 ? button_w : measured_button_width(*button);
      button->resize(bx, y_, bw, kit::metric(kit::Metric::control_height));
      bx += bw + gap;
    }
  }
  y_ += kit::metric(kit::Metric::row_pitch) +
        (wrap ? 0 : error_reserve(field, row_clearance(height)));
}

void RowFlow::button_row(const std::initializer_list<Fl_Widget *> buttons) {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int height = kit::metric(kit::Metric::control_height);
  int total = 0;
  for (const auto *button : buttons)
    if (shown(button)) total += measured_button_width(*button) + gap;
  if (total == 0) return;
  const int indent = total - gap <= width_ - label_col_ ? label_col_ : 0;
  int offset = indent;
  for (auto *button : buttons) {
    if (!shown(button)) continue;
    const int width = measured_button_width(*button);
    if (offset > indent && offset + width > width_) {
      y_ += height + gap;
      offset = indent;
    }
    place(button, x_ + offset, y_, width, height);
    offset += width + gap;
  }
  y_ += kit::metric(kit::Metric::row_pitch);
}

void RowFlow::pair(Fl_Widget *left, Fl_Widget *right, const int field_w) {
  if (commit_) {
    if (!shown(left)) hide_caption(left);
    if (!shown(right)) hide_caption(right);
  }
  if (!shown(left) && !shown(right))
    return;
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int half = (width_ - gap) / 2;
  const int rest = width_ - half - gap;
  const int floor_w = kit::scaled(binding_field_floor);
  const auto minimum = [&](const Fl_Widget *field) {
    const auto *choice = dynamic_cast<const Fl_Choice *>(field);
    return choice ? std::max(floor_w, choice_width(*choice)) : floor_w;
  };
  const auto fits = [&](const Fl_Widget *field, const int available) {
    if (!shown(field)) return true;
    if (inline_label(field))
      return kit::check_label_offset() + measured_label_width(field) <= available;
    return measured_label_width(field) + gap + minimum(field) <= available;
  };
  if (!fits(left, half) || !fits(right, rest)) {
    row(left, field_w);
    row(right, field_w);
    return;
  }
  // A label takes the wanted column while its field still fits beside it, so
  // the pairs of one slot line up.
  const auto column = [&](const Fl_Widget *field, const int wanted, const int available) {
    if (!shown(field) || inline_label(field)) return 0;
    const int own = measured_label_width(field) + gap;
    return available - wanted >= minimum(field) ? std::max(own, wanted) : own;
  };
  const auto place_half = [&](Fl_Widget *field, const int left_x, const int available,
                              const int label_w) {
    if (!commit_ || !shown(field)) return;
    const int room = available - label_w;
    put(field, left_x, left_x + label_w, y_,
        field_w > 0 && !inline_label(field) ? std::min(field_w, room) : room, false);
    place_field_error_line(field, room);
  };
  place_half(left, x_, half, column(left, label_col_, half));
  place_half(right, x_ + half + gap, rest, column(right, std::max(kit::scaled(pair_label_width), right_label_col_), rest));
  const auto pair_reserve = [&](const Fl_Widget *field) {
    return shown(field) ? error_reserve(field, row_clearance(field_height(field))) : 0;
  };
  y_ += kit::metric(kit::Metric::row_pitch) + std::max(pair_reserve(left), pair_reserve(right));
}

void RowFlow::plain(Fl_Widget *widget, const int width) {
  if (!shown(widget))
    return;
  if (inline_label(widget)) {
    const int need = kit::check_label_offset() + measured_label_width(widget);
    required_width_ = std::max(required_width_, need);
    const int w = width > 0 ? std::min(width, width_) : std::min(need, width_);
    place(widget, x_, y_, w, kit::metric(kit::Metric::control_height));
  } else {
    place(widget, x_ + label_col_, y_, width > 0 ? width : width_ - label_col_,
          kit::metric(kit::Metric::control_height));
  }
  y_ += kit::metric(kit::Metric::row_pitch);
}

void RowFlow::block(Fl_Widget *widget, const int height) {
  if (widget == nullptr)
    return;
  const int reserve = label_reserve(widget);
  if (commit_) {
    if (auto *caption = caption_of(widget))
      place_caption(*caption, *widget, x_, y_, width_, reserve - kit::caption_gap());
    else if (draws_label(widget))
      kit::caption_above(*widget);
    place(widget, x_, y_ + reserve, width_, height);
  }
  if (shown(widget))
    y_ += reserve + height + kit::metric(kit::Metric::gap_dialog);
}

void RowFlow::block_to_bottom(Fl_Widget *widget, const int min_height) {
  if (widget == nullptr)
    return;
  const int reserve = label_reserve(widget);
  const int height =
      bottom_ > y_ + reserve ? std::max(min_height, bottom_ - y_ - reserve - 2) : min_height;
  block(widget, height);
}

} // namespace layerc::editor
