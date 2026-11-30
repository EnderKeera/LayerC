#include "appearance_window.hpp"
#include "editor_color.hpp"
#include "kit/painters.hpp"
#include "platform/contrast.hpp"
#include "test_support.hpp"

#include <FL/Fl_Button.H>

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
  primary_button_hover_floor();
}
