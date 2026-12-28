#include "panel_item_dialog.hpp"

#include <array>
#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "appearance_floor.hpp"
#include "editor_pages.hpp"
#include "editor_popup.hpp"
#include "profile_edit.hpp"
#include "editor_color.hpp"
#include "editor_color_chooser.hpp"
#include "profile_mutations.hpp"
#include "item_preview.hpp"
#include "layerc/core/cooldown_engine.hpp"
#include "layerc/core/panel_geometry.hpp"
#include "layerc/core/panel_presentation.hpp"
#include "panel_item_preview_state.hpp"
#include "platform/overlay_preview.hpp"
#include "platform/services.hpp"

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
constexpr const char *input_help =
    "Lights while you press the cooldown's keys or buttons. This item shows only keys the "
    "profile binds. Anyone who can see your screen or stream can see when you press them, also "
    "while you type in the game's chat.";
constexpr const char *input_global =
    "A global profile cannot show key presses, so this item is unavailable. Match the profile to "
    "one program first.";
constexpr const char *input_unbound =
    "No key or button is bound to this cooldown, so this item is unavailable. Bind one first.";

// Rows of Item type. The first five are also the positions of the item contents;
// Timer preset exists only while adding.
constexpr int input_kind = 5;
constexpr int preset_kind = 6;
int kind_row(const core::OverlayItem &item) {
  return std::holds_alternative<core::InputItem>(item.content)
             ? input_kind
             : static_cast<int>(item.content.index());
}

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
[[nodiscard]] const char *preview_kind_word(const core::OverlayItem &item) {
  // The word comes from the draft content because the presentation row
  // folds both timer contents into OverlayItemKind::timer.
  if (std::holds_alternative<core::AutomationTimerItem>(item.content)) return "Automation timer";
  if (std::holds_alternative<core::CooldownActiveTimerItem>(item.content))
    return "Active-duration timer";
  if (std::holds_alternative<core::CounterItem>(item.content)) return "Counter";
  if (std::holds_alternative<core::IndicatorItem>(item.content)) return "Indicator";
  if (std::holds_alternative<core::InputItem>(item.content)) return "Key or button";
  return "Cooldown";
}

[[nodiscard]] std::string hex_color(const std::uint32_t color) {
  char buffer[8]{};
  std::snprintf(buffer, sizeof(buffer), "#%06X", color & 0xFFFFFFU);
  return buffer;
}

void add_line(std::vector<std::string> &lines, std::string line) {
  if (std::ranges::find(lines, line) == lines.end()) lines.push_back(std::move(line));
}

// One readability warning: the pair, its ratio and the threshold. A light
// text color that fails also gets the dark ink suggestion, per the
// Readability rule, when that ink actually reads better on the same ground.
void contrast_line(std::vector<std::string> &lines, const std::uint32_t text,
                   const std::uint32_t against, const char *ground, const double minimum) {
  const double ratio = rgb_contrast_ratio(text, against);
  if (ratio >= minimum) return;
  const bool light =
      rgb_relative_luminance(text) >= 0.5 && rgb_contrast_ratio(dark_ink, against) > ratio;
  std::string line = light ? "Light text " : "Text ";
  line += hex_color(text) + " on " + ground + " " + hex_color(against) + " is only " +
          contrast_ratio_label(ratio) + " (needs " + contrast_ratio_label(minimum) + ")";
  line += light ? "; try " + hex_color(dark_ink) + "." : std::string{"."};
  add_line(lines, std::move(line));
}

[[nodiscard]] bool op_contains(const OverlayPreviewOp &op, const int px, const int py) noexcept {
  return px >= op.x && px < op.x + op.width && py >= op.y && py < op.y + op.height;
}

// Readability lines for the draft item as presented: text against its
// ground and the panel background at 4.5:1, marks against the background
// at 3:1, and a label the painter cuts to fit its rectangle. Derived from
// the painted ops, so the lines match what the well draws. The draft's
// ops are the ones inside its own item rectangle, never a same-named
// neighbour, and its marks are checked with or without a label.
[[nodiscard]] std::vector<std::string>
readability_lines_for(const core::Panel &panel, const std::vector<core::ItemPresentation> &rows,
                      const OverlayPreviewPaint &paint, const std::string &draft_id,
                      const std::optional<core::PanelRect> &draft_rect) {
  std::vector<std::string> lines;
  const auto row = std::ranges::find(rows, draft_id, &core::ItemPresentation::item_id);
  if (row == rows.end() || !draft_rect) return lines;
  const auto inside_draft = [&](const OverlayPreviewOp &op) {
    const int cx = op.x + op.width / 2;
    const int cy = op.y + op.height / 2;
    return cx >= draft_rect->left && cx < draft_rect->right && cy >= draft_rect->top &&
           cy < draft_rect->bottom;
  };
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
    if (op.kind != OverlayPreviewOp::Kind::text || !inside_draft(op)) continue;
    contrast_line(lines, op.rgb, background, "the background", 4.5);
    const int center_x = op.x + op.width / 2;
    const int center_y = op.y + op.height / 2;
    bool fill_behind = false;
    for (std::size_t prior = 0; prior < index && !fill_behind; ++prior) {
      const auto &candidate = paint.ops[prior];
      fill_behind = candidate.kind == OverlayPreviewOp::Kind::fill && candidate.rgb == row->color &&
                    op_contains(candidate, center_x, center_y);
    }
    if (fill_behind) contrast_line(lines, op.rgb, row->color, "the fill", 4.5);
    if (preview_text_is_cut(paint, op, 1.0)) {
      // Name the card or bar the label must fit, from the shared overlay
      // geometry, not the inset text box.
      const auto &shown = row->name.empty() ? row->label : row->name;
      const auto width = bar_style ? static_cast<long long>(panel.bar.width)
                                   : static_cast<long long>(core::overlay_metrics.card_item_width);
      add_line(lines, "\u201C" + review_text(shown) + "\u201D is cut to fit the " +
                          std::to_string(width) + (bar_style ? " px bar." : " px card."));
    }
    break;
  }
  // Marks: the item's colour and the largest edge drawn within the item's
  // own rectangle (a single bar's outline shrinks with its progress; the
  // panel's outer edge is not the item's), whether or not a label is drawn.
  const auto within_draft = [&](const OverlayPreviewOp &op) {
    return op.x >= draft_rect->left && op.y >= draft_rect->top &&
           op.x + op.width <= draft_rect->right && op.y + op.height <= draft_rect->bottom;
  };
  const OverlayPreviewOp *edge = nullptr;
  for (const auto &candidate : paint.ops)
    if (candidate.kind == OverlayPreviewOp::Kind::stroke && within_draft(candidate) &&
        (!edge || candidate.width * candidate.height > edge->width * edge->height))
      edge = &candidate;
  if (edge) {
    for (const std::uint32_t mark : {row->color, edge->rgb}) {
      const double ratio = rgb_contrast_ratio(mark, background);
      if (ratio < 3.0)
        add_line(lines, "Mark " + hex_color(mark) + " is only " + contrast_ratio_label(ratio) +
                            " against the background (needs " + contrast_ratio_label(3.0) + ").");
    }
  }
  return lines;
}

} // namespace

PanelItemDialog::Content::Content(PanelItemDialog &dialog)
    : Fl_Group(0, 0, 0, 0), dialog_(dialog) {}

static int widest_widget_label(std::initializer_list<Fl_Widget *> widgets) {
  fl_font(FL_HELVETICA, kit::body());
  int widest = 0;
  for (auto *widget : widgets)
    if (widget != nullptr && widget->label() != nullptr)
      widest = std::max(widest, static_cast<int>(fl_width(widget->label())));
  return widest;
}

int PanelItemDialog::Content::left_label_width() const {
  return widest_widget_label({dialog_.kind_, dialog_.source_, dialog_.label_, dialog_.maximum_,
                              dialog_.display_, dialog_.flash_, dialog_.interval_});
}

int PanelItemDialog::Content::right_label_width() const {
  return widest_widget_label({dialog_.show_, dialog_.backdrop_});
}

int PanelItemDialog::Content::minimum_width() const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int left = left_label_width() + gap + kit::scaled(170);
  const int right = std::max(kit::scaled(300), right_label_width() + gap + kit::scaled(170));
  return left + gap + right;
}

int PanelItemDialog::Content::height_for(const int width) const {
  return place(0, 0, width, 0, false);
}

int PanelItemDialog::Content::place(const int x, const int y, const int width, const int,
                                    const bool apply) const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int control_h = kit::metric(kit::Metric::control_height);
  const int combo_h = kit::metric(kit::Metric::combo_height);
  const int glyph = kit::metric(kit::Metric::status_glyph);
  const int well_w = kit::scaled(300);
  const int well_h = kit::scaled(150);
  const int right_label_w = right_label_width();
  const int right_w = std::max(well_w, right_label_w + gap + kit::scaled(170));
  const int left_w = std::max(0, width - right_w - gap);
  const int kind = dialog_.kind_ ? dialog_.kind_->value() : 0;
  fl_font(FL_HELVETICA, kit::body());

  int cy = y;
  // RowLabels sit beside their fields at the same height (DesignSystem.md,
  // Geometry); the check boxes and the colour button draw their own text,
  // so they keep the full column width. Kind-conditional labels hide and
  // show with their fields.
  const int label_w = left_label_width();
  const auto row = [&](Fl_Widget *widget, Fl_Widget *label, const int height, const bool shown) {
    if (!shown) {
      if (apply) {
        widget->hide();
        if (label) label->hide();
      }
      return;
    }
    if (apply) {
      widget->show();
      if (label) {
        label->show();
        label->resize(x, cy, label_w, height);
        widget->resize(x + label_w + gap, cy, std::max(0, left_w - label_w - gap), height);
      } else
        widget->resize(x, cy, left_w, height);
    }
    cy += height + gap;
  };
  row(dialog_.kind_, dialog_.kind_label_, combo_h, true);
  row(dialog_.source_, dialog_.source_label_, combo_h, true);
  row(dialog_.custom_label_, nullptr, control_h, true);
  row(dialog_.label_, dialog_.text_label_, control_h, true);
  row(dialog_.use_panel_fill_, nullptr, control_h, true);
  row(dialog_.color_, nullptr, control_h, true);
  row(dialog_.maximum_, dialog_.maximum_label_, control_h, kind == 3);
  row(dialog_.display_, dialog_.display_label_, combo_h, kind == 3);
  row(dialog_.flash_, dialog_.flash_label_, control_h, kind == 4);
  row(dialog_.interval_, dialog_.interval_label_, control_h, kind == preset_kind);

  const int status_w = std::max(0, left_w - glyph - gap);
  const std::string pips_probe = "Pip display requires an integer maximum from 1 to " +
                                 std::to_string(core::max_counter_pips) + ".";
  const int status_h =
      std::max({glyph, kit::wrapped_height(item_help, status_w),
                kit::wrapped_height(input_help, status_w),
                kit::wrapped_height(input_global, status_w),
                kit::wrapped_height(input_unbound, status_w),
                kit::wrapped_height("No compatible source. Configure a cooldown, timer action "
                                    "or variable first.",
                                    status_w),
                kit::wrapped_height(pips_probe.c_str(), status_w),
                kit::wrapped_height("Flashes at 3 Hz; faster flashing is capped.", status_w)});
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
  const auto right_row = [&](Fl_Widget *widget, Fl_Widget *label) {
    if (apply) {
      label->show();
      label->resize(rx, ry, right_label_w, combo_h);
      widget->show();
      widget->resize(rx + right_label_w + gap, ry, std::max(0, right_w - right_label_w - gap),
                     combo_h);
    }
    ry += combo_h + gap;
  };
  right_row(dialog_.show_, dialog_.show_label_);
  right_row(dialog_.backdrop_, dialog_.backdrop_label_);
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
      std::min<std::size_t>(dialog_.readability_lines_.size(), kMaxReadabilityLines);
  for (std::size_t line = 0; line < static_cast<std::size_t>(kMaxReadabilityLines); ++line) {
    if (line >= line_count) {
      if (apply) {
        dialog_.readability_marks_[line]->hide();
        dialog_.readability_[line]->hide();
      }
      continue;
    }
    const int line_h = kit::wrapped_height(dialog_.readability_lines_[line].c_str(), lines_w);
    if (apply) {
      dialog_.readability_marks_[line]->show();
      dialog_.readability_marks_[line]->resize(rx, ry, glyph, glyph);
      dialog_.readability_[line]->show();
      dialog_.readability_[line]->resize(rx + glyph + gap, ry, lines_w, line_h);
    }
    ry += line_h + gap;
  }
  return std::max(left_h, ry - gap - y);
}

void PanelItemDialog::Content::resize(const int x, const int y, const int w, const int h) {
  Fl_Group::resize(x, y, w, h);
  place(x, y, w, h, true);
}

PanelItemDialog::PanelItemDialog(const core::GameProfile &profile,
                                 const std::optional<core::AutomationProfile> &automation,
                                 std::optional<core::OverlayItem> current, Apply apply,
                                 Fl_Window *owner, std::string panel_caption, core::Panel panel,
                                 Announce announce, SteadyTimeout::Now now,
                                 SteadyTimeout::Scheduler scheduler)
    : DialogWindow(1, 1, current ? "Edit overlay item — LayerE" : "Add overlay item — LayerE"),
      profile_(profile), automation_(automation), current_(std::move(current)),
      apply_(std::move(apply)), owner_(owner), panel_caption_(std::move(panel_caption)),
      panel_(std::move(panel)), announce_(std::move(announce)),
      caption_text_(panel_caption_.empty() ? "Panel preview" : panel_caption_),
      wake_([this] { tick_preview(); }, now, scheduler), now_(now) {
  begin();
  content_ = new Content(*this);
  content_->begin();
  // Side RowLabels sit beside their fields; place() aligns and pairs them.
  const auto input = [](const char *label) {
    return new EditorField<Fl_Input>(0, 0, 1, kit::metric(kit::Metric::control_height), label);
  };
  const auto side_label = [](Fl_Group &group, Fl_Widget *field) {
    field->labeltype(FL_NO_LABEL);
    auto *label = new kit::RowLabel(field->label(), *field);
    group.insert(*label, group.find(field));
    return label;
  };
  kind_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height), "Item type");
  kind_label_ = side_label(*content_, kind_);
  kind_->add("Cooldown|Automation timer|Active-duration timer|Counter|Indicator|Key or button");
  if (!current_) kind_->add("Timer preset");
  kind_->value(current_ ? kind_row(*current_) : 0);
  source_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height), "Source");
  source_label_ = side_label(*content_, source_);
  custom_label_ =
      new kit::CheckBox(0, 0, 1, kit::metric(kit::Metric::control_height), "Custom label");
  label_ = input("Item label");
  label_->tooltip("An explicitly empty custom label is preserved.");
  text_label_ = side_label(*content_, label_);
  use_panel_fill_ =
      new kit::CheckBox(0, 0, 1, kit::metric(kit::Metric::control_height), "&Use panel fill");
  color_ = new kit::ColorButton(0, 0, 1, kit::metric(kit::Metric::control_height));
  maximum_ = input("Counter maximum (optional)");
  maximum_label_ = side_label(*content_, maximum_);
  display_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height), "Counter display");
  display_label_ = side_label(*content_, display_);
  display_->add("Number|Pips");
  display_->value(0);
  flash_ = input("Flash Hz (0 = off)");
  flash_->value("0");
  flash_label_ = side_label(*content_, flash_);
  interval_ = input("Preset seconds");
  interval_->value("5");
  interval_label_ = side_label(*content_, interval_);
  status_mark_ =
      new EditorStatusMark(0, 0, kit::scaled(18), kit::metric(kit::Metric::control_height));
  status_ = new kit::WrappedText(0, 0, 1, kit::metric(kit::Metric::control_height), item_help);
  status_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  preview_ = new ItemPreview(0, 0, 1, 1);
  for (int line = 0; line < kMaxReadabilityLines; ++line) {
    readability_marks_[line] =
        new EditorStatusMark(0, 0, kit::scaled(18), kit::metric(kit::Metric::control_height));
    readability_marks_[line]->kind(StatusKind::warning);
    readability_[line] = new kit::WrappedText(0, 0, 1, kit::metric(kit::Metric::control_height));
    readability_[line]->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  }
  caption_ = new kit::WrappedText(0, 0, 1, kit::metric(kit::Metric::control_height));
  caption_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  literal_label(*caption_, review_text(caption_text_));
  show_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height), "Show");
  show_label_ = side_label(*content_, show_);
  backdrop_ = new EditorChoice(0, 0, 1, kit::metric(kit::Metric::combo_height), "Backdrop");
  backdrop_label_ = side_label(*content_, backdrop_);
  backdrop_->add("Dark|Bright");
  backdrop_->value(0);
  content_->end();

  auto &buttons = *new kit::ButtonRow;
  primary_ = new Fl_Button(0, 0, 1, kit::metric(kit::Metric::control_height),
                           current_ ? "&Save item" : "&Add item");
  primary_->callback(
      [](Fl_Widget *, void *data) { static_cast<PanelItemDialog *>(data)->accept(); }, this);
  auto *cancel = new Fl_Button(0, 0, 1, kit::metric(kit::Metric::control_height), "&Cancel");
  cancel->callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
  buttons.action(*primary_);
  buttons.action(*cancel);
  buttons.end();
  primary_button(*primary_);
  dialog_actions(*primary_, *cancel);

  kind_->callback(
      [](Fl_Widget *, void *data) {
        auto &dialog = *static_cast<PanelItemDialog *>(data);
        dialog.fill_sources();
        dialog.rebuild_show_items();
        dialog.update_fields();
      },
      this);
  // The source decides whether a key or button item can show anything.
  source_->callback(
      [](Fl_Widget *, void *data) { static_cast<PanelItemDialog *>(data)->update_fields(); }, this);
  custom_label_->callback(
      [](Fl_Widget *, void *data) { static_cast<PanelItemDialog *>(data)->update_fields(); }, this);
  label_->when(FL_WHEN_CHANGED);
  label_->callback(
      [](Fl_Widget *, void *data) { static_cast<PanelItemDialog *>(data)->update_fields(); }, this);
  flash_->when(FL_WHEN_CHANGED);
  flash_->callback(
      [](Fl_Widget *, void *data) { static_cast<PanelItemDialog *>(data)->update_fields(); }, this);
  maximum_->when(FL_WHEN_CHANGED);
  const auto counter_changed = [](Fl_Widget *, void *data) {
    auto &dialog = *static_cast<PanelItemDialog *>(data);
    dialog.rebuild_show_items(true);
    dialog.refresh_preview();
  };
  maximum_->callback(counter_changed, this);
  display_->callback(counter_changed, this);
  show_->callback(
      [](Fl_Widget *, void *data) { static_cast<PanelItemDialog *>(data)->refresh_preview(); },
      this);
  backdrop_->callback(
      [](Fl_Widget *, void *data) { static_cast<PanelItemDialog *>(data)->refresh_preview(); },
      this);
  use_panel_fill_->callback(
      [](Fl_Widget *, void *data) {
        auto &dialog = *static_cast<PanelItemDialog *>(data);
        if (dialog.use_panel_fill_->value())
          dialog.item_color_.reset();
        else
          dialog.item_color_ = dialog.panel_.bar.fill_color;
        dialog.sync_color_button();
        dialog.update_fields();
        dialog.refresh_preview();
      },
      this);
  color_->callback(
      [](Fl_Widget *, void *data) { static_cast<PanelItemDialog *>(data)->pick_color(); }, this);
  for (Fl_Widget *field :
       std::array<Fl_Widget *, 12>{kind_, source_, custom_label_, label_, use_panel_fill_, color_,
                                   maximum_, display_, flash_, interval_, show_, backdrop_})
    accessibility::describe_with(*field, *status_);

  std::string source;
  if (current_) item_color_ = current_->color;
  sync_color_button();
  if (current_) {
    custom_label_->value(current_->label.has_value());
    label_->value(current_->label.value_or("").c_str());
    if (const auto *item = std::get_if<core::CooldownItem>(&current_->content))
      source = item->cooldown_id;
    if (const auto *item = std::get_if<core::AutomationTimerItem>(&current_->content))
      source = item->timer_id;
    if (const auto *item = std::get_if<core::CooldownActiveTimerItem>(&current_->content))
      source = item->cooldown_id;
    if (const auto *item = std::get_if<core::InputItem>(&current_->content))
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

  frame_ = new kit::DialogFrame(*this, *content_, buttons, 800, 0, kit::DialogSizing::fixed);
  end();
  set_modal();
  if (owner_) {
    screen_num(owner_->screen_num());
    position(owner_->x(), owner_->y());
  }
  fill_sources(source);
  rebuild_show_items();
  update_fields();
  if (owner_)
    position(owner_->x() + (owner_->w() - w()) / 2, owner_->y() + (owner_->h() - h()) / 2);
  frame_->place();
  apply_editor_window_appearance(*this);
}

PanelItemDialog::~PanelItemDialog() {
  wake_.cancel();
  Fl_Double_Window::hide();
  delete frame_;
}

void PanelItemDialog::fill_sources(const std::string &selected) {
  clear_editor_menu(*source_);
  source_ids_.clear();
  const auto add = [&](const std::string &id, const std::string &name) {
    if (std::ranges::find(source_ids_, id) != source_ids_.end()) return;
    source_ids_.push_back(id);
    add_choice(*source_, name.empty() || name == id ? id : name + " — " + id);
  };
  const auto kind = kind_->value();
  if (kind == 0 || kind == 2 || kind == input_kind || kind == preset_kind) {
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
        const bool compatible =
            numeric || (kind == 4 && variable.type == core::AutomationValueType::boolean);
        if (compatible) add(variable.id, variable.id);
      }
    }
  }
  auto chosen = selected;
  if (!chosen.empty() && std::ranges::find(source_ids_, chosen) == source_ids_.end())
    add(chosen, chosen + " (unavailable)");
  // A new indicator keeps the Boolean-first default when one is available.
  if (chosen.empty() && kind == 4 && automation_) {
    const auto flag =
        std::ranges::find_if(automation_->variables, [](const core::AutomationVariable &variable) {
          return variable.type == core::AutomationValueType::boolean;
        });
    if (flag != automation_->variables.end() &&
        std::ranges::find(source_ids_, flag->id) != source_ids_.end())
      chosen = flag->id;
  }
  const auto found = std::ranges::find(source_ids_, chosen);
  source_->value(source_ids_.empty()          ? -1
                 : found == source_ids_.end() ? 0
                                              : static_cast<int>(found - source_ids_.begin()));
}

void PanelItemDialog::sync_color_button() {
  use_panel_fill_->value(!item_color_);
  const auto shown = item_color_.value_or(panel_.bar.fill_color);
  color_->copy_label(("Color " + format_rgb(shown)).c_str());
  kit::set_color_button(*color_, "Color", shown);
  color_->redraw();
}

void PanelItemDialog::pick_color() {
  const auto &bar = panel_.bar;
  const auto choice =
      overlay_color_choice({item_color_.value_or(bar.fill_color), bar.background_color,
                            bar.border_color, bar.text_color, bar.show_text},
                           OverlayColorPart::fill, caption_text_);
  const auto chosen = choose_color(*color_, choice);
  if (!chosen) return;
  // Accepting the picker pins the selected RGB, even when it matches the panel.
  item_color_ = *chosen;
  sync_color_button();
  refresh_preview();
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
  else if (kind_->value() == input_kind) {
    const auto row = source_->value();
    const auto *id = row >= 0 && static_cast<std::size_t>(row) < source_ids_.size()
                         ? &source_ids_[static_cast<std::size_t>(row)]
                         : nullptr;
    if (profile_.game.global)
      set_status(input_global, StatusKind::warning);
    else if (id != nullptr && std::ranges::find(profile_.bindings, *id,
                                                &core::InputBinding::cooldown_id) ==
                                  profile_.bindings.end())
      set_status(input_unbound, StatusKind::warning);
    else
      set_status(input_help, StatusKind::none);
  } else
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
  item.label = custom_label_->value() ? std::optional<std::string>(label_->value()) : std::nullopt;
  item.color = item_color_;
  const auto source = source_->value();
  const std::string id = source >= 0 && static_cast<std::size_t>(source) < source_ids_.size()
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
    if (*maximum_->value()) counter.max = number(maximum_->value()).value_or(0.0);
    counter.display =
        display_->value() == 1 ? core::CounterDisplay::pips : core::CounterDisplay::number;
    item.content = std::move(counter);
    break;
  }
  case 4: {
    const auto rate = number(flash_->value());
    item.content = core::IndicatorItem{id, rate ? *rate : 0.0};
    break;
  }
  case input_kind:
    item.content = core::InputItem{id};
    break;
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
    const auto draft = draft_item();
    const auto values = counter_preview_values(std::get<core::CounterItem>(draft.content));
    if (values)
      for (const double value : *values) show_->add(number_text(value).c_str());
    show_->add("Unavailable");
  } else if (kind == 4)
    show_->add("Lit|Lit flashing|Off|Unavailable");
  else if (kind == 1 || kind == 2)
    show_->add("Running|Stopped|Unavailable");
  else if (kind == input_kind)
    show_->add("Pressed|Not pressed|Unavailable");
  else
    show_->add("Ready|Cooling|Unavailable");
  show_->value(keep_index && selected >= 0 && selected < show_->size() ? selected : 0);
}

void PanelItemDialog::hide() {
  wake_.cancel();
  motion_active_ = false;
  DialogWindow::hide();
}

void PanelItemDialog::arm_preview_timer(const StagedItemPreview &staged,
                                        const core::TimePoint now) {
  if (!motion_active_ || !staged.moving) {
    wake_.cancel();
    return;
  }
  if (staged.cooldown_moving) {
    // The Windows overlay countdown cadence.
    wake_.start(std::chrono::milliseconds{16});
    return;
  }
  if (staged.next_wakeup) {
    const auto minimum = std::chrono::milliseconds{1};
    wake_.start(std::max<std::chrono::steady_clock::duration>(*staged.next_wakeup - now, minimum));
  } else {
    wake_.cancel();
  }
}

void PanelItemDialog::tick_preview() {
  // A tick only restages and repaints: readability lines, the description
  // and the layout are edit-time concerns and never change here.
  if (!motion_active_ || !preview_) return;
  if (!preview_motion_enabled()) {
    motion_active_ = false;
    refresh_preview();
    return;
  }
  const auto now = now_();
  const auto staged =
      stage_item_preview(profile_, automation_, panel_, draft_item(), current_.has_value(),
                         show_ ? show_->value() : 0, motion_epoch_, now, true);
  motion_epoch_ = staged.epoch;
  preview_->set_paint(staged.paint, staged.width, staged.height, staged.panel.anchor_x,
                      staged.panel.anchor_y, staged.draft_rect);
  arm_preview_timer(staged, now);
}

void PanelItemDialog::refresh_preview() {
  if (!preview_) return;
  const auto draft = draft_item();
  const int show = show_ ? show_->value() : 0;
  const auto now = now_();
  const bool moving_state =
      (std::get_if<core::CooldownItem>(&draft.content) && show == 1) ||
      (std::get_if<core::IndicatorItem>(&draft.content) && show == 1 &&
       core::indicator_flash_hz(std::get<core::IndicatorItem>(draft.content).flash_hz) > 0.0);
  const bool want_motion = moving_state && preview_motion_enabled();
  if (want_motion && !motion_active_) motion_epoch_ = now;
  motion_active_ = want_motion;
  const auto staged = stage_item_preview(profile_, automation_, panel_, draft, current_.has_value(),
                                         show, motion_epoch_, now, want_motion);
  motion_epoch_ = staged.epoch;
  preview_->set_backdrop(backdrop_ && backdrop_->value() == 1 ? PreviewBackdropKind::bright
                                                              : PreviewBackdropKind::dark);
  preview_->set_paint(staged.paint, staged.width, staged.height, staged.panel.anchor_x,
                      staged.panel.anchor_y, staged.draft_rect);
  auto new_lines =
      readability_lines_for(staged.panel, staged.items, staged.paint, draft.id, staged.draft_rect);
  const bool lines_changed = new_lines != readability_lines_;
  readability_lines_ = std::move(new_lines);
  for (std::size_t line = 0; line < static_cast<std::size_t>(kMaxReadabilityLines); ++line) {
    if (readability_[line])
      literal_label(*readability_[line], line < readability_lines_.size()
                                             ? review_text(readability_lines_[line])
                                             : std::string{});
    if (readability_marks_[line]) readability_marks_[line]->kind(StatusKind::warning);
  }
  std::string description = "Preview: " + std::string(preview_kind_word(draft)) + " \u201C" +
                            staged.name + "\u201D \u00B7 " + staged.state_word;
  for (const auto &readability_line : readability_lines_) description += " " + readability_line;
  accessibility::set_accessible_description(*preview_, description);
  if (lines_changed && frame_) frame_->refit();
  arm_preview_timer(staged, now);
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
  // A preserved non-RGB color extension stays only while no typed color
  // is pinned; refuse the conflict inline, keep the extension untouched,
  // and send the user to Use panel fill to retry.
  if (current_ && !current_->color && item_color_ && current_->extra_fields.contains("color")) {
    error("This item already stores non-RGB color data. Check Use panel "
          "fill to keep it.",
          use_panel_fill_);
    return;
  }
  PanelItemDraft draft;
  if (current_) draft.item = *current_;
  draft.item.label =
      custom_label_->value() ? std::optional<std::string>(label_->value()) : std::nullopt;
  draft.item.color = item_color_;
  switch (kind_->value()) {
  case 0:
    draft.item.content = core::CooldownItem{id};
    break;
  case 1:
    draft.item.content = core::AutomationTimerItem{id};
    break;
  case 2:
    draft.item.content = core::CooldownActiveTimerItem{id};
    break;
  case 3: {
    core::CounterItem counter;
    counter.variable = id;
    if (*maximum_->value()) {
      counter.max = number(maximum_->value());
      if (!counter.max || *counter.max <= 0.0) {
        error("Counter maximum must be a finite positive number, or empty.", maximum_);
        return;
      }
    }
    counter.display =
        display_->value() == 1 ? core::CounterDisplay::pips : core::CounterDisplay::number;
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
        existing != nullptr && existing->flash_hz > core::max_shown_indicator_flash_hz &&
        existing->flash_hz <= core::max_indicator_flash_hz && rate && *rate == existing->flash_hz;
    if (!rate ||
        (*rate != 0.0 && !preserved_high_flash &&
         (*rate < core::min_indicator_flash_hz || *rate > core::max_shown_indicator_flash_hz))) {
      error("Flash Hz must be 0 (off), or between 0.5 and 3.", flash_);
      return;
    }
    draft.item.content = core::IndicatorItem{id, *rate};
    break;
  }
  case input_kind:
    draft.item.content = core::InputItem{id};
    break;
  case preset_kind: {
    const auto interval = parse_duration_seconds(interval_->value());
    if (!interval || *interval < core::min_automation_timer_interval) {
      error("Preset seconds must be at least 0.05 and within the cooldown limit.", interval_);
      return;
    }
    draft.timer_preset = true;
    draft.interval = *interval;
    draft.item.content = core::CooldownItem{id};
    break;
  }
  default:
    error("Unknown item types are preserved but cannot be edited.", kind_);
    return;
  }
  if (const auto failure = apply_(draft)) {
    error(*failure, nullptr);
    return;
  }
  hide();
}

} // namespace layerc::editor
