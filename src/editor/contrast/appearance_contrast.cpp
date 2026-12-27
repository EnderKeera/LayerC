#include "appearance_contrast.hpp"

#include "appearance_floor.hpp"

#include "layerc/platform/native_theme.hpp"
#include "layerc/platform/text.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace layerc::editor {
namespace {

using layerc::platform::EditorControlRole;

constexpr std::array contrast_pairs{ContrastPair::text_fill, ContrastPair::disabled_fill,
                                    ContrastPair::text_hover, ContrastPair::text_selection};

// The roles as the Appearance dialog lists them.
constexpr std::array<std::string_view, static_cast<std::size_t>(EditorControlRole::count)>
    role_labels{"Window",      "Toolbar", "Saved profiles", "Labels",  "Buttons",
                "Text inputs", "Lists",   "Check boxes",    "Preview", "Status"};

layerc::platform::NativeThemeColors
role_colors(const layerc::platform::EditorAppearanceSettings &settings,
            const EditorControlRole role) {
  return layerc::platform::preset_theme_colors(settings.theme, settings.accent, role,
                                               settings.overrides[static_cast<std::size_t>(role)]);
}

// The two colors a pair measures in one role's resolved colors.
std::pair<COLORREF, COLORREF> pair_colors(const layerc::platform::NativeThemeColors &colors,
                                          const ContrastPair pair) {
  switch (pair) {
  case ContrastPair::disabled_fill:
    return {colors.disabled, colors.fill};
  case ContrastPair::text_hover:
    return {colors.text, colors.hover};
  case ContrastPair::text_selection:
    return {colors.text, colors.selection};
  case ContrastPair::text_fill:
    break;
  }
  return {colors.text, colors.fill};
}

// The shared floors and wording (src/editor/common/appearance_floor) under
// this check's pair names, one to one.
ContrastPairKind pair_kind(const ContrastPair pair) noexcept {
  switch (pair) {
  case ContrastPair::disabled_fill:
    return ContrastPairKind::disabled_fill;
  case ContrastPair::text_hover:
    return ContrastPairKind::text_hover;
  case ContrastPair::text_selection:
    return ContrastPairKind::text_selection;
  case ContrastPair::text_fill:
    break;
  }
  return ContrastPairKind::text_fill;
}

// A System pair is changed only if its foreground or actual background is
// authored. A retained border or hover override does not change Text / Fill.
bool system_pair_changed(const std::uint32_t fields, const ContrastPair pair,
                         const bool accent_overridden) {
  using namespace layerc::platform;
  switch (pair) {
  case ContrastPair::disabled_fill:
    return (fields & (editor_disabled | editor_fill)) != 0;
  case ContrastPair::text_hover:
    return (fields & (editor_text | editor_hover)) != 0;
  case ContrastPair::text_selection:
    return accent_overridden || (fields & (editor_text | editor_selection)) != 0;
  case ContrastPair::text_fill:
    return (fields & (editor_text | editor_fill)) != 0;
  }
  return false;
}

// Hover contrast applies to interactive chrome only; selection contrast also
// to the lists.
bool contrast_pair_applies(const EditorControlRole role, const ContrastPair pair) noexcept {
  if (pair == ContrastPair::text_hover)
    return role == EditorControlRole::button || role == EditorControlRole::checkbox;
  if (pair == ContrastPair::text_selection)
    return role == EditorControlRole::button || role == EditorControlRole::checkbox ||
           role == EditorControlRole::list || role == EditorControlRole::sidebar;
  return true;
}

} // namespace

double contrast_minimum(const ContrastPair pair) noexcept {
  return contrast_floor(pair_kind(pair));
}

namespace {

template <class Inspect>
std::optional<ContrastFailure>
inspect_contrasts(const layerc::platform::EditorAppearanceSettings &settings,
                  const Inspect &inspect) {
  using namespace layerc::platform;
  const bool system = settings.theme == EditorTheme::system;
  const bool accent_overridden = settings.accent != 0;
  for (std::size_t index = 0; index < settings.overrides.size(); ++index) {
    const auto role = static_cast<EditorControlRole>(index);
    const auto colors = role_colors(settings, role);
    for (const auto pair : contrast_pairs) {
      if (!contrast_pair_applies(role, pair) ||
          (system &&
           !system_pair_changed(settings.overrides[index].fields, pair, accent_overridden)))
        continue;
      const auto [foreground, background] = pair_colors(colors, pair);
      const double ratio = layerc::platform::contrast_ratio(foreground, background);
      const ContrastFailure check{role, pair, ratio};
      if (inspect(check)) return check;
    }
  }

  constexpr auto role = EditorControlRole::button;
  const auto colors = role_colors(settings, role);
  const auto fields = settings.overrides[static_cast<std::size_t>(role)].fields;
  const auto check_primary = [&](const ContrastPair pair, const bool pressed,
                                 const bool hot) -> std::optional<ContrastFailure> {
    const double ratio =
        contrast_ratio(colors.on_accent, native_primary_button_fill(colors, pressed, hot));
    const ContrastFailure check{role, pair, ratio, true};
    if (inspect(check)) return check;
    return std::nullopt;
  };
  if (!system || accent_overridden)
    if (auto failure = check_primary(ContrastPair::text_fill, false, false)) return failure;
  if (!system || accent_overridden || (fields & editor_text) != 0)
    if (auto failure = check_primary(ContrastPair::text_hover, false, true)) return failure;
  if (!system || accent_overridden || (fields & editor_fill) != 0)
    return check_primary(ContrastPair::text_selection, true, false);
  return std::nullopt;
}

} // namespace

std::optional<ContrastFailure>
first_contrast_failure(const layerc::platform::EditorAppearanceSettings &settings) {
  return inspect_contrasts(settings, [](const ContrastFailure &check) {
    return check.ratio < contrast_minimum(check.pair);
  });
}

std::vector<ContrastFailure>
measured_native_role_contrasts(const layerc::platform::EditorAppearanceSettings &settings,
                               const EditorControlRole role, const std::uint32_t field) {
  using namespace layerc::platform;
  std::vector<ContrastFailure> checks;
  (void)inspect_contrasts(settings, [&](const ContrastFailure &check) {
    const auto fields = settings.overrides[static_cast<std::size_t>(check.role)].fields;
    const bool matches =
        check.primary_button
            ? (!field || (role == check.role &&
                          ((field == editor_text && check.pair == ContrastPair::text_hover) ||
                           (field == editor_fill && check.pair == ContrastPair::text_selection))))
        : !field ? check.pair == ContrastPair::text_selection && !(fields & editor_selection)
                 : role == check.role && system_pair_changed(field, check.pair, false);
    if (matches) checks.push_back(check);
    return false;
  });
  return checks;
}

std::string contrast_failure_text(const ContrastFailure &failure) {
  const auto role = static_cast<std::size_t>(failure.role);
  return contrast_refusal_text(role < role_labels.size() ? role_labels[role] : role_labels[0],
                               pair_kind(failure.pair), failure.ratio,
                               failure.primary_button
                                   ? primary_button_surface(pair_kind(failure.pair))
                                   : std::string_view{});
}

} // namespace layerc::editor
