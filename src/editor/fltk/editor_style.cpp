#include "editor_style.hpp"
#ifdef _WIN32
#include "platform/win32/window_settings.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/platform/native_theme.hpp"
#endif
#include "editor_appearance.hpp"
#include "editor_color.hpp"
#include "editor_popup.hpp"
#include "kit/color_button.hpp"
#include "kit/disabled_ink.hpp"
#include "kit/list_browser.hpp"
#include "kit/menus.hpp"
#include "kit/pointer_state.hpp"
#include "kit/scrollbar.hpp"
#include "kit/status.hpp"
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

const Fl_Window *live_paint_window() noexcept {
  const auto *current = Fl_Window::current();
  if (current) {
    for (auto *shown = Fl::first_window(); shown; shown = Fl::next_window(shown))
      if (shown == current) return shown;
  }
  return nullptr;
}

namespace {

// FLTK's first free slot; registered only by install_editor_style.
constexpr Fl_Boxtype menu_bar_box = FL_FREE_BOXTYPE;
constexpr auto primary_box = static_cast<Fl_Boxtype>(FL_FREE_BOXTYPE + 2);
constexpr auto field_box = static_cast<Fl_Boxtype>(FL_FREE_BOXTYPE + 4);
bool installed = false;

using kit::fl_of;
using kit::rgb_of;

// The appearance the authored drawing resolves its tokens from; the dialogs
// and the shell set it when they apply an appearance.
EditorAppearance style_appearance;
std::optional<ContrastPalette> contrast_palette;

bool has_visible_focus(const Fl_Widget *widget) {
  return widget && widget->active_r() && widget->visible_focus() && Fl::visible_focus();
}

bool matches(const Fl_Widget *widget, const EditorBounds &box) {
  return widget && widget->x() == box.x && widget->y() == box.y &&
         widget->w() == box.width && widget->h() == box.height;
}

bool matches_current(const Fl_Widget *widget, const EditorBounds &box) {
  const auto *window = live_paint_window();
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
  const auto *window = enabled ? nullptr : live_paint_window();
  return window ? matching_box_owner(*window, box, color, false) : nullptr;
}

EditorRole idle_border_role(const EditorBounds &box, const Fl_Color color, const bool enabled) {
  constexpr auto button = static_cast<std::size_t>(EditorRole::button);
  constexpr auto edit = static_cast<std::size_t>(EditorRole::edit);
  const auto &overrides = style_appearance.overrides;
  if (!enabled || contrast_palette || (!overrides[button].border && !overrides[edit].border))
    return EditorRole::count;
  const auto *window = live_paint_window();
  if (!window) return EditorRole::count;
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

void bar_box(const int x, const int y, const int w, const int h, Fl_Color) {
  kit::clear_disabled_label_hint();
  kit::paint_menu_strip({x, y, w, h}, kit::menu_ink(EditorRole::toolbar));
}

// The inset follows the body size, so a Text size change registers it again.
// FLTK starts the text 1 px inside the box's own inset.
void register_field_box() {
  const int inset = kit::scaled(6) - 1;
  Fl::set_boxtype(field_box, flat_box, static_cast<uchar>(inset), 1,
                  static_cast<uchar>(inset * 2), 2, focus_box);
}

void apply_desktop_font() {
  const auto font = desktop_font();
  if (!font) {
    kit::set_body(FL_NORMAL_SIZE);
    return;
  }
  static std::array<std::string, 4> names;
  static constexpr std::array<Fl_Font, 4> faces{FL_HELVETICA, FL_HELVETICA_BOLD,
                                                FL_HELVETICA_ITALIC, FL_HELVETICA_BOLD_ITALIC};
#ifdef _WIN32
  // FLTK's GDI table stores this pointer and picks the style from its
  // prefix, so register the full native family unmangled under each one.
  static constexpr std::array<const char *, 4> prefixes{" ", "B", "I", "P"};
  for (std::size_t index = 0; index < faces.size(); ++index) {
    names[index] = prefixes[index] + font->family;
    Fl::set_font(faces[index], names[index].c_str());
  }
#else
  // FLTK names its sans faces " sans"/"Bsans" (Xft) or "Sans Bold" (Pango);
  // replacing "sans" keeps each face's style marker.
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
#endif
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
  register_field_box();
  [[maybe_unused]] static const auto field_box_metrics =
      kit::subscribe_metrics_changed(register_field_box);
#ifdef _WIN32
  // FLTK's GDI font table stores this pointer and expects a style prefix.
  static const std::string mono = " " +
      core::try_wide_to_utf8(platform::native_monospace_face()).value_or("Consolas");
  Fl::set_font(FL_COURIER, mono.c_str());
#endif
  kit::apply_scrollbar_metrics();
}

Fl_Boxtype editor_menu_bar_box() noexcept { return installed ? menu_bar_box : FL_UP_BOX; }

Fl_Boxtype editor_field_box() noexcept { return installed ? field_box : FL_DOWN_BOX; }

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

void HintedInput::hint(const char *text, const bool while_focused) {
  hint_ = text;
  while_focused_ = while_focused;
  redraw();
}

int HintedInput::handle(const int event) {
  const int result = EditorField<Fl_Input>::handle(event);
  if (event == FL_UNFOCUS && on_leave) on_leave();
  return result;
}

void HintedInput::draw() {
  const bool shown = hint_ != nullptr && size() == 0 && active_r() &&
                     (while_focused_ || Fl::focus() != this);
  // FLTK repaints only the changed part of the text, which would leave pieces
  // of the hint behind or paint it twice.
  if (shown || painted_) clear_damage(FL_DAMAGE_ALL);
  EditorField<Fl_Input>::draw();
  painted_ = shown;
  if (!shown) return;
  const int left = x() + Fl::box_dx(box()) + 1;
  const int width = w() - Fl::box_dw(box()) - 2;
  // A custom fill can make subtext unreadable; the field's own text never is.
  const auto subtext = current_editor_tokens().subtext;
  const bool readable = rgb_contrast_ratio(subtext, rgb_of(color())) >= 4.5;
  fl_push_clip(left, y(), width, h());
  fl_font(textfont(), textsize());
  fl_color(readable ? fl_of(subtext) : textcolor());
  fl_draw(kit::elided_text(hint_, width).c_str(), left, y(), width, h(), FL_ALIGN_LEFT, nullptr, 0);
  fl_pop_clip();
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
  const int size = kit::metric(kit::Metric::status_glyph);
  const int top = y() + std::max(0, (std::min(h(), FL_NORMAL_SIZE + 8) - size) / 2);
  kit::paint_status_glyph(kind_, x() + (w() - size) / 2, top);
}

} // namespace layerc::editor
