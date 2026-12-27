#include "appearance_window.hpp"
#include "editor_color.hpp"
#include "editor_style.hpp"
#include "kit/painters.hpp"
#include "platform/contrast.hpp"
#include "test_support.hpp"

#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>

#include <algorithm>

namespace {

namespace editor = layerc::editor;
namespace kit = editor::kit;
using editor::ContrastPairKind;
using editor::EditorRole;
using layerc::test::expect;

void neutral_button_hover_floor() {
  constexpr auto buttons = static_cast<std::size_t>(EditorRole::button);
  const auto minimum = editor::contrast_floor(ContrastPairKind::text_hover);
  editor::EditorAppearance copper;
  auto &override = copper.overrides[buttons];
  // #9D9D9D on Copper's #2D2D2D panel is 5.08:1; on #383838 hover, 4.32:1.
  // Keep selection on #1F1F1F (6.08:1) so only hover fails.
  override.text = 0x9D9D9DU;
  override.selection = editor::editor_tokens(copper).background;
  const auto colors = *editor::theme_role_colors(copper, EditorRole::button);
  const auto hover = kit::neutral_button_hover_fill(copper, std::nullopt);
  const auto hover_ratio = editor::rgb_contrast_ratio(colors.text, hover);
  expect(editor::rgb_contrast_ratio(colors.text, colors.fill) >= minimum &&
             editor::rgb_contrast_ratio(colors.text, colors.selection) >= minimum &&
             hover_ratio < minimum,
         "the Copper Buttons text clears idle and selection but not hover");

  editor::SystemRoleColors system;
  system.field[buttons] = system.control[buttons] = colors;
  expect(!editor::first_role_contrast_failure(copper, system, {}),
         "without the painted hover fill the Copper override clears the floors");
  const auto failure = editor::first_role_contrast_failure(copper, system, {}, hover);
  expect(failure && failure->role == EditorRole::button &&
             failure->pair == ContrastPairKind::text_hover && failure->ratio == hover_ratio &&
             !failure->ground && !failure->primary_button &&
             editor::role_contrast_failure_text(*failure) ==
                 "Buttons: Text / Hover contrast is 4.3:1; at least 4.5:1 is required.",
         "the painted hover fill refuses with the shared Buttons wording");

  auto system_appearance = copper;
  system_appearance.theme = editor::EditorTheme::system;
  expect(!editor::first_role_contrast_failure(system_appearance, system, {}),
         "System keeps the idle fill on hover so it has no separate hover refusal");
  system.field[buttons].fill = colors.text;
  const auto system_failure = editor::first_role_contrast_failure(system_appearance, system, {});
  expect(system_failure && system_failure->pair == ContrastPairKind::text_fill,
         "System still checks the overridden text against its rest fill");

  override.text = 0xB0B0B0U;
  expect(!editor::first_role_contrast_failure(copper, system, {}, hover),
         "a Buttons text override that reads on both fills is accepted");
}

void role_parts_floors() {
  constexpr auto buttons = static_cast<std::size_t>(EditorRole::button);
  constexpr auto edit = static_cast<std::size_t>(EditorRole::edit);
  constexpr auto preview = static_cast<std::size_t>(EditorRole::preview);
  constexpr auto checkbox = static_cast<std::size_t>(EditorRole::checkbox);
  editor::SystemRoleColors system;
  system.field.fill({0xFFFFFF, 0x000000, 0xFFFFFF});
  system.control.fill({0xC0C0C0, 0x000000, 0xFFFFFF});
  system.disabled = 0xFFFFFF;
  const auto fails = [&](const editor::EditorAppearance &appearance, const EditorRole role,
                         const ContrastPairKind pair) {
    const auto failure = editor::first_role_contrast_failure(
        appearance, system, {}, kit::neutral_button_hover_fill(appearance, std::nullopt));
    return failure && failure->role == role && failure->pair == pair && !failure->ground &&
           failure->ratio < editor::contrast_floor(pair);
  };

  for (const auto theme : {editor::EditorTheme::copper, editor::EditorTheme::teal,
                           editor::EditorTheme::plum, editor::EditorTheme::dark}) {
    editor::EditorAppearance preset;
    preset.theme = theme;
    expect(!editor::first_role_contrast_failure(
               preset, system, {}, kit::neutral_button_hover_fill(preset, std::nullopt)),
           "an untouched preset passes the nominal role parts floors");
    auto &parts = preset.overrides[preview];
    parts.border = editor::theme_role_colors(preset, EditorRole::preview)->fill;
    expect(!editor::first_role_contrast_failure(preset, system, {}),
           "a low-contrast Border remains advisory");
    parts.disabled = parts.border;
    expect(fails(preset, EditorRole::preview, ContrastPairKind::disabled_fill),
           "preset Preview Disabled / Fill refuses the low-contrast override");
  }

  editor::EditorAppearance appearance;
  appearance.overrides[edit].hover = editor::theme_role_colors(appearance, EditorRole::edit)->text;
  expect(fails(appearance, EditorRole::edit, ContrastPairKind::text_hover),
         "preset Text fields Text / Hover refuses the drop-down hover override");
  appearance.overrides[edit].hover.reset();
  appearance.overrides[checkbox].hover =
      editor::theme_role_colors(appearance, EditorRole::checkbox)->text;
  expect(!editor::first_role_contrast_failure(appearance, system, {}),
         "FLTK never measures checkbox text against its hover fill");

  appearance = {};
  appearance.theme = editor::EditorTheme::system;
  expect(!editor::first_role_contrast_failure(appearance, system, {}),
         "untouched System skips Disabled / Fill even if the desktop pair has low contrast");
  auto &parts = appearance.overrides[preview];
  parts.disabled = 0xF0F0F0;
  expect(fails(appearance, EditorRole::preview, ContrastPairKind::disabled_fill),
         "System Preview Disabled / Fill refuses when Disabled is overridden");
  parts.disabled.reset();
  parts.fill = 0xE8E8E8;
  expect(fails(appearance, EditorRole::preview, ContrastPairKind::disabled_fill),
         "System Preview Disabled / Fill uses desktop disabled ink when only Fill changes");
  parts.fill.reset();
  appearance.overrides[edit].text = 0x101010;
  expect(!editor::first_role_contrast_failure(appearance, system, {}),
         "System Text fields has no separate Text / Hover without a painted override");
  appearance.overrides[edit].hover = 0x101010;
  expect(fails(appearance, EditorRole::edit, ContrastPairKind::text_hover),
         "System Text fields Text / Hover refuses the painted drop-down override");
  appearance.overrides[edit] = {};
  appearance.overrides[buttons].hover = 0x000000;
  expect(fails(appearance, EditorRole::button, ContrastPairKind::text_hover),
         "System Buttons Text / Hover refuses the painted button override");
}

void painted_disabled_floor() {
  using editor::SurfacePart;
  using editor::TextInk;
  constexpr auto buttons = static_cast<std::size_t>(EditorRole::button);
  constexpr auto labels = static_cast<std::size_t>(EditorRole::label);
  constexpr auto edit = static_cast<std::size_t>(EditorRole::edit);
  constexpr auto window = static_cast<std::size_t>(EditorRole::window);
  constexpr auto disabled = ContrastPairKind::disabled_fill;

  Fl_Double_Window root(180, 150);
  Fl_Button button(10, 10, 100, kit::metric(kit::Metric::control_height), "Button");
  Fl_Box label(10, 50, 100, kit::metric(kit::Metric::control_height), "Label");
  editor::EditorChoice choice(10, 90, 100, kit::metric(kit::Metric::combo_height));
  choice.add("Value");
  choice.value(0);
  root.end();
  const auto pairs = editor::painted_text_pairs(root, nullptr, nullptr, true);

  editor::SystemRoleColors system;
  system.field.fill({0x171717, 0xFFFFFF, 0x444444});
  system.control = system.field;
  system.control[window].fill = 0x1F1F1F;
  system.disabled = 0x686868;
  const auto failure = [&](const editor::EditorAppearance &appearance) {
    return editor::first_role_contrast_failure(appearance, system, pairs);
  };
  const auto mixed = [&](const editor::EditorAppearance &appearance, EditorRole role,
                         std::uint32_t ink) {
    const auto result = failure(appearance);
    const auto ratio = editor::rgb_contrast_ratio(ink, 0x1F1F1F);
    return result && result->role == role && result->pair == disabled && result->ratio == ratio &&
           result->ground == EditorRole::window && result->ground_part == SurfacePart::fill &&
           editor::role_contrast_failure_text(*result) ==
               std::string(editor::role_label(role)) + ": Disabled / Fill contrast is " +
                   editor::contrast_ratio_label(ratio) +
                   " on the Window fill; at least 3:1 is required.";
  };

  editor::EditorAppearance appearance;
  for (const auto theme : {editor::EditorTheme::copper, editor::EditorTheme::teal,
                           editor::EditorTheme::plum, editor::EditorTheme::dark})
    expect(!failure(editor::EditorAppearance{.theme = theme, .accent = {}}),
           "untouched presets pass with their collected disabled pairs");

  appearance.overrides[buttons].disabled = 0x5B5B5B;
  const auto button_failure = failure(appearance);
  expect(button_failure && button_failure->role == EditorRole::button &&
             button_failure->pair == disabled && !button_failure->ground &&
             button_failure->ratio >= 2.0 && button_failure->ratio < 2.05 &&
             editor::role_contrast_failure_text(*button_failure) ==
                 "Buttons: Disabled / Fill contrast is 2.0:1; at least 3:1 is required.",
         "the nominal Buttons Disabled / Fill refusal precedes painted pairs");
  appearance.overrides[buttons] = {};

  appearance.overrides[labels].fill = 0x171717;
  appearance.overrides[labels].disabled = 0x686868;
  expect(!editor::first_role_contrast_failure(appearance, system, {}) &&
             mixed(appearance, EditorRole::label, 0x686868),
         "collected disabled Labels / Window refuses after all nominal pairs pass");
  appearance.overrides[labels].disabled = 0x6D6D6D;
  const double passing_ratio = editor::rgb_contrast_ratio(0x6D6D6D, 0x1F1F1F);
  expect(passing_ratio > 3.15 && passing_ratio < 3.25 && !failure(appearance),
         "a painted 3.2:1 Disabled / Fill pair passes");
  appearance.overrides[labels] = {};

  appearance.overrides[edit].disabled = 0x686868;
  expect(!editor::first_role_contrast_failure(appearance, system, {}) &&
             mixed(appearance, EditorRole::edit, 0x686868),
         "collected disabled drop-down uses its Window fill instead of the Edit fill");

  appearance = {};
  appearance.theme = editor::EditorTheme::system;
  expect(!failure(appearance), "untouched System skips low painted disabled pairs");
  appearance.overrides[labels].text = 0xE0E0E0;
  appearance.overrides[window].selection = 0xA0A0A0;
  expect(!failure(appearance), "System Text and Selection overrides alone do not check disabled");
  appearance.overrides[labels].disabled = 0x686868;
  expect(mixed(appearance, EditorRole::label, 0x686868),
         "System checks a painted pair when Labels Disabled is overridden");
  appearance.overrides[labels] = {};
  appearance.overrides[edit].disabled = 0x686868;
  expect(mixed(appearance, EditorRole::edit, 0x686868),
         "System checks a painted pair when Text fields Disabled is overridden");
  appearance.overrides[edit] = {};
  appearance.overrides[buttons].disabled = 0x5A5A5A;
  const auto system_button = failure(appearance);
  expect(system_button && system_button->role == EditorRole::button &&
             system_button->pair == disabled,
         "System checks the Buttons nominal pair when its Disabled is overridden");
  appearance.overrides[buttons] = {};
  appearance.overrides[window].fill = 0x1F1F1F;
  appearance.overrides[window].disabled = 0xFFFFFF;
  expect(mixed(appearance, EditorRole::label, system.disabled),
         "System Window Fill override checks the painted pair with unoverridden Labels Disabled");

  expect(std::find(pairs.begin(), pairs.end(),
                   editor::PaintedTextPair{
                       EditorRole::edit, TextInk::disabled, {EditorRole::window}}) != pairs.end(),
         "the collected drop-down contributes the Window disabled ground");
}

void primary_button_hover_floor() {
  // White ink on #737373 at rest is 4.74:1, on #878787 hover is 3.59:1,
  // and on #636363 pressed is 6.01:1.
  editor::EditorAppearance copper;
  copper.accent = 0x737373U;
  const auto fills = kit::primary_button_fills(copper, std::nullopt);
  const auto ink = editor::editor_tokens(copper).on_accent;
  Fl_Button button(0, 0, 0, 0);
  button.labelcolor(kit::fl_of(ink));
  button.color(kit::fl_of(fills.rest));
  button.selection_color(kit::fl_of(fills.pressed));
  const auto hover_ratio = editor::rgb_contrast_ratio(ink, fills.hover);
  expect(editor::rgb_contrast_ratio(ink, fills.rest) >=
                 editor::contrast_floor(ContrastPairKind::text_fill) &&
             hover_ratio < editor::contrast_floor(ContrastPairKind::text_hover) &&
             editor::rgb_contrast_ratio(ink, fills.pressed) >=
                 editor::contrast_floor(ContrastPairKind::text_selection) &&
             editor::rgb_contrast_ratio(
                 kit::rgb_of(fl_contrast(button.labelcolor(), button.selection_color())),
                 fills.pressed) >= editor::contrast_floor(ContrastPairKind::text_selection),
         "primary rest and both pressed inks clear the floors, but primary hover does not");

  const auto failure = editor::primary_contrast_failure(button, copper);
  expect(failure && failure->role == EditorRole::button && failure->primary_button &&
             failure->pair == ContrastPairKind::text_hover && failure->ratio == hover_ratio &&
             editor::role_contrast_failure_text(*failure) ==
                 "Buttons: Text / Hover contrast is 3.5:1 on the primary button hover fill; "
                 "at least 4.5:1 is required.",
         "primary hover refuses with the shared primary hover wording");
}

} // namespace

void fltk_kit_appearance_floor_contracts() {
  neutral_button_hover_floor();
  role_parts_floors();
  painted_disabled_floor();
  primary_button_hover_floor();
}
