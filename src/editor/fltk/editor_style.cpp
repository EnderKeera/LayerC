#include "editor_style.hpp"
#ifdef _WIN32
#include "platform/win32/window_settings.hpp"
#endif
#include "editor_appearance.hpp"
#include "editor_popup.hpp"
#include "kit/color_button.hpp"
#include "kit/disabled_ink.hpp"
#include "kit/pointer_state.hpp"
#include "platform/services.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Browser_.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Input_.H>
#include <FL/Fl_Light_Button.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>

namespace layerc::editor {
namespace {

// FLTK's first free slot; registered only by install_editor_style.
constexpr Fl_Boxtype menu_bar_box = FL_FREE_BOXTYPE;
constexpr auto primary_box = static_cast<Fl_Boxtype>(FL_FREE_BOXTYPE + 2);
bool installed = false;

using kit::fl_of;
using kit::rgb_of;

// The appearance the authored drawing resolves its tokens from; the dialogs
// and the shell set it when they apply an appearance.
EditorAppearance style_appearance;
std::optional<ContrastPalette> contrast_palette;

// An inactive control's outline fades halfway into its fill.
Fl_Color legacy_outline_for(const Fl_Color fill) {
  const auto border = fl_of(control_border(rgb_of(fill)));
  return Fl::draw_box_active() ? border : fl_color_average(border, fill, 0.5F);
}

bool has_visible_focus(const Fl_Widget *widget) {
  return widget && widget->active_r() && widget->visible_focus() && Fl::visible_focus();
}

bool matches(const Fl_Widget *widget, const EditorBounds &box) {
  return widget && widget->x() == box.x && widget->y() == box.y &&
         widget->w() == box.width && widget->h() == box.height;
}

bool matches_current(const Fl_Widget *widget, const EditorBounds &box) {
  const auto *window = Fl_Window::current();
  return matches(widget, box) && (!window || widget->window() == window);
}

const Fl_Widget *state_widget(const EditorBounds &box) {
  for (const auto *widget : {kit::pressed_widget(), kit::hot_widget(), Fl::focus(),
                             kit::keyed_widget()}) {
    if (matches_current(widget, box) &&
        (dynamic_cast<const Fl_Input_ *>(widget) || dynamic_cast<const Fl_Button *>(widget)))
      return widget;
  }
  return nullptr;
}

const Fl_Widget *matching_box_owner(const Fl_Group &group, const EditorBounds &box,
                                    const Fl_Color color, const bool enabled) {
  for (int i = group.children(); i-- > 0;) {
    const auto *widget = group.child(i);
    if (!widget->visible() || widget->as_window()) continue;
    if (const auto *nested = widget->as_group()) {
      if (const auto *owner = matching_box_owner(*nested, box, color, enabled)) return owner;
    } else if (const auto *button = dynamic_cast<const Fl_Button *>(widget)) {
      if ((button->active_r() != 0) != enabled) continue;
      if (matches(button, box) && (button->color() == color || button->selection_color() == color))
        return button;
    } else if (const auto *input = dynamic_cast<const Fl_Input_ *>(widget)) {
      if (matches(input, box) && input->color() == color && (input->active_r() != 0) == enabled)
        return input;
    }
  }
  return nullptr;
}

const Fl_Widget *box_owner(const EditorBounds &box, const Fl_Color color, const bool enabled) {
  if (const auto *widget = state_widget(box)) return widget;
  const auto *window = Fl_Window::current();
  return enabled || !window ? nullptr : matching_box_owner(*window, box, color, false);
}

EditorRole idle_border_role(const EditorBounds &box, const Fl_Color color, const bool enabled) {
  constexpr auto button = static_cast<std::size_t>(EditorRole::button);
  constexpr auto edit = static_cast<std::size_t>(EditorRole::edit);
  const auto &overrides = style_appearance.overrides;
  const auto *window = Fl_Window::current();
  if (!enabled || !window || contrast_palette || (!overrides[button].border && !overrides[edit].border))
    return EditorRole::count;
  const auto *owner = matching_box_owner(*window, box, color, true);
  if (dynamic_cast<const Fl_Button *>(owner)) return EditorRole::button;
  if (dynamic_cast<const Fl_Input_ *>(owner)) return EditorRole::edit;
  return EditorRole::count;
}

void hint_box_label(const Fl_Widget *owner, const bool enabled) {
  if (enabled) {
    kit::clear_disabled_label_hint();
  } else if (dynamic_cast<const Fl_Light_Button *>(owner)) {
    kit::note_disabled_label_role(owner, EditorRole::checkbox);
  } else if (dynamic_cast<const Fl_Button *>(owner)) {
    kit::note_disabled_label_role(owner, EditorRole::button);
  } else if (dynamic_cast<const Fl_Input_ *>(owner)) {
    kit::note_disabled_label_role(owner, EditorRole::edit);
  } else {
    kit::clear_disabled_label_hint();
  }
}

std::uint32_t outline_for(const kit::ControlInk &ink, const bool enabled) {
  return enabled ? ink.border : ink.divider;
}

bool focused_field(const Fl_Widget *widget) {
  return widget && widget == Fl::focus() && has_visible_focus(widget);
}

void focused_frame(const EditorBounds &box) {
  const auto *focus = Fl::focus();
  if (matches_current(focus, box) && has_visible_focus(focus) &&
      dynamic_cast<const Fl_Browser_ *>(focus)) {
    const int width = kit::metric(kit::Metric::focus_width);
    fl_color(fl_of(current_editor_tokens().accent));
    fl_rectf(box.x, box.y + std::max(0, box.height - width), box.width, std::min(box.height, width));
  }
}

// FLTK registers this as a boxtype focus callback: the box type and both
// colours come from Fl, the ring uses this widget's own tokens.
void focus_box(Fl_Boxtype, const int x, const int y, const int w, const int h,
               Fl_Color, Fl_Color) {
  const auto *focus = Fl::focus();
  if (focus == nullptr || !has_visible_focus(focus)) return;
  const EditorBounds box{x, y, w, h};
  if (dynamic_cast<const Fl_Browser_ *>(focus) && matches_current(focus, box)) {
    focused_frame(box);
    return;
  }
  draw_editor_focus(x, y, w, h, is_primary_button(*focus));
}

void no_box(int, int, int, int, Fl_Color) { kit::clear_disabled_label_hint(); }
void solid_box(int x, int y, int w, int h, Fl_Color color) {
  kit::clear_disabled_label_hint();
  fl_rectf(x, y, w, h, Fl::box_color(color));
}

void flat_frame(const int x, const int y, const int w, const int h, const Fl_Color color) {
  const EditorBounds box{x, y, w, h};
  const bool enabled = Fl::draw_box_active() != 0;
  const auto *widget = box_owner(box, color, enabled);
  hint_box_label(widget, enabled);
  if (dynamic_cast<const Fl_Input_ *>(widget) && focused_field(widget)) {
    draw_editor_focus(x, y, w, h);
  } else {
    const auto fill = Fl::box_color(color);
    const auto ink = kit::control_ink(idle_border_role(box, color, enabled), rgb_of(fill));
    kit::paint_control_outline(box, outline_for(ink, enabled));
    focused_frame(box);
  }
}

void flat_box(const int x, const int y, const int w, const int h, const Fl_Color color) {
  const EditorBounds box{x, y, w, h};
  const bool enabled = Fl::draw_box_active() != 0;
  const auto *widget = box_owner(box, color, enabled);
  hint_box_label(widget, enabled);
  if (const auto *button = dynamic_cast<const Fl_Button *>(widget)) {
    const bool pressed = button->value() != 0;
    const auto fill = rgb_of(pressed || !enabled ? button->color() : color);
    kit::paint_button(box, {.enabled = enabled, .hot = kit::hot_widget() == button,
                            .pressed = pressed}, kit::control_ink(EditorRole::button, fill));
  } else if (dynamic_cast<const Fl_Input_ *>(widget)) {
    kit::paint_field(box, {.enabled = enabled, .focused = focused_field(widget)},
                     kit::control_ink(EditorRole::edit, rgb_of(color)));
  } else {
    const auto ink = kit::control_ink(idle_border_role(box, color, enabled), rgb_of(Fl::box_color(color)));
    kit::paint_control_box(box, ink.fill, outline_for(ink, enabled));
    focused_frame(box);
  }
}

void primary_button_box(const int x, const int y, const int w, const int h, const Fl_Color color) {
  const EditorBounds box{x, y, w, h};
  const bool enabled = Fl::draw_box_active() != 0;
  const auto *button = dynamic_cast<const Fl_Button *>(box_owner(box, color, enabled));
  kit::note_disabled_label_role(enabled ? nullptr : button, EditorRole::button);
  kit::paint_button(box, {.enabled = enabled,
                          .hot = button && kit::hot_widget() == button,
                          .pressed = button && button->value() != 0,
                          .primary = true}, kit::control_ink(EditorRole::button, rgb_of(color)));
}

void bar_box(const int x, const int y, const int w, const int h, const Fl_Color color) {
  kit::clear_disabled_label_hint();
  const Fl_Color fill = Fl::box_color(color);
  fl_rectf(x, y, w, h, fill);
  fl_color(contrast_palette ? fl_of(contrast_palette->tokens.divider)
                            : fl_color_average(legacy_outline_for(fill), fill, 0.5F));
  fl_xyline(x, y + h - 1, x + w - 1);
}

// FLTK names its sans faces " sans"/"Bsans" (Xft) or "Sans Bold" (Pango);
// replacing "sans" keeps each face's style marker.
void apply_desktop_font() {
  const auto description = desktop_font_description();
  const auto font =
      description ? parse_desktop_font(*description) : std::optional<DesktopFont>{};
  if (!font) {
    kit::set_body(FL_NORMAL_SIZE);
    return;
  }
  static std::array<std::string, 4> names;
  static constexpr std::array<Fl_Font, 4> faces{FL_HELVETICA, FL_HELVETICA_BOLD,
                                                FL_HELVETICA_ITALIC, FL_HELVETICA_BOLD_ITALIC};
  for (std::size_t index = 0; index < faces.size(); ++index) {
    const char *current = Fl::get_font(faces[index]);
    if (current == nullptr) continue;
    std::string name = current;
    std::string folded = name;
    for (auto &c : folded) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto at = folded.find("sans");
    if (at == std::string::npos) continue;
    names[index] = name.substr(0, at) + font->family + name.substr(at + 4);
    Fl::set_font(faces[index], names[index].c_str());
  }
  // The forms are authored at FLTK's 14 px. A larger desktop size scales this
  // app's screens; XSETTINGS and the rest of the desktop are never touched
  // (DesignSystem.md, Density).
  const auto metrics = desktop_text_metrics(font->pixels);
  FL_NORMAL_SIZE = metrics.normal_size;
  kit::set_body(FL_NORMAL_SIZE);
#ifdef _WIN32
  set_windows_desktop_text_scale(metrics.scale);
#else
  for (int screen = 0; screen < Fl::screen_count(); ++screen)
    Fl::screen_scale(screen, Fl::screen_scale(screen) * metrics.scale);
#endif
}

} // namespace

void install_editor_style() {
  if (installed) return;
  installed = true;
  kit::install_disabled_label_ink();
  for (const auto box : {FL_UP_BOX, FL_DOWN_BOX, FL_THIN_UP_BOX, FL_THIN_DOWN_BOX,
                         FL_ENGRAVED_BOX, FL_EMBOSSED_BOX})
    Fl::set_boxtype(box, flat_box, 1, 1, 2, 2, focus_box);
  for (const auto frame : {FL_UP_FRAME, FL_DOWN_FRAME, FL_THIN_UP_FRAME, FL_THIN_DOWN_FRAME,
                           FL_ENGRAVED_FRAME, FL_EMBOSSED_FRAME})
    Fl::set_boxtype(frame, flat_frame, 1, 1, 2, 2, focus_box);
  Fl::set_boxtype(FL_BORDER_BOX, flat_box, 1, 1, 2, 2, focus_box);
  Fl::set_boxtype(FL_FLAT_BOX, solid_box, 0, 0, 0, 0, focus_box);
  Fl::set_boxtype(FL_NO_BOX, no_box, 0, 0, 0, 0, focus_box);
  Fl::set_boxtype(primary_box, primary_button_box, 1, 1, 2, 2, focus_box);
  Fl::set_boxtype(menu_bar_box, bar_box, 0, 0, 0, 1, focus_box);
  apply_desktop_font();
}

Fl_Boxtype editor_menu_bar_box() noexcept { return installed ? menu_bar_box : FL_UP_BOX; }

void set_editor_style_appearance(const EditorAppearance &appearance) {
  style_appearance = appearance;
  contrast_palette = platform_contrast_palette();
}

const EditorAppearance &current_editor_style_appearance() noexcept { return style_appearance; }

const std::optional<ContrastPalette> &editor_style_contrast_palette() noexcept {
  return contrast_palette;
}

RoleColors current_editor_toolbar_colors() {
  constexpr auto role = EditorRole::toolbar;
  constexpr auto index = static_cast<std::size_t>(role);
  if (contrast_palette) return contrast_palette->roles[index];
  if (const auto colors = theme_role_colors(style_appearance, role)) return *colors;
  const auto tokens = current_editor_tokens();
  const auto &overrides = style_appearance.overrides[index];
  return {overrides.fill.value_or(tokens.background), overrides.text.value_or(tokens.text),
          overrides.selection.value_or(tokens.selection)};
}

EditorTokens current_editor_tokens() {
  return editor_style_tokens(style_appearance, contrast_palette);
}

EditorTokens editor_style_tokens(const EditorAppearance &appearance,
                                 const std::optional<ContrastPalette> &contrast) {
  if (contrast) return contrast->tokens;
  if (appearance.theme != EditorTheme::system) return editor_tokens(appearance);
  // System keeps FLTK's own palette: the tokens follow it so authored drawing
  // stays legible instead of imposing the dark ramp (DesignSystem.md, Themes).
  EditorTokens tokens = editor_tokens(appearance);
  tokens.background = rgb_of(FL_BACKGROUND_COLOR);
  tokens.panel = tokens.background;
  tokens.input = rgb_of(FL_BACKGROUND2_COLOR);
  tokens.text = rgb_of(FL_FOREGROUND_COLOR);
  tokens.secondary = tokens.subtext = tokens.verbose = tokens.text;
  tokens.accent = appearance.accent.value_or(rgb_of(FL_SELECTION_COLOR));
  tokens.selection = rgb_of(FL_SELECTION_COLOR);
  tokens.on_accent = rgb_of(fl_contrast(FL_FOREGROUND_COLOR, fl_of(tokens.accent)));
  tokens.yes = tokens.no = tokens.warning = tokens.accent_2 = tokens.text;
  tokens.on_status = tokens.background;
  return tokens;
}

void draw_editor_focus(int x, int y, int width, int height, bool primary) {
  const auto ink = kit::control_ink(EditorRole::count, rgb_of(FL_BACKGROUND_COLOR));
  kit::paint_focus_ring({x, y, width, height}, kit::focus_ring_color(ink, primary));
}

bool is_primary_button(const Fl_Widget &widget) noexcept {
  return widget.box() == primary_box;
}

void refresh_primary_button(Fl_Button &button) {
  if (dynamic_cast<kit::ColorButton *>(&button)) return;
  const auto ink = kit::control_ink(EditorRole::button, rgb_of(button.color()));
  button.color(fl_of(ink.accent));
  button.selection_color(fl_of(ink.primary_pressed));
  button.labelcolor(fl_of(ink.on_accent));
  button.redraw();
}

void primary_button(Fl_Button &button) {
  if (dynamic_cast<kit::ColorButton *>(&button)) return;
  button.box(primary_box);
  button.down_box(primary_box);
  refresh_primary_button(button);
}

void EditorChoice::draw() {
  Fl_Label selected{};
  if (const auto *item = mvalue()) {
    selected.value = item->label();
    selected.font = textfont();
    selected.size = textsize();
    selected.type = static_cast<uchar>(item->labeltype());
  }
  const auto ink = kit::control_ink(EditorRole::edit, rgb_of(color()));
  kit::note_disabled_label_role(this, EditorRole::edit);
  kit::paint_dropdown({x(), y(), w(), h()},
                      {.enabled = active_r() != 0, .hot = kit::hot_widget() == this,
                       .focused = Fl::focus() == this && has_visible_focus(this),
                       .open = popup_owner() == this}, ink, selected);
  kit::note_disabled_label_role(this, EditorRole::edit);
  draw_label();
}

EditorStatusMark::EditorStatusMark(int x, int y, int width, int height)
    : Fl_Box(x, y, width, height) {
  box(FL_FLAT_BOX);
  clear_visible_focus();
}
void EditorStatusMark::kind(const StatusKind value) {
  if (kind_ != value) { kind_ = value; redraw(); }
}
void EditorStatusMark::draw() {
  draw_box();
  const int top = y() + std::max(0, (std::min(h(), FL_NORMAL_SIZE + 8) - 12) / 2);
  draw_editor_status_glyph(kind_, x() + (w() - 12) / 2, top);
}

void draw_editor_status_glyph(const StatusKind kind, const int x, const int y,
                              const int size) {
  if (kind == StatusKind::none || size <= 0) return;
  const auto tokens = current_editor_tokens();
  const auto color = [&] {
    switch (kind) {
    case StatusKind::failure: return fl_of(tokens.no);
    case StatusKind::warning: return fl_of(tokens.warning);
    case StatusKind::success: return fl_of(tokens.yes);
    default: return fl_of(tokens.accent_2);
    }
  }();
  // The glyph itself is colored ink, not a tinted message background.
  const int unit = std::max(1, size / 6);
  fl_color(color);
  fl_line_style(FL_SOLID, std::max(2, unit));
  const int left = x + unit, right = x + size - unit;
  const int top = y + unit, bottom = y + size - unit;
  const int middle = y + size / 2;
  switch (kind) {
  case StatusKind::success:
    // A tick: down to the low point, then up to the right shoulder.
    fl_line(left, middle, x + size / 2, bottom);
    fl_line(x + size / 2, bottom, right, top + unit / 2);
    break;
  case StatusKind::failure:
    fl_line(left, top, right, bottom);
    fl_line(left, bottom, right, top);
    break;
  case StatusKind::warning:
    // An exclamation: the stem, then its dot.
    fl_line(x + size / 2, top, x + size / 2, bottom - unit * 2);
    fl_rectf(x + size / 2 - unit / 2, bottom - unit, unit, unit);
    break;
  default:
    // Information: three dots.
    for (int dot = 0; dot < 3; ++dot)
      fl_rectf(x + unit + dot * (size - 2 * unit) / 2 - unit / 2, middle - unit / 2,
               unit, unit);
    break;
  }
  fl_line_style(FL_SOLID, 0);
}

} // namespace layerc::editor
