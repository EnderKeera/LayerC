#include "panel_item_dialog.hpp"

#include <array>
#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "editor_pages.hpp"
#include "editor_popup.hpp"
#include "profile_edit.hpp"
#include "item_preview.hpp"
#include "layerc/core/cooldown_engine.hpp"
#include "layerc/core/panel_geometry.hpp"
#include "layerc/core/panel_presentation.hpp"
#include "platform/overlay_preview.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cmath>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/layout.hpp"
#include "kit/metrics.hpp"
#include "literal_text.hpp"

namespace layerc::editor {
namespace {
constexpr const char *item_help =
    "Select a source. Active-duration timers use the cooldown's active duration. "
    "Timer preset starts a one-shot automation timer on an accepted cooldown trigger.";

std::optional<double> number(const std::string_view text) {
  const auto parsed = core::json::parse(text, 1);
  const auto *value = std::get_if<core::json::Value>(&parsed);
  if (!value || !value->is_number()) return std::nullopt;
  return value->as_number();
}
std::string number_text(const double value) {
  std::string text;
  core::json::append_number(text, value);
  return text;
}
int widest_label(const std::initializer_list<const char *> labels) {
  fl_font(FL_HELVETICA, kit::body());
  int widest = 0;
  for (const char *label : labels) {
    int width = 0;
    int height = 0;
    fl_measure(label, width, height);
    widest = std::max(widest, width);
  }
  return widest;
}

[[nodiscard]] const char *preview_kind_word(const core::OverlayItem &item) {
  // Slice B2 adds the live Show state. The word comes from the draft
  // content because the presentation row folds both timer contents into
  // OverlayItemKind::timer.
  if (std::holds_alternative<core::AutomationTimerItem>(item.content))
    return "Automation timer";
  if (std::holds_alternative<core::CooldownActiveTimerItem>(item.content))
    return "Active-duration timer";
  if (std::holds_alternative<core::CounterItem>(item.content)) return "Counter";
  if (std::holds_alternative<core::IndicatorItem>(item.content))
    return "Indicator";
  return "Cooldown";
}

[[nodiscard]] std::string presented_state_word(
    const core::ItemPresentation &row) {
  if (row.unavailable) return "Unavailable";
  switch (row.kind) {
  case core::OverlayItemKind::cooldown:
    return row.ready ? "Ready"
                     : (row.value_text.empty() ? "Recovering" : row.value_text);
  case core::OverlayItemKind::timer:
    return row.active ? (row.value_text.empty() ? "Active" : row.value_text)
                      : "Stopped";
  case core::OverlayItemKind::counter:
    return row.value_text;
  case core::OverlayItemKind::indicator:
    return row.active ? "Lit" : "Off";
  }
  return row.value_text;
}

} // namespace

PanelItemDialog::Content::Content(PanelItemDialog &dialog)
    : Fl_Group(0, 0, 0, 0), dialog_(dialog) {}

int PanelItemDialog::Content::minimum_width() const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int labels = widest_label({"Item type", "Source", "Custom label",
                                   "Item label", "Counter maximum (optional)",
                                   "Counter display", "Flash Hz (0 = off)",
                                   "Preset seconds"});
  const int left = labels + gap + kit::scaled(170);
  return left + gap + kit::scaled(300);
}

int PanelItemDialog::Content::height_for(const int width) const {
  return place(0, 0, width, 0, false);
}

int PanelItemDialog::Content::place(const int x, const int y, const int width,
                                    const int, const bool apply) const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int control_h = kit::metric(kit::Metric::control_height);
  const int combo_h = kit::metric(kit::Metric::combo_height);
  const int glyph = kit::metric(kit::Metric::status_glyph);
  const int well_w = kit::scaled(300);
  const int well_h = kit::scaled(150);
  const int left_w = std::max(0, width - well_w - gap);
  const int kind = dialog_.kind_ ? dialog_.kind_->value() : 0;
  fl_font(FL_HELVETICA, kit::body());
  const int label_h = fl_height();

  int cy = y;
  // Labeled fields draw their label in the strip above the field (the
  // hid_binding_dialog pattern); reserve that strip so the label is visible
  // and never overlaps the row above. The Custom label check box draws its
  // own label beside its box, so it reserves nothing.
  const auto row = [&](Fl_Widget *widget, const int height, const bool shown,
                       const bool labeled) {
    if (!shown) {
      if (apply) widget->hide();
      return;
    }
    const int top = labeled ? cy + label_h : cy;
    if (apply) {
      widget->show();
      widget->resize(x, top, left_w, height);
    }
    cy = top + height + gap;
  };
  row(dialog_.kind_, combo_h, true, true);
  row(dialog_.source_, combo_h, true, true);
  row(dialog_.custom_label_, control_h, true, false);
  row(dialog_.label_, control_h, true, true);
  row(dialog_.maximum_, control_h, kind == 3, true);
  row(dialog_.display_, combo_h, kind == 3, true);
  row(dialog_.flash_, control_h, kind == 4, true);
  row(dialog_.interval_, control_h, kind == 5, true);

  const int status_w = std::max(0, left_w - glyph - gap);
  const std::string pips_probe =
      "Pip display requires an integer maximum from 1 to " +
      std::to_string(core::max_counter_pips) + ".";
  const int status_h =
      std::max({glyph, kit::wrapped_height(item_help, status_w),
                kit::wrapped_height(
                    "No compatible source. Configure a cooldown, timer action "
                    "or variable first.",
                    status_w),
                kit::wrapped_height(pips_probe.c_str(), status_w),
                kit::wrapped_height("Flashes at 3 Hz; faster flashing is capped.",
                                    status_w)});
  if (apply) {
    dialog_.status_mark_->show();
    dialog_.status_mark_->resize(x, cy, glyph, glyph);
    dialog_.status_->show();
    dialog_.status_->resize(x + glyph + gap, cy, status_w, status_h);
  }
  const int left_h = cy + status_h - y;

  const int rx = x + left_w + gap;
  const int caption_h =
      std::max(control_h, kit::wrapped_height(dialog_.caption_text_.c_str(), well_w));
  if (apply) {
    dialog_.preview_->show();
    dialog_.preview_->resize(rx, y, well_w, well_h);
    dialog_.caption_->show();
    dialog_.caption_->resize(rx, y + well_h + gap, well_w, caption_h);
  }
  return std::max(left_h, well_h + gap + caption_h);
}

void PanelItemDialog::Content::resize(const int x, const int y, const int w,
                                      const int h) {
  Fl_Group::resize(x, y, w, h);
  place(x, y, w, h, true);
}

PanelItemDialog::PanelItemDialog(
    const core::GameProfile &profile,
    const std::optional<core::AutomationProfile> &automation,
    std::optional<core::OverlayItem> current, Apply apply, Fl_Window *owner,
    std::string panel_caption, core::Panel panel, Announce announce)
    : DialogWindow(1, 1, current ? "Edit overlay item — LayerE"
                                  : "Add overlay item — LayerE"),
      profile_(profile), automation_(automation), current_(std::move(current)),
      apply_(std::move(apply)), owner_(owner),
      panel_caption_(std::move(panel_caption)), panel_(std::move(panel)),
      announce_(std::move(announce)),
      caption_text_(panel_caption_.empty() ? "Panel preview" : panel_caption_) {
  begin();
  content_ = new Content(*this);
  content_->begin();
  // Labels sit above their fields in the strip place() reserves.
  const auto input = [](const char *label) {
    auto *field = new EditorField<Fl_Input>(
        0, 0, 1, kit::metric(kit::Metric::control_height), label);
    field->align(FL_ALIGN_TOP_LEFT);
    return field;
  };
  kind_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height),
                           "Item type");
  kind_->align(FL_ALIGN_TOP_LEFT);
  kind_->add("Cooldown|Automation timer|Active-duration timer|Counter|Indicator");
  if (!current_) kind_->add("Timer preset");
  kind_->value(current_ ? static_cast<int>(current_->content.index()) : 0);
  source_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height),
                             "Source");
  source_->align(FL_ALIGN_TOP_LEFT);
  custom_label_ = new kit::CheckBox(
      0, 0, 1, kit::metric(kit::Metric::control_height), "Custom label");
  label_ = input("Item label");
  label_->tooltip("An explicitly empty custom label is preserved.");
  maximum_ = input("Counter maximum (optional)");
  display_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height),
                              "Counter display");
  display_->align(FL_ALIGN_TOP_LEFT);
  display_->add("Number|Pips");
  display_->value(0);
  flash_ = input("Flash Hz (0 = off)");
  flash_->value("0");
  interval_ = input("Preset seconds");
  interval_->value("5");
  status_mark_ = new EditorStatusMark(
      0, 0, kit::scaled(18), kit::metric(kit::Metric::control_height));
  status_ = new kit::WrappedText(0, 0, 1, kit::metric(kit::Metric::control_height),
                                 item_help);
  status_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  preview_ = new ItemPreview(0, 0, 1, 1);
  caption_ = new kit::WrappedText(0, 0, 1, kit::metric(kit::Metric::control_height));
  caption_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  literal_label(*caption_, review_text(caption_text_));
  content_->end();

  auto &buttons = *new kit::ButtonRow;
  primary_ = new Fl_Button(0, 0, 1, kit::metric(kit::Metric::control_height),
                           current_ ? "&Save item" : "&Add item");
  primary_->callback(
      [](Fl_Widget *, void *data) {
        static_cast<PanelItemDialog *>(data)->accept();
      },
      this);
  auto *cancel = new Fl_Button(0, 0, 1, kit::metric(kit::Metric::control_height),
                               "&Cancel");
  cancel->callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
  buttons.action(*primary_);
  buttons.action(*cancel);
  buttons.end();
  primary_button(*primary_);
  dialog_actions(*primary_, *cancel);

  kind_->callback([](Fl_Widget *, void *data) {
    auto &dialog = *static_cast<PanelItemDialog *>(data);
    dialog.fill_sources();
    dialog.update_fields();
  }, this);
  custom_label_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemDialog *>(data)->update_fields();
  }, this);
  flash_->when(FL_WHEN_CHANGED);
  flash_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemDialog *>(data)->update_fields();
  }, this);
  for (Fl_Widget *field : std::array<Fl_Widget *, 8>{kind_, source_, custom_label_,
                                                     label_, maximum_, display_,
                                                     flash_, interval_})
    accessibility::describe_with(*field, *status_);

  std::string source;
  if (current_) {
    custom_label_->value(current_->label.has_value());
    label_->value(current_->label.value_or("").c_str());
    if (const auto *item = std::get_if<core::CooldownItem>(&current_->content))
      source = item->cooldown_id;
    if (const auto *item = std::get_if<core::AutomationTimerItem>(&current_->content))
      source = item->timer_id;
    if (const auto *item =
            std::get_if<core::CooldownActiveTimerItem>(&current_->content))
      source = item->cooldown_id;
    if (const auto *item = std::get_if<core::CounterItem>(&current_->content)) {
      source = item->variable;
      if (item->max) maximum_->value(number_text(*item->max).c_str());
      display_->value(item->display == core::CounterDisplay::pips ? 1 : 0);
    }
    if (const auto *item = std::get_if<core::IndicatorItem>(&current_->content)) {
      source = item->variable;
      flash_->value(number_text(item->flash_hz).c_str());
    }
  }

  frame_ = new kit::DialogFrame(*this, *content_, buttons, 800, 0,
                                kit::DialogSizing::fixed);
  end();
  set_modal();
  if (owner_) {
    screen_num(owner_->screen_num());
    position(owner_->x(), owner_->y());
  }
  fill_sources(source);
  update_fields();
  frame_->place();
  apply_editor_window_appearance(*this);
}

PanelItemDialog::~PanelItemDialog() { delete frame_; }

void PanelItemDialog::fill_sources(const std::string &selected) {
  clear_editor_menu(*source_);
  source_ids_.clear();
  const auto add = [&](const std::string &id, const std::string &name) {
    if (std::ranges::find(source_ids_, id) != source_ids_.end()) return;
    source_ids_.push_back(id);
    add_choice(*source_, name.empty() || name == id ? id : name + " — " + id);
  };
  const auto kind = kind_->value();
  if (kind == 0 || kind == 2 || kind == 5) {
    for (const auto &cooldown : profile_.cooldowns) add(cooldown.id, cooldown.name);
  } else if (automation_) {
    if (kind == 1) {
      for (const auto &definition : automation_->automations)
        for (const auto &rule : definition.rules)
          for (const auto &action : rule.actions)
            if (action.kind == core::AutomationActionKind::create_timer)
              add(action.target, action.target);
    } else {
      for (const auto &variable : automation_->variables) {
        const bool numeric = variable.type == core::AutomationValueType::integer ||
                             variable.type == core::AutomationValueType::number;
        const bool compatible = numeric ||
            (kind == 4 && variable.type == core::AutomationValueType::boolean);
        if (compatible) add(variable.id, variable.id);
      }
    }
  }
  auto chosen = selected;
  if (!chosen.empty() &&
      std::ranges::find(source_ids_, chosen) == source_ids_.end())
    add(chosen, chosen + " (unavailable)");
  // A new indicator keeps the Boolean-first default when one is available.
  if (chosen.empty() && kind == 4 && automation_) {
    const auto flag = std::ranges::find_if(
        automation_->variables, [](const core::AutomationVariable &variable) {
          return variable.type == core::AutomationValueType::boolean;
        });
    if (flag != automation_->variables.end() &&
        std::ranges::find(source_ids_, flag->id) != source_ids_.end())
      chosen = flag->id;
  }
  const auto found = std::ranges::find(source_ids_, chosen);
  source_->value(source_ids_.empty() ? -1 : found == source_ids_.end()
      ? 0 : static_cast<int>(found - source_ids_.begin()));
}

void PanelItemDialog::set_status(const std::string &message, StatusKind kind) {
  status_text_ = message;
  literal_label(*status_, review_text(status_text_));
  status_mark_->kind(kind);
  status_->redraw();
}

void PanelItemDialog::update_fields() {
  if (custom_label_->value())
    label_->activate();
  else
    label_->deactivate();
  const auto rate = number(flash_->value());
  if (kind_->value() == 4 && rate && *rate > core::max_shown_indicator_flash_hz)
    set_status("Flashes at 3 Hz; faster flashing is capped.", StatusKind::warning);
  else
    set_status(item_help, StatusKind::none);
  refresh_preview();
  if (frame_) frame_->refit();
}

void PanelItemDialog::error(const std::string &message, Fl_Widget *field) {
  set_status(message, StatusKind::failure);
  if (announce_) announce_(status_, message);
  if (frame_) frame_->refit();
  if (field) field->take_focus();
}

core::OverlayItem PanelItemDialog::draft_item() const {
  core::OverlayItem item = current_ ? *current_ : core::OverlayItem{};
  item.label = custom_label_->value()
                   ? std::optional<std::string>(label_->value())
                   : std::nullopt;
  const auto source = source_->value();
  const std::string id =
      source >= 0 && static_cast<std::size_t>(source) < source_ids_.size()
          ? source_ids_[static_cast<std::size_t>(source)]
          : std::string{};
  switch (kind_->value()) {
  case 1:
    item.content = core::AutomationTimerItem{id};
    break;
  case 2:
    item.content = core::CooldownActiveTimerItem{id};
    break;
  case 3: {
    core::CounterItem counter;
    counter.variable = id;
    counter.max = number(maximum_->value());
    counter.display = display_->value() == 1 ? core::CounterDisplay::pips
                                              : core::CounterDisplay::number;
    item.content = std::move(counter);
    break;
  }
  case 4: {
    const auto rate = number(flash_->value());
    item.content = core::IndicatorItem{id, rate ? *rate : 0.0};
    break;
  }
  default:
    item.content = core::CooldownItem{id};
    break;
  }
  return item;
}

void PanelItemDialog::refresh_preview() {
  if (!preview_) return;
  core::Panel panel = panel_;
  if (!panel.items) panel.items = std::vector<core::OverlayItem>{};
  const auto draft = draft_item();
  bool replaced = false;
  if (current_) {
    for (auto &item : *panel.items) {
      if (item.id == current_->id) {
        item = draft;
        replaced = true;
        break;
      }
    }
  }
  if (!replaced) panel.items->push_back(draft);
  // No live session values in this dialog: present the draft panel with
  // the core's static defaults (a ready cooldown, stopped timers, each
  // variable's default counter/indicator). Slice B2's Show overrides
  // them with live values.
  const auto now = core::MonotonicClock::now();
  core::CooldownEngine engine(profile_.cooldowns,
                                    profile_.cooldown_groups);
  const auto states = engine.snapshot(now);
  std::optional<core::AutomationRuntimeSnapshot> automation;
  if (automation_)
    automation = core::automation_default_snapshot(*automation_);
  core::PanelPresentationOverrides overrides;
  overrides.edit_mode = true;
  const auto presentation = core::present_panel(
      panel, profile_.cooldowns, states,
      automation ? &*automation : nullptr, overrides, now);
  const auto &presentations = presentation.items;
  std::string name;
  std::string state_word;
  for (const auto &row : presentations) {
    if (row.item_id == draft.id) {
      name = row.name;
      state_word = presented_state_word(row);
      break;
    }
  }
  const auto paint = overlay_preview_paint(panel, presentations);
  const auto geometry = core::panel_geometry(panel, presentations.size()).size;
  preview_->set_paint(paint, geometry.width, geometry.height, panel.anchor_x,
                      panel.anchor_y);
  accessibility::set_accessible_description(
      *preview_, "Preview: " + std::string(preview_kind_word(draft)) +
                     " \u201C" + name + "\u201D \u00B7 " + state_word);
}

void PanelItemDialog::accept() {
  const auto source = source_->value();
  if (source < 0 || static_cast<std::size_t>(source) >= source_ids_.size()) {
    error("No compatible source. Configure a cooldown, timer action or variable "
          "first.",
          source_);
    return;
  }
  const auto &id = source_ids_[static_cast<std::size_t>(source)];
  PanelItemDraft draft;
  if (current_) draft.item = *current_;
  draft.item.label = custom_label_->value()
      ? std::optional<std::string>(label_->value()) : std::nullopt;
  switch (kind_->value()) {
  case 0: draft.item.content = core::CooldownItem{id}; break;
  case 1: draft.item.content = core::AutomationTimerItem{id}; break;
  case 2: draft.item.content = core::CooldownActiveTimerItem{id}; break;
  case 3: {
    core::CounterItem counter;
    counter.variable = id;
    if (*maximum_->value()) {
      counter.max = number(maximum_->value());
      if (!counter.max || *counter.max <= 0.0) {
        error("Counter maximum must be a finite positive number, or empty.",
              maximum_);
        return;
      }
    }
    counter.display = display_->value() == 1
        ? core::CounterDisplay::pips : core::CounterDisplay::number;
    if (counter.display == core::CounterDisplay::pips &&
        (!counter.max || *counter.max > core::max_counter_pips ||
         std::floor(*counter.max) != *counter.max)) {
      error("Pip display requires an integer maximum from 1 to " +
                std::to_string(core::max_counter_pips) + ".",
            maximum_);
      return;
    }
    draft.item.content = std::move(counter);
    break;
  }
  case 4: {
    const auto rate = number(flash_->value());
    const auto *existing =
        current_ ? std::get_if<core::IndicatorItem>(&current_->content) : nullptr;
    const bool preserved_high_flash =
        existing != nullptr &&
        existing->flash_hz > core::max_shown_indicator_flash_hz &&
        existing->flash_hz <= core::max_indicator_flash_hz &&
        rate && *rate == existing->flash_hz;
    if (!rate ||
        (*rate != 0.0 && !preserved_high_flash &&
         (*rate < core::min_indicator_flash_hz ||
          *rate > core::max_shown_indicator_flash_hz))) {
      error("Flash Hz must be 0 (off), or between 0.5 and 3.", flash_);
      return;
    }
    draft.item.content = core::IndicatorItem{id, *rate};
    break;
  }
  case 5: {
    const auto interval = parse_duration_seconds(interval_->value());
    if (!interval || *interval < core::min_automation_timer_interval) {
      error("Preset seconds must be at least 0.05 and within the cooldown limit.",
            interval_);
      return;
    }
    draft.timer_preset = true;
    draft.interval = *interval;
    draft.item.content = core::CooldownItem{id};
    break;
  }
  default: error("Unknown item types are preserved but cannot be edited.", kind_); return;
  }
  if (const auto failure = apply_(draft)) {
    error(*failure, nullptr);
    return;
  }
  hide();
}

} // namespace layerc::editor
