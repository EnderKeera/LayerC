#include "panel_items_controls.hpp"
#include "accessible_widgets.hpp"
#include "editor_menus.hpp"
#include "kit/access_keys.hpp"
#include "editor_pages.hpp"
#include "panel_item_dialog.hpp"
#include "panel_items.hpp"
#include "editor_app.hpp"
#include "prompt_dialog.hpp"
#include "layerc/core/panel_presentation.hpp"
#include "kit/keyed_list_browser.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>


namespace layerc::editor {
namespace {
core::OverlayItem row_item(const core::Panel &panel, const std::size_t row) {
  if (panel.items) return (*panel.items)[row];
  return {.id = core::legacy_item_id(row), .label = std::nullopt,
          .content = core::CooldownItem{panel.cooldown_ids[row]}, .extra_fields = {}};
}
std::size_t row_count(const core::Panel &panel) {
  return panel.items ? panel.items->size() : panel.cooldown_ids.size();
}

constexpr std::string_view opaque_reason =
    "This item kind is kept as it is and can't be edited here.";
constexpr std::string_view last_reason = "A panel needs at least one item.";

// The line under the list: each disabled action's reason, in action order.
std::string reason_line(const bool full, const bool opaque, const bool last) {
  std::string line;
  const auto add = [&](const bool shown, const std::string_view reason) {
    if (!shown) return;
    if (!line.empty()) line += ' ';
    line += reason;
  };
  add(full, "A panel holds at most " + std::to_string(core::max_overlay_items_per_panel) +
                " items.");
  add(opaque, opaque_reason);
  add(last, last_reason);
  return line;
}

// The height of `text` wrapped as `widget` draws an inside label
// (Fl_Widget::draw_label insets a left-aligned label by 3 px a side).
int wrapped_label_height(const Fl_Widget &widget, const std::string &text,
                         const int outer_width) {
  int width = outer_width - Fl::box_dw(widget.box());
  if (width > 11 && (widget.align() & (FL_ALIGN_LEFT | FL_ALIGN_RIGHT)) != 0) width -= 6;
  int height = 0;
  fl_font(widget.labelfont(), widget.labelsize());
  fl_measure(text.c_str(), width, height, 0);
  return height;
}
} // namespace

// The panel items list: right-click and Shift+F10/Menu open the shared
// item commands for the clicked or focused row (see EditorMenus). F2 and a
// double-click edit the row, and Del removes it.
class PanelItemsControls::ItemBrowser final : public kit::KeyedListBrowser {
public:
  ItemBrowser(const int x, const int y, const int width, const int height,
              const char *label, PanelItemsControls &owner)
      : kit::KeyedListBrowser(x, y, width, height, label), owner_(owner) {}
  int handle(const int event) override {
    const bool keyboard = event == FL_KEYDOWN && Fl::focus() == this && active_r();
    const bool pointer = event == FL_PUSH && Fl::event_button() == FL_RIGHT_MOUSE && active_r();
    if ((event == FL_PUSH || event == FL_RELEASE) && Fl::event_button() == FL_LEFT_MOUSE && active_r())
      return left_button(event);
    // The list can outlive its page while the window closes and still gets
    // focus and leave events then, so the owner is read only past this point.
    if (!keyboard && !pointer) return kit::KeyedListBrowser::handle(event);
    auto &app = owner_.app_;
    if (keyboard) {
      if (const auto *item = focused_context_shortcut(EditorMenuContext::panel_items)) {
        if (item->command) {
          if (value() > 0 && value() <= size()) run_command(app, *item->command);
          return 1;
        }
      } else {
        const int key = Fl::event_key();
        const bool plain = !Fl::event_state(FL_SHIFT | FL_CTRL | FL_ALT | FL_META);
        if (!plain || (key != FL_F + 2 && key != FL_Delete))
          return kit::KeyedListBrowser::handle(event);
        // Taken even when the button is disabled: F2 would otherwise go on to
        // the window and rename the cooldown.
        run_command(app, key == FL_Delete ? EditorCommand::remove_item : EditorCommand::edit_item);
        return 1;
      }
    }
    // One pin/select/refusal path for both entry points: pin the target
    // row's full key and the panel before selecting; a refused or
    // retargeted selection (even for the same row) opens nothing. A
    // blank pointer pins the current value without targeting any row.
    const int clicked = pointer ? row_at(Fl::event_x(), Fl::event_y()) : value();
    const bool has_target = clicked > 0 && clicked <= size();
    const int pinned_value = has_target ? clicked : value();
    const std::string pinned_key = pinned_value > 0 ? row_key(pinned_value) : std::string{};
    const std::string pinned_panel = app.selected_panel();
    const auto pinned_index = app.panel_index();
    if (pointer && has_target) value(clicked);
    if (!owner_.select() || !pinned_index || app.panel_index() != pinned_index ||
        app.selected_panel() != pinned_panel || value() != pinned_value ||
        (pinned_value > 0 && (pinned_value > size() || row_key(pinned_value) != pinned_key)))
      return 1;
    if (keyboard) {
      if (auto *window = top_window()) kit::show_access_key_cues(*window);
      app.show_context_menu(EditorMenuContext::panel_items, has_target,
                            context_anchor(*this, pinned_value), this);
    } else
      app.show_context_menu(EditorMenuContext::panel_items, has_target, std::nullopt, this);
    return 1;
  }

private:
  // The dialog opens on the release, when no press is left to finish.
  int left_button(const int event) {
    const int row = row_at(Fl::event_x(), Fl::event_y());
    const int pressed = std::exchange(
        double_clicked_, event == FL_PUSH && Fl::event_clicks() == 1 ? row : 0);
    Fl_Widget_Tracker alive(this);
    const int handled = kit::KeyedListBrowser::handle(event);
    // A refused selection has put the former row back.
    if (alive.exists() && event == FL_RELEASE && pressed > 0 && row == pressed && value() == row)
      run_command(owner_.app_, EditorCommand::edit_item);
    return handled;
  }

  PanelItemsControls &owner_;
  int double_clicked_{};
};

void PanelItemsControls::build(const int top, const int bottom) {
  group_ = new Fl_Group(495, top, 540, bottom - top);
  group_->begin();
  // Created in focus order, then laid out from their measured text.
  items_ = new ItemBrowser(500, top, 355, 0, "Panel items (ordered)", *this);
  items_->align(FL_ALIGN_TOP_LEFT);
  items_->has_scrollbar(Fl_Browser_::VERTICAL);
  reason_ = make_disabled_reason(500, top, 355, 0);
  items_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemsControls *>(data)->select();
  }, this);
  const auto button = [&](const char *label) {
    auto *value = new Fl_Button(500, top, 80, kit::metric(kit::Metric::control_height), label);
    value->labelsize(FL_NORMAL_SIZE);
    return value;
  };
  add_ = button("Add item...");
  edit_ = button("Edit item...");
  remove_ = button("Remove item...");
  up_ = button("Move up");
  down_ = button("Move down");
  add_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemsControls *>(data)->edit(true);
  }, this);
  edit_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemsControls *>(data)->edit(false);
  }, this);
  remove_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemsControls *>(data)->remove();
  }, this);
  up_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemsControls *>(data)->move(-1);
  }, this);
  down_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemsControls *>(data)->move(1);
  }, this);
  group_->end();

  // FLTK draws a top label at the bottom of the space between the group's top
  // and the list, so that space is one group gap plus the label's own height
  // at the current text size (DesignSystem.md, Spacing).
  int label_width = 0, line_height = 0;
  items_->measure_label(label_width, line_height);
  const int band = top + kit::metric(kit::Metric::gap_dialog);
  // Two action columns at the group's right edge, each as wide as the widest
  // caption inside its box (80 px as authored, never narrower).
  int column = 80;
  for (const auto *action : {add_, edit_, remove_, up_, down_}) {
    int width = 0, height = 0;
    action->measure_label(width, height);
    column = std::max(column, width + Fl::box_dw(action->box()) + 6);
  }
  const int second = group_->x() + group_->w() - 5 - column;
  const int first = second - 5 - column;
  const int pitch = kit::metric(kit::Metric::control_height) + kit::metric(kit::Metric::gap_dialog);
  const auto place = [&](Fl_Button *action, const int x, const int y) {
    action->resize(x, y, column, kit::metric(kit::Metric::control_height));
  };
  place(add_, first, band);
  place(edit_, second, band);
  place(remove_, first, band + pitch);
  place(up_, second, band + pitch);
  place(down_, second, band + 2 * pitch);
  // The list and its reason line fill the rest; the line keeps room for the
  // longest reason it can show, wrapped. A full panel has more than one item,
  // so the "full" and "last item" reasons never show together.
  const int list_width = first - kit::metric(kit::Metric::gap_dialog) - items_->x();
  reason_->resize(items_->x(), bottom, list_width, 0);
  int reason_height = line_height;
  for (const auto &line : {reason_line(true, true, false), reason_line(false, true, true)})
    reason_height = std::max(reason_height, wrapped_label_height(*reason_, line, list_width));
  const int reason_y = bottom - reason_height;
  const int list_y = band + line_height;
  reason_->resize(items_->x(), reason_y, list_width, reason_height);
  items_->resize(items_->x(), list_y, list_width, reason_y - list_y);
}

namespace {
bool thirds_fit(const int width, Fl_Button *const (&actions)[3]) {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int third = (width - 2 * gap) / 3;
  for (Fl_Button *action : actions) {
    if (action == nullptr)
      return false;
    int w = 0, h = 0;
    action->measure_label(w, h);
    const int caption = w + Fl::box_dw(action->box()) +
                        2 * kit::metric(kit::Metric::button_text_pad);
    if (caption > third)
      return false;
  }
  return true;
}
} // namespace

int PanelItemsControls::minimum_height(const int width) const {
  if (items_ == nullptr)
    return kit::scaled(84);
  const int gap = kit::metric(kit::Metric::gap_dialog);
  int label_width = 0, line_height = 0;
  items_->measure_label(label_width, line_height);
  int reason_height = line_height;
  if (reason_ != nullptr)
    for (const auto &line : {reason_line(true, true, false), reason_line(false, true, true)})
      reason_height = std::max(reason_height, wrapped_label_height(*reason_, line, width));
  const int list_min = kit::scaled(84);
  Fl_Button *const top_row[3] = {add_, edit_, remove_};
  const int rows = thirds_fit(width, top_row) ? 2 : 3;
  const int pitch = kit::metric(kit::Metric::row_pitch);
  const int ch = kit::metric(kit::Metric::control_height);
  return gap + line_height + list_min + gap + (rows - 1) * pitch + ch + gap + reason_height;
}

void PanelItemsControls::place(const int x, const int y, const int width, const int height) {
  if (group_ == nullptr || height <= 0)
    return;
  group_->resize(x, y, width, height);
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int bottom = y + height;
  int label_width = 0, line_height = 0;
  items_->measure_label(label_width, line_height);
  const int pitch = kit::metric(kit::Metric::row_pitch);
  const int ch = kit::metric(kit::Metric::control_height);
  int reason_height = line_height;
  for (const auto &line : {reason_line(true, true, false), reason_line(false, true, true)})
    reason_height = std::max(reason_height, wrapped_label_height(*reason_, line, width));
  const int reason_y = bottom - reason_height;
  Fl_Button *const top_row[3] = {add_, edit_, remove_};
  const bool thirds = thirds_fit(width, top_row);
  const int rows = thirds ? 2 : 3;
  const int buttons_bottom = reason_y - gap;
  const int first_row_y = buttons_bottom - ch - (rows - 1) * pitch;
  const int half = (width - gap) / 2;
  if (thirds) {
    const int third = (width - 2 * gap) / 3;
    add_->resize(x, first_row_y, third, ch);
    edit_->resize(x + third + gap, first_row_y, third, ch);
    remove_->resize(x + 2 * (third + gap), first_row_y, width - 2 * (third + gap), ch);
  } else {
    add_->resize(x, first_row_y, half, ch);
    edit_->resize(x + half + gap, first_row_y, width - half - gap, ch);
    remove_->resize(x, first_row_y + pitch, width, ch);
  }
  const int move_y = first_row_y + (rows - 1) * pitch;
  up_->resize(x, move_y, half, ch);
  down_->resize(x + half + gap, move_y, width - half - gap, ch);
  reason_->resize(x, reason_y, width, reason_height);
  const int list_y = y + gap + line_height;
  items_->resize(x, list_y, width, std::max(0, first_row_y - gap - list_y));
}

void PanelItemsControls::show(const core::GameProfile &profile,
                              const std::optional<std::size_t> panel) {
  for (Fl_Widget *widget : std::initializer_list<Fl_Widget *>{group_, items_}) widget->activate();
  const int selection = items_->value();
  items_->clear();
  if (panel) {
    const auto &value = profile.panels[*panel];
    for (std::size_t row = 0; row < row_count(value); ++row) {
      const auto item = row_item(value, row);
      const auto &id = value.items ? item.id : value.cooldown_ids[row];
      items_->add_row(item_kind_text(item) + " — " + item_display_name(profile, item),
                      profile.id + '\0' + value.id + '\0' + id);
    }
    if (items_->size()) items_->value(std::clamp(selection, 1, items_->size()));
  }
  // A list rebuild only recomputes the action reasons; it never retargets
  // the cooldown selection or slot groups while typing.
  update_reasons();
}

void PanelItemsControls::clear() {
  items_->clear();
  reason_->copy_label("");
  reason_->hide();
  for (auto *button : {add_, edit_, remove_})
    accessibility::describe_with_tooltip(*button, "");
  // The list lives in the sidebar, outside the deactivated panel page, so it
  // is deactivated here (each control too, matching the page's own walk).
  for (Fl_Widget *widget : std::initializer_list<Fl_Widget *>{
           group_, items_, add_, edit_, remove_, up_, down_})
    widget->deactivate();
}

std::optional<std::size_t> PanelItemsControls::selected() const {
  const auto row = items_->value();
  if (row < 1 || row > items_->size()) return std::nullopt;
  return static_cast<std::size_t>(row - 1);
}

bool PanelItemsControls::sync_cooldown_view() {
  const auto panel = app_.panel_index();
  const auto row = selected();
  if (!panel || !row || !app_.session.has_document()) return false;
  const auto &profile = app_.session.document().profile();
  if (*panel >= profile.panels.size()) return false;
  const auto &value = profile.panels[*panel];
  if (*row >= row_count(value)) return false;
  const auto item = row_item(value, *row);
  if (const auto *cooldown = std::get_if<core::CooldownItem>(&item.content))
    app_.panel_item_cooldown_selected(cooldown->cooldown_id);
  else
    app_.panel_item_noncooldown_selected();
  return true;
}

bool PanelItemsControls::select() {
  const auto previous = selection_;
  if (!app_.apply_fields()) {
    if (previous && *previous < static_cast<std::size_t>(items_->size()))
      items_->value(static_cast<int>(*previous + 1));
    update_reasons();
    app_.update_menus();
    return false;
  }
  app_.session.end_text_edit();
  selection_ = selected();
  sync_cooldown_view();
  app_.redraw_preview();
  update_reasons();
  app_.update_menus();
  return true;
}

void PanelItemsControls::update_reasons() {
  const auto index = app_.panel_index();
  const auto *panel = index ? &app_.session.document().profile().panels[*index] : nullptr;
  const auto row = selected();
  const auto count = panel ? row_count(*panel) : 0;
  const bool has_row = panel && row && *row < count;
  const bool opaque = has_row && !core::overlay_item_kind(row_item(*panel, *row));
  const bool last = has_row && count == 1;
  const bool full = count >= core::max_overlay_items_per_panel;
  const auto active = [](Fl_Widget *widget, const bool enabled) {
    if (enabled) widget->activate(); else widget->deactivate();
  };
  const auto action = [&](Fl_Button *button, const bool enabled, const std::string &reason) {
    active(button, enabled);
    accessibility::describe_with_tooltip(*button, reason);
  };
  action(add_, panel && !full, reason_line(full, false, false));
  action(edit_, has_row && !opaque, reason_line(false, opaque, false));
  action(remove_, has_row && !last, reason_line(false, false, last));
  active(up_, has_row && *row > 0);
  active(down_, has_row && *row + 1 < count);
  const auto line = reason_line(full, opaque, last);
  reason_->copy_label(line.c_str());
  if (line.empty()) reason_->hide(); else reason_->show();
  selection_ = selected();
}

void PanelItemsControls::edit(const bool adding) {
  if (!app_.apply_fields()) return;
  const auto panel = app_.panel_index();
  const auto row = selected();
  if (!panel || (!adding && !row)) return;
  std::optional<core::OverlayItem> current;
  if (!adding) {
    current = row_item(app_.session.document().profile().panels[*panel], *row);
    if (!core::overlay_item_kind(*current)) return;
  }
  const auto &panel_ref = app_.session.document().profile().panels[*panel];
  const std::string caption =
      "Panel \u201C" + panel_ref.name + "\u201D \u00B7 " +
      std::string(panel_ref.style == core::PanelStyle::card ? "card" : "bar") +
      " \u00B7 " +
      std::string(panel_ref.layout == core::PanelLayout::row ? "row"
                    : panel_ref.layout == core::PanelLayout::column ? "column" : "grid");
  PanelItemDialog dialog(
      app_.session.document().profile(), app_.session.document().automation(),
      std::move(current), [&](const PanelItemDraft &draft) {
        const auto error = app_.session.edit_items(
            [&](auto &profile, auto &automation) -> std::optional<std::string> {
              if (draft.timer_preset) {
                const auto &source = std::get<core::CooldownItem>(draft.item.content);
                auto result = add_automation_timer_preset(profile, automation, *panel,
                    source.cooldown_id, draft.interval, draft.item.label, make_uuid_item_id,
                    draft.item.color);
                if (const auto *failure = std::get_if<ItemEditError>(&result))
                  return failure->message;
                return std::nullopt;
              }
              const auto failure = adding
                  ? add_panel_item(profile, automation, *panel, draft.item)
                  : update_panel_item(profile, automation, *panel, *row, draft.item);
              return failure ? std::optional<std::string>(failure->message) : std::nullopt;
            });
        if (!error) {
          app_.refresh();
          if (adding) items_->value(items_->size());
          select();
          app_.report(StatusKind::success, "Overlay item applied. Save publishes the profile and modules together.");
        }
        return error;
      },
      app_.main_window(), caption, panel_ref,
      [&](Fl_Widget *source, const std::string &message) {
        if (auto *a11y = app_.accessibility_ptr()) a11y->announce(source, message);
      });
  dialog.show();
  while (dialog.shown()) Fl::wait();
}

void PanelItemsControls::remove() {
  if (!app_.apply_fields()) return;
  const auto panel = app_.panel_index(), row = selected();
  if (!panel || !row) return;
  const auto &profile = app_.session.document().profile();
  if (*panel >= profile.panels.size()) return;
  const auto &before = profile.panels[*panel];
  if (*row >= row_count(before) || row_count(before) == 1) return;
  const auto generation = app_.session.edit_generation();
  const auto key = items_->row_key(items_->value());
  const bool opaque = before.items &&
                      std::holds_alternative<core::OpaqueOverlayItem>((*before.items)[*row].content);
  if (!confirm_prompt(app_.main_window(), "Remove overlay item",
                      opaque ? "Remove this unsupported item? Its preserved data will be deleted."
                             : "Remove the selected overlay item?",
                      "Remove"))
    return;
  // The prompt is modal, but the selection is re-read rather than trusted:
  // only the same document generation, panel, row and composite key may be
  // removed (opaque rows often carry no stable ID of their own).
  const auto panel_after = app_.panel_index(), row_after = selected();
  if (!app_.session.has_document() || app_.session.edit_generation() != generation ||
      !panel_after || !row_after || *panel_after != *panel || *row_after != *row ||
      !items_ || items_->row_key(items_->value()) != key)
    return;
  const auto &after_profile = app_.session.document().profile();
  if (*panel_after >= after_profile.panels.size()) return;
  const auto &after = after_profile.panels[*panel_after];
  if (*row_after >= row_count(after) || row_count(after) == 1) return;
  const auto error = app_.session.edit_items(
      [&](auto &profile, auto &automation) -> std::optional<std::string> {
        const auto failure = remove_panel_item(profile, automation, *panel, *row);
        return failure ? std::optional<std::string>(failure->message) : std::nullopt;
      });
  app_.refresh();
  sync_cooldown_view();
  update_reasons();
  app_.report(error ? StatusKind::failure : StatusKind::success,
              error.value_or("Overlay item removed."));
}

void PanelItemsControls::move(const int direction) {
  if (!app_.apply_fields()) return;
  const auto panel = app_.panel_index(), row = selected();
  if (!panel || !row) return;
  if ((direction < 0 && *row == 0) ||
      (direction > 0 && *row + 1 >= static_cast<std::size_t>(items_->size()))) return;
  const auto target = direction < 0 ? *row - 1 : *row + 1;
  const auto error = app_.session.edit_items(
      [&](auto &profile, auto &automation) -> std::optional<std::string> {
        const auto failure = move_panel_item(profile, automation, *panel, *row, target);
        return failure ? std::optional<std::string>(failure->message) : std::nullopt;
      });
  app_.refresh();
  if (!error) items_->value(static_cast<int>(target + 1));
  select();
  app_.report(error ? StatusKind::failure : StatusKind::success,
              error.value_or("Overlay item reordered."));
}

bool PanelItemsControls::owns(const Fl_Widget *widget) const {
  return widget && (widget == group_ || widget == items_ || widget == add_ ||
      widget == edit_ || widget == remove_ || widget == up_ || widget == down_);
}

} // namespace layerc::editor
