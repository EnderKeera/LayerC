#include "kit/painters.hpp"

#include "editor_color.hpp"
#include "editor_geometry.hpp"
#include "editor_style.hpp"
#include "kit/metrics.hpp"

#include <FL/Fl_Graphics_Driver.H>
#include <FL/fl_config.h>
#include <FL/fl_draw.H>
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace layerc::editor::kit {
namespace {

void paint_fill(const EditorBounds &box, const std::uint32_t fill) {
  fl_rectf(box.x, box.y, box.width, box.height, fl_of(fill));
}

// The device pixel where fl_rectf puts a logical edge: Cairo rounds, the GDI
// and Xlib drivers truncate.
int device_edge(const int logical, const float scale) {
#ifdef FLTK_USE_CAIRO
  return static_cast<int>(
      std::ceil(std::round(logical * static_cast<double>(scale) * 256.0) / 256.0 - 0.5));
#else
  const int edge = static_cast<int>(static_cast<float>(std::abs(logical)) * scale + 0.001F);
  return logical < 0 ? -edge : edge;
#endif
}

void paint_outline(const EditorBounds &box, const std::uint32_t color, const int width) {
  for (int inset = 0; inset < width && 2 * inset < std::min(box.width, box.height); ++inset)
    paint_rect({box.x + inset, box.y + inset, box.width - 2 * inset, box.height - 2 * inset},
               color);
}

RoleColors control_role_colors(const EditorAppearance &appearance,
                               const std::optional<ContrastPalette> &contrast,
                               const EditorTokens &tokens, const EditorRole role) {
  if (role == EditorRole::count) return {tokens.background, tokens.text, tokens.selection};
  const auto index = static_cast<std::size_t>(role);
  if (contrast) return contrast->roles[index];
  if (const auto colors = theme_role_colors(appearance, role)) return *colors;
  const auto &item = appearance.overrides[index];
  const auto fill = role == EditorRole::edit     ? tokens.input
                    : role == EditorRole::button ? tokens.panel
                                                 : tokens.background;
  return {item.fill.value_or(fill), item.text.value_or(tokens.text),
          item.selection.value_or(tokens.selection)};
}

PrimaryFills painted_primary_fills(const ControlInk &ink) {
  return {ink.accent, ink.state_outline ? ink.accent : ink.primary_hover,
          ink.state_outline ? ink.accent : ink.primary_pressed};
}

ControlInk default_button_ink(const EditorAppearance &appearance,
                              const std::optional<ContrastPalette> &contrast) {
  const auto colors = control_role_colors(
      appearance, contrast, editor_style_tokens(appearance, contrast), EditorRole::button);
  return control_ink(appearance, contrast, EditorRole::button, colors.fill);
}

} // namespace

// What a neutral control paints while hot: its hover colour, or under
// System and contrast themes its own fill unless the hover is overridden.
std::uint32_t painted_neutral_hover_fill(const ControlInk &ink) {
  return ink.state_outline && !ink.hover_override ? ink.fill : ink.hover;
}

std::uint32_t rgb_of(const Fl_Color color) {
  uchar r{}, g{}, b{};
  Fl::get_color(color, r, g, b);
  return (static_cast<std::uint32_t>(r) << 16U) | (static_cast<std::uint32_t>(g) << 8U) | b;
}

Fl_Color fl_of(const std::uint32_t rgb) {
  return fl_rgb_color(static_cast<uchar>(rgb >> 16U), static_cast<uchar>(rgb >> 8U),
                      static_cast<uchar>(rgb));
}

namespace {

ControlInk resolve_control_ink(const EditorAppearance &appearance,
                               const std::optional<ContrastPalette> &contrast,
                               const EditorRole role, const std::optional<std::uint32_t> fill) {
  auto tokens = editor_style_tokens(appearance, contrast);
  const bool system = !contrast && appearance.theme == EditorTheme::system;
  const bool state_outline = system || contrast.has_value();
  if (system) tokens.disabled = rgb_of(fl_inactive(FL_FOREGROUND_COLOR));
  const auto colors = control_role_colors(appearance, contrast, tokens, role);
  const auto button = role == EditorRole::button
                          ? colors
                          : control_role_colors(appearance, contrast, tokens, EditorRole::button);
  const auto window = role == EditorRole::window
                          ? colors
                          : control_role_colors(appearance, contrast, tokens, EditorRole::window);
  const RoleOverride empty;
  const auto &overrides = contrast || role == EditorRole::count
                              ? empty
                              : appearance.overrides[static_cast<std::size_t>(role)];
  const auto parts = role_state_colors(role, tokens, overrides);
  const auto rest_fill = fill.value_or(colors.fill);
  const auto border = contrast ? (rest_fill == tokens.accent ? tokens.accent : tokens.border)
                               : overrides.border.value_or(control_border(rest_fill));
  return {.fill = rest_fill,
          .text = colors.text,
          .border = border,
          .hover = parts.hover,
          .pressed = tokens.pressed,
          .disabled = parts.disabled,
          .divider = system ? tokens.disabled : tokens.divider,
          .accent = tokens.accent,
          .on_accent = tokens.on_accent,
          .background = window.fill,
          .input = tokens.input,
          .primary_hover = contrast ? tokens.accent : rgb_blend(tokens.accent, button.text, 40),
          .primary_pressed = contrast ? tokens.accent : rgb_blend(tokens.accent, button.fill, 60),
          .button_fill = button.fill,
          .primary_focus = state_outline ? tokens.on_accent : tokens.text,
          .secondary = tokens.secondary,
          .state_outline = state_outline,
          .hover_override = parts.hover_override};
}

} // namespace

ControlInk control_ink(const EditorAppearance &appearance,
                       const std::optional<ContrastPalette> &contrast, const EditorRole role,
                       const std::uint32_t rest_fill) {
  return resolve_control_ink(appearance, contrast, role, rest_fill);
}

ControlInk control_ink(const EditorRole role, const std::uint32_t rest_fill) {
  return control_ink(current_editor_style_appearance(), editor_style_contrast_palette(), role,
                     rest_fill);
}

ControlInk control_ink(const EditorRole role) {
  return resolve_control_ink(current_editor_style_appearance(), editor_style_contrast_palette(),
                             role, std::nullopt);
}

PrimaryFills primary_button_fills(const EditorAppearance &appearance,
                                  const std::optional<ContrastPalette> &contrast) {
  return painted_primary_fills(default_button_ink(appearance, contrast));
}

std::uint32_t neutral_button_hover_fill(const EditorAppearance &appearance,
                                        const std::optional<ContrastPalette> &contrast) {
  return painted_neutral_hover_fill(default_button_ink(appearance, contrast));
}

std::uint32_t focus_ring_color(const ControlInk &ink, const bool primary) {
  return primary ? ink.primary_focus : ink.accent;
}

void paint_rule(EditorBounds box, const std::uint32_t color, const bool trailing) {
  const float scale = fl_graphics_driver->scale();
  const auto cover = [&](int &start, int &length) {
    if (length != 1 || device_edge(start, scale) != device_edge(start + 1, scale)) return;
    if (trailing) --start;
    length = 2;
  };
  if (scale < 1.0F) {
    cover(box.x, box.width);
    cover(box.y, box.height);
  }
  paint_fill(box, color);
}

void paint_rect(const EditorBounds &box, const std::uint32_t color) {
  if (box.width <= 0 || box.height <= 0) return;
  if (fl_graphics_driver->scale() >= 1.0F) {
    fl_rect(box.x, box.y, box.width, box.height, fl_of(color));
    return;
  }
  paint_rule({box.x, box.y, box.width, 1}, color);
  paint_rule({box.x, box.y, 1, box.height}, color);
  paint_rule({box.x, box.y + box.height - 1, box.width, 1}, color, true);
  paint_rule({box.x + box.width - 1, box.y, 1, box.height}, color, true);
}

void paint_control_box(const EditorBounds &box, const std::uint32_t fill,
                       const std::uint32_t outline) {
  paint_fill(box, fill);
  paint_control_outline(box, outline);
}

void paint_control_outline(const EditorBounds &box, const std::uint32_t outline) {
  paint_outline(box, outline, metric(Metric::outline));
}

void paint_button(const EditorBounds &box, const ControlState state, const ControlInk &ink) {
  auto fill = ink.fill;
  auto border = ink.border;
  if (state.primary) {
    const auto fills = painted_primary_fills(ink);
    fill = !state.enabled  ? ink.button_fill
           : state.pressed ? fills.pressed
           : state.hot     ? fills.hover
                           : fills.rest;
    border = ink.accent;
  } else if (state.enabled) {
    if (state.pressed)
      fill = ink.state_outline ? ink.fill : ink.pressed;
    else if (state.hot)
      fill = painted_neutral_hover_fill(ink);
  }
  if (!state.enabled)
    border = ink.divider;
  else if (ink.state_outline && (state.hot || state.pressed))
    border = ink.accent;
  paint_fill(box, fill);
  if (state.enabled && state.focused)
    paint_focus_ring(box, focus_ring_color(ink, state.primary));
  else
    paint_control_outline(box, border);
}

void paint_field(const EditorBounds &box, const ControlState state, const ControlInk &ink) {
  paint_fill(box, ink.fill);
  if (state.enabled && state.focused)
    paint_focus_ring(box, ink.accent);
  else
    paint_control_outline(box, state.enabled ? ink.border : ink.divider);
}

void paint_dropdown(const EditorBounds &box, const ControlState state, const ControlInk &ink,
                    Fl_Label value) {
  const bool hot = state.enabled && (state.hot || state.open);
  const auto fill = !state.enabled ? ink.background
                    : hot          ? painted_neutral_hover_fill(ink)
                                   : ink.fill;
  paint_fill(box, fill);
  if (state.enabled && (state.focused || state.open))
    paint_focus_ring(box, ink.accent);
  else
    paint_control_outline(box, !state.enabled             ? ink.divider
                               : hot && ink.state_outline ? ink.accent
                                                          : ink.border);

  const auto text = fl_of(state.enabled ? ink.text : ink.disabled);
  const int zone = metric(Metric::chevron_zone);
  const int inset = metric(Metric::swatch_inset);
  const int pad = metric(Metric::focus_width);
  const int width = box.width - inset - zone;
  const int height = box.height - 2 * pad;
  if (value.value && width > 0 && height > 0) {
    value.color = text;
    const auto shortcuts = fl_draw_shortcut;
    fl_draw_shortcut = 0;
    value.draw(box.x + inset, box.y + pad, width, height,
               FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
    fl_draw_shortcut = shortcuts;
  }

  const int center_x = box.x + box.width - zone / 2, center_y = box.y + box.height / 2;
  const int half = scaled(3), top = center_y - scaled(1), bottom = center_y + scaled(2);
  fl_color(text);
  fl_line_style(FL_SOLID, metric(Metric::focus_width));
  fl_line(center_x - half, top, center_x, bottom, center_x + half, top);
  fl_line_style(FL_SOLID, 0);
}

void paint_focus_ring(const EditorBounds &box, const std::uint32_t color) {
  paint_outline(box, color, metric(Metric::focus_width));
}

} // namespace layerc::editor::kit
