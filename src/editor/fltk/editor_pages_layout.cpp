#include "editor_pages.hpp"

#include "editor_layout_rules.hpp"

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

bool shown(const Fl_Widget *widget) noexcept { return widget != nullptr && widget->visible() != 0; }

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
  flow.place(title_, flow.x(), flow.y(), std::max(1, flow.width() - toggle_w - gap()), control_h());
  flow.place(advanced_, flow.x() + flow.width() - toggle_w, flow.y(), toggle_w, control_h());
  flow.skip(control_h() + kit::scaled(10));

  // Cap the path itself, not the path and both of its actions together.
  const int label_w = kit::scaled(96);
  const int browse_w = button_w(browse_, 88);
  const int choose_w = button_w(choose_running_, 150);
  const int actions_w = choose_w + gap() + (shown(browse_) ? browse_w + gap() : 0);
  const int cap = label_w + kit::metric(kit::Metric::field_cap) + actions_w;
  RowFlow fields(flow.x(), flow.y(), std::min(flow.width(), cap), flow.commit());
  if (!flow.messages()) fields.leave_out_messages();
  fields.label_column({name_, application_, folder_, window_class_}, label_w);
  if (shown(profile_id_)) {
    fields.pair(name_, profile_id_);
  } else {
    fields.row(name_);
    fields.row(profile_id_); // Hide the caption, too.
  }
  fields.row_with_buttons(application_, {{browse_, browse_w}, {choose_running_, choose_w}});

  const int indent = fields.label_width();
  if (shown(folder_note_)) {
    // Under its field, as a hint, and close to it.
    const int width = std::max(1, fields.width() - indent);
    const int height = wrapped_widget_text_height(folder_note_, width);
    const int note_gap = kit::scaled(4);
    fields.place(folder_note_, fields.x() + indent, fields.y() - gap() + note_gap, width, height);
    fields.skip(height + note_gap);
  }
  if (shown(exact_path_)) {
    const int check = check_w(exact_path_);
    const int beside =
        std::min(fields.width(), indent + kit::metric(kit::Metric::field_cap)) - check - gap();
    fields.place(exact_path_, fields.x(), fields.y(), check, control_h());
    if (beside >= kit::scaled(144)) {
      fields.place(exact_value_, fields.x() + check + gap(), fields.y(), beside, control_h());
    } else {
      fields.skip(row_pitch());
      fields.place(exact_value_, fields.x(), fields.y(), fields.width(), control_h());
    }
    fields.skip(row_pitch());
  }

  // The optional match criteria follow Application in keyboard order, on one
  // row unless that would squeeze the text edits.
  const int match_w = fields.width() - 2 * gap();
  const int folder_w = indent + kit::scaled(190);
  if (shown(folder_) && match_w - folder_w >= 2 * (label_w + kit::scaled(120))) {
    RowFlow folder(fields.x(), fields.y(), folder_w, fields.commit());
    if (!flow.messages()) folder.leave_out_messages();
    folder.label_column({folder_}, indent);
    folder.row(folder_);
    // Nothing is below the row, so its reason may use the whole width.
    if (fields.commit()) folder_->place_error_line(fields.width() - indent);
    RowFlow match(fields.x() + folder_w + gap(), fields.y(), fields.width() - folder_w - gap(),
                  fields.commit());
    match.label_column({window_class_});
    match.pair(window_class_, window_title_);
    fields.skip(std::max(folder.y(), match.y()) - fields.y());
  } else {
    fields.row(folder_);
    fields.pair(window_class_, window_title_);
  }
  flow.skip(fields.y() - flow.y());
}

// --- CooldownPage ---------------------------------------------------------

int CooldownPage::list_minimum(const bool messages) const {
  int buttons = row_pitch() + control_h();
  if (messages && shown(remove_reason_))
    buttons += kit::scaled(4) +
               wrapped_widget_text_height(
                   remove_reason_, std::max(button_w(add_button_, 150), button_w(remove_, 150)));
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

int CooldownPage::binding_text_width() const {
  return kit::field_text_width(*binding_, binding_->value());
}

bool CooldownPage::binding_row_stale() const {
  if (!shown(cooldown_fields_)) return false;
  const int floor_w = std::max(kit::scaled(binding_field_floor), binding_text_width());
  return (binding_room_ < floor_w) != binding_wrapped_;
}

void CooldownPage::place_fields(RowFlow &flow) {
  flow.heading(timing_heading_);
  flow.label_column({cooldown_name_, duration_, active_duration_, binding_, cooldown_id_, charges_,
                     retrigger_, recovery_, groups_},
                    kit::metric(kit::Metric::timing_label));
  const int number_w = kit::scaled(80);
  // The full rows end where the pairs under them do, past the field cap.
  flow.row(cooldown_name_, flow.width());
  // Keep the Active hint outside the pair. RowFlow wraps the pair as a unit
  // when the labels and field floors no longer fit, including at larger fonts.
  const int hint_w = kit::text_width(active_hint_->label()) + gap();
  RowFlow times(flow.x(), flow.y(), flow.width() - hint_w, flow.commit());
  if (!flow.messages()) times.leave_out_messages();
  times.label_column({duration_, active_duration_}, flow.label_width());
  times.pair(duration_, active_duration_, number_w);
  flow.skip(times.y() - flow.y());
  if (flow.commit()) {
    const int left = active_duration_->x() + active_duration_->w() + gap();
    active_hint_->resize(left, active_duration_->y(), std::max(0, flow.x() + flow.width() - left),
                         control_h());
  }
  const int button_gap = gap();
  const int key_w = button_w(capture_key_, 100);
  const int hid_w = shown(capture_hid_) ? button_w(capture_hid_, 60) : 0;
  const int buttons_w = key_w + hid_w + (hid_w > 0 ? button_gap : 0);
  // The buttons also leave the row when the field would cut its keys off. The
  // window's minimum width does not follow the keys, so its measure skips them.
  const int floor_w =
      std::max(kit::scaled(binding_field_floor), flow.messages() ? binding_text_width() : 0);
  const bool wrap =
      capture_buttons_wrap(flow.width(), flow.label_width(), buttons_w, button_gap, floor_w);
  if (flow.commit()) {
    binding_room_ = flow.width() - flow.label_width() - buttons_w - button_gap;
    binding_wrapped_ = wrap;
  }
  if (!wrap) {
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
  flow.pair(cooldown_id_, charges_);
  flow.pair(retrigger_, recovery_);
  flow.row(groups_, flow.width());
}

// --- BindingPage ----------------------------------------------------------

void BindingPage::place(RowFlow &flow) {
  const int add_w = std::max(button_w(add_key_button_, 100), button_w(add_mouse_button_, 100));
  const int remove_w = button_w(remove_button_, 124);
  flow.heading(heading_);
  const int list_w = flow.width() - remove_w - gap();
  const int row = kit::metric(kit::Metric::list_row);
  const int frame = 2 * kit::metric(kit::Metric::outline);
  // Keep Remove beside the selected row where the list stays readable. Limit
  // spare height so the add controls stay close even with a tall look slot.
  const bool beside = list_w >= kit::scaled(144);
  const auto controls = [&](RowFlow &rows) {
    if (!beside) {
      rows.place(remove_button_, rows.x(), rows.y(), std::min(rows.width(), remove_w), control_h());
      rows.skip(row_pitch());
    }
    rows.label_column({key_code_, mouse_button_}, kit::metric(kit::Metric::timing_label));
    rows.row_with_buttons(key_code_, {{add_key_button_, add_w}});
    rows.row_with_buttons(mouse_button_, {{add_mouse_button_, add_w}});
  };
  RowFlow rest(flow.x(), 0, flow.width(), false);
  controls(rest);
  const int room = flow.bottom() - flow.y() - gap() - rest.y();
  const int height = std::clamp(room, 2 * row + frame, 4 * row + frame);
  flow.place(bindings_, flow.x(), flow.y(), beside ? list_w : flow.width(), height);
  if (beside)
    flow.place(remove_button_, flow.x() + list_w + gap(), flow.y(), remove_w, control_h());
  flow.skip(height + gap());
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
    const int list_h = std::max(row_pitch() + control_h(), 2 * (kit::metric(kit::Metric::list_row) +
                                                                kit::metric(kit::Metric::outline)));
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
  flow.row(panel_name_, flow.width()); // As wide as the pairs below.
  flow.pair(layout_, style_);
  flow.pair(anchor_x_, anchor_y_);
  flow.pair(bar_width_, bar_height_, kit::scaled(80));
  // Keep each swatch next to its editable hex field, in creation order. The
  // Background column needs more room than Fill, so measure them separately.
  const std::array<Fl_Input *, 4> values{fill_, background_, border_, text_color_};
  const bool with_values = shown(fill_);
  const int hex_w = kit::metric(kit::Metric::color_hex_width);
  const auto swatch_w = [&](const std::size_t column) {
    return kit::color_button_label_padding(control_h()) +
           std::max(kit::text_width(color_buttons_[column]->label()),
                    kit::text_width(color_buttons_[column + 2]->label()));
  };
  const int left_min = swatch_w(0) + gap() + hex_w;
  const int right_min = swatch_w(1) + gap() + hex_w;
  const bool paired = !with_values || left_min + gap() + right_min <= flow.width();
  const int left_w =
      paired && with_values ? std::clamp(half, left_min, flow.width() - gap() - right_min) : half;
  for (std::size_t part = 0; part < color_buttons_.size(); ++part) {
    const bool right = paired && part % 2 == 1;
    const int offset = right ? left_w + gap() : 0;
    const int cell_w = !paired ? flow.width() : right ? flow.width() - offset : left_w;
    const int button = cell_w - (with_values ? gap() + hex_w : 0);
    flow.place(color_buttons_[part], flow.x() + offset, flow.y(), button, control_h());
    if (with_values)
      flow.place(values[part], flow.x() + offset + button + gap(), flow.y(), hex_w, control_h());
    if (!paired || right) flow.skip(row_pitch());
  }
  const int show_w = check_w(show_text_);
  const int hide_w = check_w(hide_ready_);
  const int drag_w = check_w(direct_drag_);
  const bool all_checks =
      shown(direct_drag_) && show_w + hide_w + drag_w + 2 * gap() <= flow.width();
  const bool one_row = all_checks || (show_w <= half && hide_w <= rest);
  flow.place(show_text_, flow.x(), flow.y(), std::min(show_w, flow.width()), control_h());
  if (!one_row) flow.skip(control_h());
  const int hide_x = all_checks ? flow.x() + show_w + gap() : one_row ? second : flow.x();
  flow.place(hide_ready_, hide_x, flow.y(), std::min(hide_w, flow.width()), control_h());
  if (shown(direct_drag_)) {
    if (!all_checks) flow.skip(control_h());
    flow.place(direct_drag_, all_checks ? hide_x + hide_w + gap() : flow.x(), flow.y(),
               std::min(drag_w, flow.width()), control_h());
  }
  flow.skip(control_h());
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
