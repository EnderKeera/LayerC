#include "editor_appearance.hpp"
#include "editor_color.hpp"

#include "layerc/core/json.hpp"
#include "layerc/platform/durable_file.hpp"
#include "layerc/platform/text.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

namespace layerc::editor {
namespace {
namespace json = layerc::core::json;

constexpr std::size_t max_appearance_bytes = 64 * 1024;
constexpr std::int64_t appearance_version = 1;

// The Windows neutral dark ramp (layerc::platform::neutral_theme) and the
// preset accents, named once so no UI file writes a hex colour of its own.
constexpr std::uint32_t copper_accent = 0xD88E4B;
constexpr std::uint32_t teal_accent = 0x5AB6AA;
constexpr std::uint32_t plum_accent = 0xB382E2;
constexpr std::uint32_t slate_accent = 0x8FA3B8;

constexpr EditorTokens neutral_tokens{
    .background = 0x1F1F1F,
    .panel = 0x2D2D2D,
    .input = 0x171717,
    .border = 0x6E6E6E,
    .divider = 0x333333,
    .text = 0xF3F3F3,
    .secondary = 0xB8B8B8,
    .subtext = 0xA3A3A3,
    .verbose = 0x9A9A9A,
    .disabled = 0x808080,
    .button_hover = 0x383838,
    .row_hover = 0x2A2A2A,
    .pressed = 0x262626,
    .accent = copper_accent,
    .selection = 0x2A2A2A,
    .on_accent = 0x141414,
    .yes = 0x00E676,
    .no = 0xFF5A5A,
    .warning = 0xFFD740,
    .accent_2 = accent_2_blue,
    .on_status = 0x141414,
};

constexpr std::array<std::string_view, static_cast<std::size_t>(EditorTheme::count)> theme_names{
    "copper", "teal", "plum", "system", "dark"};
constexpr std::array<std::string_view, static_cast<std::size_t>(EditorTheme::count)> theme_labels{
    "Graphite / Copper", "Graphite / Teal", "Graphite / Plum", "System (FLTK colours)",
    "Graphite / Slate"};
constexpr std::array<std::string_view, editor_role_count> role_names{
    "window", "toolbar", "sidebar",  "label",   "button",
    "edit",   "list",    "checkbox", "preview", "status"};
constexpr std::array<std::string_view, editor_role_count> role_labels{
    "Window",      "Menu bar", "Profile list", "Labels",  "Buttons",
    "Text fields", "Lists",    "Check boxes",  "Preview", "Status text"};

std::optional<std::uint32_t> color_field(const json::Value &object, const std::string_view key,
                                         std::string &error) {
  const auto *value = object.find(key);
  if (!value) return std::nullopt;
  const auto color = value->is_string() ? json::parse_color_text(value->as_string()) : std::nullopt;
  if (!color) error = std::string(key) + " must be a #RRGGBB colour";
  return color;
}

void append_color_member(std::string &out, bool &first, const std::string_view key,
                         const std::optional<std::uint32_t> &color) {
  if (!color) return;
  out += first ? "" : ",";
  first = false;
  json::append_quoted(out, key);
  out += ':';
  json::append_color_quoted(out, *color);
}
} // namespace

std::string_view theme_name(const EditorTheme theme) noexcept {
  const auto index = static_cast<std::size_t>(theme);
  return index < theme_names.size() ? theme_names[index] : std::string_view{};
}
std::string_view theme_label(const EditorTheme theme) noexcept {
  const auto index = static_cast<std::size_t>(theme);
  return index < theme_labels.size() ? theme_labels[index] : std::string_view{};
}
std::string_view role_name(const EditorRole role) noexcept {
  const auto index = static_cast<std::size_t>(role);
  return index < role_names.size() ? role_names[index] : std::string_view{};
}
std::string_view role_label(const EditorRole role) noexcept {
  const auto index = static_cast<std::size_t>(role);
  return index < role_labels.size() ? role_labels[index] : std::string_view{};
}

std::uint32_t preset_accent(const EditorTheme theme) noexcept {
  switch (theme) {
  case EditorTheme::teal:
    return teal_accent;
  case EditorTheme::plum:
    return plum_accent;
  case EditorTheme::dark:
    return slate_accent;
  default:
    return copper_accent;
  }
}

std::uint32_t fixed_ink(const EditorTokens &tokens, const FixedInk ink) noexcept {
  switch (ink) {
  case FixedInk::secondary:
    return tokens.secondary;
  case FixedInk::subtext:
    return tokens.subtext;
  case FixedInk::yes:
    return tokens.yes;
  case FixedInk::no:
    return tokens.no;
  case FixedInk::warning:
    return tokens.warning;
  case FixedInk::accent_2:
    return tokens.accent_2;
  }
  return tokens.text;
}

std::uint32_t fltk_inactive_rgb(const std::uint32_t fill, const std::uint32_t partner) noexcept {
  constexpr float weight = .33f;
  const auto channel = [&](const unsigned shift) {
    const auto a = static_cast<float>((fill >> shift) & 0xFFU);
    const auto b = static_cast<float>((partner >> shift) & 0xFFU);
    return static_cast<std::uint32_t>(a * weight + b * (1.0f - weight)) << shift;
  };
  return channel(16) | channel(8) | channel(0);
}

EditorTokens editor_tokens(const EditorAppearance &appearance) noexcept {
  const auto accent = appearance.accent.value_or(preset_accent(appearance.theme));
  auto tokens = neutral_tokens;
  tokens.accent = accent;
  // About a quarter of the accent over the window, as on Windows.
  tokens.selection = rgb_blend(neutral_tokens.background, accent, 60);
  tokens.on_accent = rgb_on_accent(accent);
  tokens.accent_2 = rgb_accent_2(accent);
  return tokens;
}

RoleStateColors role_state_colors(const EditorRole role, const EditorTokens &tokens,
                                  const RoleOverride &overrides) noexcept {
  const bool button_hover = role == EditorRole::button || role == EditorRole::toolbar ||
                            role == EditorRole::checkbox || role == EditorRole::count;
  return {overrides.hover.value_or(button_hover ? tokens.button_hover : tokens.row_hover),
          overrides.disabled.value_or(tokens.disabled), overrides.hover.has_value()};
}

DesktopTextMetrics desktop_text_metrics(const std::optional<int> pixels) noexcept {
  const int size = std::max(11, pixels.value_or(14));
  return {std::min(size, 14), std::max(1.0F, static_cast<float>(size) / 14.0F)};
}

std::optional<RoleColors> theme_role_colors(const EditorAppearance &appearance,
                                            const EditorRole role) {
  if (appearance.theme == EditorTheme::system) return std::nullopt;
  const auto tokens = editor_tokens(appearance);
  RoleColors colors{.fill = tokens.background, .text = tokens.text, .selection = tokens.selection};
  switch (role) {
  case EditorRole::sidebar:
  case EditorRole::edit:
  case EditorRole::list:
  case EditorRole::preview:
    colors.fill = tokens.input;
    break;
  case EditorRole::button:
    colors.fill = tokens.panel;
    break;
  case EditorRole::label:
  case EditorRole::status:
    colors.text = tokens.secondary;
    break;
  // FLTK draws the check mark and a light button's lamp in the selection
  // colour: the full accent, like the filled Windows check box.
  case EditorRole::checkbox:
    colors.selection = tokens.accent;
    break;
  default:
    break;
  }
  const auto &override_ = appearance.overrides[static_cast<std::size_t>(role)];
  if (override_.fill) colors.fill = *override_.fill;
  if (override_.text) colors.text = *override_.text;
  if (override_.selection) colors.selection = *override_.selection;
  return colors;
}

namespace {

// A role's colours as `appearance` paints them: the preset's, else FLTK's
// System colours (as an input field or as another control) with the
// overrides applied.
RoleColors resolved_role_colors(const EditorAppearance &appearance, const SystemRoleColors &system,
                                const EditorRole role, const bool input_field) {
  if (const auto preset = theme_role_colors(appearance, role)) return *preset;
  const auto index = static_cast<std::size_t>(role);
  RoleColors colors = (input_field ? system.field : system.control)[index];
  const auto &item = appearance.overrides[index];
  if (item.fill) colors.fill = *item.fill;
  if (item.text) colors.text = *item.text;
  if (item.selection) colors.selection = *item.selection;
  return colors;
}

// Check the existing text pairs before the new pairs for each role.
template <class Measure>
std::optional<RoleContrastFailure>
nominal_role_failure(const EditorAppearance &appearance, const SystemRoleColors &system,
                     const EditorTokens &tokens, const EditorRole role,
                     const std::optional<std::uint32_t> button_hover_fill, const Measure &inspect) {
  const bool system_theme = appearance.theme == EditorTheme::system;
  const bool system_choice = system_theme && role == EditorRole::edit;
  const auto &item = appearance.overrides[static_cast<std::size_t>(role)];
  const auto colors = resolved_role_colors(appearance, system, role, true);
  const auto choice =
      system_choice ? resolved_role_colors(appearance, system, role, false) : colors;
  const auto parts = role_state_colors(role, tokens, item);
  // Check boxes draw their selection colour as the mark, not behind text.
  const bool selection_behind_text =
      role == EditorRole::button || role == EditorRole::list || role == EditorRole::sidebar;
  const auto measure = [&](const ContrastPairKind pair, const std::uint32_t foreground,
                           const std::uint32_t background, const bool overridden,
                           const std::optional<PaintedPurpose> purpose = {}) {
    if (system_theme && !overridden) return std::optional<RoleContrastFailure>{};
    RoleContrastFailure check{role,
                              pair,
                              rgb_contrast_ratio(foreground, background),
                              purpose ? std::optional{role} : std::nullopt,
                              SurfacePart::fill,
                              false,
                              purpose};
    return inspect(check) ? std::optional{check} : std::nullopt;
  };
  const bool text_or_fill = item.text.has_value() || item.fill.has_value();
  if (auto failure = measure(ContrastPairKind::text_fill, colors.text, colors.fill, text_or_fill))
    return failure;
  if (system_choice)
    if (auto failure = measure(ContrastPairKind::text_fill, choice.text, choice.fill, text_or_fill))
      return failure;
  const bool text_or_hover = item.text.has_value() || parts.hover_override;
  if (role == EditorRole::button) {
    const auto hover = system_theme
                           ? (parts.hover_override ? std::optional{parts.hover} : std::nullopt)
                           : button_hover_fill;
    if (hover)
      if (auto failure = measure(ContrastPairKind::text_hover, colors.text, *hover, text_or_hover))
        return failure;
  }
  if (selection_behind_text)
    if (auto failure = measure(ContrastPairKind::text_selection, colors.text, colors.selection,
                               item.text.has_value() || item.selection.has_value()))
      return failure;
  const auto disabled_fill = [&](const std::uint32_t fill) {
    return measure(ContrastPairKind::disabled_fill, parts.disabled, fill,
                   item.disabled.has_value() || item.fill.has_value());
  };
  if (auto failure = disabled_fill(colors.fill)) return failure;
  if (system_choice)
    if (auto failure = disabled_fill(choice.fill)) return failure;
  const bool separate_hover = !system_theme || parts.hover_override;
  if (separate_hover && (role == EditorRole::edit || role == EditorRole::toolbar ||
                         role == EditorRole::list || role == EditorRole::sidebar))
    if (auto failure =
            measure(ContrastPairKind::text_hover, choice.text, parts.hover, text_or_hover))
      return failure;
  if (role == EditorRole::toolbar) {
    // The shortcut column keeps Secondary ink even if Menu bar Text changes.
    const auto shortcut = [&](const ContrastPairKind pair, const std::uint32_t fill,
                              const bool overridden) {
      return measure(pair, tokens.secondary, fill, overridden, PaintedPurpose::menu_shortcut);
    };
    if (auto failure = shortcut(ContrastPairKind::text_fill, colors.fill, item.fill.has_value()))
      return failure;
    if (separate_hover)
      return shortcut(ContrastPairKind::text_hover, parts.hover, parts.hover_override);
  }
  return std::nullopt;
}

template <class Measure>
std::optional<RoleContrastFailure>
inspect_role_contrasts(const EditorAppearance &appearance, const SystemRoleColors &system,
                       const std::span<const PaintedTextPair> painted,
                       const std::optional<std::uint32_t> button_hover_fill,
                       const Measure &inspect) {
  const bool system_theme = appearance.theme == EditorTheme::system;
  auto tokens = editor_tokens(appearance);
  if (system_theme) {
    tokens.disabled = system.disabled;
    tokens.secondary = tokens.subtext = system.foreground;
    tokens.yes = tokens.no = tokens.warning = tokens.accent_2 = system.foreground;
    tokens.verbose = system.verbose;
  }
  for (std::size_t index = 0; index < editor_role_count; ++index)
    if (auto failure = nominal_role_failure(
            appearance, system, tokens, static_cast<EditorRole>(index), button_hover_fill, inspect))
      return failure;
  const auto window_index = static_cast<std::size_t>(EditorRole::window);
  auto partner = system.control[window_index].fill;
  if (!system_theme) {
    const auto fill = resolved_role_colors(appearance, system, EditorRole::window, false).fill;
    // Fl::background clamps each endpoint before building the gray ramp.
    const auto channel = [&](unsigned shift) {
      return std::clamp((fill >> shift) & 0xFFU, 1U, 254U) << shift;
    };
    partner = channel(16) | channel(8) | channel(0);
  }
  for (const auto &pair : painted) {
    if (pair.fixed) {
      const auto role = pair.ground.role;
      if (system_theme && !appearance.overrides[static_cast<std::size_t>(role)].fill) continue;
      auto fill = resolved_role_colors(appearance, system, role, pair.ground.input_field).fill;
      if (pair.dimmed) fill = fltk_inactive_rgb(fill, partner);
      const double ratio = rgb_contrast_ratio(fixed_ink(tokens, *pair.fixed), fill);
      RoleContrastFailure check{role,
                                ContrastPairKind::text_fill,
                                ratio,
                                role,
                                SurfacePart::fill,
                                false,
                                pair.purpose,
                                pair.dimmed};
      if (inspect(check)) return check;
      continue;
    }
    const auto &text_item = appearance.overrides[static_cast<std::size_t>(pair.text)];
    const auto &ground_item = appearance.overrides[static_cast<std::size_t>(pair.ground.role)];
    const bool disabled = pair.ink == TextInk::disabled;
    const bool selection = !disabled && pair.ground.part == SurfacePart::selection;
    const bool overridden = (disabled ? text_item.disabled : text_item.text).has_value() ||
                            (selection ? ground_item.selection : ground_item.fill).has_value();
    if (system_theme && !overridden) continue;
    // Mono diagnostics keep the verbose ink until their role's text is set.
    const auto ink =
        disabled ? role_state_colors(pair.text, tokens, text_item).disabled
        : pair.ink == TextInk::verbose && !text_item.text
            ? tokens.verbose
            : resolved_role_colors(appearance, system, pair.text,
                                   pair.text != pair.ground.role || pair.ground.input_field)
                  .text;
    const auto ground =
        resolved_role_colors(appearance, system, pair.ground.role, pair.ground.input_field);
    const auto kind = disabled    ? ContrastPairKind::disabled_fill
                      : selection ? ContrastPairKind::text_selection
                                  : ContrastPairKind::text_fill;
    const double ratio = rgb_contrast_ratio(ink, selection ? ground.selection : ground.fill);
    RoleContrastFailure check{pair.text, kind, ratio, {}, SurfacePart::fill};
    if (pair.ground.role != pair.text) {
      check.ground = pair.ground.role;
      check.ground_part = selection ? SurfacePart::selection : SurfacePart::fill;
    }
    if (inspect(check)) return check;
  }
  return std::nullopt;
}

RoleColorPart contrast_foreground(ContrastPairKind pair) {
  return pair == ContrastPairKind::disabled_fill ? &RoleOverride::disabled : &RoleOverride::text;
}

RoleColorPart contrast_background(ContrastPairKind pair) {
  if (pair == ContrastPairKind::text_hover) return &RoleOverride::hover;
  if (pair == ContrastPairKind::text_selection) return &RoleOverride::selection;
  return &RoleOverride::fill;
}

} // namespace

std::optional<RoleContrastFailure>
first_role_contrast_failure(const EditorAppearance &appearance,
                            const std::array<RoleColors, editor_role_count> &system_roles) {
  const auto &window = system_roles[static_cast<std::size_t>(EditorRole::window)];
  const SystemRoleColors system{system_roles, system_roles,
                                system_roles[static_cast<std::size_t>(EditorRole::status)].text,
                                window.text, fltk_inactive_rgb(window.text, window.fill)};
  return first_role_contrast_failure(appearance, system, {});
}

std::optional<RoleContrastFailure>
first_role_contrast_failure(const EditorAppearance &appearance, const SystemRoleColors &system,
                            const std::span<const PaintedTextPair> painted,
                            const std::optional<std::uint32_t> button_hover_fill) {
  return inspect_role_contrasts(
      appearance, system, painted, button_hover_fill,
      [](const RoleContrastFailure &check) { return check.ratio < contrast_floor(check.pair); });
}

std::vector<RoleContrastFailure>
measured_role_contrasts(const EditorAppearance &appearance, const SystemRoleColors &system,
                        const std::span<const PaintedTextPair> painted,
                        const RoleContrastFocus target,
                        const std::optional<std::uint32_t> button_hover_fill) {
  std::vector<RoleContrastFailure> checks;
  (void)inspect_role_contrasts(
      appearance, system, painted, button_hover_fill, [&](const RoleContrastFailure &check) {
        const auto ground = check.ground.value_or(check.role);
        const auto background = contrast_background(check.pair);
        const bool matches =
            target.part
                ? (target.role == ground && target.part == background) ||
                      (!check.purpose && target.role == check.role &&
                       target.part == contrast_foreground(check.pair)) ||
                      (target.role == EditorRole::window && target.part == &RoleOverride::fill &&
                       check.dimmed && appearance.theme != EditorTheme::system)
                : appearance.theme != EditorTheme::system &&
                      background == &RoleOverride::selection &&
                      !appearance.overrides[static_cast<std::size_t>(ground)].selection;
        if (matches && std::find(checks.begin(), checks.end(), check) == checks.end())
          checks.push_back(check);
        return false;
      });
  return checks;
}

// Ordinary role pairs (primary and fixed ink have their own paths):
//   pair              foreground  background  Win32 default
//   Text / Fill       text        fill        text
//   Disabled / Fill   disabled    fill        disabled
//   Text / Hover      text        hover       hover
//   Text / Selection  text        selection   selection
RoleContrastFocus role_contrast_focus(const EditorAppearance &appearance,
                                      const RoleContrastFailure &failure) noexcept {
  const auto foreground = contrast_foreground(failure.pair);
  const auto background = contrast_background(failure.pair);
  if (failure.purpose) return {failure.ground.value_or(failure.role), background};
  const auto &item = appearance.overrides[static_cast<std::size_t>(failure.role)];
  if (item.*foreground) return {failure.role, foreground};
  if (failure.ground) {
    const auto &ground = appearance.overrides[static_cast<std::size_t>(*failure.ground)];
    const auto part = failure.ground_part == SurfacePart::selection ? &RoleOverride::selection
                                                                    : &RoleOverride::fill;
    return ground.*part ? RoleContrastFocus{*failure.ground, part}
                        : RoleContrastFocus{failure.role, foreground};
  }
  const auto fallback = background == &RoleOverride::fill ? foreground : background;
  return {failure.role, item.*background ? background : fallback};
}

std::string_view painted_purpose_label(const PaintedPurpose purpose) noexcept {
  constexpr std::array purposes{
      "empty-list title",     "empty-list hint",    "disabled-button reason", "Options hint",
      "menu shortcut",        "shortcut separator", "shortcut hint",          "diagnostics intro",
      "diagnostics label",    "diagnostics status", "empty snapshot title",   "empty snapshot hint",
      "visual trigger state", "visual trigger hint"};
  return purposes[static_cast<std::size_t>(purpose)];
}

std::string role_contrast_failure_text(const RoleContrastFailure &failure) {
  if (failure.primary_button)
    return contrast_refusal_text(role_label(failure.role), failure.pair, failure.ratio,
                                 primary_button_surface(failure.pair));
  if (failure.purpose) {
    std::string message{role_label(*failure.ground)};
    message += ": ";
    message += painted_purpose_label(*failure.purpose);
    message += " contrast is " + contrast_ratio_label(failure.ratio) + " on the ";
    message += failure.dimmed                                 ? "dimmed fill"
               : failure.pair == ContrastPairKind::text_hover ? "hover fill"
                                                              : "fill";
    return message + "; at least 4.5:1 is required.";
  }
  std::string surface;
  if (failure.ground) {
    surface = role_label(*failure.ground);
    surface += failure.ground_part == SurfacePart::selection ? " selection" : " fill";
  }
  return contrast_refusal_text(role_label(failure.role), failure.pair, failure.ratio, surface);
}

std::uint32_t control_border(const std::uint32_t fill) noexcept {
  const auto luma =
      (((fill >> 16U) & 0xFFU) * 299U + ((fill >> 8U) & 0xFFU) * 587U + (fill & 0xFFU) * 114U) /
      1000U;
  return rgb_blend(fill, luma < 128U ? 0xFFFFFFU : 0x000000U, 91);
}

std::optional<DesktopFont> parse_desktop_font(const std::string_view description) {
  std::vector<std::string> words;
  std::string word;
  for (const char c : description) {
    if (c == ' ' || c == '\t') {
      if (!word.empty()) words.push_back(std::exchange(word, {}));
    } else {
      word += c;
    }
  }
  if (!word.empty()) words.push_back(std::move(word));
  if (words.empty()) return std::nullopt;
  DesktopFont font;
  // A trailing number is the size: points, or pixels with a "px" suffix.
  std::string_view size = words.back();
  const bool pixel_size = size.ends_with("px");
  if (pixel_size) size.remove_suffix(2);
  double value{};
  const auto [end, error] = std::from_chars(size.data(), size.data() + size.size(), value);
  if (error == std::errc{} && end == size.data() + size.size() && !size.empty()) {
    words.pop_back();
    if (value > 0.0 && value <= 200.0)
      font.pixels = static_cast<int>(std::lround(pixel_size ? value : value * 96.0 / 72.0));
  }
  std::string rest;
  for (const auto &item : words) rest += (rest.empty() ? "" : " ") + item;
  // "Family A, Family B, Style": the first family; styles follow the list.
  if (const auto comma = rest.find(','); comma != std::string::npos) {
    rest.resize(comma);
  } else {
    static constexpr std::array<std::string_view, 34> styles{"normal",
                                                             "roman",
                                                             "oblique",
                                                             "italic",
                                                             "small-caps",
                                                             "thin",
                                                             "ultra-light",
                                                             "extra-light",
                                                             "light",
                                                             "semi-light",
                                                             "demi-light",
                                                             "book",
                                                             "regular",
                                                             "medium",
                                                             "semi-bold",
                                                             "demi-bold",
                                                             "bold",
                                                             "ultra-bold",
                                                             "extra-bold",
                                                             "heavy",
                                                             "black",
                                                             "ultra-black",
                                                             "extra-black",
                                                             "ultra-heavy",
                                                             "ultra-condensed",
                                                             "extra-condensed",
                                                             "condensed",
                                                             "semi-condensed",
                                                             "semi-expanded",
                                                             "expanded",
                                                             "extra-expanded",
                                                             "ultra-expanded",
                                                             "not-rotated",
                                                             "upside-down"};
    const auto is_style = [](std::string text) {
      for (auto &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      return std::ranges::find(styles, text) != styles.end();
    };
    while (words.size() > 1 && is_style(words.back())) words.pop_back();
    rest.clear();
    for (const auto &item : words) rest += (rest.empty() ? "" : " ") + item;
  }
  while (!rest.empty() && rest.back() == ' ') rest.pop_back();
  if (rest.empty()) return std::nullopt;
  font.family = std::move(rest);
  return font;
}

std::optional<std::string> xsettings_string(const std::span<const unsigned char> data,
                                            const std::string_view name) {
  // XSETTINGS: byte order, 3 pad, serial, count; then per setting a type, a
  // pad, a 16-bit name length, the name (padded to 4), a serial and a value.
  if (data.size() < 12 || data[0] > 1) return std::nullopt;
  const bool msb_first = data[0] == 1;
  const auto read = [&](const std::size_t at, const std::size_t bytes) {
    std::uint32_t value{};
    for (std::size_t index = 0; index < bytes; ++index) {
      const std::uint32_t byte = data[at + (msb_first ? index : bytes - 1 - index)];
      value = (value << 8U) | byte;
    }
    return value;
  };
  const auto padded = [](const std::size_t length) { return (length + 3U) & ~std::size_t{3}; };
  const auto count = read(8, 4);
  std::size_t at = 12;
  for (std::uint32_t index = 0; index < count; ++index) {
    if (data.size() - at < 4) return std::nullopt;
    const auto type = data[at];
    const std::size_t name_length = read(at + 2, 2);
    at += 4;
    if (data.size() - at < padded(name_length) + 4) return std::nullopt;
    const std::string_view setting(reinterpret_cast<const char *>(data.data() + at), name_length);
    at += padded(name_length) + 4;
    if (type == 0) { // integer
      if (data.size() - at < 4) return std::nullopt;
      at += 4;
    } else if (type == 1) { // string
      if (data.size() - at < 4) return std::nullopt;
      const std::size_t length = read(at, 4);
      at += 4;
      if (data.size() - at < padded(length)) return std::nullopt;
      if (setting == name)
        return std::string(reinterpret_cast<const char *>(data.data() + at), length);
      at += padded(length);
    } else if (type == 2) { // colour
      if (data.size() - at < 8) return std::nullopt;
      at += 8;
    } else {
      return std::nullopt;
    }
  }
  return std::nullopt;
}

std::string appearance_json(const EditorAppearance &appearance) {
  std::string out = "{\"appearanceVersion\":";
  json::append_unsigned(out, static_cast<std::uint64_t>(appearance_version));
  out += ",\"theme\":";
  json::append_quoted(out, theme_name(appearance.theme));
  if (appearance.accent) {
    out += ",\"accent\":";
    json::append_color_quoted(out, *appearance.accent);
  }
  // Only changed roles are written; with none, "overrides" is omitted.
  bool first_role = true;
  for (std::size_t index = 0; index < editor_role_count; ++index) {
    const auto &item = appearance.overrides[index];
    if (item == RoleOverride{}) continue;
    out += first_role ? ",\"overrides\":{" : ",";
    first_role = false;
    json::append_quoted(out, role_names[index]);
    out += ":{";
    bool first = true;
    append_color_member(out, first, "fill", item.fill);
    append_color_member(out, first, "text", item.text);
    append_color_member(out, first, "border", item.border);
    append_color_member(out, first, "hover", item.hover);
    append_color_member(out, first, "selection", item.selection);
    append_color_member(out, first, "disabled", item.disabled);
    out += '}';
  }
  if (!first_role) out += '}';
  out += "}\n";
  return out;
}

std::variant<EditorAppearance, std::string> parse_appearance(const std::string_view text) {
  if (text.size() > max_appearance_bytes) return std::string("the appearance file is too large");
  const auto parsed = json::parse(text);
  if (const auto *failure = std::get_if<json::ParseError>(&parsed))
    return "invalid JSON at byte " + std::to_string(failure->offset) + ": " + failure->message;
  const auto &root = std::get<json::Value>(parsed);
  if (!root.is_object()) return std::string("the appearance file is not a JSON object");
  for (const auto &[key, value] : root.as_object()) {
    (void)value;
    if (key != "appearanceVersion" && key != "theme" && key != "accent" && key != "overrides")
      return "unknown appearance field \"" + key + "\"";
  }
  const auto *version = root.find("appearanceVersion");
  if (!version || !version->is_integer() || version->as_integer() != appearance_version)
    return std::string("unsupported appearanceVersion");
  EditorAppearance appearance;
  const auto *theme = root.find("theme");
  const auto found = theme && theme->is_string()
                         ? std::ranges::find(theme_names, theme->as_string())
                         : theme_names.end();
  if (found == theme_names.end()) return std::string("unknown theme");
  appearance.theme = static_cast<EditorTheme>(found - theme_names.begin());
  std::string error;
  if (const auto accent = color_field(root, "accent", error)) appearance.accent = *accent;
  if (!error.empty()) return error;
  if (const auto *overrides = root.find("overrides")) {
    if (!overrides->is_object()) return std::string("overrides must be an object");
    for (const auto &[key, value] : overrides->as_object()) {
      const auto role = std::ranges::find(role_names, key);
      if (role == role_names.end()) return "unknown override role \"" + key + "\"";
      if (!value.is_object()) return "override " + key + " must be an object";
      auto &item = appearance.overrides[static_cast<std::size_t>(role - role_names.begin())];
      item.fill = color_field(value, "fill", error);
      item.text = color_field(value, "text", error);
      item.border = color_field(value, "border", error);
      item.hover = color_field(value, "hover", error);
      item.selection = color_field(value, "selection", error);
      item.disabled = color_field(value, "disabled", error);
      if (!error.empty()) return key + ": " + error;
    }
  }
  return appearance;
}

AppearanceLoad load_editor_appearance(const std::filesystem::path &path) {
  if (path.empty()) return {{}, "No configuration directory: HOME is not an absolute path."};
  std::error_code code;
  if (!std::filesystem::exists(path, code) && !code) return {};
  const auto text = layerc::platform::read_durable_text(path, max_appearance_bytes);
  if (!text) return {{}, "The editor appearance file could not be read; defaults are in use."};
  auto parsed = parse_appearance(*text);
  if (const auto *error = std::get_if<std::string>(&parsed))
    return {{}, "The editor appearance file is invalid (" + *error + "); defaults are in use."};
  return {std::get<EditorAppearance>(std::move(parsed)), {}};
}

std::optional<std::string> save_editor_appearance(const std::filesystem::path &path,
                                                  const EditorAppearance &appearance) {
  if (path.empty()) return std::string("No configuration directory: HOME is not an absolute path.");
  std::error_code code;
  std::filesystem::create_directories(path.parent_path(), code);
  if (code || !layerc::platform::flush_directory_hierarchy(path.parent_path()))
    return "Appearance not saved: cannot prepare " + platform::path_for_display(path.parent_path());
  const auto text = appearance_json(appearance);
  const auto bytes = std::as_bytes(std::span(text.data(), text.size()));
  if (layerc::platform::write_durable_file(path, bytes) ==
      layerc::platform::DurablePublishOutcome::failed)
    return "Appearance not saved: writing " + platform::path_for_display(path) + " failed.";
  return std::nullopt;
}

} // namespace layerc::editor
