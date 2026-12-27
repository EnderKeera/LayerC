#include "panel_items.hpp"
#include "profile_document.hpp"
#include "profile_edit.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
using namespace layerc::core;
using namespace layerc::editor;
using layerc::test::expect;
GameProfile base() {
  auto profile = make_new_profile();
  profile.game.executable_name = "fixture.exe";
  return profile;
}
ItemIdSource ids() {
  return [n = 0U]() mutable { return "row-" + std::to_string(++n); };
}
void sync_and_typed_removal() {
  auto profile = base();
  profile.panels.front().cooldown_ids.clear();
  profile.panels.front().items = std::vector<OverlayItem>{
      {.id = "counter",
       .content = CounterItem{
           .variable = "stacks", .max = std::nullopt, .display = CounterDisplay::number}}};
  sync_bar_panels(profile);
  expect(profile.panels.size() == 1 && profile.panels[0].items->size() == 2 &&
             profile.panels[0].items->front().id == "counter" &&
             panel_has_cooldown(profile.panels[0], "ability"),
         "sync retains typed non-cooldown rows and appends a missing cooldown with an ID");
  const auto before = profile;
  expect(!split_grouped_bars(profile, 1000) && profile == before,
         "split grouped bars does not rewrite mixed typed panels");
  profile.cooldowns.front().active_duration = Milliseconds{1000};
  profile.panels.front().items->push_back(
      {.id = "active", .content = CooldownActiveTimerItem{"ability"}});
  auto other = profile.cooldowns.front();
  other.id = "other";
  profile.cooldowns.push_back(other);
  profile.bindings.push_back(
      {.cooldown_id = "other", .chord = InputChord{{{InputDevice::keyboard, 0x13, 0}}}});
  AutomationProfile graph;
  graph.profile_id = profile.id;
  graph.variables.push_back({.id = "stacks",
                             .type = AutomationValueType::integer,
                             .default_value = AutomationValue(std::int64_t{3})});
  ProfileDocument document;
  document.start_draft(profile, DraftOrigin::fresh, {}, graph);
  const auto error = document.remove_cooldown("ability");
  if (!expect(!error, error ? error->message : "typed cooldown removal succeeds")) return;
  expect(document.profile().panels.front().items->front().id == "counter" &&
             std::ranges::none_of(*document.profile().panels.front().items,
                                  [](const auto &item) {
                                    return std::holds_alternative<CooldownActiveTimerItem>(
                                        item.content);
                                  }),
         "cooldown deletion prunes both cooldown kinds but keeps unrelated typed rows");
}
void atomic_refusals() {
  const auto profile = base();
  layerc::platform::ProfileBundleLoad loaded;
  loaded.profile = profile;
  loaded.modules.get<AutomationModule>() = layerc::platform::AutomationSidecarLoad::invalid(
      {.path = "$", .message = "fixture invalid sidecar"}, {});
  ProfileDocument document;
  document.open({}, std::move(loaded));
  bool called = false;
  const auto blocked = document.edit_profile_and_automation(
      [&](auto &, auto &) -> std::optional<std::string> {
        called = true;
        return {};
      },
      DocumentChangeKind::immediate);
  expect(blocked.status == ModuleEditStatus::blocked && !called && document.profile() == profile &&
             document.has_unreadable_module() && !document.dirty(),
         "atomic item edits preserve unreadable automation and never invoke their mutation");
  document.start_draft(profile, DraftOrigin::fresh);
  const auto invalid = document.edit_profile_and_automation(
      [](auto &p, auto &a) -> std::optional<std::string> {
        p.name = "Must not leak";
        a.emplace();
        a->profile_id = "different-profile";
        return {};
      },
      DocumentChangeKind::immediate);
  expect(invalid.status == ModuleEditStatus::invalid && document.profile() == profile &&
             !document.automation() && !document.dirty() && !document.can_undo(),
         "invalid combined candidates change neither value nor history");
  auto mutable_profile = profile;
  std::optional<AutomationProfile> graph;
  const auto next = ids();
  expect(move_panel_item(mutable_profile, graph, 0, 0, 1, next).has_value() &&
             mutable_profile == profile && !graph,
         "out-of-range moves do not leak promotion");
}
void preset_collisions() {
  auto profile = base();
  AutomationProfile initial;
  initial.profile_id = profile.id;
  initial.variables.push_back({.id = "ability-active",
                               .type = AutomationValueType::integer,
                               .default_value = AutomationValue(std::int64_t{1})});
  AutomationAction action;
  action.kind = AutomationActionKind::create_timer;
  action.target = "reserved";
  action.value = expr::literal(AutomationValue(DurationValue{Milliseconds{50}}));
  AutomationRule rule;
  rule.id = "keep-rule";
  rule.event = AutomationEventKind::session_started;
  rule.actions.push_back(action);
  initial.automations.push_back({.id = "ability-timer", .name = "Keep unchanged", .rules = {rule}});
  std::optional<AutomationProfile> graph = initial;
  const auto next = ids();
  const auto result =
      add_automation_timer_preset(profile, graph, 0, "ability", Milliseconds{50}, {}, next);
  const auto *added = std::get_if<TimerPresetResult>(&result);
  if (!expect(added != nullptr, "50 ms timer preset is accepted at the exact lower bound")) return;
  expect(added->timer_id != "ability-active" && added->automation_id != "ability-timer" &&
             graph->automations.front() == initial.automations.front() &&
             graph->variables == initial.variables,
         "preset avoids variable/automation IDs and preserves existing rules and defaults");
}
} // namespace

void auto_created_bar_appearance() {
  auto profile = base();
  profile.panels.clear();
  sync_bar_panels(profile);
  expect(profile.panels.size() == 1 && profile.panels.front().bar == new_bar_appearance(),
         "an auto-created bar uses the new appearance");
  auto loaded = base();
  loaded.panels.front().bar.fill_color = 0x102030;
  sync_bar_panels(loaded);
  expect(loaded.panels.front().bar.fill_color == 0x102030 &&
             loaded.panels.front().bar != new_bar_appearance(),
         "sync never rewrites a loaded bar appearance");
}

GameProfile typed_grouped_profile() {
  auto profile = base();
  auto second = profile.cooldowns.front();
  second.id = "other";
  second.name = "Other";
  profile.cooldowns.push_back(second);
  profile.bindings.push_back(
      {.cooldown_id = "other", .chord = InputChord{{{InputDevice::keyboard, 0x13, 0}}}});
  OverlayItem first;
  first.id = "row-a";
  first.content = CooldownItem{"ability"};
  first.color = 0x112233U;
  OverlayItem second_item;
  second_item.id = "row-b";
  second_item.content = CooldownItem{"other"};
  second_item.extra_fields.emplace("future", json::Value(true));
  auto &panel = profile.panels.front();
  panel.items = std::vector<OverlayItem>{first, second_item};
  panel.cooldown_ids = {"stale"};
  panel.bar.height = 18;
  panel.anchor_y = 0.75;
  return profile;
}

void typed_split_contracts() {
  auto profile = typed_grouped_profile();
  const auto first_item = profile.panels.front().items->at(0);
  const auto second_item = profile.panels.front().items->at(1);
  expect(can_split_grouped_bar(profile.panels.front()),
         "an all-cooldown typed bar can split despite a stale legacy vector");
  const auto first = split_grouped_bars(profile, 240);
  expect(first == 0U && profile.panels.size() == 2 && profile.panels[0].items &&
             *profile.panels[0].items == std::vector<OverlayItem>{first_item} &&
             profile.panels[1].items &&
             *profile.panels[1].items == std::vector<OverlayItem>{second_item} &&
             profile.panels[0].cooldown_ids.empty() && profile.panels[1].cooldown_ids.empty(),
         "typed split preserves every item, clears the legacy vector");
  expect(profile.panels[0].id == "main-ability" && profile.panels[1].id == "main-other" &&
             std::abs(profile.panels[0].anchor_y - 0.70) < 1e-9 &&
             std::abs(profile.panels[1].anchor_y - 0.80) < 1e-9 &&
             profile.panels[0].bar.height == 18,
         "typed split keeps unique ids, order, offsets and layout");
  // Duplicate cooldown sources still split into one bar per item.
  auto duplicated = typed_grouped_profile();
  duplicated.panels.front().items->at(1).content = CooldownItem{"ability"};
  expect(can_split_grouped_bar(duplicated.panels.front()) &&
             split_grouped_bars(duplicated, 240) == 0U && duplicated.panels.size() == 2 &&
             duplicated.panels[0].id == "main-ability" &&
             duplicated.panels[1].id == "main-ability-2",
         "duplicate typed cooldown sources split with unique panel ids");
  // Mixed, opaque, single-item and non-bar typed panels never split.
  auto mixed = typed_grouped_profile();
  mixed.panels.front().items->at(1).content =
      CounterItem{.variable = "stacks", .max = std::nullopt, .display = CounterDisplay::number};
  const auto mixed_before = mixed;
  expect(!can_split_grouped_bar(mixed.panels.front()) && !split_grouped_bars(mixed, 240) &&
             mixed == mixed_before,
         "a mixed typed panel is left untouched");
  auto opaque = typed_grouped_profile();
  opaque.panels.front().items->at(1).content = OpaqueOverlayItem{
      json::Value(json::Value::Object{{"kind", json::Value(std::string("future-kind"))}})};
  const auto opaque_before = opaque;
  expect(!can_split_grouped_bar(opaque.panels.front()) && !split_grouped_bars(opaque, 240) &&
             opaque == opaque_before,
         "an opaque typed panel is left untouched");
  auto single = typed_grouped_profile();
  single.panels.front().items->pop_back();
  expect(!can_split_grouped_bar(single.panels.front()),
         "a single typed cooldown item cannot split");
  auto card = typed_grouped_profile();
  card.panels.front().style = PanelStyle::card;
  expect(!can_split_grouped_bar(card.panels.front()), "a typed card panel cannot split");
  // Legacy panels keep the existing predicate behavior.
  auto legacy = base();
  legacy.panels.front().cooldown_ids.push_back("stale-copy");
  expect(can_split_grouped_bar(legacy.panels.front()), "a grouped legacy bar can split");
}

void typed_split_history_contracts() {
  ProfileDocument document;
  auto grouped = typed_grouped_profile();
  grouped.id = "fixture";
  document.start_draft(grouped, DraftOrigin::fresh);
  const auto before = document.profile();
  const auto refused = document.edit_profile_and_automation(
      [](auto &candidate, auto &) -> std::optional<std::string> {
        (void)split_grouped_bars(candidate, 240);
        return std::string("refused by test");
      },
      DocumentChangeKind::immediate);
  expect(refused.status == ModuleEditStatus::refused && document.profile() == before &&
             !document.can_undo(),
         "a refused split changes neither the profile nor history");
  const CompanionProfile companion{.profile_id = before.id,
                                   .slots = {{.slot_index = 0, .panel_id = "main"}}};
  expect(!validate_companion_profile(companion, before),
         "the companion module is valid for the grouped profile");
  const auto blocked = document.edit_profile_and_automation(
      [](auto &candidate, auto &) -> std::optional<std::string> {
        (void)split_grouped_bars(candidate, 240);
        return {};
      },
      DocumentChangeKind::immediate, &companion);
  expect(blocked.status == ModuleEditStatus::invalid &&
             blocked.message ==
                 "The edit would invalidate the read-only Game Bar companion module." &&
             document.profile() == before && !document.can_undo(),
         "a split that breaks the read-only Game Bar link is refused without history");
  const auto applied = document.edit_profile_and_automation(
      [](auto &candidate, auto &) -> std::optional<std::string> {
        (void)split_grouped_bars(candidate, 240);
        return {};
      },
      DocumentChangeKind::immediate);
  expect(applied.accepted() && document.profile().panels.size() == 2 && document.can_undo(),
         "an accepted typed split is one edit");
  expect(document.undo() && document.profile() == before,
         "one Undo restores the grouped typed panel");
}

void editor_panel_item_additional_contracts() {
  sync_and_typed_removal();
  atomic_refusals();
  preset_collisions();
  auto_created_bar_appearance();
  typed_split_contracts();
  typed_split_history_contracts();
}
