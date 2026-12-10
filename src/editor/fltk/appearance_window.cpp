#include "appearance_window.hpp"
#include "accessible_widgets.hpp"
#include "editor_accessibility.hpp"
#include "editor_color.hpp"
#include "editor_color_chooser.hpp"
#include "editor_style.hpp"
#include "kit/color_button.hpp"
#include "kit/list_browser.hpp"
#include "kit/painters.hpp"
#include "kit/tooltip.hpp"
#include "options_window.hpp"
#include "overlay_contrast.hpp"
#include "shortcuts_window.hpp"
#include "profile_mutations.hpp"
#include "platform/editor_appearance_store.hpp"
#include "platform/window_chrome.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Browser_.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include "kit/dialog_keys.hpp"
#include <FL/Fl_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Light_Button.H>
#include <FL/Fl_Menu_.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace layerc::editor {
namespace {

Fl_Color fl(const std::uint32_t rgb) {
  return fl_rgb_color(static_cast<uchar>(rgb >> 16U), static_cast<uchar>(rgb >> 8U),
                      static_cast<uchar>(rgb));
}

// FLTK's startup palette, captured before the first theme replaces it.
struct SystemPalette {
  std::array<std::array<uchar, 3>, 4> rgb{};
  bool captured{};
  static constexpr std::array<Fl_Color, 4> indices{FL_BACKGROUND_COLOR, FL_BACKGROUND2_COLOR,
                                                   FL_FOREGROUND_COLOR, FL_SELECTION_COLOR};
  void capture() {
    if (captured) return;
    for (std::size_t index = 0; index < indices.size(); ++index)
      Fl::get_color(indices[index], rgb[index][0], rgb[index][1], rgb[index][2]);
    captured = true;
  }
  void restore() const {
    Fl::background(rgb[0][0], rgb[0][1], rgb[0][2]);
    Fl::background2(rgb[1][0], rgb[1][1], rgb[1][2]);
    Fl::foreground(rgb[2][0], rgb[2][1], rgb[2][2]);
    Fl::set_color(FL_SELECTION_COLOR, rgb[3][0], rgb[3][1], rgb[3][2]);
  }
};
SystemPalette system_palette;

void set_global(const RoleColors &window, const RoleColors &edit) {
  const auto channel = [](std::uint32_t rgb, unsigned shift) { return static_cast<uchar>(rgb >> shift); };
  Fl::background(channel(window.fill, 16), channel(window.fill, 8), channel(window.fill, 0));
  Fl::background2(channel(edit.fill, 16), channel(edit.fill, 8), channel(edit.fill, 0));
  Fl::foreground(channel(window.text, 16), channel(window.text, 8), channel(window.text, 0));
  Fl::set_color(FL_SELECTION_COLOR, channel(window.selection, 16), channel(window.selection, 8),
                channel(window.selection, 0));
}

std::optional<EditorRole> role_of(Fl_Widget *widget, const Fl_Widget *sidebar,
                                  const Fl_Widget *preview) {
  if (widget == sidebar) return EditorRole::sidebar;
  if (widget == preview) return EditorRole::preview;
  if (dynamic_cast<Fl_Menu_Bar *>(widget)) return EditorRole::toolbar;
  if (dynamic_cast<Fl_Output *>(widget)) return EditorRole::status;
  if (dynamic_cast<Fl_Input_ *>(widget) || dynamic_cast<Fl_Choice *>(widget)) return EditorRole::edit;
  if (const auto *list = dynamic_cast<const kit::ListBrowser *>(widget)) return list->appearance_role();
  if (dynamic_cast<Fl_Browser_ *>(widget)) return EditorRole::list;
  if (dynamic_cast<Fl_Light_Button *>(widget)) return EditorRole::checkbox;
  if (dynamic_cast<Fl_Button *>(widget)) return EditorRole::button;
  if (dynamic_cast<Fl_Box *>(widget)) return EditorRole::label;
  if (dynamic_cast<Fl_Group *>(widget)) return EditorRole::window;
  return std::nullopt;
}

std::uint32_t rgb_of(const Fl_Color color) {
  uchar r{}, g{}, b{};
  Fl::get_color(color, r, g, b);
  return (static_cast<std::uint32_t>(r) << 16U) | (static_cast<std::uint32_t>(g) << 8U) | b;
}

// FLTK's class colours, which the Linux editor otherwise never changes. An
// edit-role widget is an input field or a choice; only fields take the
// FL_BACKGROUND2_COLOR fill.
RoleColors system_role_colors(const EditorRole role, const bool input_field) {
  const bool field = role == EditorRole::status || role == EditorRole::list ||
      role == EditorRole::sidebar || (role == EditorRole::edit && input_field);
  Fl_Color fill = field ? FL_BACKGROUND2_COLOR : FL_BACKGROUND_COLOR;
  if (role == EditorRole::preview) {
    const auto input = current_editor_tokens().input;
    fill = fl_rgb_color(static_cast<uchar>((input >> 16U) & 0xFFU),
                        static_cast<uchar>((input >> 8U) & 0xFFU),
                        static_cast<uchar>(input & 0xFFU));
  }
  // Tabs and their page groups use this colour as the tab's fill, not a text highlight.
  const Fl_Color selection = (role == EditorRole::button || role == EditorRole::window)
                                 ? FL_BACKGROUND_COLOR
                                 : role == EditorRole::checkbox ? FL_FOREGROUND_COLOR
                                                                : FL_SELECTION_COLOR;
  return {rgb_of(fill), rgb_of(FL_FOREGROUND_COLOR), rgb_of(selection)};
}

RoleColors system_colors(Fl_Widget *widget, const EditorRole role) {
  return system_role_colors(role, dynamic_cast<Fl_Input_ *>(widget) != nullptr);
}

// What the System theme measures each role against: FLTK's colours as an
// input field and as another control paint it, and the System text inks.
SystemRoleColors system_role_set() {
  SystemRoleColors colors;
  for (std::size_t index = 0; index < editor_role_count; ++index) {
    colors.field[index] = system_role_colors(static_cast<EditorRole>(index), true);
    colors.control[index] = system_role_colors(static_cast<EditorRole>(index), false);
  }
  colors.verbose = current_editor_tokens().verbose;
  colors.foreground = rgb_of(FL_FOREGROUND_COLOR);
  colors.disabled = rgb_of(fl_inactive(FL_FOREGROUND_COLOR));
  return colors;
}

void paint(Fl_Widget *widget, const RoleColors &colors, const Fl_Color label,
           const bool use_verbose) {
  widget->color(fl(colors.fill));
  widget->selection_color(fl(colors.selection));
  widget->labelcolor(label);
  if (auto *input = dynamic_cast<Fl_Input_ *>(widget)) input->textcolor(fl(colors.text));
  else if (auto *browser = dynamic_cast<Fl_Browser_ *>(widget)) browser->textcolor(fl(colors.text));
  else if (auto *menu = dynamic_cast<Fl_Menu_ *>(widget)) menu->textcolor(fl(colors.text));
  if (dynamic_cast<Fl_Button *>(widget) || dynamic_cast<Fl_Box *>(widget)) widget->labelcolor(fl(colors.text));
  // Mono diagnostics keep their own ink at the verbose tone unless the
  // status role overrides it (DesignSystem.md, Status strip).
  if (auto *output = dynamic_cast<Fl_Multiline_Output *>(widget);
      output != nullptr && output->textfont() == FL_COURIER && use_verbose) {
    output->textcolor(fl(current_editor_tokens().verbose));
    return;
  }
  // A primary button keeps its accent fill and contrasting label through a
  // live theme-role application (DesignSystem.md, Buttons).
  if (auto *button = dynamic_cast<Fl_Button *>(widget);
      button != nullptr && is_primary_button(*button))
    refresh_primary_button(*button);
}

std::optional<RoleColors> applied_role_colors(const EditorAppearance &appearance,
                                              const EditorRole role) {
  if (const auto &contrast = editor_style_contrast_palette())
    return contrast->roles[static_cast<std::size_t>(role)];
  return theme_role_colors(appearance, role);
}

void apply_tree(Fl_Widget *widget, const EditorAppearance &appearance, const Fl_Widget *sidebar,
                const Fl_Widget *preview, const Fl_Color label) {
  if (const auto role = role_of(widget, sidebar, preview)) {
    auto colors = applied_role_colors(appearance, *role);
    if (!colors) {
      colors = system_colors(widget, *role);
      const auto &item = appearance.overrides[static_cast<std::size_t>(*role)];
      if (item.fill) colors->fill = *item.fill;
      if (item.text) colors->text = *item.text;
      if (item.selection) colors->selection = *item.selection;
    }
    paint(widget, *colors, label,
          editor_style_contrast_palette() ||
              !appearance.overrides[static_cast<std::size_t>(*role)].text.has_value());
    if (widget == preview) widget->labelcolor(fl(colors->text));
    // Fl_Tabs fills each unselected tab with its page's selection colour and
    // only the selected tab with its own: neutral pages keep the accent tint
    // on the selected tab alone.
    if (const auto button = applied_role_colors(appearance, EditorRole::button);
        button && widget->as_group() && dynamic_cast<Fl_Tabs *>(widget->parent()))
      widget->selection_color(fl(button->fill));
  }
  if (auto *group = widget->as_group())
    for (int index = 0; index < group->children(); ++index)
      apply_tree(group->child(index), appearance, sidebar, preview, label);
}

// A box that fills its area; a frame or no box shows the surface beneath.
bool paints_surface(const Fl_Widget &widget) {
  if (widget.as_window()) return true;
  // Fl_Browser_::draw fills a browser without a box as an FL_DOWN_BOX.
  if (widget.box() == FL_NO_BOX && dynamic_cast<const Fl_Browser_ *>(&widget)) return true;
  static constexpr std::array<Fl_Boxtype, 8> unfilled{
      FL_NO_BOX, FL_UP_FRAME, FL_DOWN_FRAME, FL_THIN_UP_FRAME, FL_THIN_DOWN_FRAME,
      FL_ENGRAVED_FRAME, FL_EMBOSSED_FRAME, FL_BORDER_FRAME};
  const auto box = widget.box();
  return box != FL_SHADOW_FRAME &&
         std::find(unfilled.begin(), unfilled.end(), box) == unfilled.end();
}

struct PairScope {
  const Fl_Widget *sidebar{};
  const Fl_Widget *preview{};
  bool preset{};
  std::vector<PaintedTextPair> pairs;
  void add(const PaintedTextPair &pair) {
    if (std::find(pairs.begin(), pairs.end(), pair) == pairs.end()) pairs.push_back(pair);
  }
  void add(const EditorRole text, const TextInk ink, const PaintedSurface ground) {
    add({text, ink, ground});
  }
  void add(const PaintedText &text, const PaintedSurface ground) {
    add({ground.role, TextInk::role_text, ground, text.ink, text.purpose, false});
    if (text.dimmed_variant)
      add({ground.role, TextInk::role_text, ground, text.ink, text.purpose, true});
  }
};

// `ground` is the painted surface this widget sits on.
void collect_pairs(Fl_Widget &widget, PairScope &scope, const PaintedSurface ground) {
  if (&widget == scope.preview) return; // its contents keep the profile's colours
  const auto role = role_of(&widget, scope.sidebar, scope.preview);
  const auto *tabs = dynamic_cast<const Fl_Tabs *>(widget.parent());
  const bool input = dynamic_cast<Fl_Input_ *>(&widget) != nullptr;
  PaintedSurface beneath = ground;
  if (role && paints_surface(widget)) beneath = {*role, input, SurfacePart::fill};
  const auto *painter = dynamic_cast<const PaintedTextSource *>(&widget);
  if (painter)
    for (const auto &text : painter->painted_text())
      scope.add(text, text.ground == PaintedGround::own_fill && role
                          ? PaintedSurface{*role, input, SurfacePart::fill} : ground);
  // Enabled primary buttons use the same accent palette, checked separately.
  const bool primary = is_primary_button(widget);
  if (role) {
    const bool choice = dynamic_cast<Fl_Choice *>(&widget) != nullptr;
    const bool can_dim = *role != EditorRole::window && *role != EditorRole::preview &&
                         (*role != EditorRole::status || input);
    const auto disabled_ground = choice ? PaintedSurface{EditorRole::window}
                                 : input && widget.box() != FL_NO_BOX ? PaintedSurface{*role, true}
                                 : beneath;
    const auto add_value = [&](TextInk ink) {
      scope.add(*role, ink, beneath);
      if (can_dim)
        scope.add(input ? EditorRole::edit : *role, TextInk::disabled, disabled_ground);
    };
    if (auto *output = dynamic_cast<Fl_Multiline_Output *>(&widget);
               output != nullptr && output->textfont() == FL_COURIER) {
      add_value(TextInk::verbose);
    } else if (input || dynamic_cast<Fl_Browser_ *>(&widget) || dynamic_cast<Fl_Menu_ *>(&widget)) {
      add_value(TextInk::role_text);
    }
    const char *label = widget.label();
    // A painting box draws its label in its fixed ink (declared above); a
    // painting browser still draws its caption in the Labels text.
    const bool label_painted = painter && dynamic_cast<Fl_Box *>(&widget);
    if (!label_painted && label != nullptr && *label != '\0' && widget.labeltype() != FL_NO_LABEL &&
        !widget.as_window()) {
      if (tabs) {
        // FLTK 1.4 Fl_Tabs::draw_tab: the selected tab on the tabs' selection
        // colour, the others on their page's (the Buttons fill with a preset).
        const auto tabs_role = role_of(widget.parent(), scope.sidebar, scope.preview)
                                   .value_or(EditorRole::window);
        scope.add(EditorRole::label, TextInk::role_text,
                  {tabs_role, false, SurfacePart::selection});
        scope.add(EditorRole::label, TextInk::role_text,
                  scope.preset ? PaintedSurface{EditorRole::button, false, SurfacePart::fill}
                               : PaintedSurface{*role, false, SurfacePart::selection});
      } else {
        // Buttons and boxes draw their label in their own text; every other
        // widget in the Labels text (paint above).
        const bool own_ink = dynamic_cast<Fl_Button *>(&widget) || dynamic_cast<Fl_Box *>(&widget);
        const auto align = widget.align();
        const bool inside = (align & 15U) == 0 || (align & FL_ALIGN_INSIDE) != 0;
        const auto text = own_ink ? *role : EditorRole::label;
        const auto surface = inside ? beneath : ground;
        if (!primary) scope.add(text, TextInk::role_text, surface);
        if (can_dim && !(inside && input)) {
          const auto disabled_role = inside && choice ? EditorRole::edit
                                     : inside ? text : EditorRole::label;
          const auto disabled_surface = inside && primary ? PaintedSurface{EditorRole::button}
                                        : inside && choice ? disabled_ground : surface;
          scope.add(disabled_role, TextInk::disabled, disabled_surface);
        }
      }
    }
  }
  if (auto *group = widget.as_group()) {
    // Fl_Tabs fills its panel with the selected page's colour.
    const auto inner = tabs && role ? PaintedSurface{*role, false, SurfacePart::fill} : beneath;
    for (int index = 0; index < group->children(); ++index)
      collect_pairs(*group->child(index), scope, inner);
  }
}

bool appearance_document_window(const Fl_Window &window) {
  return !window.parent() && !window.menu_window() && !window.tooltip_window();
}

class AppearanceDialog;
void apply_desktop_appearance(const EditorAppearance &appearance, Fl_Window &root,
                              const Fl_Widget *sidebar, const Fl_Widget *preview,
                              AppearanceDialog *dialog = nullptr);

// Fl_Button::draw may change the pressed ink; a return button keeps it.
// Measure both against the same states refresh_primary_button paints.
template<class Inspect>
std::optional<RoleContrastFailure> inspect_primary_contrast(
    const EditorAppearance &appearance, const Fl_Color ink, const Fl_Color rest,
    const Fl_Color pressed, const Inspect &inspect) {
  const bool system_accent = appearance.theme == EditorTheme::system && !appearance.accent;
  constexpr auto role = static_cast<std::size_t>(EditorRole::button);
  const auto check = [&](const ContrastPairKind pair, const Fl_Color text, const Fl_Color fill) {
    const RoleContrastFailure result{EditorRole::button, pair, rgb_contrast_ratio(rgb_of(text), rgb_of(fill)),
                                     {}, SurfacePart::fill, true};
    return inspect(result) ? std::optional{result} : std::nullopt;
  };
  if (!system_accent) {
    if (auto failure = check(ContrastPairKind::text_fill, ink, rest)) return failure;
  } else if (!appearance.overrides[role].fill) {
    return std::nullopt;
  }
  const auto fills = kit::primary_button_fills(appearance, std::nullopt);
  if (fills.hover != fills.rest)
    if (auto failure = check(ContrastPairKind::text_hover, ink, fl(fills.hover))) return failure;
  if (auto failure = check(ContrastPairKind::text_selection, ink, pressed)) return failure;
  return check(ContrastPairKind::text_selection, fl_contrast(ink, pressed), pressed);
}

std::string hex_or_empty(const std::optional<std::uint32_t> &color) {
  return color ? format_rgb(*color) : std::string{};
}

class AppearanceDialog final : public kit::DialogWindow {
  class Content final : public Fl_Group, public kit::DialogContent {
  public:
    static constexpr std::array field_labels{"Accent #RRGGBB", "Role fill", "Role text", "Role border",
                                             "Role hover", "Role selection", "Role disabled"};
    static constexpr std::array chooser_labels{"Choose accent...", "Choose fill...", "Choose text...",
                                                "Choose border...", "Choose hover...", "Choose selection...",
                                                "Choose disabled..."};
    static constexpr const char *note_text =
        "An empty accent uses the preset's. Colors below override one role; empty fields use the theme.";
    // The longest line the status row can be asked to show (an invalid-field
    // message); the band reserves its wrapped height so failures never
    // push the rows above it around.
    static constexpr const char *status_probe =
        "Role selection must be #RRGGBB or empty; the last valid colors stay previewed.";
    Content() : Fl_Group(0, 0, 0, 0) {
      const int control = kit::metric(kit::Metric::control_height),
                combo = kit::metric(kit::Metric::combo_height);
      theme_ = new EditorChoice(0, 0, 0, combo, "Theme");
      theme_->align(FL_ALIGN_TOP_LEFT);
      // Menu paths treat '/' as a submenu: add a placeholder, then the label.
      for (std::size_t index = 0; index < static_cast<std::size_t>(EditorTheme::count); ++index) {
        const auto item = theme_->add(("theme-" + std::to_string(index)).c_str());
        theme_->replace(item, std::string(theme_label(static_cast<EditorTheme>(index))).c_str());
      }
      // Creation order is tab order: theme, accent, then the role choice
      // before the role fields it scopes (the note box is skipped).
      const auto make_field = [&](std::size_t index) {
        fields_[index] = new EditorField<Fl_Input>(0, 0, 0, control, field_labels[index]);
        fields_[index]->align(FL_ALIGN_TOP_LEFT);
        choosers_[index] = new kit::ColorButton(0, 0, 0, control, chooser_labels[index]);
      };
      make_field(0);
      note_ = new kit::WrappedText(0, 0, 0, 0, note_text);
      note_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
      role_ = new EditorChoice(0, 0, 0, combo, "Role");
      role_->align(FL_ALIGN_TOP_LEFT);
      for (std::size_t index = 0; index < editor_role_count; ++index)
        role_->add(std::string(role_label(static_cast<EditorRole>(index))).c_str());
      role_->value(0);
      for (std::size_t index = 1; index < fields_.size(); ++index) make_field(index);
      reset_role_ = new Fl_Button(0, 0, 0, control, "Reset role colors");
      reset_all_ = new Fl_Button(0, 0, 0, control, "Reset all colors");
      mark_ = new EditorStatusMark(0, 0, 0, 0);
      status_ = new kit::WrappedText(0, 0, 0, 0);
      status_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
      end();
    }
    [[nodiscard]] Fl_Group &group() override { return *this; }
    [[nodiscard]] int minimum_width() const override {
      fl_font(FL_HELVETICA, kit::body());
      const int gap = kit::metric(kit::Metric::gap_dialog);
      int widest = kit::button_width("Reset role colors") + gap + kit::button_width("Reset all colors");
      for (std::size_t index = 0; index < fields_.size(); ++index) {
        widest = std::max(widest, longest_word(field_labels[index]));
        widest = std::max(widest, kit::scaled(145) + gap + chooser_width(index));
      }
      widest = std::max(widest, longest_word("Theme"));
      widest = std::max(widest, longest_word("Role"));
      widest = std::max(widest, longest_word(note_text));
      widest = std::max(widest, longest_word(status_probe));
      return widest;
    }
    [[nodiscard]] int height_for(int width) const override { return place(0, 0, width, false); }
    void resize(int x, int y, int w, int h) override {
      Fl_Group::resize(x, y, w, h);
      (void)place(x, y, w, true);
    }
    EditorChoice *theme_{};
    EditorChoice *role_{};
    std::array<Fl_Input *, 7> fields_{};
    std::array<kit::ColorButton *, 7> choosers_{};
    Fl_Button *reset_role_{};
    Fl_Button *reset_all_{};
    EditorStatusMark *mark_{};
    Fl_Box *status_{};
  private:
    [[nodiscard]] int chooser_width(const std::size_t index) const {
      int label_w = 0, label_h = 0;
      fl_measure(choosers_[index]->label(), label_w, label_h);
      return std::max(kit::scaled(145),
                      label_w + kit::color_button_label_padding(kit::metric(kit::Metric::control_height)));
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
      fl_font(FL_HELVETICA, kit::body());
      const int caption = fl_height(), gap = kit::metric(kit::Metric::gap_dialog),
                control = kit::metric(kit::Metric::control_height),
                combo = kit::metric(kit::Metric::combo_height);
      int cy = y;
      const auto choice_row = [&](EditorChoice *choice) {
        if (layout) choice->resize(x, cy + caption, w, combo);
        cy += caption + combo + gap;
      };
      const auto field_row = [&](const std::size_t index) {
        const int chosen = chooser_width(index), field_w = w - gap - chosen;
        if (layout) {
          fields_[index]->resize(x, cy + caption, field_w, control);
          choosers_[index]->resize(x + field_w + gap, cy + caption, chosen, control);
        }
        cy += caption + control + gap;
      };
      choice_row(theme_);
      field_row(0);
      const int note_h = kit::wrapped_height(note_text, w);
      if (layout) note_->resize(x, cy, w, note_h);
      cy += note_h + gap;
      choice_row(role_);
      for (std::size_t index = 1; index < fields_.size(); ++index) field_row(index);
      const int reset_w = kit::button_width("Reset role colors");
      if (layout) {
        reset_role_->resize(x, cy, reset_w, control);
        reset_all_->resize(x + reset_w + gap, cy, kit::button_width("Reset all colors"), control);
      }
      cy += control + gap;
      const int glyph = kit::metric(kit::Metric::status_glyph);
      const int status_w = w - glyph - gap;
      const int status_h = std::max({glyph, 3 * caption, kit::wrapped_height(status_probe, status_w)});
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
                   const Fl_Widget *preview, EditorAccessibility *a11y, AppearanceSaver saver)
      : DialogWindow(520, 535, "Appearance — LayerE"), staged(current), a11y_(a11y),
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
      field->callback([](Fl_Widget *, void *self) {
        auto &dialog = *static_cast<AppearanceDialog *>(self);
        if (dialog.read_fields()) dialog.preview_changes();
      }, this);
    }
    for (std::size_t index = 0; index < content_->choosers_.size(); ++index) {
      choosers_[index] = {this, index, content_->choosers_[index], Content::chooser_labels[index]};
      content_->choosers_[index]->callback([](Fl_Widget *, void *data) {
        const auto &target = *static_cast<const Target *>(data);
        target.dialog->pick(target.index);
      }, &choosers_[index]);
    }
    chooser_count_ = choosers_.size();
    theme->callback([](Fl_Widget *, void *self) {
      auto &dialog = *static_cast<AppearanceDialog *>(self);
      dialog.staged.theme = static_cast<EditorTheme>(dialog.theme->value());
      dialog.preview_changes();
    }, this);
    role->callback([](Fl_Widget *, void *self) {
      auto &dialog = *static_cast<AppearanceDialog *>(self);
      dialog.load_role();
      dialog.preview_changes();
    }, this);
    content_->reset_role_->callback([](Fl_Widget *, void *self) {
      auto &dialog = *static_cast<AppearanceDialog *>(self);
      dialog.staged.overrides[static_cast<std::size_t>(dialog.role->value())] = {};
      dialog.load_role(); dialog.preview_changes();
    }, this);
    content_->reset_all_->callback([](Fl_Widget *, void *self) {
      auto &dialog = *static_cast<AppearanceDialog *>(self);
      dialog.staged.overrides = {}; dialog.staged.accent.reset();
      dialog.load(); dialog.preview_changes();
    }, this);
    // The line under the fields explains every colour control the way the
    // role list's contrast line does (DesignSystem.md, Screen readers).
    for (Fl_Input *field : color_fields()) accessibility::describe_with(*field, *status);
    for (const auto &target : choosers_) accessibility::describe_with(*target.button, *status);
    auto &buttons = *new kit::ButtonRow;
    const int control = kit::metric(kit::Metric::control_height);
    auto *cancel = new Fl_Button(0, 0, 0, control, "Cancel");
    save_ = new Fl_Button(0, 0, 0, control, "Save appearance");
    // The closing primary comes first, then Cancel (DesignSystem.md,
    // Dialogs: the same OK / Cancel order at the right in every dialog).
    buttons.action(*save_);
    buttons.action(*cancel);
    buttons.end();
    primary_button(*save_);
    dialog_actions(*save_, *cancel);
    save_->callback([](Fl_Widget *, void *self) {
      static_cast<AppearanceDialog *>(self)->apply_changes();
    }, this);
    cancel->callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
    end();
    set_modal();
    screen_num(root_.screen_num());
    position(root_.x(), root_.y());
    frame_ = std::make_unique<kit::DialogFrame>(*this, *content_, buttons, 520, 0,
                                                kit::DialogSizing::fixed);
    position(root_.x() + (root_.w() - w()) / 2, root_.y() + (root_.h() - h()) / 2);
    frame_->place();
    apply_editor_window_appearance(*this);
    load();
  }

  // Precedence: an invalid field's message, then the contrast-theme notice
  // (the overrides are set aside, so nothing refuses), then the first role
  // below a floor as FLTK paints it, then as the shared Windows record
  // paints in the other editor, else an empty line.
  void refresh_contrast_notice() {
    if (!invalid_fields_) {
      failure_.reset();
      if (!editor_style_contrast_palette()) {
        failure_ = first_role_contrast_failure(staged, system_role_set(), contrast_pairs(),
                                               button_hover_fill(staged));
        if (!failure_) failure_ = primary_contrast_failure(*save_, staged);
        if (!failure_) failure_ = shared_appearance_failure(staged);
      }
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
    const auto window_fill = rgb_of(color());
    status->labelcolor(fl(rgb_contrast_ratio(tokens.text, window_fill) >=
                                  rgb_contrast_ratio(tokens.on_status, window_fill)
                              ? tokens.text
                              : tokens.on_status));
    status->redraw();
  }

  EditorAppearance staged;
  bool applied{};

private:
  static constexpr std::array<RoleColorPart, 7> parts{
      nullptr, &RoleOverride::fill, &RoleOverride::text, &RoleOverride::border,
      &RoleOverride::hover, &RoleOverride::selection, &RoleOverride::disabled};
  [[nodiscard]] Fl_Input *role_field(const RoleColorPart part) const {
    const auto index = std::find(parts.begin(), parts.end(), part) - parts.begin();
    return color_fields()[static_cast<std::size_t>(index)];
  }

  [[nodiscard]] std::vector<PaintedTextPair> contrast_pairs() {
    PairScope scope{sidebar_, preview_, staged.theme != EditorTheme::system, {}};
    const PaintedSurface background{EditorRole::window, false, SurfacePart::fill};
    collect_pairs(root_, scope, background);
    collect_pairs(*this, scope, background);
    // Modeless tools can stay open while Appearance previews its draft.
    for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
      if (window != &root_ && window != this && appearance_document_window(*window))
        collect_pairs(*window, scope, background);
    for (const auto &hint : options_painted_text) scope.add(hint, background);
    for (const auto &shortcut : shortcuts_painted_text) scope.add(shortcut, background);
    return std::move(scope.pairs);
  }

  static std::optional<std::uint32_t> button_hover_fill(const EditorAppearance &appearance) {
    if (appearance.theme == EditorTheme::system) return std::nullopt;
    return kit::neutral_button_hover_fill(appearance, std::nullopt);
  }

  // Apply refuses below a floor unless a contrast theme sets the overrides
  // aside; reading the fields measures the shared record once more first.
  // It selects the failing role and focuses the part to adjust: the pair's
  // foreground if the role overrides it, else its background if overridden,
  // else the part Win32 focuses. Text painted on another role's surface
  // focuses the failing role's foreground if overridden, else the ground
  // role's overridden fill or selection, else the foreground. Accent, primary
  // and fixed-ink pairs focus the corresponding color field instead.
  void apply_changes() {
    if (!read_fields()) return;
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
      role->value(static_cast<int>(selected));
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
    hide();
  }
  // A failed save keeps the dialog open with the staged choices: the
  // failure shows on the status line, is announced, and focus returns to
  // the button that has to be pressed again.
  void refuse_save(const std::string &message) {
    if (!invalid_fields_) {
      status_mark->kind(StatusKind::failure);
      status->copy_label(message.c_str());
      status->redraw();
    }
    save_->take_focus();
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
      const auto color =
          parse_rgb(fields[index]->value()).value_or(fallback_color(index));
      kit::set_color_button(*target.button, target.label, color);
    }
  }
  // The accent, then the role parts in field order. Border, hover and
  // disabled open with what the kit painters paint for the selected role in
  // the staged draft: its outline, its hover fill and its disabled ink.
  [[nodiscard]] std::uint32_t fallback_color(const std::size_t chooser) const {
    if (chooser == 0) return staged.accent.value_or(preset_accent(staged.theme));
    const auto selected = static_cast<EditorRole>(role->value());
    const auto system = system_role_set();
    const auto &contrast = editor_style_contrast_palette();
    const auto role_colors = resolved_colors(staged, system, contrast, selected, true);
    auto ink = kit::control_ink(staged, editor_style_contrast_palette(), selected, role_colors.fill);
    switch (chooser) {
    case 1: return role_colors.fill;
    case 2: return role_colors.text;
    case 3: return ink.border;
    case 4:
      if (selected == EditorRole::edit)
        ink.fill = resolved_colors(staged, system, contrast, selected, false).fill;
      else if (selected == EditorRole::checkbox)
        ink.fill = ink.input;
      return kit::painted_neutral_hover_fill(ink);
    case 5: return role_colors.selection;
    default: return ink.disabled;
    }
  }
  // The accent and the six role parts, in chooser order.
  [[nodiscard]] std::array<Fl_Input *, 7> color_fields() const {
    return {accent, fill, text, border, hover, selection, disabled};
  }
  void pick(const std::size_t index) {
    constexpr std::array names{"Accent", "fill", "text", "border", "hover", "selection", "disabled"};
    auto &field = *color_fields()[index];
    const auto initial = parse_rgb(field.value()).value_or(fallback_color(index));
    const auto selected = static_cast<EditorRole>(role->value());
    const RoleContrastFocus target{selected, parts[index]};
    std::string title = index ? std::string(role_label(selected)) + " " + names[index] : names[0];
    const ColorChoice choice{std::move(title), std::string(theme_label(staged.theme)), initial,
        [base = staged, target, system = system_role_set(), painted = contrast_pairs(),
         contrast = editor_style_contrast_palette()](const std::uint32_t candidate) {
      auto appearance = base;
      if (target.part) appearance.overrides[static_cast<std::size_t>(target.role)].*(target.part) = candidate;
      else appearance.accent = candidate;

      const auto role = target.part ? target.role : EditorRole::button;
      auto colors = resolved_colors(appearance, system, contrast, role, true);
      auto ink = kit::control_ink(appearance, contrast, role, colors.fill);
      ColorPreview result{{colors.fill, colors.text, ink.border}, {}};
      if (!target.part) {
        result.sample = {ink.accent, ink.on_accent, ink.accent, "Primary action"};
      } else if (target.part == &RoleOverride::hover) {
        if (role == EditorRole::edit) ink.fill = resolved_colors(appearance, system, contrast, role, false).fill;
        else if (role == EditorRole::checkbox) ink.fill = ink.input;
        result.sample.fill = kit::painted_neutral_hover_fill(ink);
      } else if (target.part == &RoleOverride::selection) {
        result.sample.fill = colors.selection;
      } else if (target.part == &RoleOverride::disabled) {
        result.sample.text = ink.disabled;
      }

      if (contrast) return result; // The palette sets overrides and their save floors aside.
      auto measured = measured_role_contrasts(
          appearance, system, painted, target, button_hover_fill(appearance));
      if (!target.part || (role == EditorRole::button &&
                           (target.part == &RoleOverride::fill || target.part == &RoleOverride::text))) {
        const auto primary = kit::control_ink(appearance, std::nullopt, EditorRole::button, colors.fill);
        (void)inspect_primary_contrast(appearance, fl(primary.on_accent), fl(primary.accent),
            fl(primary.primary_pressed), [&](const RoleContrastFailure &check) {
          if ((!target.part || (target.part == &RoleOverride::fill &&
                               check.pair == ContrastPairKind::text_selection) ||
                              (target.part == &RoleOverride::text &&
                               check.pair == ContrastPairKind::text_hover)) &&
              std::find(measured.begin(), measured.end(), check) == measured.end())
            measured.push_back(check);
          return false;
        });
      }
      const auto add_check = [&](const RoleContrastFailure &check, const bool native) {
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
        if (native) name += " (Win32 editor)";
        result.checks.push_back({std::move(name), check.ratio, contrast_floor(check.pair), true});
      };
      for (const auto &check : measured) add_check(check, false);
      for (const auto &check : shared_appearance_contrasts(appearance, target))
        if (std::find(measured.begin(), measured.end(), check) == measured.end()) add_check(check, true);
      if (target.part == &RoleOverride::border)
        result.checks.push_back({"Fill", rgb_contrast_ratio(candidate, colors.fill),
                                 overlay_mark_minimum, false});
      return result;
    }};
    if (const auto color = choose_color(*choosers_[index].button, choice)) {
      field.value(format_rgb(*color).c_str());
      if (read_fields()) preview_changes();
    }
  }

  static RoleColors resolved_colors(const EditorAppearance &appearance, const SystemRoleColors &system,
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
    const auto &item = staged.overrides[static_cast<std::size_t>(role->value())];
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
      if (!color && invalid.empty()) invalid = name;
      return color;
    };
    const auto accent_value = read(accent, "Accent");
    auto &item = staged.overrides[static_cast<std::size_t>(role->value())];
    auto next = item;
    next.fill = read(fill, "Role fill");
    next.text = read(text, "Role text");
    next.border = read(border, "Role border");
    next.hover = read(hover, "Role hover");
    next.selection = read(selection, "Role selection");
    next.disabled = read(disabled, "Role disabled");
    if (!invalid.empty()) {
      invalid_fields_ = true;
      status_mark->kind(StatusKind::none);
      status->copy_label((invalid + " must be #RRGGBB or empty; the last valid colors stay previewed.").c_str());
      status->redraw();
      sync_choosers();
      return false;
    }
    staged.accent = accent_value;
    item = next;
    invalid_fields_ = false;
    return true;
  }
  void preview_changes() {
    apply_desktop_appearance(staged, root_, sidebar_, preview_, this);
    sync_choosers();
  }

  bool invalid_fields_{};
  std::optional<RoleContrastFailure> failure_;

  struct Target {
    AppearanceDialog *dialog{};
    std::size_t index{};
    kit::ColorButton *button{};
    const char *label{};
  };
  std::array<Target, 7> choosers_{};
  std::size_t chooser_count_{};
  Fl_Choice *theme{}, *role{};
  Fl_Input *accent{}, *fill{}, *text{}, *border{}, *hover{}, *selection{}, *disabled{};
  Fl_Button *save_{};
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

void set_appearance_palette(const EditorAppearance &appearance) {
  system_palette.capture();
  set_editor_style_appearance(appearance);
  const auto window = applied_role_colors(appearance, EditorRole::window);
  const auto edit = applied_role_colors(appearance, EditorRole::edit);
  if (window && edit) set_global(*window, *edit);
  else system_palette.restore();
  kit::apply_tooltip_style();
}

void paint_appearance_window(const EditorAppearance &appearance, Fl_Window &root,
                             const Fl_Widget *sidebar, const Fl_Widget *preview) {
  const auto label = applied_role_colors(appearance, EditorRole::label);
  const auto &label_override = appearance.overrides[static_cast<std::size_t>(EditorRole::label)];
  const Fl_Color label_color = label ? fl(label->text)
                               : label_override.text ? fl(*label_override.text) : FL_FOREGROUND_COLOR;
  apply_tree(&root, appearance, sidebar, preview, label_color);
  root.redraw();
}

void apply_desktop_appearance(const EditorAppearance &appearance, Fl_Window &root,
                              const Fl_Widget *sidebar, const Fl_Widget *preview,
                              AppearanceDialog *dialog) {
  set_appearance_palette(appearance);
  paint_appearance_window(appearance, root, sidebar, preview);
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window)) {
    if (window == &root || window == dialog || !appearance_document_window(*window)) continue;
    if (auto *candidate = dynamic_cast<AppearanceDialog *>(window)) dialog = candidate;
    else paint_appearance_window(appearance, *window, nullptr, nullptr);
  }
  if (dialog) {
    paint_appearance_window(appearance, *dialog, nullptr, nullptr);
    dialog->refresh_contrast_notice();
  }
  refresh_editor_window_chrome();
}

} // namespace

std::vector<PaintedTextPair> painted_text_pairs(Fl_Widget &root, const Fl_Widget *sidebar,
                                                const Fl_Widget *preview, const bool preset) {
  PairScope scope{sidebar, preview, preset, {}};
  collect_pairs(root, scope, {EditorRole::window, false, SurfacePart::fill});
  return std::move(scope.pairs);
}

std::optional<RoleContrastFailure> primary_contrast_failure(const Fl_Button &button,
                                                           const EditorAppearance &appearance) {
  return inspect_primary_contrast(appearance, button.labelcolor(), button.color(), button.selection_color(),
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

std::optional<EditorAppearance>
edit_editor_appearance(const EditorAppearance &current, Fl_Window &root,
                       const Fl_Widget *sidebar, const Fl_Widget *preview,
                       EditorAccessibility *a11y, AppearanceSaver saver) {
  AppearanceDialog dialog(current, root, sidebar, preview, a11y, std::move(saver));
  apply_desktop_appearance(current, root, sidebar, preview, &dialog);
  dialog.show();
  while (dialog.shown()) Fl::wait();
  if (!dialog.applied) {
    apply_desktop_appearance(current, root, sidebar, preview);
    return std::nullopt;
  }
  return dialog.staged;
}

} // namespace layerc::editor
