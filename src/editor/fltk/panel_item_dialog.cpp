#include "panel_item_dialog.hpp"

#include <array>
#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "editor_pages.hpp"
#include "editor_popup.hpp"
#include "profile_edit.hpp"
#include "editor_color.hpp"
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
#include <cstdio>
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
  // The word comes from the draft content because the presentation row
  // folds both timer contents into OverlayItemKind::timer.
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
    return row.ready ? "Ready" : "Cooling";
  case core::OverlayItemKind::timer:
    return row.active ? "Running" : "Stopped";
  case core::OverlayItemKind::counter:
    return row.value_text;
  case core::OverlayItemKind::indicator:
    return row.active ? "Lit" : "Off";
  }
  return row.value_text;
}

[[nodiscard]] std::string hex_color(const std::uint32_t color) {
  char buffer[8]{};
  std::snprintf(buffer, sizeof(buffer), "#%06X", color & 0xFFFFFFU);
  return buffer;
}

[[nodiscard]] std::string ratio_text(const double ratio) {
  char buffer[16]{};
  std::snprintf(buffer, sizeof(buffer), "%.1f", ratio);
  return buffer;
}

void add_line(std::vector<std::string> &lines, std::string line) {
  if (std::ranges::find(lines, line) == lines.end())
    lines.push_back(std::move(line));
}

// One readability warning: the pair, its ratio and the threshold. A light
// text color that fails also gets the dark ink suggestion, per the
// Readability rule, when that ink actually reads better on the same ground.
void contrast_line(std::vector<std::string> &lines, const std::uint32_t text,
                   const std::uint32_t against, const char *ground,
                   const double minimum) {
  const double ratio = rgb_contrast_ratio(text, against);
  if (ratio >= minimum) return;
  const bool light = rgb_relative_luminance(text) >= 0.5 &&
                     rgb_contrast_ratio(dark_ink, against) > ratio;
  std::string line = light ? "Light text " : "Text ";
  line += hex_color(text) + " on " + ground + " " + hex_color(against) +
          " is only " + ratio_text(ratio) + ":1 (needs " +
          ratio_text(minimum) + ":1)";
  line += light ? "; try " + hex_color(dark_ink) + "." : std::string{"."};
  add_line(lines, std::move(line));
}

// The largest op of `kind` painted before `index` whose rect contains the
// text op's centre: the ground, edge or card the text actually sits in.
[[nodiscard]] const OverlayPreviewOp *enclosing_op(
    const OverlayPreviewPaint &paint, const std::size_t index,
    const OverlayPreviewOp::Kind kind) {
  const auto &op = paint.ops[index];
  const int center_x = op.x + op.width / 2;
  const int center_y = op.y + op.height / 2;
  const OverlayPreviewOp *best = nullptr;
  int best_area = -1;
  for (std::size_t prior = 0; prior < index; ++prior) {
    const auto &candidate = paint.ops[prior];
    if (candidate.kind != kind || center_x < candidate.x ||
        center_x >= candidate.x + candidate.width || center_y < candidate.y ||
        center_y >= candidate.y + candidate.height)
      continue;
    const int area = candidate.width * candidate.height;
    if (area > best_area) {
      best_area = area;
      best = &candidate;
    }
  }
  return best;
}

// Readability lines for the draft item as presented: text against its
// ground and the panel background at 4.5:1, marks against the background
// at 3:1, and a label the painter cuts to fit its rectangle. Derived from
// the painted ops, so the lines match what the well draws.
[[nodiscard]] std::vector<std::string> readability_lines_for(
    const core::Panel &panel,
    const std::vector<core::ItemPresentation> &rows,
    const OverlayPreviewPaint &paint, const std::string &draft_id) {
  std::vector<std::string> lines;
  const auto row = std::ranges::find(rows, draft_id,
                                     &core::ItemPresentation::item_id);
  if (row == rows.end() || row->label.empty()) return lines;
  // The bar painter composes label and state into one text op; match a
  // text op that starts with the label as well as the exact card label.
  const bool bar_style = panel.style == core::PanelStyle::bar;
  std::uint32_t background = panel.bar.background_color;
  if (!bar_style) {
    for (const auto &candidate : paint.ops) {
      if (candidate.kind == OverlayPreviewOp::Kind::fill) {
        background = candidate.rgb;
        break;
      }
    }
  }
  for (std::size_t index = 0; index < paint.ops.size(); ++index) {
    const auto &op = paint.ops[index];
    if (op.kind != OverlayPreviewOp::Kind::text ||
        !(op.text == row->label || op.text.rfind(row->label, 0) == 0))
      continue;
    contrast_line(lines, op.rgb, background, "the background", 4.5);
    const int center_x = op.x + op.width / 2;
    const int center_y = op.y + op.height / 2;
    bool fill_behind = false;
    for (std::size_t prior = 0; prior < index && !fill_behind; ++prior) {
      const auto &candidate = paint.ops[prior];
      fill_behind =
          candidate.kind == OverlayPreviewOp::Kind::fill &&
          candidate.rgb == row->color && center_x >= candidate.x &&
          center_x < candidate.x + candidate.width &&
          center_y >= candidate.y &&
          center_y < candidate.y + candidate.height;
    }
    if (fill_behind)
      contrast_line(lines, op.rgb, row->color, "the fill", 4.5);
    if (preview_text_is_cut(paint, op, 1.0)) {
      // Name the card or bar the label must fit, from the shared overlay
      // geometry, not the inset text box.
      const auto &shown = row->name.empty() ? row->label : row->name;
      const auto width =
          bar_style ? static_cast<long long>(panel.bar.width)
                    : static_cast<long long>(
                          core::overlay_metrics.card_item_width);
      add_line(lines, "\u201C" + review_text(shown) +
                          "\u201D is cut to fit the " +
                          std::to_string(width) +
                          (bar_style ? " px bar." : " px card."));
    }
    if (const auto *edge =
            enclosing_op(paint, index, OverlayPreviewOp::Kind::stroke)) {
      for (const std::uint32_t mark : {row->color, edge->rgb}) {
        const double ratio = rgb_contrast_ratio(mark, background);
        if (ratio < 3.0)
          add_line(lines, "Mark " + hex_color(mark) + " is only " +
                              ratio_text(ratio) +
                              ":1 against the background (needs 3:1).");
      }
    }
    break;
  }
  return lines;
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
  // Show and Backdrop sit under the well in the right column, above the
  // caption; the left column never moves for them.
  int ry = y + well_h + gap;
  const auto right_row = [&](Fl_Widget *widget) {
    if (apply) {
      widget->show();
      widget->resize(rx, ry + label_h, well_w, combo_h);
    }
    ry += label_h + combo_h + gap;
  };
  right_row(dialog_.show_);
  right_row(dialog_.backdrop_);
  if (apply) {
    dialog_.preview_->show();
    dialog_.preview_->resize(rx, y, well_w, well_h);
    dialog_.caption_->show();
    dialog_.caption_->resize(rx, ry, well_w, caption_h);
  }
  // Readability lines under the caption: one warning-marked line per
  // failing check. They warn and never block; the reserved height grows
  // with the line count at the right column width.
  ry += caption_h + gap;
  const int lines_w = std::max(0, well_w - glyph - gap);
  const std::size_t line_count =
      std::min<std::size_t>(dialog_.readability_lines_.size(),
                            kMaxReadabilityLines);
  for (std::size_t line = 0;
       line < static_cast<std::size_t>(kMaxReadabilityLines); ++line) {
    if (line >= line_count) {
      if (apply) {
        dialog_.readability_marks_[line]->hide();
        dialog_.readability_[line]->hide();
      }
      continue;
    }
    const int line_h = kit::wrapped_height(
        dialog_.readability_lines_[line].c_str(), lines_w);
    if (apply) {
      dialog_.readability_marks_[line]->show();
      dialog_.readability_marks_[line]->resize(rx, ry, glyph, glyph);
      dialog_.readability_[line]->show();
      dialog_.readability_[line]->resize(rx + glyph + gap, ry, lines_w,
                                         line_h);
    }
    ry += line_h + gap;
  }
  return std::max(left_h, ry - gap - y);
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
  for (int line = 0; line < kMaxReadabilityLines; ++line) {
    readability_marks_[line] = new EditorStatusMark(
        0, 0, kit::scaled(18), kit::metric(kit::Metric::control_height));
    readability_marks_[line]->kind(StatusKind::warning);
    readability_[line] = new kit::WrappedText(
        0, 0, 1, kit::metric(kit::Metric::control_height));
    readability_[line]->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT |
                              FL_ALIGN_WRAP);
  }
  caption_ = new kit::WrappedText(0, 0, 1, kit::metric(kit::Metric::control_height));
  caption_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  literal_label(*caption_, review_text(caption_text_));
  show_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height),
                           "Show");
  show_->align(FL_ALIGN_TOP_LEFT);
  backdrop_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height),
                               "Backdrop");
  backdrop_->align(FL_ALIGN_TOP_LEFT);
  backdrop_->add("Dark|Bright");
  backdrop_->value(0);
  rebuild_show_items();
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
    dialog.rebuild_show_items();
    dialog.update_fields();
  }, this);
  custom_label_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemDialog *>(data)->update_fields();
  }, this);
  label_->when(FL_WHEN_CHANGED);
  label_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemDialog *>(data)->update_fields();
  }, this);
  flash_->when(FL_WHEN_CHANGED);
  flash_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemDialog *>(data)->update_fields();
  }, this);
  maximum_->when(FL_WHEN_CHANGED);
  maximum_->callback([](Fl_Widget *, void *data) {
    auto &dialog = *static_cast<PanelItemDialog *>(data);
    dialog.rebuild_show_items(true);
    dialog.refresh_preview();
  }, this);
  show_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemDialog *>(data)->refresh_preview();
  }, this);
  backdrop_->callback([](Fl_Widget *, void *data) {
    static_cast<PanelItemDialog *>(data)->refresh_preview();
  }, this);
  for (Fl_Widget *field :
       std::array<Fl_Widget *, 10>{kind_, source_, custom_label_, label_,
                                   maximum_, display_, flash_, interval_,
                                   show_, backdrop_})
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

void PanelItemDialog::rebuild_show_items(const bool keep_index) {
  const int selected = show_ ? show_->value() : 0;
  clear_editor_menu(*show_);
  const int kind = kind_ ? kind_->value() : 0;
  if (kind == 3) {
    std::optional<double> maximum;
    if (maximum_ && *maximum_->value()) maximum = number(maximum_->value());
    const double half = maximum ? std::floor(*maximum / 2.0) : 1.0;
    const double top = maximum ? *maximum : 10.0;
    show_->add(("0|" + number_text(half) + "|" + number_text(top) +
                "|Unavailable")
                   .c_str());
  }
  else if (kind == 4)
    show_->add("Lit|Lit flashing|Off|Unavailable");
  else if (kind == 1 || kind == 2)
    show_->add("Running|Stopped|Unavailable");
  else
    show_->add("Ready|Cooling|Unavailable");
  show_->value(keep_index && selected >= 0 && selected < show_->size()
                   ? selected
                   : 0);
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
  // Show stages one presented state without touching the draft: the
  // presented inputs are adjusted exactly as a live session would produce
  // them (an engine trigger, a snapshot variable or timer, the epoch).
  const auto now = core::MonotonicClock::now();
  const int show = show_ ? show_->value() : 0;
  const auto *cooldown = std::get_if<core::CooldownItem>(&draft.content);
  const auto *active =
      std::get_if<core::CooldownActiveTimerItem>(&draft.content);
  const auto *timer = std::get_if<core::AutomationTimerItem>(&draft.content);
  const auto *counter = std::get_if<core::CounterItem>(&draft.content);
  const auto *indicator = std::get_if<core::IndicatorItem>(&draft.content);
  std::vector<core::CooldownDefinition> definitions = profile_.cooldowns;
  if ((cooldown || active) && show == 2) {
    const std::string &missing =
        cooldown ? cooldown->cooldown_id : active->cooldown_id;
    definitions.erase(
        std::remove_if(definitions.begin(), definitions.end(),
                       [&](const core::CooldownDefinition &definition) {
                         return definition.id == missing;
                       }),
        definitions.end());
  }
  core::CooldownEngine engine(definitions, profile_.cooldown_groups);
  core::TimePoint present_now = now;
  const auto find_definition =
      [&](const std::string &id) -> const core::CooldownDefinition * {
    const auto found =
        std::ranges::find(definitions, id, &core::CooldownDefinition::id);
    return found == definitions.end() ? nullptr : &*found;
  };
  if (cooldown && show == 1) {
    if (const auto *definition = find_definition(cooldown->cooldown_id);
        definition && engine.trigger(cooldown->cooldown_id, now))
      present_now = now + definition->duration / 2;
  } else if (active && show == 0) {
    if (const auto *definition = find_definition(active->cooldown_id);
        definition &&
        definition->active_duration > core::Milliseconds::zero() &&
        engine.trigger(active->cooldown_id, now))
      present_now = now + definition->active_duration / 2;
  }
  const auto states = engine.snapshot(present_now);
  std::optional<core::AutomationRuntimeSnapshot> automation;
  if (automation_)
    automation = core::automation_default_snapshot(*automation_);
  if (timer && automation) {
    if (show == 2) {
      auto &declared = automation->declared_timer_ids;
      declared.erase(
          std::remove(declared.begin(), declared.end(), timer->timer_id),
          declared.end());
    } else if (show == 0) {
      core::AutomationTimer entry;
      entry.id = timer->timer_id;
      entry.interval = core::Milliseconds{20000};
      entry.due = now + core::Milliseconds{10000};
      const auto found = std::ranges::find(automation->timers, entry.id,
                                          &core::AutomationTimer::id);
      if (found == automation->timers.end())
        automation->timers.push_back(entry);
      else
        *found = entry;
    }
  }
  if (counter) {
    if (show == 3)
      automation.reset();
    else if (automation) {
      std::int64_t value{};
      if (counter->max) {
        if (show == 1)
          value = static_cast<std::int64_t>(std::floor(*counter->max / 2.0));
        else if (show == 2)
          value = static_cast<std::int64_t>(*counter->max);
      } else if (show == 1) {
        value = 1;
      } else if (show == 2) {
        value = 10;
      }
      automation->variables[counter->variable] = core::AutomationValue(value);
    }
  }
  if (indicator) {
    if (show == 0) {
      // Steady Lit: the presented panel copy loses the flash rate; the
      // draft (and any saved item) keeps its own flash_hz.
      for (auto &item : *panel.items)
        if (item.id == draft.id)
          std::get<core::IndicatorItem>(item.content).flash_hz = 0.0;
    }
    if (show == 3)
      automation.reset();
    else if (automation)
      automation->variables[indicator->variable] =
          core::AutomationValue(show != 2);
  }
  core::PanelPresentationOverrides overrides;
  overrides.edit_mode = true;
  overrides.presentation_epoch = now;
  const auto presentation = core::present_panel(
      panel, definitions, states,
      automation ? &*automation : nullptr, overrides, present_now);
  const auto &presentations = presentation.items;
  std::string name;
  std::string state_word;
  for (const auto &row : presentations) {
    if (row.item_id == draft.id) {
      name = row.label.empty() ? row.name : row.label;
      state_word = presented_state_word(row);
      if (indicator && show == 1 && !row.unavailable && row.active)
        state_word = core::indicator_flash_hz(indicator->flash_hz) > 0.0
                         ? "Lit flashing"
                         : "Lit (Flash Hz is off)";
      break;
    }
  }
  preview_->set_backdrop(backdrop_ && backdrop_->value() == 1
                              ? PreviewBackdropKind::bright
                              : PreviewBackdropKind::dark);
  const auto paint = overlay_preview_paint(panel, presentations);
  const auto geometry = core::panel_geometry(panel, presentations.size()).size;
  preview_->set_paint(paint, geometry.width, geometry.height, panel.anchor_x,
                      panel.anchor_y);
  auto new_lines =
      readability_lines_for(panel, presentations, paint, draft.id);
  const bool lines_changed = new_lines != readability_lines_;
  readability_lines_ = std::move(new_lines);
  for (std::size_t line = 0;
       line < static_cast<std::size_t>(kMaxReadabilityLines); ++line) {
    if (readability_[line])
      literal_label(*readability_[line],
                    line < readability_lines_.size()
                        ? review_text(readability_lines_[line])
                        : std::string{});
    if (readability_marks_[line])
      readability_marks_[line]->kind(StatusKind::warning);
  }
  std::string description = "Preview: " +
                            std::string(preview_kind_word(draft)) + " \u201C" +
                            name + "\u201D \u00B7 " + state_word;
  for (const auto &readability_line : readability_lines_)
    description += " " + readability_line;
  accessibility::set_accessible_description(*preview_, description);
  if (lines_changed && frame_) frame_->refit();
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
