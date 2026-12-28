// The input display's core rules: what can light a row, what ends it, and which
// surfaces never learn about it.
#include "layerc/core/automation.hpp"
#include "layerc/core/companion.hpp"
#include "layerc/core/companion_snapshot.hpp"
#include "layerc/core/input_display.hpp"
#include "layerc/core/panel_presentation.hpp"
#include "layerc/core/profile.hpp"

#include "storable_profile.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace layerc::core;
using layerc::test::expect;
using namespace std::chrono_literals;

constexpr InputToken key_e{InputDevice::keyboard, 0x12, 0};
constexpr InputToken key_f{InputDevice::keyboard, 0x21, 0};
constexpr InputToken left_ctrl{InputDevice::keyboard, 0x1D, 0};
constexpr InputToken wheel_up{InputDevice::mouse, 6, 0};
const TimePoint start = TimePoint{} + 1h;

// One cooldown for each chord, and one panel with an input row for each.
GameProfile shown_profile(const std::vector<InputChord> &chords) {
  GameProfile profile;
  profile.id = "shown";
  profile.name = "Shown";
  profile.game.executable_name = "game.exe";
  Panel panel;
  panel.id = "main";
  panel.name = "Main";
  panel.style = PanelStyle::bar;
  panel.bar.hide_when_ready = true;
  panel.items.emplace();
  for (std::size_t index = 0; index < chords.size(); ++index) {
    const auto id = "c" + std::to_string(index);
    profile.cooldowns.push_back({.id = id, .name = "Skill " + id, .duration = 5s});
    profile.bindings.push_back({.cooldown_id = id, .chord = chords[index]});
    panel.items->push_back({.id = "row" + std::to_string(index), .content = InputItem{id}});
  }
  profile.panels.push_back(std::move(panel));
  return profile;
}

PanelPresentation shown(const GameProfile &profile, const HeldBindings *held,
                        PanelPresentationOverrides options = {}) {
  const auto rows = input_rows(profile);
  options.input_rows = rows;
  options.held = held;
  return present_panel(session_kind(profile), profile.panels.front(), profile.cooldowns, {},
                       options, start);
}

bool press(HeldBindings &held, const InputToken token, const TimePoint at = start) {
  return held.feed({token, true}, at);
}
bool release(HeldBindings &held, const InputToken token, const TimePoint at = start) {
  return held.feed({token, false}, at);
}
// A session that has seen every key up, as after a first tap.
HeldBindings ready(const GameProfile &profile) {
  HeldBindings held(profile);
  for (const auto &token : held.waiting()) held.observed_up(token);
  return held;
}

void unbound_input_changes_nothing() {
  const std::vector<InputToken> bound{key_e,
                                      {InputDevice::mouse, 4, 0},
                                      {InputDevice::controller, 13, 0},
                                      {InputDevice::generic_hid, 1, 0}};
  for (const auto &token : bound) {
    auto profile = shown_profile({InputChord{{token}}});
    // Bound, but to a cooldown that no row shows.
    profile.cooldowns.push_back({.id = "hidden", .name = "Hidden", .duration = 5s});
    profile.bindings.push_back({.cooldown_id = "hidden", .chord = InputChord{{key_f}}});
    auto held = ready(profile);
    const auto before = shown(profile, &held);
    std::vector<InputToken> others{key_f};
    for (const auto device : {InputDevice::keyboard, InputDevice::mouse, InputDevice::controller,
                              InputDevice::generic_hid})
      for (std::uint16_t code = 0; code < 0x60; ++code)
        for (const std::uint8_t slot : {std::uint8_t{0}, std::uint8_t{1}})
          others.push_back({device, code, slot});
    bool silent = true;
    for (const auto &other : others) {
      if (other == token) continue;
      silent = silent && !press(held, other) && shown(profile, &held).items == before.items &&
               !held.next_deadline() && !release(held, other);
    }
    const auto after = shown(profile, &held);
    expect(silent && after.items == before.items && after.visible == before.visible &&
               after.next_wakeup == before.next_wakeup,
           "no unbound input of any kind changes a row, a deadline or a redraw");
    expect(press(held, token) && shown(profile, &held).items.front().active,
           "the bound input itself lights the row");
  }
}

void chords_light_as_a_whole() {
  const auto profile = shown_profile({InputChord{{left_ctrl, key_f}}});
  auto held = ready(profile);
  expect(!press(held, left_ctrl) && !held.lit("c0"), "half a chord stays dark");
  expect(press(held, key_f) && held.lit("c0"), "the whole chord lights the row");
  expect(!press(held, key_f), "key repeat is not a change");
  expect(release(held, left_ctrl, start + 1s) && !held.lit("c0"),
         "releasing one key of the chord ends it");
  expect(!release(held, key_f, start + 1s), "the other release changes nothing more");

  auto shared = shown_profile({InputChord{{key_e}}});
  shared.bindings.push_back({.cooldown_id = "c0", .chord = InputChord{{key_f}}});
  auto either = ready(shared);
  expect(press(either, key_e) && !press(either, key_f) &&
             !release(either, key_e, start + 1s) && either.lit("c0") &&
             release(either, key_f, start + 1s),
         "several bindings share one lit row that does not tell them apart");
  expect(shown(shared, &either).items.front().label == "E or F", "the label names every binding");
}

void short_taps_stay_visible() {
  const auto profile = shown_profile({InputChord{{key_e}}, InputChord{{wheel_up}}});
  auto held = ready(profile);
  expect(press(held, key_e) && !held.next_deadline(), "a held key needs no deadline");
  expect(!release(held, key_e, start + 10ms) && held.lit("c0") &&
             held.next_deadline() == start + min_input_lit_time,
         "a short tap stays lit until 80 ms after its press");
  expect(!press(held, key_e, start + 50ms) && !release(held, key_e, start + 60ms) &&
             held.next_deadline() == start + 50ms + min_input_lit_time,
         "a second tap restarts the one deadline and is no redraw");
  expect(!held.expire(start + 129ms) && held.expire(start + 130ms) && !held.lit("c0") &&
             !held.next_deadline(),
         "the row goes dark at the deadline and leaves nothing armed");
  HeldBindings fresh(profile);
  expect(press(fresh, wheel_up) && !release(fresh, wheel_up) && fresh.lit("c1") &&
             fresh.expire(start + 80ms),
         "a wheel step lights at once, because it is never already down");
}

void a_press_counts_only_after_a_release() {
  const auto profile = shown_profile({InputChord{{key_e}}});
  HeldBindings held(profile);
  expect(!press(held, key_e) && !held.lit("c0") && !press(held, key_e),
         "a new session does not light for a key that may already be down");
  expect(!release(held, key_e) && press(held, key_e), "it lights once the release was seen");
  expect(held.clear() && !held.lit("c0") && !held.next_deadline(),
         "clearing ends the row at once, minimum time or not");
  expect(!press(held, key_e, start + 1ms) && !held.lit("c0"),
         "repeats of the still-held key stay dark after a clear");
  expect(held.waiting() == std::vector{key_e} && !held.clear(), "every token waits after a clear");
  held.observed_up(key_e);
  expect(!held.lit("c0") && held.waiting().empty() && press(held, key_e),
         "a key known to be up lights on its next press, not before");
  held.observed_up(key_e);
  expect(held.lit("c0") && release(held, key_e, start + 1s),
         "an observation does not end a press that was seen");
}

void global_profiles_have_no_held_state() {
  auto profile = shown_profile({InputChord{{key_e}}});
  auto window_held = ready(profile);
  expect(press(window_held, key_e), "the window profile lights");
  profile.game = {};
  profile.game.global = true;
  HeldBindings held(profile);
  expect(!held.tracking() && held.waiting().empty() && !release(held, key_e) &&
             !press(held, key_e) && !held.lit("c0"),
         "a global session tracks nothing");
  // Even with a lit state from elsewhere the presenter refuses.
  const auto refused = shown(profile, &window_held);
  expect(refused.items.front().unavailable && !refused.items.front().active &&
             refused.items.front().unavailable_reason == ItemUnavailableReason::global_session,
         "the presenter refuses a global session on its own");
  expect(shown_input_count(profile) == 0 && import_notices(profile, nullptr).empty(),
         "a global profile shows no keys, so its import needs no notice");
}

void rows_without_a_key_are_unavailable() {
  auto profile = shown_profile({InputChord{{key_e}}});
  auto held = ready(profile);
  (void)press(held, key_e);
  const auto reason = [&](const GameProfile &candidate) {
    const auto row = shown(candidate, &held).items.front();
    return row.unavailable && !row.active ? row.unavailable_reason : ItemUnavailableReason::none;
  };
  auto unbound = profile;
  unbound.bindings.front().cooldown_id = "other";
  expect(reason(unbound) == ItemUnavailableReason::unbound, "a cooldown without a key says so");
  auto missing = profile;
  missing.cooldowns.front().id = "renamed";
  expect(reason(missing) == ItemUnavailableReason::missing_source,
         "a missing cooldown is an unavailable row");
  const auto bare = present_panel(SessionKind::window, profile.panels.front(), profile.cooldowns,
                                  {}, {}, start);
  expect(bare.items.front().unavailable, "a caller that resolves no rows gets none");
  expect(!shown(profile, nullptr).items.front().active &&
             !shown(profile, nullptr).items.front().unavailable,
         "without held state a row is dark, not missing");

  std::vector<InputChord> many;
  for (std::uint16_t code = 1; code <= 20; ++code)
    many.push_back(InputChord{{{InputDevice::keyboard, code, 0}}});
  const auto crowded = shown_profile(many);
  auto crowded_held = ready(crowded);
  const auto rows = shown(crowded, &crowded_held);
  expect(std::ranges::count(rows.items, ItemUnavailableReason::over_limit,
                            &ItemPresentation::unavailable_reason) == 4 &&
             !rows.items[15].unavailable && rows.items[16].unavailable,
         "the seventeenth row and later ones are unavailable");
  expect(!press(crowded_held, {InputDevice::keyboard, 17, 0}) &&
             press(crowded_held, {InputDevice::keyboard, 16, 0}) &&
             shown_input_count(crowded) == max_input_rows_per_profile,
         "keys past the limit are not tracked either");
}

void visibility_and_wakeups_never_tell() {
  const auto profile = shown_profile({InputChord{{key_e}}});
  auto held = ready(profile);
  const auto dark = shown(profile, &held);
  (void)press(held, key_e);
  const auto lit = shown(profile, &held);
  (void)release(held, key_e, start + 1ms);
  const auto fading = shown(profile, &held);
  expect(dark.visible && lit.visible && !dark.items.front().active && lit.items.front().active,
         "a hide-when-ready panel with an input row shows whether it is lit or not");
  expect(!dark.next_wakeup && !lit.next_wakeup && !fading.next_wakeup && held.next_deadline(),
         "the lit deadline is never a presentation wakeup, which also paces the Game Bar");
  expect(!row_lit(dark.items.front()) && row_lit(lit.items.front()) &&
             dark.items.front().color == lit.items.front().color &&
             dark.items.front().label == lit.items.front().label,
         "lit differs by the fill, not by colour or text alone");
}

void automation_cannot_touch_an_input_row() {
  const auto profile = shown_profile({InputChord{{key_e}}});
  auto held = ready(profile);
  const auto plain = shown(profile, &held).items;
  PanelPresentationOverrides options;
  options.text = "Reworded";
  options.items = {{.item_id = "row0", .visible = false, .text = "Hidden", .color = 0x123456}};
  expect(shown(profile, &held, options).items == plain,
         "neither panel text nor an item override changes the row");
  expect(!panel_item_targetable(profile.panels.front(), "row0") &&
             (overlay_all_item_kinds & overlay_item_kind_bit(OverlayItemKind::input)) == 0,
         "the kind is no automation target");
  AutomationAction action;
  action.kind = AutomationActionKind::set_overlay_override;
  action.target = "main";
  action.item_id = "row0";
  action.name = "tint";
  action.property = "color";
  action.value = expr::literal(AutomationValue(std::int64_t{1}));
  AutomationRule rule;
  rule.id = "rule";
  rule.event = AutomationEventKind::session_started;
  rule.actions = {action};
  AutomationProfile automation;
  automation.profile_id = profile.id;
  automation.automations = {{.id = "a", .name = "A", .rules = {rule}}};
  expect(!validate_automation_profile(automation, profile).message.empty(),
         "a module that targets the row is refused");
}

void other_surfaces_are_the_same_without_the_item() {
  auto with = shown_profile({InputChord{{key_e}}, InputChord{{left_ctrl, key_f}}});
  with.panels.front().items->push_back({.id = "cooldown", .content = CooldownItem{"c0"}});
  auto without = with;
  std::erase_if(*without.panels.front().items, [](const OverlayItem &item) {
    return std::holds_alternative<InputItem>(item.content);
  });
  const auto snapshot = [](const GameProfile &profile) {
    return build_companion_snapshot(profile.id, "window:1", profile.panels, profile.cooldowns, {},
                                    std::nullopt, start);
  };
  const auto json = snapshot(with);
  expect(!json.empty() && json == snapshot(without),
         "a Game Bar snapshot has the same bytes with and without the rows");
  CompanionTypedItem row;
  row.item_id = "row0";
  row.kind = OverlayItemKind::input;
  CompanionSessionSnapshot forged;
  forged.snapshot_version = companion_snapshot_version_typed;
  forged.profile_id = "p";
  forged.session_key = "window:1";
  CompanionPanelSnapshot panel;
  panel.panel_id = "main";
  panel.typed_items = {row};
  forged.preferences = {{.slot_index = 0, .panel_id = "main"}};
  forged.available_panels = {{.panel_id = "main", .name = "Main"}};
  forged.panels = {panel};
  expect(validate_companion_snapshot(forged).has_value(), "a snapshot cannot carry the kind");
  forged.panels.front().typed_items.front().kind = OverlayItemKind::counter;
  expect(!validate_companion_snapshot(forged), "the same snapshot with another kind is valid");

  expect(overlay_item_diagnostics(with, nullptr, start) ==
             overlay_item_diagnostics(without, nullptr, start),
         "working rows add no diagnostic");
  with.bindings.clear();
  with.game = {};
  with.game.global = true;
  const auto lines = overlay_item_diagnostics(with, nullptr, start);
  expect(lines.size() == 2 && lines.front().find("global") != std::string::npos,
         "an unavailable row is a static reason");
}

void profiles_round_trip() {
  auto profile = shown_profile({InputChord{{key_e}}});
  auto &item = profile.panels.front().items->front();
  item.label = "Dash";
  item.color = 0x50BAC8;
  item.extra_fields.emplace("future", json::Value(true));
  const auto text = serialize_profile_json(profile);
  auto parsed = parse_profile_json(text);
  const auto *restored = std::get_if<GameProfile>(&parsed);
  expect(text.find(R"("kind": "input")") != std::string::npos && restored != nullptr &&
             restored->panels == profile.panels && serialize_profile_json(*restored) == text,
         "the item keeps its cooldown, label, colour and unknown fields");
  // What a build that only preserves the kind leaves after it deletes the cooldown.
  auto orphaned = profile;
  std::get<InputItem>(orphaned.panels.front().items->front().content).cooldown_id = "deleted";
  expect(std::holds_alternative<GameProfile>(parse_profile_json(serialize_profile_json(orphaned))),
         "a missing cooldown does not stop the profile from loading");
  const auto refused = [&](const std::string_view from, const std::string_view to) {
    auto broken = text;
    const auto at = broken.find(from);
    if (!expect(at != std::string::npos, "the fixture has the field to break")) return;
    broken.replace(at, from.size(), to);
    expect(std::holds_alternative<ProfileError>(parse_profile_json(broken)),
           "malformed input item is refused: " + std::string(to));
  };
  refused(R"("kind": "input")", R"("kind": "input", "variable": "x")");
  refused(R"("kind": "input")", R"("kind": "input", "source": "automation")");
  auto empty = profile;
  std::get<InputItem>(empty.panels.front().items->front().content).cooldown_id.clear();
  expect(validate_profile(empty).has_value(), "an empty cooldown id is refused");
}

void imports_warn_first() {
  const auto profile = shown_profile({InputChord{{left_ctrl, key_f}}, InputChord{{key_f}}});
  expect(import_notices(profile, nullptr) ==
             std::vector<std::string>{"This profile shows when you press 2 of its keys. Anyone who "
                                      "can see your screen or stream can see them."},
         "the notice counts each shown key once");
  auto plain = profile;
  plain.panels.front().items = std::vector<OverlayItem>{{.id = "c", .content = CooldownItem{"c0"}}};
  expect(import_notices(plain, nullptr).empty(), "a profile without the item has no notice");

  AutomationRule rule;
  rule.id = "any";
  rule.event = AutomationEventKind::input_released;
  AutomationProfile automation;
  automation.automations = {{.id = "a", .name = "A", .rules = {rule}}};
  expect(import_notices(plain, &automation).size() == 1 &&
             import_notices(profile, &automation).size() == 2,
         "a rule that runs on every key is named, whether or not a row shows keys");
  automation.automations.front().rules.front().source_filter = "keyboard:18";
  expect(!automation_reads_every_key(automation), "a rule for one key is not");
  automation.automations.front().rules.front().source_filter.clear();
  automation.automations.front().enabled = false;
  expect(!automation_reads_every_key(automation), "nor is a disabled automation");
  expect(import_notices(plain, nullptr, 1) ==
                 std::vector<std::string>{
                     "1 sound is missing; its cue will use the default sound."} &&
             import_notices(plain, nullptr, 2) ==
                 std::vector<std::string>{
                     "2 sounds are missing; their cues will use the default sound."},
         "missing cue sounds are counted");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(unbound_input_changes_nothing),
                 LAYERC_TEST_CASE(chords_light_as_a_whole),
                 LAYERC_TEST_CASE(short_taps_stay_visible),
                 LAYERC_TEST_CASE(a_press_counts_only_after_a_release),
                 LAYERC_TEST_CASE(global_profiles_have_no_held_state),
                 LAYERC_TEST_CASE(rows_without_a_key_are_unavailable),
                 LAYERC_TEST_CASE(visibility_and_wakeups_never_tell),
                 LAYERC_TEST_CASE(automation_cannot_touch_an_input_row),
                 LAYERC_TEST_CASE(other_surfaces_are_the_same_without_the_item),
                 LAYERC_TEST_CASE(profiles_round_trip), LAYERC_TEST_CASE(imports_warn_first))
