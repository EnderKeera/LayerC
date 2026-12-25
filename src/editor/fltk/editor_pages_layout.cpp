#include "editor_pages.hpp"

#include "../editor_layout_rules.hpp"

#include "editor_style.hpp"
#include "main_layout.hpp"
#include "kit/color_button.hpp"
#include "kit/layout.hpp"
#include "kit/number_field.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Output.H>
#include <FL/Fl.H>

#include <algorithm>
#include <array>

namespace layerc::editor {
namespace {

int gap() { return kit::metric(kit::Metric::gap_dialog); }
int control_h() { return kit::metric(kit::Metric::control_height); }
int row_pitch() { return kit::metric(kit::Metric::row_pitch); }

bool shown(const Fl_Widget *widget) noexcept {
  return widget != nullptr && widget->visible() != 0;
}

// The main window's authored button width, or more when the caption needs it.
int button_w(const Fl_Button *button, const int logical) {
  return button == nullptr
             ? 0
             : std::max(kit::scaled(logical), kit::text_width(button->label()) +
                                                  kit::metric(kit::Metric::button_text_pad));
}

int check_w(const Fl_Check_Button *check) {
  return check == nullptr ? 0
                          : kit::check_label_offset() + kit::text_width(check->label()) +
                                kit::check_ring_margin();
}

} // namespace

// --- ProfilePage ----------------------------------------------------------

void ProfilePage::place(RowFlow &flow) {
  const int toggle_w = button_w(advanced_, 132);
  flow.place(title_, flow.x(), flow.y(), std::max(1, flow.width() - toggle_w - gap()),
             control_h());
  flow.place(advanced_, flow.x() + flow.width() - toggle_w, flow.y(), toggle_w, control_h());
  flow.skip(control_h() + kit::scaled(10));

  // Every row ends where a field at its widest does.
  const int label_w = kit::scaled(96);
  RowFlow fields(flow.x(), flow.y(),
                 std::min(flow.width(), label_w + kit::metric(kit::Metric::field_cap)),
                 flow.commit());
  fields.label_column({name_, profile_id_, application_, window_class_, window_title_}, label_w);
  fields.row(name_);
  fields.row(profile_id_);
  fields.row_with_buttons(application_, {{browse_, button_w(browse_, 88)},
                                         {choose_running_, button_w(choose_running_, 150)}});
  fields.row(exact_path_);
  fields.pair(window_class_, window_title_);
  flow.skip(fields.y() - flow.y());
}

// --- CooldownPage ---------------------------------------------------------

int CooldownPage::list_minimum(const bool messages) const {
  int buttons = row_pitch() + control_h();
  if (messages && shown(remove_reason_))
    buttons += kit::scaled(4) +
               wrapped_widget_text_height(remove_reason_, std::max(button_w(add_button_, 150),
                                                                   button_w(remove_, 150)));
  return std::max(kit::scaled(84), buttons);
}

void CooldownPage::place_list(const int x, const int y, const int width, const int height) {
  const int button_width = std::max(button_w(add_button_, 150), button_w(remove_, 150));
  const int list_w = std::min(kit::scaled(560), width - button_width - gap());
  const int top = y + kit::metric(kit::Metric::heading_pitch);
  const int bottom = y + height;
  heading_->resize(x, y, list_w, kit::scaled(20));
  cooldowns_->resize(x, top, list_w, std::max(0, bottom - top));
  const int left = x + list_w + gap();
  add_button_->resize(left, top, button_width, control_h());
  remove_->resize(left, top + row_pitch(), button_width, control_h());
  const int reason_top = top + row_pitch() + control_h() + kit::scaled(4);
  remove_reason_->resize(left, reason_top, button_width, std::max(0, bottom - reason_top));
}

void CooldownPage::place_fields(RowFlow &flow) {
  flow.heading(timing_heading_);
  flow.label_column({cooldown_name_, duration_, active_duration_, binding_, cooldown_id_,
                     charges_, retrigger_, recovery_, groups_},
                    kit::metric(kit::Metric::timing_label));
  const int number_w = kit::scaled(80);
  flow.row(cooldown_name_);
  flow.row(duration_, number_w);
  flow.row(active_duration_, number_w);
  if (flow.commit()) {
    const int left = active_duration_->x() + active_duration_->w() + gap();
    active_hint_->resize(left, active_duration_->y(),
                         std::max(0, flow.x() + flow.width() - left), control_h());
  }
  const int button_gap = gap();
  const int key_w = button_w(capture_key_, 100);
  const int hid_w = shown(capture_hid_) ? button_w(capture_hid_, 60) : 0;
  const int buttons_w = key_w + hid_w + (hid_w > 0 ? button_gap : 0);
  if (!capture_buttons_wrap(flow.width(), flow.label_width(), buttons_w, button_gap,
                           kit::scaled(binding_field_floor))) {
    flow.row_with_buttons(binding_, {{capture_key_, key_w}, {capture_hid_, hid_w}});
  } else {
    flow.row(binding_);
    // The wrapped buttons start under the field when they fit there, else at
    // the slot's left edge; HID takes its own row when the pair still does not fit.
    const int right = flow.x() + flow.width();
    const int under_field = flow.x() + flow.label_width();
    const int bx = under_field + buttons_w <= right ? under_field : flow.x();
    flow.place(capture_key_, bx, flow.y(), key_w, control_h());
    if (hid_w > 0 && bx + buttons_w <= right) {
      flow.place(capture_hid_, bx + key_w + button_gap, flow.y(), hid_w, control_h());
    } else if (hid_w > 0) {
      flow.skip(row_pitch());
      flow.place(capture_hid_, bx, flow.y(), hid_w, control_h());
    }
    flow.skip(row_pitch());
  }
  flow.row(cooldown_id_);
  flow.row(charges_, number_w);
  flow.row(retrigger_);
  flow.row(recovery_);
  flow.row(groups_);
}

// --- BindingPage ----------------------------------------------------------

void BindingPage::place(RowFlow &flow) {
  const int add_w = std::max(button_w(add_key_button_, 100), button_w(add_mouse_button_, 100));
  const auto controls = [&](RowFlow &rows) {
    rows.place(remove_button_, rows.x(), rows.y(),
               std::min(rows.width(), button_w(remove_button_, 124)), control_h());
    rows.skip(row_pitch());
    rows.label_column({key_code_, mouse_button_}, kit::metric(kit::Metric::timing_label));
    rows.row_with_buttons(key_code_, {{add_key_button_, add_w}});
    rows.row_with_buttons(mouse_button_, {{add_mouse_button_, add_w}});
  };
  flow.heading(heading_);
  // The list takes what the rows under it leave of the slot.
  RowFlow rest(flow.x(), 0, flow.width(), false);
  controls(rest);
  flow.block(bindings_,
             std::max(kit::scaled(84), flow.bottom() - flow.y() - gap() - rest.y()));
  controls(flow);
}

// --- PanelPage ------------------------------------------------------------

void PanelPage::place(RowFlow &flow, const bool with_position) {
  const int half = (flow.width() - gap()) / 2;
  const int rest = flow.width() - half - gap();
  const int second = flow.x() + half + gap();
  flow.heading(heading_);
  if (shown(panels_)) {
    const int button_width = std::max(button_w(add_button_, 88), button_w(remove_button_, 88));
    const int reserve = label_reserve(panels_);
    const int list_h = std::max(3 * text_line_height(panels_), kit::scaled(84));
    const int left = flow.x() + flow.width() - button_width;
    const int top = flow.y() + reserve;
    if (flow.commit()) kit::caption_above(*panels_);
    flow.place(panels_, flow.x(), top, flow.width() - button_width - gap(), list_h);
    flow.place(add_button_, left, top, button_width, control_h());
    flow.place(remove_button_, left, top + row_pitch(), button_width, control_h());
    flow.skip(reserve + list_h + gap());
  }
  if (flow.commit() && panel_fields_ != nullptr && flow.bottom() > flow.y())
    panel_fields_->resize(flow.x(), flow.y(), flow.width(), flow.bottom() - flow.y());

  flow.label_column({panel_name_, layout_, anchor_x_, bar_width_}, kit::scaled(56));
  flow.row(panel_name_);
  flow.pair(layout_, style_);
  flow.pair(anchor_x_, anchor_y_);
  flow.pair(bar_width_, bar_height_, kit::scaled(80));
  // Two buttons to a row, or one beside its own value while the values show.
  const std::array<Fl_Input *, 4> values{fill_, background_, border_, text_color_};
  const bool with_values = shown(fill_);
  for (std::size_t part = 0; part < color_buttons_.size(); ++part) {
    const bool right = !with_values && part % 2 == 1;
    flow.place(color_buttons_[part], right ? second : flow.x(), flow.y(), right ? rest : half,
               control_h());
    if (with_values) flow.place(values[part], second, flow.y(), rest, control_h());
    if (with_values || right) flow.skip(row_pitch());
  }
  const int show_w = check_w(show_text_);
  const int hide_w = check_w(hide_ready_);
  const bool one_row = show_w <= half && hide_w <= rest;
  flow.place(show_text_, flow.x(), flow.y(), std::min(show_w, flow.width()), control_h());
  if (!one_row) flow.skip(control_h());
  flow.place(hide_ready_, one_row ? second : flow.x(), flow.y(),
             std::min(hide_w, flow.width()), control_h());
  flow.skip(control_h());
  if (shown(direct_drag_)) {
    flow.place(direct_drag_, flow.x(), flow.y(), std::min(check_w(direct_drag_), flow.width()),
               control_h());
    flow.skip(control_h());
  }
  if (with_position) {
    flow.skip(kit::scaled(4));
    flow.place(position_button_, flow.x(), flow.y(),
               std::min(flow.width(), button_w(position_button_, 180)), control_h());
    flow.skip(control_h());
  }
  // The drag hint and the contrast line come last in the look slot. The hint's
  // height is its measured wrapped height at the slot width in both passes, so
  // measure and placement agree.
  flow.skip(kit::scaled(4));
  const char *hint = drag_hint_text(!with_position);
  if (flow.commit() && std::string_view(drag_hint_->label()) != hint) drag_hint_->copy_label(hint);
  const int hint_h = wrapped_text_height(drag_hint_, hint, flow.width());
  flow.place(drag_hint_, flow.x(), flow.y(), flow.width(), hint_h);
  flow.skip(hint_h + kit::scaled(4));
  const int mark_w = kit::scaled(18);
  const int text_w = std::max(0, flow.width() - mark_w - gap());
  const int contrast_h = wrapped_widget_text_height(contrast_line_, text_w);
  flow.place(contrast_mark_, flow.x(), flow.y(), mark_w, text_line_height(contrast_line_));
  flow.place(contrast_line_, flow.x() + mark_w + gap(), flow.y(), text_w, contrast_h);
  // Hiding the bar's text ends its warning, and must not move the row under the
  // pointer that did it: the room stays while the text would bring it back.
  if (!contrast_room_.empty() && flow.messages())
    flow.skip(wrapped_text_height(contrast_line_, contrast_room_.c_str(), text_w) + gap());
}

void PanelPage::host_position(Fl_Group &content, const Fl_Widget *preview) {
  if (position_button_ == nullptr) return;
  Fl_Group *host = preview != nullptr ? &content : panel_tab_;
  if (position_button_->parent() == host) return;
  // Tab order is reading order in both places.
  if (preview != nullptr)
    content.insert(*position_button_, content.find(preview));
  else
    panel_tab_->add(position_button_);
}

void PanelPage::place_position(const int x, const int y, const int width) {
  if (position_button_ == nullptr) return;
  const int button_width = std::min(width, button_w(position_button_, 180));
  position_button_->resize(x + width - button_width, y, button_width, control_h());
}

Fl_Widget *PanelPage::position_control() const { return position_button_; }

} // namespace layerc::editor
