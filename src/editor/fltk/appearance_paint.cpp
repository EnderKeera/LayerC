#include "appearance_paint.hpp"
#include "appearance_window.hpp"
#include "editor_style.hpp"
#include "kit/list_browser.hpp"
#include "kit/tooltip.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Browser_.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Light_Button.H>
#include <FL/Fl_Menu_.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <optional>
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
  const auto channel = [](std::uint32_t rgb, unsigned shift) {
    return static_cast<uchar>(rgb >> shift);
  };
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
  // Selectable prose belongs to the dialog, unlike a status readout.
  if (dynamic_cast<DialogProse *>(widget)) return EditorRole::window;
  if (dynamic_cast<Fl_Output *>(widget)) return EditorRole::status;
  if (dynamic_cast<Fl_Input_ *>(widget) || dynamic_cast<Fl_Choice *>(widget))
    return EditorRole::edit;
  if (const auto *list = dynamic_cast<const kit::ListBrowser *>(widget))
    return list->appearance_role();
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
    fill =
        fl_rgb_color(static_cast<uchar>((input >> 16U) & 0xFFU),
                     static_cast<uchar>((input >> 8U) & 0xFFU), static_cast<uchar>(input & 0xFFU));
  }
  // Tabs and their page groups use this colour as the tab's fill, not a text highlight.
  const Fl_Color selection = (role == EditorRole::button || role == EditorRole::window)
                                 ? FL_BACKGROUND_COLOR
                             : role == EditorRole::checkbox ? FL_FOREGROUND_COLOR
                                                            : FL_SELECTION_COLOR;
  return {rgb_of(fill), rgb_of(FL_FOREGROUND_COLOR), rgb_of(selection)};
}

RoleColors system_colors(Fl_Widget *widget, const EditorRole role) {
  auto colors = system_role_colors(role, dynamic_cast<Fl_Input_ *>(widget) != nullptr);
  // The window role's selection is its own fill, which would hide a text highlight.
  if (dynamic_cast<DialogProse *>(widget)) colors.selection = rgb_of(FL_SELECTION_COLOR);
  return colors;
}

} // namespace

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

namespace {

void paint(Fl_Widget *widget, const RoleColors &colors, const Fl_Color label,
           const bool use_verbose) {
  widget->color(fl(colors.fill));
  widget->selection_color(fl(colors.selection));
  widget->labelcolor(label);
  if (auto *input = dynamic_cast<Fl_Input_ *>(widget))
    input->textcolor(fl(colors.text));
  else if (auto *browser = dynamic_cast<Fl_Browser_ *>(widget))
    browser->textcolor(fl(colors.text));
  else if (auto *menu = dynamic_cast<Fl_Menu_ *>(widget))
    menu->textcolor(fl(colors.text));
  if (dynamic_cast<Fl_Button *>(widget) || dynamic_cast<Fl_Box *>(widget))
    widget->labelcolor(fl(colors.text));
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
      FL_NO_BOX,          FL_UP_FRAME,       FL_DOWN_FRAME,     FL_THIN_UP_FRAME,
      FL_THIN_DOWN_FRAME, FL_ENGRAVED_FRAME, FL_EMBOSSED_FRAME, FL_BORDER_FRAME};
  const auto box = widget.box();
  return box != FL_SHADOW_FRAME &&
         std::find(unfilled.begin(), unfilled.end(), box) == unfilled.end();
}

} // namespace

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
                          ? PaintedSurface{*role, input, SurfacePart::fill}
                          : ground);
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
      if (can_dim) scope.add(input ? EditorRole::edit : *role, TextInk::disabled, disabled_ground);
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
        const auto tabs_role =
            role_of(widget.parent(), scope.sidebar, scope.preview).value_or(EditorRole::window);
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
                                     : inside         ? text
                                                      : EditorRole::label;
          const auto disabled_surface = inside && primary  ? PaintedSurface{EditorRole::button}
                                        : inside && choice ? disabled_ground
                                                           : surface;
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

void set_appearance_palette(const EditorAppearance &appearance) {
  system_palette.capture();
  set_editor_style_appearance(appearance);
  const auto window = applied_role_colors(appearance, EditorRole::window);
  const auto edit = applied_role_colors(appearance, EditorRole::edit);
  if (window && edit)
    set_global(*window, *edit);
  else
    system_palette.restore();
  kit::apply_tooltip_style();
}

void paint_appearance_window(const EditorAppearance &appearance, Fl_Window &root,
                             const Fl_Widget *sidebar, const Fl_Widget *preview) {
  const auto label = applied_role_colors(appearance, EditorRole::label);
  const auto &label_override = appearance.overrides[static_cast<std::size_t>(EditorRole::label)];
  const Fl_Color label_color = label                 ? fl(label->text)
                               : label_override.text ? fl(*label_override.text)
                                                     : FL_FOREGROUND_COLOR;
  apply_tree(&root, appearance, sidebar, preview, label_color);
  root.redraw();
}

std::vector<PaintedTextPair> painted_text_pairs(Fl_Widget &root, const Fl_Widget *sidebar,
                                                const Fl_Widget *preview, const bool preset) {
  PairScope scope{sidebar, preview, preset, {}};
  collect_pairs(root, scope, {EditorRole::window, false, SurfacePart::fill});
  return std::move(scope.pairs);
}

} // namespace layerc::editor
