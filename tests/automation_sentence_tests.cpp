#include "automation_graph.hpp"
#include "automation_pending.hpp"
#include "automation_sentence.hpp"
#include "profile_edit.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// The words, lists and pending text of a sentence rule, without a window.
void automation_sentence_contracts();

namespace {
using namespace layerc::editor;
using namespace std::chrono_literals;
namespace core = layerc::core;
using core::AutomationValue;
using core::AutomationValueType;
using layerc::test::expect;
using Graph = std::optional<core::AutomationProfile>;

constexpr core::InputToken key_e{core::InputDevice::keyboard, 0x12, 0};
constexpr core::InputToken key_q{core::InputDevice::keyboard, 0x10, 0};
constexpr core::InputToken left_ctrl{core::InputDevice::keyboard, 0x1D, 0};

core::GameProfile fixture_profile() {
  auto profile = make_new_profile();
  profile.cooldowns.push_back({.id = "dash", .name = "Dash", .duration = 5s});
  profile.bindings.push_back({.cooldown_id = "dash", .chord = {{left_ctrl, key_e}}});
  profile.panels.front().items = std::vector<core::OverlayItem>{
      {.id = "row-ability", .content = core::CooldownItem{"ability"}},
      {.id = "row-active", .content = core::CooldownActiveTimerItem{"dash"}},
      {.id = "row-counter", .label = "Attempts", .content = core::CounterItem{"attempts", {}}},
      {.id = "row-timer", .label = "Buff", .content = core::AutomationTimerItem{"buff"}},
      {.id = "row-flag", .label = "Armed", .content = core::IndicatorItem{"armed"}},
      {.id = "row-bad", .content = core::CounterItem{"not an id", {}}},
      {.id = "row-later", .content = core::OpaqueOverlayItem{}}};
  return profile;
}

Graph fixture_graph(const core::GameProfile &profile) {
  Graph graph(std::in_place);
  graph->profile_id = profile.id;
  graph->variables = {
      {.id = "armed"},
      {.id = "ratio", .type = AutomationValueType::number, .default_value = AutomationValue(0.5)},
      {.id = "words",
       .type = AutomationValueType::string,
       .default_value = AutomationValue(std::string())}};
  return graph;
}

std::vector<std::string> labels(const SentenceOptions &options) {
  std::vector<std::string> result;
  for (const auto &option : options) result.push_back(option.label);
  return result;
}
const SimpleForm *form_of(const SimpleFormResult &result) {
  return std::get_if<SimpleForm>(&result);
}

void words() {
  const auto profile = fixture_profile();
  const auto graph = fixture_graph(profile);
  const auto says = [&](const SimpleForm &form, const std::string_view text,
                        const bool number_known = true) {
    const auto actual = sentence_text(profile, graph, form, number_known);
    expect(actual == text, "expected \"" + std::string(text) + "\", got \"" + actual + "\"");
  };
  says({InputPressedTrigger{key_e}, AddToVariableAction{"attempts"}},
       "When E is pressed, add 1 to Attempts.");
  says({}, "When \u2026 is pressed, add 1 to \u2026.");
  says({InputPressedTrigger{key_e}, AddToVariableAction{"attempts"}},
       "When E is pressed, add \u2026 to Attempts.", false);
  says({InputPressedTrigger{key_e}, AddToVariableAction{"counter"}},
       "When E is pressed, add 1 to a new counter.");
  says({CooldownReadyTrigger{"dash"}, ShowPanelAction{"main", true, 2s}},
       "When Dash is ready, show Main panel for 2 s.");
  says({CooldownReadyTrigger{"dash"}, ShowPanelAction{"main", false, std::nullopt}},
       "When Dash is ready, hide Main panel until changed.");
  says({SessionStartedTrigger{}, StartTimerAction{"buff", 1500ms, true}},
       "When the session starts, start timer Buff, every 1.5 s.");
  says({SessionStartedTrigger{}, StartTimerAction{"timer", 5s, false}},
       "When the session starts, start a new timer for 5 s.");
  says({TimerFiredTrigger{"buff"}, SetVariableAction{"armed", AutomationValue(false)}},
       "When timer Buff fires, set Armed to off.");
  says({TimerFiredTrigger{"buff"}, TriggerCooldownAction{"dash"}},
       "When timer Buff fires, trigger Dash.");
  says({TimerFiredTrigger{"buff"}, ResetCooldownAction{}}, "When timer Buff fires, reset \u2026.");
}

void lists() {
  const auto profile = fixture_profile();
  auto graph = fixture_graph(profile);
  const SimpleForm form;
  // Names only, each input once, and a captured one after the bound ones.
  const auto inputs = input_options(profile, key_q);
  expect(inputs.size() == 3 && inputs[0].label == "E" && inputs[2].label == "Q" &&
             inputs[2].id == core::input_source_id(key_q) && input_options(profile, {}).size() == 2,
         "the inputs the profile binds, and the captured one");
  expect(labels(counter_options(profile, graph, form)) ==
             std::vector<std::string>{"ratio", "Attempts", "New counter"},
         "number variables, a counter item without its variable, and a new one; a name that no "
         "automation can use is left out");
  expect(labels(variable_options(profile, graph)) == std::vector<std::string>{"Armed", "ratio"},
         "variables with a value the sentence can show");
  expect(labels(timer_options(profile, graph, form)) ==
             std::vector<std::string>{"Buff", "New timer"},
         "the timer an item shows, and a new one");

  // A new timer keeps its id while the form is open, and never takes a used one.
  graph->automations.push_back(
      {.id = "one",
       .name = "one",
       .rules = {build_simple_rule("r", {SessionStartedTrigger{}, StartTimerAction{"timer", 1s}},
                                   graph)}});
  auto taken = form;
  taken.action = StartTimerAction{timer_options(profile, graph, form).back().id, 1s};
  expect(std::get<StartTimerAction>(taken.action).timer_id == "timer-2" &&
             timer_options(profile, graph, taken).back().id == "timer-2" &&
             labels(timer_options(profile, graph, taken)) ==
                 std::vector<std::string>{"timer", "Buff", "New timer"},
         "a new timer gets a free id that stays with the form");

  const auto kinds = std::size(simple_action_labels);
  for (std::size_t kind{}; kind < kinds; ++kind)
    expect(new_action(profile, graph, form, kind).index() == kind,
           std::string(simple_action_labels[kind]) + " makes its own action");
  for (std::size_t kind{}; kind < std::size(simple_trigger_labels); ++kind)
    expect(new_trigger(profile, graph, kind).index() == kind,
           std::string(simple_trigger_labels[kind]) + " makes its own trigger");
  expect(
      std::get<ShowPanelAction>(new_action(profile, graph, form, 4)).panel_id == "main" &&
          std::get<TriggerCooldownAction>(new_action(profile, graph, form, 2)).cooldown_id.empty(),
      "a blank fills itself only when there is one choice");
  expect(set_action(graph, "ratio", AutomationValue(true)).value == AutomationValue(0.0) &&
             set_action(graph, "ratio", AutomationValue(2.5)).value == AutomationValue(2.5),
         "another variable keeps the value only when it still fits");
}

void items() {
  const auto profile = fixture_profile();
  const auto graph = fixture_graph(profile);
  const auto &panel = profile.panels.front();
  const auto sentence = [&](const std::size_t row) {
    return item_sentence(profile, graph, panel, (*panel.items)[row]);
  };
  const auto starts = [&](const std::size_t row, const SimpleForm &form,
                          const std::string_view name) {
    const auto result = sentence(row);
    const auto *item = std::get_if<ItemSentence>(&result);
    expect(item != nullptr && item->form == form && item->name == name,
           "the item fills in its half: " + std::string(name));
  };
  starts(0, {CooldownReadyTrigger{"ability"}, ShowPanelAction{"main", true, 2s}}, "Ability");
  starts(1, {CooldownReadyTrigger{"dash"}, ShowPanelAction{"main", true, 2s}}, "Dash");
  starts(2, {InputPressedTrigger{}, AddToVariableAction{"attempts"}}, "Attempts");
  starts(3, {InputPressedTrigger{}, StartTimerAction{"buff", 5s, false}}, "Buff");
  starts(4, {InputPressedTrigger{}, SetVariableAction{"armed", AutomationValue(true)}}, "Armed");
  for (const std::size_t row : {std::size_t{5}, std::size_t{6}}) {
    const auto result = sentence(row);
    const auto *refusal = std::get_if<std::string>(&result);
    expect(refusal != nullptr && refusal->find("$") == std::string::npos && !refusal->empty(),
           "an item that cannot be automated says why in plain words");
  }
  auto homes = graph;
  homes->automations = {
      {.id = "other",
       .name = "other",
       .rules = {build_simple_rule("r", {SessionStartedTrigger{}, ResetCooldownAction{"dash"}},
                                   graph)}},
      {.id = "counts",
       .name = "counts",
       .rules = {build_simple_rule("r", {SessionStartedTrigger{}, AddToVariableAction{"ratio"}},
                                   graph)}}};
  expect(sentence_home(homes, {InputPressedTrigger{}, AddToVariableAction{"ratio"}}) == 1 &&
             sentence_home(homes, {InputPressedTrigger{}, TriggerCooldownAction{"dash"}}) == 0 &&
             sentence_home(homes, {InputPressedTrigger{}, AddToVariableAction{"attempts"}}) == -1 &&
             sentence_home(std::nullopt, {}) == -1,
         "a rule joins the automation that already acts on the same thing");
}

// One automation with one stored rule, its number written as a whole number
// although the variable takes decimals.
Graph with_rule(const core::GameProfile &profile) {
  auto graph = fixture_graph(profile);
  auto rule =
      build_simple_rule("count", {InputPressedTrigger{key_e}, AddToVariableAction{"ratio"}}, graph);
  rule.priority = 3;
  graph->automations.push_back({.id = "home", .name = "Home", .rules = {std::move(rule)}});
  return graph;
}
AutomationPendingFields fields_of(const Graph &graph, const AutomationSelection selection) {
  const auto &automation = graph->automations[static_cast<std::size_t>(selection.automation)];
  AutomationPendingFields typed{.name = automation.name,
                                .enabled = automation.enabled,
                                .node = automation_node_fields(*graph, selection),
                                .sentence = std::nullopt,
                                .sentence_problem = std::nullopt};
  if (selection.rule >= 0)
    if (const auto recognized =
            recognize_simple_rule(automation.rules[static_cast<std::size_t>(selection.rule)]);
        const auto *form = form_of(recognized))
      typed.sentence = *form;
  return typed;
}

void pending_edits() {
  const auto profile = fixture_profile();
  const auto stored = with_rule(profile);
  for (const int action : {-1, 0}) {
    const AutomationPendingBase base{stored, {0, 0, action}, std::nullopt};
    auto typed = fields_of(stored, base.selection);
    expect(!node_fields_pending(base, typed), "an untouched sentence has nothing pending");
    auto graph = stored;
    expect(!merge_pending_fields(graph, base, typed) && graph == stored,
           "merging it changes nothing, not even how the number is written");

    typed.sentence->trigger = InputPressedTrigger{key_q};
    auto expected = stored;
    expected->automations[0].rules[0].source_filter = core::input_source_id(key_q);
    expect(node_fields_pending(base, typed) && !merge_pending_fields(graph, base, typed) &&
               graph == expected,
           "another input writes only the source");

    // Meanwhile the action changed; only the typed half replaces its own.
    auto newer = stored;
    newer->automations[0].rules[0].actions[0].value = core::expr::literal(AutomationValue(2.5));
    auto merged = newer;
    newer->automations[0].rules[0].source_filter = core::input_source_id(key_q);
    expect(!merge_pending_fields(merged, base, typed) && merged == newer,
           "a newer change to the other half stays");

    auto advanced = stored;
    advanced->automations[0].rules[0].condition = core::expr::variable("armed");
    const auto kept = advanced;
    expect(merge_pending_fields(advanced, base, typed).has_value() && advanced == kept,
           "a rule that is no sentence any more is refused, not converted");

    typed.sentence_problem = "Enter a number.";
    graph = stored;
    expect(merge_pending_fields(graph, base, typed) == typed.sentence_problem && graph == stored,
           "a number that is not one is the reason given");
  }
  const AutomationPendingBase base{stored, {0, 0, -1}, std::nullopt};
  auto typed = fields_of(stored, base.selection);
  typed.node.priority = "9";
  typed.name = "Renamed";
  auto graph = stored;
  expect(!merge_pending_fields(graph, base, typed) &&
             graph->automations[0].rules[0].priority == 9 &&
             graph->automations[0].name == "Renamed" &&
             graph->automations[0].rules[0].actions == stored->automations[0].rules[0].actions,
         "the automation's own fields still merge beside the sentence");
}

void pending_additions() {
  const auto profile = fixture_profile();
  const SimpleForm form{InputPressedTrigger{key_q}, AddToVariableAction{"attempts"}};
  {
    const AutomationPendingBase base{std::nullopt, {}, "Attempts"};
    AutomationPendingFields typed;
    typed.sentence = form;
    Graph graph;
    expect(node_fields_pending(base, typed) &&
               add_pending_rule(graph, base, profile, typed) ==
                   AutomationEditResult(AutomationSelection{0, 0, -1}) &&
               graph && graph->automations[0].name == "Attempts" &&
               validate_automation_graph(*graph, profile).empty(),
           "a new rule brings its automation, name and variable");
    typed.sentence->trigger = InputPressedTrigger{};
    Graph untouched;
    expect(add_pending_rule(untouched, base, profile, typed) ==
                   AutomationEditResult(std::string("Choose an input.")) &&
               !untouched,
           "without an input nothing is added");
  }
  const auto stored = with_rule(profile);
  const AutomationPendingBase base{stored, {0, -1, -1}, "Attempts"};
  auto typed = fields_of(stored, base.selection);
  typed.sentence = form;
  auto graph = stored;
  expect(add_pending_rule(graph, base, profile, typed) ==
                 AutomationEditResult(AutomationSelection{0, 1, -1}) &&
             graph->automations[0].name == "Home" &&
             graph->automations[0].rules[0] == stored->automations[0].rules[0],
         "a rule for an existing automation joins it and renames nothing");
  auto gone = fixture_graph(profile);
  const auto before = gone;
  expect(std::holds_alternative<std::string>(add_pending_rule(gone, base, profile, typed)) &&
             gone == before,
         "a removed automation refuses the rule");
}
} // namespace

void automation_sentence_contracts() {
  words();
  lists();
  items();
  pending_edits();
  pending_additions();
}
