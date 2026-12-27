// The exact boundaries of the main window's shared layout rules.
#include "editor_layout_rules.hpp"
#include "test_support.hpp"

namespace {

using layerc::test::expect;

// In a compact 287 px slot, Capture key stays beside a 95 px binding;
// adding the advanced HID button wraps both below it.
void binding_row_wraps_at_its_floor() {
  using layerc::editor::binding_field_floor;
  using layerc::editor::capture_buttons_wrap;
  constexpr int label = 84;
  constexpr int gap = 8;
  constexpr int capture = 100;
  constexpr int advanced = capture + 60 + gap;
  expect(!capture_buttons_wrap(287, label, capture, gap, binding_field_floor),
         "a compact timing column keeps Capture key on the binding row");
  expect(capture_buttons_wrap(287, label, advanced, gap, binding_field_floor),
         "Capture key and HID wrap where they would overlap the binding");
  expect(!capture_buttons_wrap(label + capture + gap + binding_field_floor,
                               label, capture, gap, binding_field_floor) &&
             capture_buttons_wrap(label + capture + gap + binding_field_floor -
                                      1,
                                  label, capture, gap, binding_field_floor),
         "the row wraps exactly when the binding would drop below its floor");
  for (const int dpi : {96, 144, 192}) {
    const auto scaled = [dpi](const int value) { return value * dpi / 96; };
    expect(!capture_buttons_wrap(scaled(287), scaled(label), scaled(capture),
                                 scaled(gap), scaled(binding_field_floor)),
           "the binding row decision is independent of DPI scaling");
  }
}

void settings_slots_and_cooldown_list() {
  using layerc::editor::main_groups_top;
  using layerc::editor::main_layout_wide;
  using layerc::editor::main_opening_slot_width;
  using layerc::editor::main_slot_width;
  using layerc::editor::main_three_slot_width;

  // Three equal slots from the detail column to the right margin.
  constexpr int margin = 12;
  constexpr int gap = 16;
  constexpr int detail_left = margin + 240 + gap;
  constexpr int preview_from = 1100;
  constexpr int slot_min = 260;
  constexpr int sidebar_max = 280;
  constexpr int opening = main_three_slot_width(margin, sidebar_max, gap, main_opening_slot_width);
  constexpr int left = margin + sidebar_max + gap;
  static_assert(main_slot_width(opening, margin, left, gap) == main_opening_slot_width);
  static_assert(opening <= 1536 && main_opening_slot_width > slot_min &&
                    main_slot_width(main_three_slot_width(margin, sidebar_max, gap, slot_min),
                                    margin, left, gap) == slot_min,
                "the opening grid fits a 125% 1080p desktop without raising the resize floor");
  constexpr int slot = main_slot_width(1280, margin, detail_left, gap);
  static_assert(slot == 322 &&
                    detail_left + slot * 3 + gap * 2 <= 1280 - margin &&
                    detail_left + slot * 3 + gap * 2 > 1280 - margin - 3,
                "the three settings slots fill the detail column to the "
                "margin");
  expect(main_layout_wide(1280, slot, preview_from, slot_min),
         "a 1280 px window shows three slots and the preview corner");
  expect(!main_layout_wide(preview_from - 1, slot_min, preview_from,
                           slot_min) &&
             main_layout_wide(preview_from, slot_min, preview_from,
                              slot_min) &&
             !main_layout_wide(preview_from, slot_min - 1, preview_from,
                               slot_min),
         "a narrow window or a slot below its minimum stacks the slots");
  for (const int dpi : {96, 144, 192}) {
    const auto scaled = [dpi](const int value) { return value * dpi / 96; };
    expect(main_layout_wide(
               scaled(1280),
               main_slot_width(scaled(1280), scaled(margin),
                               scaled(detail_left), scaled(gap)),
               scaled(preview_from), scaled(slot_min)),
           "the three-slot decision is independent of DPI scaling");
  }
  // The settings row is anchored to the bottom; the list takes the rest
  // with no cap and only pushes the row down at its minimum.
  expect(main_groups_top(200, 84, gap, 700, 250) == 450 &&
             main_groups_top(200, 84, gap, 1400, 250) == 1150,
         "the cooldown list grows with the window instead of stopping at a "
         "cap");
  expect(main_groups_top(200, 84, gap, 500, 250) == 300,
         "the settings row moves down once the list is at its minimum");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(binding_row_wraps_at_its_floor),
                 LAYERC_TEST_CASE(settings_slots_and_cooldown_list))
