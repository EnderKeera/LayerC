#include "editor_pages.hpp"

#include "../editor_layout_rules.hpp"

#include "editor_style.hpp"
#include "main_layout.hpp"
#include "kit/color_button.hpp"
#include "kit/number_field.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Output.H>
#include <FL/fl_draw.H>
#include <FL/Fl.H>

#include <algorithm>
#include <cmath>

namespace layerc::editor {
namespace {

int gap() { return kit::metric(kit::Metric::gap_dialog); }
int control_h() { return kit::metric(kit::Metric::control_height); }
int row_pitch() { return kit::metric(kit::Metric::row_pitch); }

bool shown(const Fl_Widget *widget) noexcept {
  return widget != nullptr && widget->visible() != 0;
}

} // namespace

// --- StatusPane -----------------------------------------------------------

int StatusPane::footer_height() const {
  return label_reserve(status_) + kit::scaled(38) + gap() + control_h();
}

void StatusPane::place_sidebar(const int x, const int y, const int width, const int height) {
  if (height <= 0)
    return;
  const int mark_w = kit::scaled(18);
  const int module_h = std::clamp(height / 3, kit::scaled(48), kit::scaled(96));
  const auto heading_height = [width, mark_w](const Fl_Widget *output) {
    if (!output) return 0;
    int w = std::max(1, width - mark_w), h = 0;
    output->measure_label(w, h);
    return std::max(label_reserve(output), h);
  };
  const int module_reserve = heading_height(module_status_);
  const int module_h_used = std::min(module_h, std::max(0, height - module_reserve));
  if (module_mark_ != nullptr)
    module_mark_->resize(x, y + module_reserve, mark_w, module_h_used);
  if (module_status_ != nullptr)
    module_status_->resize(x + mark_w, y + module_reserve, width - mark_w, module_h_used);
  const int daemon_reserve = heading_height(daemon_status_);
  const int daemon_y = y + module_reserve + module_h_used + gap();
  const int daemon_h = height - module_reserve - module_h_used - gap() - daemon_reserve;
  if (daemon_h <= 0)
    return;
  if (daemon_mark_ != nullptr)
    daemon_mark_->resize(x, daemon_y + daemon_reserve, mark_w, daemon_h);
  if (daemon_status_ != nullptr)
    daemon_status_->resize(x + mark_w, daemon_y + daemon_reserve, width - mark_w, daemon_h);
}

void StatusPane::place_footer(const int x, const int y, const int width) {
  const int mark_w = kit::scaled(18);
  const int status_y = y + label_reserve(status_);
  const int status_h = kit::scaled(38);
  if (status_mark_ != nullptr)
    status_mark_->resize(x, status_y, mark_w, status_h);
  if (status_ != nullptr)
    status_->resize(x + mark_w + gap(), status_y, width - mark_w - gap(), status_h);
  const int by = status_y + status_h + gap();
  int bx = x;
  const auto place_button = [&](Fl_Button *button, const int authored_w) {
    if (button == nullptr)
      return;
    const int w = kit::scaled(authored_w);
    button->resize(bx, by, w, control_h());
    bx += w + gap();
  };
  place_button(save_button_, 100);
  place_button(undo_button_, 80);
  place_button(redo_button_, 80);
  place_button(daemon_button_, 130);
  if (accessibility_status_ != nullptr)
    accessibility_status_->resize(bx, by, std::max(0, x + width - bx), control_h());
}

// --- ProfilePage ----------------------------------------------------------

void ProfilePage::place(RowFlow &flow) {
  Fl_Widget *id_field = profile_id_ != nullptr ? static_cast<Fl_Widget *>(profile_id_)
                                               : static_cast<Fl_Widget *>(profile_id_output_);
  flow.label_column({name_, id_field, application_, window_class_, window_title_});
  if (shown(id_field))
    flow.pair(name_, id_field);
  else
    flow.row(name_);
  flow.row_with_buttons(application_, {{browse_, kit::scaled(115)},
                                       {choose_running_, kit::scaled(120)}});
  flow.plain(exact_path_);
  flow.pair(window_class_, window_title_);
  if (note_ != nullptr) {
    const int h = wrapped_widget_text_height(note_, flow.width());
    flow.place(note_, flow.x(), flow.y(), flow.width(), h);
    flow.skip(h + gap());
  }
}

// --- CooldownPage ---------------------------------------------------------

int CooldownPage::list_region_minimum() const {
  const int buttons_h = control_h();
  const bool reason_shown = remove_reason_ != nullptr && remove_reason_->visible() != 0;
  const int trailing = reason_shown ? gap() + buttons_h : 0;
  return label_reserve(cooldowns_) + kit::scaled(84) + gap() + buttons_h + trailing;
}

void CooldownPage::place_list(const int x, const int y, const int width, const int height) {
  const int reserve = label_reserve(cooldowns_);
  const int buttons_h = control_h();
  const int reason_h = control_h();
  // A hidden Remove reason reclaims its row for the list; with it shown,
  // buttons + gap + reason stack exactly to the region bottom.
  const bool reason_shown = remove_reason_ != nullptr && remove_reason_->visible() != 0;
  const int trailing = reason_shown ? gap() + buttons_h : 0;
  const int list_h =
      std::max(kit::scaled(84), height - reserve - gap() - buttons_h - trailing);
  if (cooldowns_ != nullptr)
    cooldowns_->resize(x, y + reserve, width, list_h);
  const int by = y + reserve + list_h + gap();
  const int bw = kit::scaled(110);
  if (add_button_ != nullptr)
    add_button_->resize(x, by, bw, buttons_h);
  if (remove_ != nullptr)
    remove_->resize(x + bw + gap(), by, bw, buttons_h);
  if (remove_reason_ != nullptr)
    remove_reason_->resize(x, by + buttons_h + gap(), width, reason_h);
}

void CooldownPage::place_fields(RowFlow &flow) {
  flow.label_column({cooldown_name_, duration_, active_duration_, binding_, charges_, recovery_,
                     retrigger_, cooldown_id_, groups_});
  flow.row(cooldown_name_);
  flow.pair(duration_, active_duration_);
  const int hint_h = wrapped_widget_text_height(active_hint_, flow.width());
  flow.place(active_hint_, flow.x(), flow.y(), flow.width(), hint_h);
  flow.skip(hint_h + gap());
  const int button_gap = gap();
  const int key_w = kit::scaled(105);
  const int hid_w = capture_hid_ != nullptr && capture_hid_->visible() ? key_w : 0;
  const int buttons_w = key_w + hid_w + (hid_w > 0 ? button_gap : 0);
  if (!capture_buttons_wrap(flow.width(), flow.label_width(), buttons_w, button_gap,
                           kit::scaled(binding_field_floor))) {
    flow.row_with_buttons(binding_, {{capture_key_, key_w}, {capture_hid_, key_w}});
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
      flow.skip(kit::metric(kit::Metric::row_pitch));
      flow.place(capture_hid_, bx, flow.y(), hid_w, control_h());
    }
    flow.skip(kit::metric(kit::Metric::row_pitch));
  }
  flow.pair(charges_, recovery_);
  flow.pair(retrigger_, cooldown_id_);
  flow.block(groups_, control_h());
}

// --- BindingPage ----------------------------------------------------------

void BindingPage::place(RowFlow &flow) {
  flow.label_column({key_code_, mouse_button_});
  flow.row_with_buttons(key_code_, {{add_key_button_, kit::scaled(150)}});
  flow.row_with_buttons(mouse_button_, {{add_mouse_button_, kit::scaled(150)}});
  flow.plain(remove_button_, kit::scaled(160));
  flow.block_to_bottom(bindings_, kit::scaled(84));
}

// --- PanelPage ------------------------------------------------------------

void PanelPage::place(RowFlow &flow, const bool with_position) {
  flow.block(panels_, std::max(3 * text_line_height(panels_), kit::scaled(84)));
  if (add_button_ != nullptr)
    flow.place(add_button_, flow.x(), flow.y(), kit::scaled(90), control_h());
  if (remove_button_ != nullptr)
    flow.place(remove_button_, flow.x() + kit::scaled(90) + gap(), flow.y(), kit::scaled(90),
               control_h());
  flow.skip(row_pitch());
  if (with_position) {
    flow.plain(position_button_);
    flow.plain(direct_drag_);
  }
  if (flow.commit() && panel_fields_ != nullptr && flow.bottom() > flow.y())
    panel_fields_->resize(flow.x(), flow.y(), flow.width(), flow.bottom() - flow.y());

  RowFlow fields(flow.x(), flow.y(), flow.width(), flow.commit());
  fields.set_bottom(flow.bottom());
  fields.label_column({panel_name_, layout_, style_, anchor_x_, anchor_y_, bar_width_, bar_height_,
                       fill_, background_, border_, text_color_});
  fields.pair(panel_name_, layout_);
  fields.row(style_);
  fields.pair(anchor_x_, anchor_y_);
  fields.pair(bar_width_, bar_height_);
  fields.pair(fill_, background_);
  fields.pair(border_, text_color_);
  fields.button_row({color_buttons_[0], color_buttons_[1], color_buttons_[2], color_buttons_[3]});
  const int gap_d = gap();
  // A check button draws its box, a gap, then the label inside the widget;
  // the widget must be at least box + gap + measured label wide or the
  // caption clips under whatever follows it.
  auto check_required = [](Fl_Check_Button *widget) -> int {
    if (widget == nullptr || widget->label() == nullptr) return 0;
    fl_font(widget->labelfont(), widget->labelsize());
    const int label_w = static_cast<int>(std::ceil(fl_width(widget->label())));
    return kit::metric(kit::Metric::checkbox) + gap() + label_w + Fl::box_dw(widget->box());
  };
  const int show_w = check_required(show_text_);
  const int colours_w =
      colours_button_ != nullptr
          ? std::max(label_text_width(colours_button_) + Fl::box_dw(colours_button_->box()) +
                         kit::metric(kit::Metric::button_text_pad) * 2,
                     kit::metric(kit::Metric::button_min_width))
          : 0;
  const int hide_w = check_required(hide_ready_);
  const int check_y = fields.y();
  if (show_text_ != nullptr)
    fields.place(show_text_, fields.x(), check_y, show_w, control_h());
  if (colours_button_ != nullptr)
    fields.place(colours_button_, fields.x() + show_w + gap_d, check_y, colours_w, control_h());
  bool hide_below = false;
  if (hide_ready_ != nullptr) {
    const int hide_x = fields.x() + show_w + gap_d + colours_w + gap_d;
    if (hide_x + hide_w <= fields.x() + fields.width()) {
      fields.place(hide_ready_, hide_x, check_y, hide_w, control_h());
    } else {
      hide_below = true;
      fields.place(hide_ready_, fields.x(), check_y + row_pitch(),
                   std::min(hide_w, fields.width()), control_h());
    }
  }
  fields.skip(row_pitch() * (hide_below ? 2 : 1));
  // The drag hint and the contrast line come last in the look slot, after
  // the Show bar text / Colors / Hide bars when ready row. The hint's
  // height is its measured wrapped height at the slot width (no fixed
  // minimum) in both passes so measure and placement agree.
  const int hint_h = wrapped_widget_text_height(drag_hint_, fields.width());
  fields.place(drag_hint_, fields.x(), fields.y(), fields.width(), hint_h);
  fields.skip(hint_h + gap());
  const int mark_w = kit::scaled(18);
  const int text_w = std::max(0, fields.width() - mark_w - gap());
  const int contrast_h = wrapped_widget_text_height(contrast_line_, text_w);
  fields.place(contrast_mark_, fields.x(), fields.y(), mark_w, text_line_height(contrast_line_));
  fields.place(contrast_line_, fields.x() + mark_w + gap(), fields.y(), text_w, contrast_h);
  if (shown(contrast_line_)) fields.skip(contrast_h + gap());

  flow.skip(fields.y() - flow.y());
}

void PanelPage::place_position(const int x, const int y, const int width) {
  if (position_button_ != nullptr)
    position_button_->resize(x, y, width, control_h());
  if (shown(direct_drag_))
    direct_drag_->resize(x, y + row_pitch(), width, control_h());
}

} // namespace layerc::editor
