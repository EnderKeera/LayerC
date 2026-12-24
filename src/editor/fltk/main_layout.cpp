#include "main_layout.hpp"

#include "editor_app.hpp"
#include "../editor_layout_rules.hpp"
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

int measured_label_width(const Fl_Widget *widget) {
  if (widget == nullptr || widget->label() == nullptr || widget->label()[0] == '\0')
    return 0;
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

void resize_group(Fl_Group *group, const int x, const int y, const int w, const int h) {
  if (group == nullptr)
    return;
  group->resize(x, y, w, h);
  group->copy_label("");
}

} // namespace

int label_reserve(const Fl_Widget *widget) {
  if (widget == nullptr || widget->label() == nullptr || widget->label()[0] == '\0')
    return 0;
  fl_font(widget->labelfont(), widget->labelsize());
  return fl_height() + 2;
}

int label_text_width(const Fl_Widget *widget) {
  return measured_label_width(widget);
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
  if (widget == nullptr || widget->label() == nullptr)
    return 0;
  fl_font(widget->labelfont(), widget->labelsize());
  int w = std::max(1, width - Fl::box_dw(widget->box()));
  int h = 0;
  fl_measure(widget->label(), w, h, FL_ALIGN_WRAP);
  return h + Fl::box_dh(widget->box());
}

RowFlow::RowFlow(const int x, const int y, const int width, const bool commit)
    : x_(x), y_(y), width_(width), commit_(commit) {}

void RowFlow::label_column(const std::initializer_list<Fl_Widget *> fields) {
  int widest = 0;
  for (const Fl_Widget *field : fields)
    if (shown(field))
      widest = std::max(widest, measured_label_width(field));
  label_col_ =
      widest > 0 ? std::min(width_ / 2, widest + kit::metric(kit::Metric::gap_dialog)) : 0;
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
void place_field_error_line(Fl_Widget *field) {
  if (auto *number = dynamic_cast<kit::NumberField *>(field))
    number->place_error_line();
}

// Extra advance so a field's error line, painted below it, never reaches the
// next row: the error height beyond the clearance the row already leaves.
// Reserved whether or not an error is shown, so both passes agree.
int error_reserve(const Fl_Widget *field, const int clearance) {
  const auto *number = dynamic_cast<const kit::NumberField *>(field);
  return number ? std::max(0, number->error_height() - clearance) : 0;
}

// The space a row_pitch advance leaves below a field of this height.
int row_clearance(const int height) {
  return kit::metric(kit::Metric::row_pitch) - height;
}
} // namespace

void RowFlow::row(Fl_Widget *field, const int field_w) {
  if (!shown(field))
    return;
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
    if (commit_) {
      field->align(FL_ALIGN_TOP_LEFT);
      field->resize(x_, y_ + reserve, w, field_height(field));
      place_field_error_line(field);
    }
    y_ += reserve + field_height(field) + gap + error_reserve(field, gap);
    return;
  }
  const int available = width_ - label_col_;
  const int w = field_w > 0 ? std::min(field_w, available)
                            : std::min(available, kit::metric(kit::Metric::field_cap));
  if (commit_) {
    field->align(FL_ALIGN_LEFT);
    field->resize(x_ + label_col_, y_, w, field_height(field));
    place_field_error_line(field);
  }
  y_ += kit::metric(kit::Metric::row_pitch) +
        error_reserve(field, row_clearance(field_height(field)));
}

void RowFlow::row_with_buttons(Fl_Widget *field,
                               const std::initializer_list<std::pair<Fl_Widget *, int>> buttons) {
  if (!shown(field))
    return;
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
  if (commit_) {
    field->align(above ? FL_ALIGN_TOP_LEFT : FL_ALIGN_LEFT);
    field->resize(x_ + indent, y_, wrap || above ? width_ - indent : field_w, height);
    place_field_error_line(field);
  }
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

void RowFlow::pair(Fl_Widget *left, Fl_Widget *right) {
  if (!shown(left) && !shown(right))
    return;
  const int gap = kit::metric(kit::Metric::gap_main);
  const int half = (width_ - gap) / 2;
  const int floor_w = kit::scaled(binding_field_floor);
  const auto fits = [&](Fl_Widget *field, int available) {
    if (!shown(field)) return true;
    if (inline_label(field))
      return kit::check_label_offset() + measured_label_width(field) <= available;
    const auto *choice = dynamic_cast<const Fl_Choice *>(field);
    const int minimum = choice ? std::max(floor_w, choice_width(*choice)) : floor_w;
    return measured_label_width(field) + kit::metric(kit::Metric::gap_dialog) + minimum <= available;
  };
  if (!fits(left, half) || !fits(right, half - gap)) {
    row(left);
    row(right);
    return;
  }
  const auto column = [&](Fl_Widget *field) {
    if (inline_label(field)) return 0;
    return shown(field) ? measured_label_width(field) + kit::metric(kit::Metric::gap_dialog) : 0;
  };
  const int lc_left = column(left);
  const int lc_right = column(right);
  if (commit_) {
    if (shown(left)) {
      left->align(inline_label(left) ? FL_ALIGN_LEFT | FL_ALIGN_INSIDE : FL_ALIGN_LEFT);
      left->resize(x_ + lc_left, y_, half - lc_left, field_height(left));
      place_field_error_line(left);
    }
    if (shown(right)) {
      right->align(inline_label(right) ? FL_ALIGN_LEFT | FL_ALIGN_INSIDE : FL_ALIGN_LEFT);
      right->resize(x_ + half + gap + lc_right, y_, half - gap - lc_right, field_height(right));
      place_field_error_line(right);
    }
  }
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
  if (commit_) place(widget, x_, y_ + reserve, width_, height);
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

// The main window's rows measured at one client width, moving nothing.
struct MainMeasure {
  int sidebar_w{}, detail_left{}, row_w{}, slot_w{}, probe_w{};
  bool wide{}, two_columns{};
  int min_list{}, fields_h{}, slot1_h{}, visual_h{}, panel_h{}, top_h{}, settings_h{};
  int list_top{}, detail_h{};

  [[nodiscard]] static MainMeasure at(EditorApp &app, int width);
};

MainMeasure MainMeasure::at(EditorApp &app, const int width) {
  const int margin = kit::metric(kit::Metric::margin);
  const int gap_main = kit::metric(kit::Metric::gap_main);
  const int section_gap = kit::metric(kit::Metric::section_gap);
  MainMeasure m;
  m.min_list = app.cooldown_page_->list_region_minimum();
  m.sidebar_w = std::clamp(width / 5, kit::metric(kit::Metric::sidebar_min),
                           kit::metric(kit::Metric::sidebar_max));
  m.detail_left = margin + m.sidebar_w + gap_main;
  m.row_w = width - m.detail_left - margin;
  if (m.row_w <= 0) return m;

  m.slot_w = main_slot_width(width, margin, m.detail_left, gap_main);
  m.wide = main_layout_wide(width, m.slot_w, kit::metric(kit::Metric::preview_from),
                            kit::metric(kit::Metric::slot_min));
  if (m.wide) {
    // The preview corner shows the default Actual size strip and the
    // position controls need their row under it; keep the list region at
    // least twice the strip height plus that row (bounded: the default
    // bar only, enlarged bars keep their existing growth behavior).
    // Both overlay paddings belong to the default one-bar strip height
    // (panel_geometry adds them; spelled out here to avoid allocation).
    const int strip_h = static_cast<int>(core::BarAppearance{}.height) +
                        2 * core::overlay_metrics.padding +
                        kit::metric(kit::Metric::profile_row) +
                        kit::metric(kit::Metric::gap_dialog);
    m.min_list = std::max(m.min_list, 2 * strip_h + section_gap +
                                          kit::metric(kit::Metric::row_pitch) +
                                          kit::metric(kit::Metric::control_height));
  }
  m.two_columns = !m.wide && m.row_w - gap_main >= kit::scaled(480);
  m.probe_w = m.wide ? m.slot_w : (m.two_columns ? (m.row_w - gap_main) / 2 : m.row_w);

  const auto measure = [](const int w, auto &&place_into) {
    RowFlow flow(0, 0, w, false);
    place_into(flow);
    return flow.y();
  };
  // A hidden slot group (a non-cooldown panel item is selected) takes no
  // room in either pass; its widgets keep their values untouched.
  const auto shown = [](const Fl_Group *group) { return group != nullptr && group->visible() != 0; };
  if (shown(app.cooldown_page_->fields_group()))
    m.fields_h = measure(m.probe_w, [&](RowFlow &f) { app.cooldown_page_->place_fields(f); });
  m.slot1_h = m.fields_h;
  if (shown(app.binding_page_->group()))
    m.slot1_h += section_gap + measure(m.probe_w, [&](RowFlow &f) { app.binding_page_->place(f); });
  if (shown(app.visual->group()))
    m.visual_h = measure(m.probe_w, [&](RowFlow &f) { app.visual->place(f); });
  m.panel_h = measure(m.probe_w, [&](RowFlow &f) { app.panel_page_->place(f, !m.wide); });
  m.top_h = measure(m.row_w, [&](RowFlow &f) { app.profile_page_->place(f); });

  if (m.wide)
    m.settings_h = std::max({m.slot1_h, m.visual_h, m.panel_h});
  else if (m.two_columns)
    m.settings_h = std::max(m.slot1_h + section_gap + m.visual_h, m.panel_h);
  else
    m.settings_h = m.slot1_h + section_gap + m.visual_h + section_gap + m.panel_h;

  m.list_top = margin + m.top_h + section_gap;
  m.detail_h = m.list_top + m.min_list + gap_main + m.settings_h + section_gap +
               app.status_pane_->footer_height() + margin;
  return m;
}

int layout_main_window(EditorApp &app) {
  Fl_Scroll *content = app.content;
  if (content == nullptr)
    return 0;
  // The menu strip and the scroll viewport share one body-scaled height, so
  // a body or Text size change keeps the strip and viewport consistent.
  const int bar_h = EditorMenus::bar_height();
  if (app.menus != nullptr)
    app.menus->bar().resize(0, 0, app.window.w(), bar_h);
  content->resize(0, bar_h, app.window.w(), std::max(0, app.window.h() - bar_h));
  const int ox = content->x() - content->xposition();
  const int oy = content->y() - content->yposition();
  const int margin = kit::metric(kit::Metric::margin);
  const int gap_main = kit::metric(kit::Metric::gap_main);
  const int section_gap = kit::metric(kit::Metric::section_gap);
  const int control_h = kit::metric(kit::Metric::control_height);
  const int row_pitch = kit::metric(kit::Metric::row_pitch);

  const int narrow_w = kit::scaled(main_client_min_width);
  const int vw = std::max(content->w(), narrow_w);
  const int vh = content->h();
  const auto size = MainMeasure::at(app, vw);
  if (size.row_w <= 0)
    return vh;
  app.window.set_stacked_height(
      bar_h + (vw == narrow_w ? size : MainMeasure::at(app, narrow_w)).detail_h);
  const auto [sidebar_w, detail_left, row_w, slot_w3, probe_w, wide, two_columns, min_list,
              fields_h, slot1_h, visual_h, panel_h, top_h, settings_h, list_top, detail_h] = size;

  ProfilePage &profile = *app.profile_page_;
  CooldownPage &cooldown = *app.cooldown_page_;
  BindingPage &binding = *app.binding_page_;
  PanelPage &panel = *app.panel_page_;
  StatusPane &status = *app.status_pane_;
  LinuxVisualEditor &visual = *app.visual;

  const bool binding_shown =
      binding.group() != nullptr && binding.group()->visible() != 0;

  const bool fields_shown =
      cooldown.fields_group() != nullptr && cooldown.fields_group()->visible() != 0;
  const bool visual_shown =
      visual.group() != nullptr && visual.group()->visible() != 0;

  const int footer_h = status.footer_height();
  const int sidebar_needed = margin + control_h + section_gap + label_reserve(app.profiles) +
                             kit::scaled(84) + section_gap +
                             panel.items().minimum_height(sidebar_w) + section_gap +
                             control_h * 2 + section_gap + row_pitch * 2 + section_gap +
                             row_pitch * 3;
  const int needed_h =
      std::max(detail_h, sidebar_needed + section_gap + footer_h + margin);
  const int content_h = std::max(vh, needed_h);
  const int footer_top = content_h - margin - footer_h;
  const int settings_top =
      main_groups_top(list_top, min_list, gap_main, footer_top - section_gap, settings_h);
  const int settings_bottom = settings_top + settings_h;
  const int list_bottom = settings_top - gap_main;
  const int list_h = list_bottom - list_top;

  if (app.scroll_origin_ != nullptr)
    app.scroll_origin_->resize(ox, oy, 1, 1);

  // Sidebar: profile commands, the profiles list, then the status panes.
  {
    const int sx = margin + ox;
    const int sy = margin + oy;
    const int third = (sidebar_w - section_gap * 2) / 3;
    if (app.new_profile_button_ != nullptr)
      app.new_profile_button_->resize(sx, sy, third, control_h);
    if (app.duplicate_profile_button_ != nullptr)
      app.duplicate_profile_button_->resize(sx + third + section_gap, sy, third, control_h);
    if (app.delete_profile_button_ != nullptr)
      app.delete_profile_button_->resize(sx + (third + section_gap) * 2, sy,
                                         sidebar_w - (third + section_gap) * 2, control_h);
    const int browsers_top = sy + control_h + section_gap;
    const int reserve = label_reserve(app.profiles);
    const int below = section_gap + control_h * 2 + section_gap + row_pitch * 2 + section_gap +
                      row_pitch * 3;
    const int items_min = panel.items().minimum_height(sidebar_w);
    const int avail = footer_top + oy - section_gap - below - browsers_top - reserve;
    const int extra = avail - kit::scaled(84) - section_gap - items_min;
    const int browser_h = kit::scaled(84) + std::max(0, extra / 2);
    const int items_h = items_min + std::max(0, extra - std::max(0, extra / 2));
    if (app.profiles != nullptr)
      app.profiles->resize(sx, browsers_top + reserve, sidebar_w, browser_h);
    const int items_top = browsers_top + reserve + browser_h + section_gap;
    panel.items().place(sx, items_top, sidebar_w, items_h);
    const int panes_top = items_top + items_h + section_gap;
    status.place_sidebar(sx, panes_top, sidebar_w, footer_top + oy - section_gap - panes_top);
  }

  // Top band: the profile fields.
  resize_group(profile.group(), detail_left + ox, margin + oy, row_w, top_h);
  {
    RowFlow flow(detail_left + ox, margin + oy, row_w, true);
    profile.place(flow);
  }

  // Cooldown list row and, while wide, the preview corner.
  const int list_w = wide ? slot_w3 * 2 + gap_main
                          : (two_columns ? probe_w : std::min(row_w, kit::scaled(560)));
  resize_group(cooldown.group(), detail_left + ox, list_top + oy,
               std::max(list_w, probe_w),
               (wide ? settings_bottom : settings_top + slot1_h) - list_top);
  cooldown.place_list(detail_left + ox, list_top + oy, list_w, list_h);
  // While wide, Position on window and Direct drag sit under the preview and
  // the panel group grows up to hold them (placed after the group's resize,
  // which would otherwise move them with it).
  // The two rows end at the list's bottom edge, so they never reach slot 3.
  const int position_top = list_top + list_h - (row_pitch + control_h);
  if (app.preview != nullptr) {
    const int preview_w = wide ? slot_w3 : 0;
    const int preview_x = detail_left + list_w + gap_main + ox;
    app.preview->resize(preview_x, list_top + oy, preview_w,
                        std::max(0, position_top - section_gap - list_top));
    if (wide)
      app.preview->show();
    else
      app.preview->hide();
  }

  // Settings slots.
  int slot1_x = detail_left;
  int slot1_w = probe_w;
  int slot2_x = detail_left;
  int slot2_w = probe_w;
  int slot2_top = settings_top;
  int slot2_h = visual_h;
  int slot3_x = detail_left;
  int slot3_w = probe_w;
  int slot3_top = settings_top;
  int slot3_h = panel_h;
  if (wide) {
    slot1_w = slot2_w = slot3_w = slot_w3;
    slot2_x = detail_left + slot_w3 + gap_main;
    slot3_x = detail_left + (slot_w3 + gap_main) * 2;
    slot2_h = settings_h;
    slot3_h = settings_h;
  } else if (two_columns) {
    slot3_x = detail_left + probe_w + gap_main;
    slot2_top = settings_top + slot1_h + section_gap;
    slot3_h = settings_h;
  } else {
    slot2_top = settings_top + slot1_h + section_gap;
    slot3_top = slot2_top + slot2_h + section_gap;
  }

  { // Slot 1: cooldown fields, then the binding list while advanced shows.
    resize_group(cooldown.fields_group(), slot1_x + ox, settings_top + oy, slot1_w, fields_h);
    if (fields_shown) {
      RowFlow flow(slot1_x + ox, settings_top + oy, slot1_w, true);
      cooldown.place_fields(flow);
    }
    if (binding_shown) {
      binding.group()->show();
      const int bind_top = settings_top + fields_h + section_gap;
      const int bind_bottom = wide ? settings_bottom : settings_top + slot1_h;
      resize_group(binding.group(), slot1_x + ox, bind_top + oy, slot1_w, bind_bottom - bind_top);
      RowFlow bind(slot1_x + ox, bind_top + oy, slot1_w, true);
      bind.set_bottom(bind_bottom + oy);
      binding.place(bind);
    } else {
      binding.group()->hide();
      resize_group(binding.group(), slot1_x + ox, settings_top + fields_h + oy, slot1_w, 0);
    }
  }

  // Slot 2: the visual trigger group.
  resize_group(visual.group(), slot2_x + ox, slot2_top + oy, slot2_w,
               visual_shown ? slot2_h : 0);
  if (visual_shown) {
    RowFlow flow(slot2_x + ox, slot2_top + oy, slot2_w, true);
    flow.set_bottom(slot2_top + slot2_h + oy);
    visual.place(flow);
  }

  // Slot 3: panels, their fields and the panel items.
  const int panel_top =
      wide && app.preview != nullptr ? std::min(position_top, slot3_top) : slot3_top;
  resize_group(panel.group(), slot3_x + ox, panel_top + oy, slot3_w,
               slot3_top + slot3_h - panel_top);
  {
    RowFlow flow(slot3_x + ox, slot3_top + oy, slot3_w, true);
    flow.set_bottom(slot3_top + slot3_h + oy);
    panel.place(flow, !wide);
  }
  if (wide && app.preview != nullptr)
    panel.place_position(slot3_x + ox, position_top + oy, slot3_w);

  status.place_footer(detail_left + ox, footer_top + oy, row_w);
  // FLTK keeps a stale (possibly negative) scroll offset when the window
  // grows after scrolling; clamp to the laid-out range so no blank band
  // appears above the content.
  {
    int laid_w = 0;
    int laid_h = content_h;
    for (int i = 0; i < content->children(); ++i) {
      const Fl_Widget *child = content->child(i);
      laid_w = std::max(laid_w, child->x() + child->w() - content->x() +
                                    content->xposition());
      laid_h = std::max(laid_h, child->y() + child->h() - content->y() +
                                    content->yposition());
    }
    const int max_x = std::max(0, laid_w - vw);
    const int max_y = std::max(0, laid_h - vh);
    content->scroll_to(std::clamp(content->xposition(), 0, max_x),
                       std::clamp(content->yposition(), 0, max_y));
  }
  return needed_h;
}

void EditorWindow::check_viewport(void *data) {
  auto &win = *static_cast<EditorWindow *>(data);
  // A minimized window has no place on a screen; fit it once it is restored.
  if (win.shown() && !win.visible()) return;
  if (!win.shown() || win.maximize_active() || win.fullscreen_active()) {
    win.fitted_screen_ = -1;
    return;
  }
  const int screen = win.screen_num();
  const float scale = Fl::screen_scale(screen);
  const bool kept = std::exchange(win.keep_place_, false);
  const bool moved = !kept && (screen != win.fitted_screen_ || scale != win.fitted_scale_);
  if (!moved && !kept && win.stacked_height_ == win.fitted_stacked_height_) return;
  win.fitted_screen_ = screen;
  win.fitted_scale_ = scale;
  win.fitted_stacked_height_ = win.stacked_height_;

  // FLTK keeps the logical client size on zoom, even if the frame no longer
  // fits. Measure decorations after mapping, outside the resize callback.
  int x{}, y{}, width{}, height{};
  Fl::screen_work_area(x, y, width, height, screen);
  const int frame_w = std::max(0, win.decorated_w() - win.w());
  const int frame_h = std::max(0, win.decorated_h() - win.h());
  const int left = x + frame_w / 2;
  const int top = y + std::max(0, frame_h - frame_w / 2);
  const int available_w = std::max(1, width - frame_w);
  const int available_h = std::max(1, height - frame_h);
  // Room for three slots even beside the widest sidebar.
  const int wide_w = std::max(kit::metric(kit::Metric::preview_from),
                              kit::metric(kit::Metric::margin) * 2 +
                                  kit::metric(kit::Metric::sidebar_max) +
                                  kit::metric(kit::Metric::gap_main) * 3 +
                                  kit::metric(kit::Metric::slot_min) * 3);
  const int min_w = main_minimum_width(kit::scaled(main_client_min_width), win.stacked_height_,
                                       wide_w, available_w, available_h);
  const int min_h = std::min(available_h, kit::scaled(main_client_min_height));
  if (!moved && !kept && min_w == win.fitted_min_width_) return;
  win.fitted_min_width_ = min_w;
  win.size_range(min_w, min_h);
  // New content only widens a window that is now too narrow. One the user
  // spread over two screens stays as it is.
  if (!moved && win.w() >= min_w && win.h() >= min_h) return;
  const int w = std::clamp(win.w(), min_w, available_w);
  const int h = std::clamp(win.h(), min_h, available_h);
  const int new_x = std::clamp(win.x(), left, left + available_w - w);
  const int new_y = std::clamp(win.y(), top, top + available_h - h);
  if (w != win.w() || h != win.h() || new_x != win.x() || new_y != win.y())
    win.resize(new_x, new_y, w, h);
}

void EditorApp::relayout_main() {
  const int needed = layout_main_window(*this);
  EditorWindow &win = window;
  const int viewport_h = win.h() - EditorMenus::bar_height();
  const int delta = needed - viewport_h;
  if (delta <= 0)
    return;
  int work_x = 0, work_y = 0, work_w = 0, work_h = 0;
  Fl::screen_work_area(work_x, work_y, work_w, work_h, win.screen_num());
  const int decorations = win.decorated_h() - win.h();
  const int max_h = std::max(win.h(), work_h - decorations);
  const int want_h = std::min(win.h() + delta, max_h);
  if (want_h > win.h()) {
    // Keep the grown frame inside the work area: move the window up when its
    // bottom edge would leave the screen, never above the work-area top.
    const int frame_side = std::max(0, (win.decorated_w() - win.w()) / 2);
    const int frame_top = std::max(0, decorations - frame_side);
    const int lowest_y = work_y + work_h - frame_side - want_h;
    const int new_y = std::max(work_y + frame_top, std::min(win.y(), lowest_y));
    win.resize(win.x(), new_y, win.w(), want_h);
    // Growing the window resizes the Fl_Scroll, and FLTK's resize handling
    // can leave a negative scroll offset; clamp again to the laid extent.
    if (content != nullptr) {
      int laid_w = 0, laid_h = 0;
      for (int i = 0; i < content->children(); ++i) {
        const Fl_Widget *child = content->child(i);
        laid_w = std::max(laid_w, child->x() + child->w() - content->x() +
                                      content->xposition());
        laid_h = std::max(laid_h, child->y() + child->h() - content->y() +
                                      content->yposition());
      }
      content->scroll_to(
          std::clamp(content->xposition(), 0,
                     std::max(0, laid_w - content->w())),
          std::clamp(content->yposition(), 0,
                     std::max(0, laid_h - content->h())));
    }
  }
}

} // namespace layerc::editor
