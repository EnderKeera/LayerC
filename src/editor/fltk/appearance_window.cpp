#include "appearance_window.hpp"
#include "appearance_paint.hpp"
#include "appearance_preview.hpp"
#include "accessible_widgets.hpp"
#include "editor_accessibility.hpp"
#include "editor_color.hpp"
#include "editor_color_chooser.hpp"
#include "editor_style.hpp"
#include "kit/color_button.hpp"
#include "kit/list_browser.hpp"
#include "kit/painters.hpp"
#include "kit/status.hpp"
#include "options_window.hpp"
#include "overlay_contrast.hpp"
#include "shortcuts_window.hpp"
#include "profile_mutations.hpp"
#include "platform/editor_appearance_store.hpp"
#include "platform/window_chrome.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include "kit/dialog_keys.hpp"
#include <FL/Fl_Input.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace layerc::editor {
namespace {

class AppearanceDialog;
void apply_desktop_appearance(const EditorAppearance &appearance, Fl_Window &root,
                              const Fl_Widget *sidebar, const Fl_Widget *preview,
                              AppearanceDialog *dialog = nullptr);

// Fl_Button::draw may change the pressed ink; a return button keeps it.
// Measure both against the same states refresh_primary_button paints.
template <class Inspect>
std::optional<RoleContrastFailure>
inspect_primary_contrast(const EditorAppearance &appearance, const Fl_Color ink,
                         const Fl_Color rest, const Fl_Color pressed, const Inspect &inspect) {
  const bool system_accent = appearance.theme == EditorTheme::system && !appearance.accent;
  constexpr auto role = static_cast<std::size_t>(EditorRole::button);
  const auto check = [&](const ContrastPairKind pair, const Fl_Color text, const Fl_Color fill) {
    const RoleContrastFailure result{
        EditorRole::button, pair, rgb_contrast_ratio(kit::rgb_of(text), kit::rgb_of(fill)), {},
        SurfacePart::fill,  true};
    return inspect(result) ? std::optional{result} : std::nullopt;
  };
  if (!system_accent) {
    if (auto failure = check(ContrastPairKind::text_fill, ink, rest)) return failure;
  } else if (!appearance.overrides[role].fill) {
    return std::nullopt;
  }
  const auto fills = kit::primary_button_fills(appearance, std::nullopt);
  if (fills.hover != fills.rest)
    if (auto failure = check(ContrastPairKind::text_hover, ink, kit::fl_of(fills.hover)))
      return failure;
  if (auto failure = check(ContrastPairKind::text_selection, ink, pressed)) return failure;
  return check(ContrastPairKind::text_selection, fl_contrast(ink, pressed), pressed);
}

// A color row's glyph. It paints like EditorStatusMark but is not one: the
// dialog's single status mark stays the one its status line follows.
class RowGlyph final : public Fl_Box {
public:
  RowGlyph() : Fl_Box(0, 0, 0, 0) {}
  void kind(const StatusKind value) {
    if (kind_ == value) return;
    kind_ = value;
    redraw();
  }

protected:
  void draw() override {
    draw_box();
    const int size = kit::metric(kit::Metric::status_glyph);
    const int top = y() + std::max(0, (std::min(h(), FL_NORMAL_SIZE + 8) - size) / 2);
    kit::paint_status_glyph(kind_, x() + (w() - size) / 2, top);
  }

private:
  StatusKind kind_{StatusKind::none};
};

std::string hex_or_empty(const std::optional<std::uint32_t> &color) {
  return color ? format_rgb(*color) : std::string{};
}

std::vector<PaintedTextPair> dialog_pairs(Fl_Window &root, const Fl_Widget *sidebar,
                                          const Fl_Widget *preview, Fl_Window &dialog,
                                          const EditorAppearance &appearance) {
  PairScope scope{sidebar, preview, appearance.theme != EditorTheme::system, {}};
  const PaintedSurface background{EditorRole::window, false, SurfacePart::fill};
  collect_pairs(root, scope, background);
  if (&root != &dialog) collect_pairs(dialog, scope, background);
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
    if (window != &root && window != &dialog && appearance_document_window(*window))
      collect_pairs(*window, scope, background);
  for (const auto &hint : options_painted_text) scope.add(hint, background);
  for (const auto &shortcut : shortcuts_painted_text) scope.add(shortcut, background);
  return std::move(scope.pairs);
}

std::optional<std::uint32_t> button_hover_fill(const EditorAppearance &appearance) {
  if (appearance.theme == EditorTheme::system) return std::nullopt;
  return kit::neutral_button_hover_fill(appearance, std::nullopt);
}

std::optional<RoleContrastFailure> dialog_failure(const EditorAppearance &appearance,
                                                  const Fl_Button &primary,
                                                  const std::vector<PaintedTextPair> &pairs) {
  if (editor_style_contrast_palette()) return std::nullopt;
  if (auto failure = first_role_contrast_failure(appearance, system_role_set(), pairs,
                                                 button_hover_fill(appearance)))
    return failure;
  if (auto failure = primary_contrast_failure(primary, appearance)) return failure;
  return shared_appearance_failure(appearance);
}

class AppearanceDialog final : public kit::DialogWindow {
  class Content final : public Fl_Group, public kit::DialogContent {
  public:
    static constexpr std::array field_labels{"Accent #RRGGBB", "Role fill",  "Role text",
                                             "Role border",    "Role hover", "Role selection",
                                             "Role disabled"};
    static constexpr std::array chooser_labels{
        "Choose accent...", "Choose fill...",      "Choose text...",    "Choose border...",
        "Choose hover...",  "Choose selection...", "Choose disabled..."};
    static constexpr const char *preview_caption = "Preview \xC2\xB7 click a part to pick its role";
    static constexpr const char *note_text = "Leave a color field empty to use the preset.";
    // The longest line the status row can be asked to show (an invalid-field
    // message); the band reserves its wrapped height so failures never
    // push the rows above it around.
    static constexpr const char *status_probe =
        "Role selection must be #RRGGBB or empty; the last valid colors stay previewed.";
    Content() : Fl_Group(0, 0, 0, 0) {
      const int control = kit::metric(kit::Metric::control_height),
                combo = kit::metric(kit::Metric::combo_height);
      theme_ = new EditorChoice(0, 0, 0, combo);
      preset_label_ = new kit::RowLabel("&Preset", *theme_);
      insert(*preset_label_, theme_);
      // Menu paths treat '/' as a submenu: add a placeholder, then the label.
      for (std::size_t index = 0; index < static_cast<std::size_t>(EditorTheme::count); ++index) {
        const auto item = theme_->add(("theme-" + std::to_string(index)).c_str());
        theme_->replace(item, std::string(theme_label(static_cast<EditorTheme>(index))).c_str());
      }
      // Progressive disclosure: the role band starts hidden and is not saved.
      advanced_ = new Fl_Button(0, 0, 0, control, show_advanced_label);
      // Creation order is tab order: preset, toggle, accent, then the list
      // before the role fields it scopes (labels and the note are skipped).
      // Each field keeps its raw label as its spoken name; the row label
      // beside it is what shows.
      const auto make_field = [&](std::size_t index) {
        fields_[index] = new EditorField<Fl_Input>(0, 0, 0, control, field_labels[index]);
        fields_[index]->labeltype(FL_NO_LABEL);
        fields_[index]->textfont(FL_COURIER);
        labels_[index] = new kit::RowLabel(row_labels[index], *fields_[index]);
        insert(*labels_[index], fields_[index]);
        choosers_[index] = new kit::ColorButton(0, 0, 0, control);
      };
      make_field(0);
      note_ = new kit::WrappedText(0, 0, 0, 0, note_text);
      note_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
      // Not focusable: the Control role list below stays the keyboard path.
      preview_ = new AppearancePreview(0, 0, 0, AppearancePreview::preferred_height());
      preview_->label(preview_caption);
      preview_->align(FL_ALIGN_TOP_LEFT);
      role_ = new kit::ListBrowser(0, 0, 0, 0);
      role_label_ = new kit::RowLabel("Control &role", *role_);
      role_heading_ = new Fl_Box(0, 0, 0, 0);
      role_heading_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      role_->when(FL_WHEN_CHANGED);
      for (std::size_t index = 0; index < editor_role_count; ++index)
        role_->add(std::string(role_label(static_cast<EditorRole>(index))).c_str());
      role_->value(1);
      for (std::size_t index = 1; index < fields_.size(); ++index) make_field(index);
      reset_role_ = new Fl_Button(0, 0, 0, control, "Reset s&elected");
      mark_ = new EditorStatusMark(0, 0, 0, 0);
      status_ = new kit::WrappedText(0, 0, 0, 0);
      status_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
      // Each row's nearest contrast check and its Changed marker. They take
      // no focus and come after the dialog's own mark and line, so the
      // dialog's status line stays the first mark and the text it leads.
      for (std::size_t index = 0; index < fields_.size(); ++index) {
        row_marks_[index] = new RowGlyph();
        row_status_[index] = new kit::WrappedText(0, 0, 0, 0);
        row_status_[index]->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
        row_changed_[index] = new kit::WrappedText(0, 0, 0, 0);
        row_changed_[index]->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
      }
      end();
      set_advanced(false);
    }
    // Show or hide the role band: the Control role list, its part rows and Reset.
    void set_advanced(const bool shown) {
      advanced_shown_ = shown;
      advanced_->label(shown ? hide_advanced_label : show_advanced_label);
      const auto reveal = [shown](Fl_Widget *widget) { shown ? widget->show() : widget->hide(); };
      reveal(role_);
      reveal(role_label_);
      reveal(role_heading_);
      for (std::size_t index = 1; index < fields_.size(); ++index) {
        reveal(labels_[index]);
        reveal(fields_[index]);
        reveal(choosers_[index]);
        reveal(row_marks_[index]);
        reveal(row_status_[index]);
        reveal(row_changed_[index]);
      }
      reveal(reset_role_);
    }
    [[nodiscard]] bool advanced_shown() const noexcept { return advanced_shown_; }
    // One row's StatusText: its glyph, its nearest check and, for an
    // explicit override that differs from the preset, "Changed".
    void set_row_status(const std::size_t index, const StatusKind kind, const std::string &line,
                        const bool changed, const Fl_Color ink, const Fl_Color changed_ink) {
      row_marks_[index]->kind(kind);
      row_status_[index]->copy_label(line.c_str());
      row_status_[index]->labelcolor(ink);
      row_changed_[index]->label(changed ? changed_text : "");
      row_changed_[index]->labelcolor(changed_ink);
      fit_row(index);
      row_status_[index]->redraw();
      row_changed_[index]->redraw();
    }
    static constexpr const char *changed_text = "Changed";
    [[nodiscard]] Fl_Group &group() override { return *this; }
    [[nodiscard]] int minimum_width() const override {
      const int gap = kit::metric(kit::Metric::gap_dialog);
      const int top = top_label_width(), hex = hex_width(), part = part_label_width();
      const int preset = preset_width(hex);
      fl_font(FL_HELVETICA, kit::body());
      const int column = role_width() + gap;
      int widest = column + kit::button_width(reset_role_->label());
      widest = std::max(widest, top + gap + preset + gap + toggle_width());
      widest = std::max(widest, top + gap + hex + gap + chooser_width());
      widest = std::max(widest, column + part + gap + hex + gap + chooser_width());
      widest = std::max(widest, longest_word(preview_caption));
      widest = std::max(widest, longest_word(note_text));
      widest = std::max(widest, longest_word(status_probe));
      return widest;
    }
    [[nodiscard]] int height_for(int width) const override { return place(0, 0, width, false); }
    void resize(int x, int y, int w, int h) override {
      Fl_Group::resize(x, y, w, h);
      (void)place(x, y, w, true);
    }
    static constexpr const char *show_advanced_label = "Show &advanced colors";
    static constexpr const char *hide_advanced_label = "Hide &advanced colors";
    static constexpr std::array row_labels{"Acce&nt", "&Fill",      "&Text",    "&Border",
                                           "&Hover",  "&Selection", "&Disabled"};
    EditorChoice *theme_{};
    kit::RowLabel *preset_label_{};
    Fl_Button *advanced_{};
    kit::ListBrowser *role_{};
    kit::RowLabel *role_label_{};
    Fl_Box *role_heading_{};
    AppearancePreview *preview_{};
    std::array<Fl_Input *, 7> fields_{};
    std::array<kit::ColorButton *, 7> choosers_{};
    std::array<kit::RowLabel *, 7> labels_{};
    std::array<RowGlyph *, 7> row_marks_{};
    std::array<Fl_Box *, 7> row_status_{};
    std::array<Fl_Box *, 7> row_changed_{};
    Fl_Button *reset_role_{};
    EditorStatusMark *mark_{};
    Fl_Box *status_{};

  private:
    bool advanced_shown_{};
    [[nodiscard]] static int role_width() { return kit::scaled(168); }
    [[nodiscard]] static int toggle_width() {
      return std::max(kit::button_width(show_advanced_label),
                      kit::button_width(hide_advanced_label));
    }
    // The right edge each row's status may reach, from the last layout.
    mutable std::array<int, 7> row_rights_{};
    // The check takes its measured width, clipped to the row; Changed
    // follows it.
    void fit_row(const std::size_t index) const {
      auto &row_status = *row_status_[index];
      auto &changed = *row_changed_[index];
      const int gap = kit::metric(kit::Metric::gap_dialog);
      const bool marked = changed.label() && *changed.label();
      const int changed_w = marked ? kit::text_width(changed_text) : 0;
      const int room =
          std::max(0, row_rights_[index] - row_status.x() - (marked ? changed_w + gap : 0));
      const int text_w = row_status.label() && *row_status.label()
                             ? std::min(room, kit::text_width(row_status.label()))
                             : 0;
      row_status.resize(row_status.x(), row_status.y(), text_w, row_status.h());
      changed.resize(row_status.x() + text_w + (text_w ? gap : 0), row_status.y(), changed_w,
                     row_status.h());
    }
    // The swatch-and-hex chooser has one fixed width (DesignSystem.md,
    // AppearanceRoles).
    [[nodiscard]] static int chooser_width() { return kit::scaled(132); }
    // Row labels share one measured width per group: Preset with Accent,
    // and the role parts beside the Control role list.
    [[nodiscard]] static int top_label_width() {
      return std::max(kit::text_width("&Preset"), kit::text_width(row_labels[0]));
    }
    [[nodiscard]] static int part_label_width() {
      int widest = 0;
      for (std::size_t index = 1; index < row_labels.size(); ++index)
        widest = std::max(widest, kit::text_width(row_labels[index]));
      return widest;
    }
    // The hex field fits #FFFFFF in the mono face and does not stretch.
    [[nodiscard]] int hex_width() const {
      fl_font(FL_COURIER, kit::body());
      const int measured = static_cast<int>(std::ceil(fl_width("#FFFFFF"))) +
                           Fl::box_dw(fields_[0]->box()) +
                           2 * kit::metric(kit::Metric::focus_width);
      return std::max(kit::metric(kit::Metric::color_hex_width), measured);
    }
    // The preset choice spans the accent field and chooser below it, and
    // always fits its longest preset name.
    [[nodiscard]] int preset_width(const int hex) const {
      fl_font(FL_HELVETICA, kit::body());
      int longest = 0;
      for (int index = 0; index < theme_->size(); ++index)
        if (const char *name = theme_->text(index))
          longest = std::max(longest, kit::text_width(name));
      return std::max(hex + kit::metric(kit::Metric::gap_dialog) + chooser_width(),
                      longest + kit::metric(kit::Metric::combo_height) +
                          2 * kit::metric(kit::Metric::gap_dialog));
    }
    static int longest_word(const char *text) {
      int widest = 0;
      std::string_view rest = text;
      while (!rest.empty()) {
        const auto word = rest.substr(0, rest.find(' '));
        int word_w = 0, word_h = 0;
        const std::string piece(word);
        fl_measure(piece.c_str(), word_w, word_h);
        widest = std::max(widest, word_w);
        rest.remove_prefix(std::min(word.size() + 1, rest.size()));
      }
      return widest;
    }
    Fl_Box *note_{};
    [[nodiscard]] int place(int x, int y, int w, const bool layout) const {
      const int top_label = top_label_width(), part_label = part_label_width(), hex = hex_width();
      const int preset = preset_width(hex);
      fl_font(FL_HELVETICA, kit::body());
      const int caption = fl_height(), gap = kit::metric(kit::Metric::gap_dialog),
                control = kit::metric(kit::Metric::control_height),
                combo = kit::metric(kit::Metric::combo_height);
      int cy = y;
      // Label, mono hex field and chooser share one row.
      const auto color_row = [&](const std::size_t index, const int start, const int label_w,
                                 const int row_y) {
        if (!layout) return;
        const int field_x = x + start + label_w + gap;
        labels_[index]->labelsize(kit::body());
        labels_[index]->resize(x + start, row_y, label_w, control);
        fields_[index]->textsize(kit::body());
        fields_[index]->resize(field_x, row_y, hex, control);
        choosers_[index]->labelsize(kit::body());
        choosers_[index]->resize(field_x + hex + gap, row_y, chooser_width(), control);
        // The glyph centres on the row like the text beside it.
        const int status_x = field_x + hex + 2 * gap + chooser_width();
        const int glyph = kit::metric(kit::Metric::status_glyph);
        const int mark_h = std::min(control, FL_NORMAL_SIZE + 8);
        row_marks_[index]->resize(status_x, row_y + (control - mark_h) / 2, glyph, mark_h);
        row_status_[index]->labelsize(kit::body());
        row_changed_[index]->labelsize(kit::body());
        row_status_[index]->resize(status_x + glyph + gap / 2, row_y, 0, control);
        row_changed_[index]->resize(status_x + glyph + gap / 2, row_y, 0, control);
        row_rights_[index] = x + w;
        fit_row(index);
      };
      {
        // The preset choice and the toggle center on one row as tall as
        // the taller of the two.
        const int toggle_w = toggle_width(), row = std::max(combo, control);
        if (layout) {
          preset_label_->labelsize(kit::body());
          preset_label_->resize(x, cy, top_label, row);
          theme_->resize(x + top_label + gap, cy + (row - combo) / 2, preset, combo);
          advanced_->resize(x + w - toggle_w, cy + (row - control) / 2, toggle_w, control);
        }
        cy += row + gap;
      }
      color_row(0, 0, top_label, cy);
      cy += control + gap;
      const int note_h = kit::wrapped_height(note_text, w);
      if (layout) note_->resize(x, cy, w, note_h);
      cy += note_h + gap;
      const int preview_h = AppearancePreview::preferred_height();
      if (layout) {
        kit::caption_above(*preview_);
        preview_->resize(x, cy + caption + kit::caption_gap(), w, preview_h);
      }
      cy += caption + kit::caption_gap() + preview_h + gap;
      if (advanced_shown_) {
        const int start = role_width() + gap;
        if (layout) {
          role_label_->resize(x, cy, role_width(), caption);
          role_heading_->resize(x + start, cy, w - start, caption);
        }
        cy += caption + kit::caption_gap();
        const int top = cy, row_pitch = kit::metric(kit::Metric::row_pitch);
        for (std::size_t index = 1; index < fields_.size(); ++index)
          color_row(index, start, part_label, top + static_cast<int>(index - 1) * row_pitch);
        cy = top + static_cast<int>(fields_.size() - 2) * row_pitch + control + gap;
        if (layout)
          reset_role_->resize(x + start, cy, kit::button_width(reset_role_->label()), control);
        cy += control;
        const int pitch = kit::metric(kit::Metric::list_row) + role_->linespacing();
        cy = std::max(cy, top + role_->size() * pitch + Fl::box_dh(role_->box()));
        if (layout) role_->resize(x, top, role_width(), cy - top);
        cy += gap;
      }
      const int glyph = kit::metric(kit::Metric::status_glyph);
      const int status_w = w - glyph - gap;
      const int status_h =
          std::max({glyph, 3 * caption, kit::wrapped_height(status_probe, status_w)});
      if (layout) {
        mark_->resize(x, cy, glyph, status_h);
        status_->resize(x + glyph + gap, cy, status_w, status_h);
      }
      cy += status_h;
      return cy - y;
    }
  };

public:
  AppearanceDialog(const EditorAppearance &current, Fl_Window &root, const Fl_Widget *sidebar,
                   const Fl_Widget *preview, EditorAccessibility *a11y, AppearanceSaver saver,
                   Fl_Window *owner = nullptr)
      : DialogWindow(720, 535, "Appearance — LayerE"), staged(current), a11y_(a11y),
        saver_(std::move(saver)), root_(root), sidebar_(sidebar), preview_(preview) {
    content_ = new Content;
    theme = content_->theme_;
    role = content_->role_;
    accent = content_->fields_[0];
    fill = content_->fields_[1];
    text = content_->fields_[2];
    border = content_->fields_[3];
    hover = content_->fields_[4];
    selection = content_->fields_[5];
    disabled = content_->fields_[6];
    status_mark = content_->mark_;
    status = content_->status_;
    for (Fl_Input *field : color_fields()) {
      field->when(FL_WHEN_CHANGED);
      field->callback(
          [](Fl_Widget *, void *self) {
            auto &dialog = *static_cast<AppearanceDialog *>(self);
            if (dialog.read_fields()) dialog.preview_changes();
          },
          this);
    }
    for (std::size_t index = 0; index < content_->choosers_.size(); ++index) {
      choosers_[index] = {this, index, content_->choosers_[index], Content::chooser_labels[index]};
      content_->choosers_[index]->callback(
          [](Fl_Widget *, void *data) {
            const auto &target = *static_cast<const Target *>(data);
            target.dialog->pick(target.index);
          },
          &choosers_[index]);
    }
    chooser_count_ = choosers_.size();
    theme->callback(
        [](Fl_Widget *, void *self) {
          auto &dialog = *static_cast<AppearanceDialog *>(self);
          dialog.staged.theme = static_cast<EditorTheme>(dialog.theme->value());
          dialog.preview_changes();
        },
        this);
    role->callback(
        [](Fl_Widget *, void *self) {
          auto &dialog = *static_cast<AppearanceDialog *>(self);
          const int row = dialog.role->value();
          if (row < 1 || row > dialog.role->size()) {
            dialog.restore_selection();
            return;
          }
          dialog.select_role(static_cast<EditorRole>(row - 1));
        },
        this);
    content_->advanced_->callback(
        [](Fl_Widget *, void *self) {
          auto &dialog = *static_cast<AppearanceDialog *>(self);
          dialog.show_advanced(!dialog.content_->advanced_shown());
          dialog.content_->advanced_->take_focus();
        },
        this);
    content_->preview_->on_pick([this](const EditorRole picked) {
      show_advanced(true);
      select_role(picked);
    });
    content_->reset_role_->callback(
        [](Fl_Widget *, void *self) {
          auto &dialog = *static_cast<AppearanceDialog *>(self);
          dialog.staged.overrides[static_cast<std::size_t>(dialog.selected_role_)] = {};
          dialog.load_role();
          dialog.preview_changes();
        },
        this);
    // The line under the fields explains every colour control the way the
    // role list's contrast line does (DesignSystem.md, Screen readers).
    for (Fl_Input *field : color_fields()) accessibility::describe_with(*field, *status);
    for (const auto &target : choosers_) accessibility::describe_with(*target.button, *status);
    auto &buttons = *new kit::ButtonRow;
    const int control = kit::metric(kit::Metric::control_height);
    auto *reset_all = new Fl_Button(0, 0, 0, control, "Reset a&ll");
    save_ = new Fl_Button(0, 0, 0, control, "OK");
    auto *cancel = new Fl_Button(0, 0, 0, control, "Cancel");
    // When editing an Options draft only the outer dialog can Apply.
    if (!owner) apply_ = new Fl_Button(0, 0, 0, control, "Appl&y");
    buttons.leading(*reset_all);
    buttons.action(*save_);
    buttons.action(*cancel);
    if (apply_) buttons.action(*apply_);
    buttons.end();
    primary_button(*save_);
    dialog_actions(*save_, *cancel);
    reset_all->callback(
        [](Fl_Widget *, void *self) {
          auto &dialog = *static_cast<AppearanceDialog *>(self);
          dialog.staged.theme = EditorTheme::copper;
          dialog.staged.overrides = {};
          dialog.staged.accent.reset();
          dialog.load();
          dialog.preview_changes();
        },
        this);
    save_->callback(
        [](Fl_Widget *, void *self) { static_cast<AppearanceDialog *>(self)->apply_changes(true); },
        this);
    if (apply_)
      apply_->callback(
          [](Fl_Widget *, void *self) {
            static_cast<AppearanceDialog *>(self)->apply_changes(false);
          },
          this);
    cancel->callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
    end();
    set_modal();
    auto &parent = owner ? *owner : root_;
    if (owner) content_->set_advanced(true);
    screen_num(parent.screen_num());
    position(parent.x(), parent.y());
    frame_ = std::make_unique<kit::DialogFrame>(*this, *content_, buttons, 720, 0,
                                                kit::DialogSizing::fixed);
    position(parent.x() + (parent.w() - w()) / 2, parent.y() + (parent.h() - h()) / 2);
    frame_->place();
    apply_editor_window_appearance(*this);
    load();
  }

  // Precedence: an invalid field's message, then the contrast-theme notice
  // (the overrides are set aside, so nothing refuses), then the first role
  // below a floor as FLTK paints it, then as the shared Windows record
  // paints in the other editor, else an empty line.
  void refresh_contrast_notice() {
    if (!invalid_field_) {
      failure_ = dialog_failure(staged, *save_, contrast_pairs());
      if (editor_style_contrast_palette())
        status->label("A contrast theme is on, so Windows colors are in use.");
      else if (failure_)
        status->copy_label(role_contrast_failure_text(*failure_).c_str());
      else
        status->label("");
      status_mark->kind(failure_ ? StatusKind::warning : StatusKind::none);
    }
    // A draft that leaves the line's own text below 4.5:1 cannot hide it:
    // the better of text and on_status on the window fill as painted.
    const auto tokens = current_editor_tokens();
    const auto window_fill = kit::rgb_of(color());
    const Fl_Color ink = kit::fl_of(rgb_contrast_ratio(tokens.text, window_fill) >=
                                            rgb_contrast_ratio(tokens.on_status, window_fill)
                                        ? tokens.text
                                        : tokens.on_status);
    status->labelcolor(ink);
    status->redraw();
    refresh_rows(ink);
  }

  EditorAppearance staged;
  // The last appearance OK or Apply saved; Cancel after Apply keeps it.
  EditorAppearance committed;
  bool applied{};

private:
  static constexpr std::array<RoleColorPart, 7> parts{nullptr,
                                                      &RoleOverride::fill,
                                                      &RoleOverride::text,
                                                      &RoleOverride::border,
                                                      &RoleOverride::hover,
                                                      &RoleOverride::selection,
                                                      &RoleOverride::disabled};
  [[nodiscard]] Fl_Input *role_field(const RoleColorPart part) const {
    const auto index = std::find(parts.begin(), parts.end(), part) - parts.begin();
    return color_fields()[static_cast<std::size_t>(index)];
  }

  [[nodiscard]] std::vector<PaintedTextPair> contrast_pairs() {
    return dialog_pairs(root_, sidebar_, preview_, *this, staged);
  }

  // Each color row shows its nearest check exactly as Choose color measures
  // it, and "Changed" for an explicit override that differs from what the
  // preset paints there (DesignSystem.md, AppearanceRoles). A contrast theme
  // sets the overrides aside, so the rows show no checks; an invalid field
  // keeps the last valid rows. Changed stays in accent_2 only while that
  // reads on the window fill, else it takes the status line's ink.
  void refresh_rows(const Fl_Color ink) {
    if (invalid_field_) return;
    const auto contrast = editor_style_contrast_palette();
    const auto tokens = current_editor_tokens();
    const auto window_fill = kit::rgb_of(color());
    const Fl_Color changed_ink = rgb_contrast_ratio(tokens.accent_2, window_fill) >=
                                         contrast_floor(ContrastPairKind::text_fill)
                                     ? kit::fl_of(tokens.accent_2)
                                     : ink;
    std::vector<PaintedTextPair> painted;
    if (!contrast) painted = contrast_pairs();
    const auto system = system_role_set();
    const auto fields = color_fields();
    for (std::size_t index = 0; index < fields.size(); ++index) {
      auto kind = StatusKind::none;
      std::string line;
      bool changed = false;
      if (!contrast) {
        const RoleContrastFocus target{selected_role_, parts[index]};
        const auto shown = parse_rgb(fields[index]->value()).value_or(fallback_color(index));
        const auto checks = color_preview(staged, target, system, painted, contrast, shown).checks;
        const auto nearest = std::min_element(
            checks.begin(), checks.end(), [](const ColorCheck &left, const ColorCheck &right) {
              return left.ratio / left.minimum < right.ratio / right.minimum;
            });
        if (nearest != checks.end()) {
          kind = nearest->ratio < nearest->minimum ? StatusKind::warning : StatusKind::success;
          line = contrast_ratio_label(nearest->ratio) + " on " +
                 (nearest->surface.empty() ? nearest->partner : nearest->surface);
        }
        auto preset = staged;
        auto &role_item = preset.overrides[static_cast<std::size_t>(selected_role_)];
        const auto explicit_color = index ? role_item.*parts[index] : preset.accent;
        if (index)
          role_item.*parts[index] = std::nullopt;
        else
          preset.accent.reset();
        changed = explicit_color && *explicit_color != fallback_color(index, preset);
      }
      content_->set_row_status(index, kind, line, changed, ink, changed_ink);
    }
  }
  void show_advanced(const bool shown) {
    if (content_->advanced_shown() == shown) return;
    content_->set_advanced(shown);
    if (frame_) frame_->refit(w());
    redraw();
  }
  void restore_selection() { role->value(static_cast<int>(selected_role_) + 1); }
  void focus_invalid_field() {
    if (invalid_field_ != accent) show_advanced(true);
    invalid_field_->take_focus();
  }
  // The browser has already moved when its callback runs. Parse against
  // the old role first: navigation must never discard a malformed draft
  // or write the old fields into the newly highlighted role.
  void select_role(const EditorRole picked) {
    if (!read_fields()) {
      restore_selection();
      focus_invalid_field();
      return;
    }
    selected_role_ = picked;
    load_role();
    preview_changes();
  }
  // Apply refuses below a floor unless a contrast theme sets the overrides
  // aside; reading the fields measures the shared record once more first.
  // It selects the failing role and focuses the part to adjust: the pair's
  // foreground if the role overrides it, else its background if overridden,
  // else the pair's own default part. Text painted on another role's surface
  // focuses the failing role's foreground if overridden, else the ground
  // role's overridden fill or selection, else the foreground. Accent, primary
  // and fixed-ink pairs focus the corresponding color field instead.
  void apply_changes(const bool close) {
    refusal_button_ = close ? save_ : apply_;
    if (!read_fields()) {
      // A malformed role field sits in the hidden band, so showing it and
      // focusing it keeps the refusal where the correction belongs.
      focus_invalid_field();
      return;
    }
    preview_changes();
    if (failure_) {
      auto selected = failure_->role;
      const auto &overrides = staged.overrides[static_cast<std::size_t>(selected)];
      Fl_Input *focus{};
      if (failure_->primary_button) {
        if (failure_->pair == ContrastPairKind::text_selection && overrides.fill)
          focus = fill;
        else if (failure_->pair == ContrastPairKind::text_hover && overrides.text)
          focus = text;
        else
          focus = accent;
      } else {
        const auto target = role_contrast_focus(staged, *failure_);
        selected = target.role;
        focus = role_field(target.part);
      }
      // A refusal names a role part, so the band that holds it is shown
      // unless the part to focus is the always-visible Accent field.
      if (focus != accent) show_advanced(true);
      selected_role_ = selected;
      load_role();
      focus->take_focus();
      return;
    }
    if (saver_) {
      if (const auto failure = saver_(staged)) {
        refuse_save(*failure);
        return;
      }
    }
    applied = true;
    committed = staged;
    if (close) hide();
  }
  // A failed save keeps the dialog open with the staged choices: the
  // failure shows on the status line, is announced, and focus returns to
  // the button that has to be pressed again.
  void refuse_save(const std::string &message) {
    if (!invalid_field_) {
      status_mark->kind(StatusKind::failure);
      status->copy_label(message.c_str());
      status->redraw();
    }
    (refusal_button_ ? refusal_button_ : save_)->take_focus();
    if (a11y_) a11y_->announce(status, message);
  }
  // Each chooser button says the colour it would open with: what its field
  // parses, else the fallback pick() starts from (DesignSystem.md, Screen
  // readers).
  void sync_choosers() {
    const auto fields = color_fields();
    for (std::size_t index = 0; index < chooser_count_; ++index) {
      const auto &target = choosers_[index];
      if (target.button == nullptr || target.label == nullptr) continue;
      const auto color = parse_rgb(fields[index]->value()).value_or(fallback_color(index));
      kit::set_color_button(*target.button, target.label, color);
      // The chooser shows the hex beside its swatch; its spoken name stays
      // the descriptive chooser name with the color.
      target.button->copy_label(format_rgb(color).c_str());
    }
  }
  // The accent, then the role parts in field order. Border, hover and
  // disabled open with what the kit painters paint for the selected role in
  // the staged draft: its outline, its hover fill and its disabled ink.
  [[nodiscard]] std::uint32_t fallback_color(const std::size_t chooser) const {
    return fallback_color(chooser, staged);
  }
  [[nodiscard]] std::uint32_t fallback_color(const std::size_t chooser,
                                             const EditorAppearance &appearance) const {
    if (chooser == 0) return appearance.accent.value_or(preset_accent(appearance.theme));
    const auto selected = selected_role_;
    const auto system = system_role_set();
    const auto &contrast = editor_style_contrast_palette();
    const auto role_colors = resolved_colors(appearance, system, contrast, selected, true);
    auto ink =
        kit::control_ink(appearance, editor_style_contrast_palette(), selected, role_colors.fill);
    switch (chooser) {
    case 1:
      return role_colors.fill;
    case 2:
      return role_colors.text;
    case 3:
      return ink.border;
    case 4:
      if (selected == EditorRole::edit)
        ink.fill = resolved_colors(appearance, system, contrast, selected, false).fill;
      else if (selected == EditorRole::checkbox)
        ink.fill = ink.input;
      return kit::painted_neutral_hover_fill(ink);
    case 5:
      return role_colors.selection;
    default:
      return ink.disabled;
    }
  }
  // The accent and the six role parts, in chooser order.
  [[nodiscard]] std::array<Fl_Input *, 7> color_fields() const {
    return {accent, fill, text, border, hover, selection, disabled};
  }
  // Use exactly the picker's measurements for the inline summary. The
  // dialog passes the unmodified draft: substituting its resolved color
  // would spuriously turn an inherited System color into an override.
  static ColorPreview color_preview(const EditorAppearance &appearance,
                                    const RoleContrastFocus target, const SystemRoleColors &system,
                                    std::span<const PaintedTextPair> painted,
                                    const std::optional<ContrastPalette> &contrast,
                                    std::uint32_t candidate) {
    const auto role = target.part ? target.role : EditorRole::button;
    auto colors = resolved_colors(appearance, system, contrast, role, true);
    auto ink = kit::control_ink(appearance, contrast, role, colors.fill);
    ColorPreview result{{colors.fill, colors.text, ink.border}, {}};
    if (!target.part) {
      result.sample = {ink.accent, ink.on_accent, ink.accent, "Primary action"};
    } else if (target.part == &RoleOverride::hover) {
      if (role == EditorRole::edit)
        ink.fill = resolved_colors(appearance, system, contrast, role, false).fill;
      else if (role == EditorRole::checkbox)
        ink.fill = ink.input;
      result.sample.fill = kit::painted_neutral_hover_fill(ink);
    } else if (target.part == &RoleOverride::selection) {
      result.sample.fill = colors.selection;
    } else if (target.part == &RoleOverride::disabled) {
      result.sample.text = ink.disabled;
    }

    if (contrast) return result; // The palette sets overrides and their save floors aside.
    auto measured =
        measured_role_contrasts(appearance, system, painted, target, button_hover_fill(appearance));
    if (!target.part || (role == EditorRole::button && (target.part == &RoleOverride::fill ||
                                                        target.part == &RoleOverride::text))) {
      const auto primary =
          kit::control_ink(appearance, std::nullopt, EditorRole::button, colors.fill);
      (void)inspect_primary_contrast(
          appearance, kit::fl_of(primary.on_accent), kit::fl_of(primary.accent),
          kit::fl_of(primary.primary_pressed), [&](const RoleContrastFailure &check) {
            if ((!target.part ||
                 (target.part == &RoleOverride::fill &&
                  check.pair == ContrastPairKind::text_selection) ||
                 (target.part == &RoleOverride::text &&
                  check.pair == ContrastPairKind::text_hover)) &&
                std::find(measured.begin(), measured.end(), check) == measured.end())
              measured.push_back(check);
            return false;
          });
    }
    const auto add_check = [&](const RoleContrastFailure &check, const bool native) {
      // The row names only the surface: "fill", "hover", "selection", or the
      // role or primary-button surface the text is painted on.
      std::string surface = check.pair == ContrastPairKind::text_hover       ? "hover"
                            : check.pair == ContrastPairKind::text_selection ? "selection"
                                                                             : "fill";
      if (check.primary_button) {
        surface = primary_button_surface(check.pair);
      } else if (check.ground && (*check.ground != check.role || check.purpose)) {
        surface = std::string(role_label(*check.ground)) + " " + surface;
        if (check.dimmed) surface += " (dimmed)";
      }
      if (native) surface += " (LayerC Calibration)";
      std::string name;
      if (check.primary_button)
        name = "Text on " + std::string(primary_button_surface(check.pair));
      else if (check.purpose)
        name = painted_purpose_label(*check.purpose);
      else
        name = contrast_pair_label(check.pair);
      if (check.ground && (*check.ground != check.role || check.purpose)) {
        if (!check.purpose) name = std::string(role_label(check.role)) + ": " + name;
        name += " on ";
        name += role_label(*check.ground);
        if (check.dimmed) name += " (dimmed)";
      } else if (!check.primary_button && (!target.part || check.role != target.role)) {
        name = std::string(role_label(check.role)) + ": " + name;
      }
      if (native) name += " (LayerC Calibration)";
      result.checks.push_back(
          {std::move(name), check.ratio, contrast_floor(check.pair), true, std::move(surface)});
    };
    for (const auto &check : measured) add_check(check, false);
    for (const auto &check : shared_appearance_contrasts(appearance, target))
      if (std::find(measured.begin(), measured.end(), check) == measured.end())
        add_check(check, true);
    if (target.part == &RoleOverride::border)
      result.checks.push_back({"Fill", rgb_contrast_ratio(candidate, colors.fill),
                               overlay_mark_minimum, false, "fill"});
    return result;
  }

  void pick(const std::size_t index) {
    constexpr std::array names{"Accent", "fill",      "text",    "border",
                               "hover",  "selection", "disabled"};
    auto &field = *color_fields()[index];
    const auto initial = parse_rgb(field.value()).value_or(fallback_color(index));
    const auto selected = selected_role_;
    const RoleContrastFocus target{selected, parts[index]};
    std::string title = index ? std::string(role_label(selected)) + " " + names[index] : names[0];
    const ColorChoice choice{
        std::move(title), std::string(theme_label(staged.theme)), initial,
        [base = staged, target, system = system_role_set(), painted = contrast_pairs(),
         contrast = editor_style_contrast_palette()](const std::uint32_t candidate) {
          auto appearance = base;
          if (target.part)
            appearance.overrides[static_cast<std::size_t>(target.role)].*(target.part) = candidate;
          else
            appearance.accent = candidate;

          return color_preview(appearance, target, system, painted, contrast, candidate);
        }};
    if (const auto color = choose_color(*choosers_[index].button, choice)) {
      field.value(format_rgb(*color).c_str());
      if (read_fields()) preview_changes();
    }
  }

  static RoleColors resolved_colors(const EditorAppearance &appearance,
                                    const SystemRoleColors &system,
                                    const std::optional<ContrastPalette> &contrast,
                                    const EditorRole role, const bool input_field) {
    const auto index = static_cast<std::size_t>(role);
    if (contrast) return contrast->roles[index];
    if (const auto colors = theme_role_colors(appearance, role)) return *colors;
    auto colors = (input_field ? system.field : system.control)[index];
    const auto &item = appearance.overrides[index];
    return {item.fill.value_or(colors.fill), item.text.value_or(colors.text),
            item.selection.value_or(colors.selection)};
  }

  void load() {
    theme->value(static_cast<int>(staged.theme));
    accent->value(hex_or_empty(staged.accent).c_str());
    load_role();
  }
  void load_role() {
    restore_selection();
    content_->role_heading_->copy_label(
        (std::string(role_label(selected_role_)) + " colors").c_str());
    const auto &item = staged.overrides[static_cast<std::size_t>(selected_role_)];
    fill->value(hex_or_empty(item.fill).c_str());
    text->value(hex_or_empty(item.text).c_str());
    border->value(hex_or_empty(item.border).c_str());
    hover->value(hex_or_empty(item.hover).c_str());
    selection->value(hex_or_empty(item.selection).c_str());
    disabled->value(hex_or_empty(item.disabled).c_str());
    // The fields now hold valid staged colours: re-read them so a stale
    // invalid-field message gives way to the live contrast line.
    (void)read_fields();
    sync_choosers();
  }
  // Empty means "not overridden"; anything else must be #RRGGBB.
  [[nodiscard]] bool read_fields() {
    std::string invalid;
    const auto read = [&](Fl_Input *field, const char *name) -> std::optional<std::uint32_t> {
      const std::string_view value = field->value();
      if (value.empty()) return std::nullopt;
      auto color = parse_rgb(value);
      if (!color && invalid.empty()) {
        invalid = name;
        invalid_field_ = field;
      }
      return color;
    };
    const auto accent_value = read(accent, "Accent");
    auto &item = staged.overrides[static_cast<std::size_t>(selected_role_)];
    auto next = item;
    next.fill = read(fill, "Role fill");
    next.text = read(text, "Role text");
    next.border = read(border, "Role border");
    next.hover = read(hover, "Role hover");
    next.selection = read(selection, "Role selection");
    next.disabled = read(disabled, "Role disabled");
    if (!invalid.empty()) {
      status_mark->kind(StatusKind::none);
      status->copy_label(
          (invalid + " must be #RRGGBB or empty; the last valid colors stay previewed.").c_str());
      status->redraw();
      sync_choosers();
      return false;
    }
    staged.accent = accent_value;
    item = next;
    invalid_field_ = nullptr;
    return true;
  }
  void preview_changes() {
    apply_desktop_appearance(staged, root_, sidebar_, preview_, this);
    sync_choosers();
  }

  Fl_Input *invalid_field_{};
  std::optional<RoleContrastFailure> failure_;

  struct Target {
    AppearanceDialog *dialog{};
    std::size_t index{};
    kit::ColorButton *button{};
    const char *label{};
  };
  std::array<Target, 7> choosers_{};
  std::size_t chooser_count_{};
  Fl_Choice *theme{};
  kit::ListBrowser *role{};
  EditorRole selected_role_{EditorRole::window};
  Fl_Input *accent{}, *fill{}, *text{}, *border{}, *hover{}, *selection{}, *disabled{};
  Fl_Button *save_{}, *apply_{}, *refusal_button_{};
  Content *content_{};
  std::unique_ptr<kit::DialogFrame> frame_;
  EditorAccessibility *a11y_{};
  AppearanceSaver saver_;
  Fl_Box *status{};
  EditorStatusMark *status_mark{};
  Fl_Window &root_;
  const Fl_Widget *sidebar_;
  const Fl_Widget *preview_;
};

void apply_desktop_appearance(const EditorAppearance &appearance, Fl_Window &root,
                              const Fl_Widget *sidebar, const Fl_Widget *preview,
                              AppearanceDialog *dialog) {
  set_appearance_palette(appearance);
  paint_appearance_window(appearance, root, sidebar, preview);
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window)) {
    if (window == &root || window == dialog || !appearance_document_window(*window)) continue;
    if (auto *candidate = dynamic_cast<AppearanceDialog *>(window))
      dialog = candidate;
    else
      paint_appearance_window(appearance, *window, nullptr, nullptr);
  }
  if (dialog) {
    paint_appearance_window(appearance, *dialog, nullptr, nullptr);
    dialog->refresh_contrast_notice();
  }
  refresh_editor_window_chrome();
}

} // namespace

std::optional<RoleContrastFailure> primary_contrast_failure(const Fl_Button &button,
                                                            const EditorAppearance &appearance) {
  return inspect_primary_contrast(
      appearance, button.labelcolor(), button.color(), button.selection_color(),
      [](const RoleContrastFailure &check) { return check.ratio < contrast_floor(check.pair); });
}

void apply_editor_appearance(const EditorAppearance &appearance, Fl_Window &root,
                             const Fl_Widget *sidebar, const Fl_Widget *preview) {
  set_appearance_palette(appearance);
  paint_appearance_window(appearance, root, sidebar, preview);
  refresh_editor_window_chrome();
}

void apply_editor_window_appearance(Fl_Window &window) {
  paint_appearance_window(current_editor_style_appearance(), window, nullptr, nullptr);
}

void reapply_editor_desktop_appearance(Fl_Window &root, const Fl_Widget *sidebar,
                                       const Fl_Widget *preview) {
  const auto appearance = current_editor_style_appearance();
  apply_desktop_appearance(appearance, root, sidebar, preview);
}

std::optional<EditorAppearance> edit_options_colors(const EditorAppearance &draft, Fl_Window &owner,
                                                    Fl_Window &root, const Fl_Widget *sidebar,
                                                    const Fl_Widget *preview,
                                                    EditorAccessibility *a11y) {
  const auto previous = current_editor_style_appearance();
  AppearanceDialog dialog(draft, root, sidebar, preview, a11y, {}, &owner);
  apply_desktop_appearance(draft, root, sidebar, preview, &dialog);
  dialog.show();
  while (dialog.shown()) Fl::wait();
  apply_desktop_appearance(previous, root, sidebar, preview);
  if (!dialog.applied) return std::nullopt;
  return dialog.committed;
}

std::optional<RoleContrastFailure>
preview_options_appearance(const EditorAppearance &draft, Fl_Window &options,
                           const Fl_Button &primary, Fl_Window &root, const Fl_Widget *sidebar,
                           const Fl_Widget *preview) {
  apply_desktop_appearance(draft, root, sidebar, preview);
  return dialog_failure(draft, primary, dialog_pairs(root, sidebar, preview, options, draft));
}

std::optional<EditorAppearance>
edit_editor_appearance(const EditorAppearance &current, Fl_Window &root, const Fl_Widget *sidebar,
                       const Fl_Widget *preview, EditorAccessibility *a11y, AppearanceSaver saver) {
  AppearanceDialog dialog(current, root, sidebar, preview, a11y, std::move(saver));
  apply_desktop_appearance(current, root, sidebar, preview, &dialog);
  dialog.show();
  while (dialog.shown()) Fl::wait();
  if (!dialog.applied) {
    apply_desktop_appearance(current, root, sidebar, preview);
    return std::nullopt;
  }
  // Cancel after Apply returns to what Apply saved, not the unsaved edits.
  apply_desktop_appearance(dialog.committed, root, sidebar, preview);
  return dialog.committed;
}

} // namespace layerc::editor
