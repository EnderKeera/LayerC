#include "automation_rule_corpus.hpp"
#include "automation_simple.hpp"
#include "automation_try.hpp"
#include "automation_wiring.hpp"
#include "layerc/core/input_matcher.hpp"
#include "layerc/core/automation_session.hpp"
#include "profile_edit.hpp"
#include "test_support.hpp"

#include <chrono>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
using namespace layerc::core;
using namespace layerc::editor;
using namespace std::chrono_literals;
using layerc::core::expr::literal;
using layerc::test::expect;

constexpr InputToken key_e{.device = InputDevice::keyboard, .code = 0x12};
constexpr InputToken key_q{.device = InputDevice::keyboard, .code = 0x10};
constexpr InputToken left_ctrl{.device = InputDevice::keyboard, .code = 0x1D};
constexpr InputToken right_ctrl{.device = InputDevice::keyboard, .code = 0xE01D};

OverlayItem counter_item(std::string id, std::string variable, std::optional<std::string> label) {
  return {
      .id = std::move(id), .label = std::move(label), .content = CounterItem{std::move(variable)}};
}

// Dash recharges two charges one after the other; Ability is LayerC's default.
GameProfile base_profile() {
  auto profile = make_new_profile();
  profile.game.executable_name = "fixture.exe";
  profile.cooldowns.push_back({.id = "dash",
                               .name = "Dash",
                               .duration = 5s,
                               .max_charges = 2,
                               .recovery = RecoveryMode::sequential});
  Panel alert{.id = "alert", .name = "Alert"};
  alert.items = {counter_item("counter", "attempts", "Attempts")};
  profile.panels.push_back(std::move(alert));
  return profile;
}

// Every ID the corpus targets.
GameProfile corpus_profile() {
  GameProfile profile;
  profile.id = "fixture";
  for (const auto *id :
       {"dash", "a", "ability", "blink", "heal", "roll", "shield", "stress-1", "stress-2",
        "stress-3", "stress-4", "stress-5", "stress-6", "stress-7", "stress-8"})
    profile.cooldowns.push_back({.id = id, .name = id, .duration = 1s});
  for (const auto *id : {"burst", "chain-ab", "defense", "movement"})
    profile.cooldown_groups.push_back({.id = id, .name = id, .cooldown_ids = {"dash"}});
  Panel typed{.id = "main", .name = "Main"};
  typed.items.emplace();
  for (const auto *id : {"cd", "cd2", "counter-row"})
    typed.items->push_back({.id = id, .content = CooldownItem{"dash"}});
  profile.panels = {std::move(typed),
                    {.id = "legacy", .name = "Legacy", .cooldown_ids = {"dash", "dash"}}};
  return profile;
}

AutomationProfile graph_with(std::vector<AutomationRule> rules) {
  AutomationProfile graph;
  graph.profile_id = "new-profile";
  graph.variables = {
      {.id = "attempts",
       .type = AutomationValueType::integer,
       .default_value = AutomationValue(std::int64_t{2})},
      {.id = "ratio", .type = AutomationValueType::number, .default_value = AutomationValue(0.5)},
      {.id = "armed", .type = AutomationValueType::boolean},
      {.id = "window",
       .type = AutomationValueType::duration,
       .default_value = AutomationValue(DurationValue{1s})}};
  graph.automations.push_back({.id = "auto", .name = "Auto", .rules = std::move(rules)});
  return graph;
}

AutomationRule rule_from(std::string id, const SimpleTrigger &trigger, const SimpleAction &action) {
  return build_simple_rule(std::move(id), {trigger, action}, std::nullopt);
}

const SimpleForm *form_of(const SimpleFormResult &result) {
  return std::get_if<SimpleForm>(&result);
}
bool not_simple(const AutomationRule &rule, const NotSimple reason) {
  const auto result = recognize_simple_rule(rule);
  const auto *actual = std::get_if<NotSimple>(&result);
  return actual != nullptr && *actual == reason && !not_simple_text(reason).empty() &&
         !apply_simple_form(rule, {}, std::nullopt).has_value();
}

// Recognize, apply unchanged and serialize; a rule that is not simple must be
// refused whole. Returns how many rules were simple.
std::size_t round_trip(const AutomationProfile &graph, const std::string &name) {
  const auto json = serialize_automation_profile_json(graph);
  std::size_t simple{};
  std::optional<AutomationProfile> edited = graph;
  for (std::size_t a{}; a < graph.automations.size(); ++a)
    for (std::size_t r{}; r < graph.automations[a].rules.size(); ++r) {
      const auto &rule = graph.automations[a].rules[r];
      const AutomationSelection selection{static_cast<int>(a), static_cast<int>(r), -1};
      const auto recognized = recognize_simple_rule(rule);
      if (const auto *form = form_of(recognized)) {
        ++simple;
        const auto applied = apply_simple_form(rule, *form, graph);
        expect(applied && *applied == rule, name + ": an unchanged form changed " + rule.id);
        expect(!simple_form_problem(*form), name + ": a recognized form has a problem");
        expect(edit_simple_rule(edited, selection, *form) == AutomationEditResult(selection),
               name + ": the unchanged edit was refused");
      } else {
        expect(!apply_simple_form(rule, {}, graph), name + ": a rule that is not simple was built");
        expect(std::holds_alternative<std::string>(edit_simple_rule(edited, selection, {})),
               name + ": a rule that is not simple was edited");
      }
    }
  expect(serialize_automation_profile_json(*edited) == json, name + ": the JSON changed");
  return simple;
}

void corpus_round_trip() {
  const auto profile = corpus_profile();
  std::size_t simple{};
  for (const auto source : layerc::test::automation_rule_corpus) {
    const auto parsed = parse_automation_profile_json(source, profile);
    const auto *graph = std::get_if<AutomationProfile>(&parsed);
    if (!expect(graph != nullptr, std::string("corpus rule was refused: ") + std::string(source)))
      continue;
    simple += round_trip(*graph, std::string(source.substr(0, 400)));
  }
  expect(simple >= 10 && simple < layerc::test::automation_rule_corpus.size(),
         "the corpus holds simple rules and others");
}

void preset_round_trip() {
  const auto profile = base_profile();
  std::optional<AutomationProfile> graph;
  for (std::size_t preset{}; preset < automation_preset_labels.size(); ++preset)
    (void)add_automation_preset(profile, graph, static_cast<AutomationPreset>(preset));
  for (const auto &entry : automation_palette)
    if (entry.target == AutomationPaletteTarget::rule)
      (void)add_palette_node(profile, graph, {0, -1, -1}, entry);
  for (const auto &entry : automation_palette)
    if (entry.target == AutomationPaletteTarget::action) {
      auto rule = make_palette_rule(AutomationPaletteNode::input_rule, "extra", "dash");
      rule.actions = {make_palette_action(entry.node, 0, "dash", "main")};
      rule.id = "palette-" + std::to_string(graph->automations[0].rules.size());
      graph->automations[0].rules.push_back(std::move(rule));
    }
  expect(validate_automation_graph(*graph, profile).empty(), "the presets are valid");
  std::size_t rules{};
  for (const auto &automation : graph->automations) rules += automation.rules.size();
  expect(round_trip(*graph, "presets") == rules, "every preset and palette rule is a sentence");
}

void excluded_shapes() {
  const auto base = rule_from("rule", InputPressedTrigger{key_e}, AddToVariableAction{"attempts"});
  expect(form_of(recognize_simple_rule(base)) != nullptr, "the base rule is simple");
  const auto with = [&](auto &&change) {
    auto rule = base;
    change(rule);
    return rule;
  };
  const auto value = [&](AutomationActionKind kind, AutomationValue next) {
    return with([&](auto &rule) {
      rule.actions[0].kind = kind;
      rule.actions[0].value = literal(std::move(next));
    });
  };
  for (const auto kind :
       {AutomationEventKind::input_released, AutomationEventKind::input_value_changed,
        AutomationEventKind::visual_observation, AutomationEventKind::cooldown_triggered,
        AutomationEventKind::group_triggered, AutomationEventKind::group_ready,
        AutomationEventKind::session_stopping, AutomationEventKind::variable_changed})
    expect(not_simple(with([&](auto &rule) { rule.event = kind; }), NotSimple::event),
           "an event the sentence does not offer");
  for (const auto kind : {AutomationEventKind::input_pressed, AutomationEventKind::cooldown_ready,
                          AutomationEventKind::timer_fired})
    expect(not_simple(with([&](auto &rule) {
                        rule.event = kind;
                        rule.source_filter.clear();
                      }),
                      NotSimple::any_source),
           "an empty source");
  for (const auto *source : {"keyboard:018", "keyboard:0", "keyboard:18:0", "controller:0:leftX",
                             "controller:3", "keyboard:70000", "keyboard: 18", "Keyboard:18", "x"})
    expect(not_simple(with([&](auto &rule) { rule.source_filter = source; }), NotSimple::source),
           std::string("a source no input produces: ") + source);
  expect(not_simple(with([](auto &rule) { rule.event = AutomationEventKind::session_started; }),
                    NotSimple::source),
         "a session start with a source");
  expect(not_simple(with([](auto &rule) { rule.condition = expr::variable("armed"); }),
                    NotSimple::condition) &&
             not_simple(with([](auto &rule) { rule.condition = literal(AutomationValue(false)); }),
                        NotSimple::condition),
         "conditions");
  expect(not_simple(with([](auto &rule) { rule.actions.push_back(rule.actions[0]); }),
                    NotSimple::action_count) &&
             not_simple(with([](auto &rule) { rule.actions.clear(); }), NotSimple::action_count),
         "more or less than one action");
  for (const auto &spec : automation_action_specs) {
    const bool offered = spec.kind == AutomationActionKind::set_variable ||
                         spec.kind == AutomationActionKind::increment_variable ||
                         spec.kind == AutomationActionKind::trigger_cooldown ||
                         spec.kind == AutomationActionKind::reset_cooldown ||
                         spec.kind == AutomationActionKind::create_timer ||
                         spec.kind == AutomationActionKind::set_overlay_override;
    if (!offered)
      expect(not_simple(with([&](auto &rule) { rule.actions[0].kind = spec.kind; }),
                        NotSimple::action),
             std::string("an action the sentence does not offer: ") + std::string(spec.wire_name));
  }
  expect(not_simple(with([](auto &rule) { rule.actions[0].value = expr::variable("attempts"); }),
                    NotSimple::expression),
         "a calculated value");
  using enum AutomationActionKind;
  expect(
      not_simple(value(set_variable, AutomationValue(std::string("x"))), NotSimple::value_type) &&
          not_simple(value(set_variable, AutomationValue(AutomationList{})),
                     NotSimple::value_type) &&
          not_simple(value(set_variable, AutomationValue(AutomationMap{})),
                     NotSimple::value_type) &&
          not_simple(value(set_variable, AutomationValue(ConfidenceValue{0.5})),
                     NotSimple::value_type) &&
          not_simple(value(increment_variable, AutomationValue(DurationValue{1s})),
                     NotSimple::value_type),
      "values without a field");
  expect(
      not_simple(value(increment_variable, AutomationValue(simple_number_limit + 1)),
                 NotSimple::value_range) &&
          not_simple(value(set_variable, AutomationValue(-1e12)), NotSimple::value_range) &&
          not_simple(value(set_variable, AutomationValue(std::numeric_limits<double>::quiet_NaN())),
                     NotSimple::value_range) &&
          not_simple(value(set_variable, AutomationValue(DurationValue{-1ms})),
                     NotSimple::value_range) &&
          not_simple(value(create_timer, AutomationValue(DurationValue{49ms})),
                     NotSimple::value_range) &&
          not_simple(value(create_timer, AutomationValue(DurationValue{max_simple_duration + 1ms})),
                     NotSimple::value_range),
      "values out of a field's range");

  const auto show = rule_from("show", SessionStartedTrigger{}, ShowPanelAction{"alert", true, 2s});
  const auto panel = [&](auto &&change) {
    auto rule = show;
    change(rule.actions[0]);
    return rule;
  };
  expect(not_simple(panel([](auto &action) { action.item_id = "counter"; }), NotSimple::item) &&
             not_simple(panel([](auto &action) { action.property = "showText"; }),
                        NotSimple::property) &&
             not_simple(panel([](auto &action) { action.secondary = expr::variable("window"); }),
                        NotSimple::expression) &&
             not_simple(panel([](auto &action) {
                          action.secondary = literal(AutomationValue(DurationValue{25h}));
                        }),
                        NotSimple::value_range),
         "item overrides, other properties and other expiry times");
}

void supported_shapes() {
  const auto profile = base_profile();
  const std::vector<SimpleTrigger> triggers{
      InputPressedTrigger{key_e},
      InputPressedTrigger{{.device = InputDevice::mouse, .code = 4}},
      InputPressedTrigger{{.device = InputDevice::controller, .code = 3, .controller_index = 1}},
      InputPressedTrigger{{.device = InputDevice::generic_hid, .code = 1}},
      CooldownReadyTrigger{"dash"},
      SessionStartedTrigger{},
      TimerFiredTrigger{"pulse"}};
  const std::vector<SimpleAction> actions{
      AddToVariableAction{"attempts", AutomationValue(std::int64_t{-3})},
      AddToVariableAction{"ratio", AutomationValue(0.1)},
      SetVariableAction{"attempts", AutomationValue(std::int64_t{0})},
      SetVariableAction{"ratio", AutomationValue(2.5)},
      SetVariableAction{"armed", AutomationValue(true)},
      SetVariableAction{"window", AutomationValue(DurationValue{1500ms})},
      TriggerCooldownAction{"dash"},
      ResetCooldownAction{"dash"},
      ShowPanelAction{"alert", true, 2s},
      ShowPanelAction{"alert", false, std::nullopt},
      StartTimerAction{"pulse", 5s, false},
      StartTimerAction{"pulse", 50ms, true}};
  for (const auto &trigger : triggers)
    for (const auto &action : actions) {
      const SimpleForm form{trigger, action};
      std::optional<AutomationProfile> graph = graph_with({});
      const auto added = add_simple_rule(profile, graph, {0, -1, -1}, form);
      expect(added == AutomationEditResult(AutomationSelection{0, 0, -1}), "a form becomes a rule");
      expect(validate_automation_graph(*graph, profile).empty(),
             "the built rule is valid: " + validate_automation_graph(*graph, profile));
      const auto recognized = recognize_simple_rule(graph->automations[0].rules[0]);
      expect(form_of(recognized) != nullptr && *form_of(recognized) == form,
             "the built rule reads back as its form");
    }
}

void edits_change_only_their_blank() {
  auto original =
      rule_from("keep-id", InputPressedTrigger{key_e}, ShowPanelAction{"alert", true, 2s});
  original.priority = 7;
  original.actions[0].name = "my-layer";
  std::optional<AutomationProfile> graph = graph_with({original});
  auto &rule = graph->automations[0].rules[0];

  auto form = *form_of(recognize_simple_rule(rule));
  std::get<ShowPanelAction>(form.action).duration = std::nullopt;
  auto expected = original;
  expected.actions[0].secondary.reset();
  expect(!std::holds_alternative<std::string>(edit_simple_rule(graph, {0, 0, -1}, form)) &&
             graph->automations[0].rules[0] == expected,
         "clearing the time keeps the id, the priority and the action name");

  form.trigger = CooldownReadyTrigger{"dash"};
  expected.event = AutomationEventKind::cooldown_ready;
  expected.source_filter = "dash";
  expect(!std::holds_alternative<std::string>(edit_simple_rule(graph, {0, 0, -1}, form)) &&
             graph->automations[0].rules[0] == expected,
         "another trigger keeps the action");

  std::get<ShowPanelAction>(form.action).panel_id = "main";
  (void)edit_simple_rule(graph, {0, 0, -1}, form);
  expect(graph->automations[0].rules[0].actions[0].name == "panel-visibility",
         "another panel gets its own override name");

  // An integer literal in a number variable, a timer in plain milliseconds and
  // a zero expiry are all kept as written.
  auto typed = rule_from("typed", InputPressedTrigger{key_e},
                         AddToVariableAction{"ratio", AutomationValue(std::int64_t{1})});
  auto same = *form_of(recognize_simple_rule(typed));
  std::get<AddToVariableAction>(same.action).amount = AutomationValue(1.0);
  expect(apply_simple_form(typed, same, graph) == typed, "1 and 1.0 are the same field text");
  auto timer = rule_from("timer", SessionStartedTrigger{}, StartTimerAction{"pulse", 1s, false});
  timer.actions[0].value = literal(AutomationValue(std::int64_t{1000}));
  auto repeating = *form_of(recognize_simple_rule(timer));
  std::get<StartTimerAction>(repeating.action).repeating = true;
  auto repeated = timer;
  repeated.actions[0].repeating = true;
  expect(apply_simple_form(timer, repeating, graph) == repeated,
         "repeating keeps the interval as written");
  auto forever = rule_from("zero", SessionStartedTrigger{}, ShowPanelAction{"alert", true, 1s});
  forever.actions[0].secondary = literal(AutomationValue(DurationValue{0ms}));
  auto hide = *form_of(recognize_simple_rule(forever));
  expect(!std::get<ShowPanelAction>(hide.action).duration, "zero never expires");
  std::get<ShowPanelAction>(hide.action).visible = false;
  auto hidden = forever;
  hidden.actions[0].value = literal(AutomationValue(false));
  expect(apply_simple_form(forever, hide, graph) == hidden, "a zero time stays as written");
}

void graph_edits() {
  const auto profile = base_profile();
  std::optional<AutomationProfile> graph;
  const SimpleForm count{InputPressedTrigger{key_q}, AddToVariableAction{"attempts"}};

  const auto counter = counter_variable(graph, profile.panels[1].items->front());
  const auto *missing = std::get_if<CounterVariable>(&counter);
  expect(missing != nullptr && missing->id == "attempts" && !missing->exists,
         "the counter's variable has to be created");
  expect(add_simple_rule(profile, graph, {}, count) ==
                 AutomationEditResult(AutomationSelection{0, 0, -1}) &&
             graph && graph->variables.size() == 1 &&
             graph->variables[0].type == AutomationValueType::integer &&
             graph->variables[0].default_value == AutomationValue(std::int64_t{0}) &&
             validate_automation_graph(*graph, profile).empty(),
         "one edit creates the module, the automation, the variable and the rule");
  const auto existing = counter_variable(graph, profile.panels[1].items->front());
  expect(std::get<CounterVariable>(existing).exists, "the created variable is found");
  expect(add_simple_rule(profile, graph, {0, -1, -1}, count) ==
                 AutomationEditResult(AutomationSelection{0, 1, -1}) &&
             graph->automations[0].rules[0].id != graph->automations[0].rules[1].id &&
             graph->variables.size() == 1,
         "a second rule gets a free id and shares the variable");
  expect(add_simple_rule(profile, graph, {}, count) ==
                 AutomationEditResult(AutomationSelection{1, 0, -1}) &&
             graph->automations[0].id != graph->automations[1].id,
         "no selection adds an automation");

  auto whole = count;
  std::get<AddToVariableAction>(whole.action).amount = AutomationValue(2.0);
  (void)add_simple_rule(profile, graph, {0, -1, -1}, whole);
  expect(graph->automations[0].rules.back().actions[0].value ==
             literal(AutomationValue(std::int64_t{2})),
         "a whole number is written as the variable's type");
  const auto before = graph;
  std::get<AddToVariableAction>(whole.action).amount = AutomationValue(2.5);
  expect(add_simple_rule(profile, graph, {0, -1, -1}, whole) ==
                 AutomationEditResult(std::string("This variable takes a whole number.")) &&
             edit_simple_rule(graph, {0, 0, -1}, whole) ==
                 AutomationEditResult(std::string("This variable takes a whole number.")) &&
             graph == before,
         "a refused value changes nothing");
  expect(add_simple_rule(profile, graph, {0, -1, -1}, {}) ==
                 AutomationEditResult(std::string("Choose an input.")) &&
             graph == before,
         "an empty blank is named");
  expect(simple_form_problem({SessionStartedTrigger{}, StartTimerAction{"pulse", 10ms}}) &&
             simple_form_problem({SessionStartedTrigger{}, ShowPanelAction{"alert", true, 0ms}}) &&
             simple_form_problem({TimerFiredTrigger{}, TriggerCooldownAction{"dash"}}) &&
             !simple_form_problem({SessionStartedTrigger{}, TriggerCooldownAction{"dash"}}),
         "times and names out of range are named");

  graph->variables[0].type = AutomationValueType::string;
  graph->variables[0].default_value = AutomationValue(std::string());
  expect(std::holds_alternative<std::string>(
             counter_variable(graph, profile.panels[1].items->front())) &&
             std::holds_alternative<std::string>(
                 counter_variable(graph, {.id = "x", .content = CooldownItem{"dash"}})),
         "a counter on text and an item that is no counter are refused");
}

// Two "until changed" rules must undo each other in the real runtime, whatever
// their order, because the newest press is what the user means.
void panel_rules_replace_each_other() {
  const auto profile = base_profile();
  std::optional<AutomationProfile> graph;
  (void)add_simple_rule(profile, graph, {},
                        {InputPressedTrigger{key_e}, ShowPanelAction{"alert", true, {}}});
  (void)add_simple_rule(profile, graph, {0, -1, -1},
                        {InputPressedTrigger{key_q}, ShowPanelAction{"alert", false, {}}});
  (void)add_simple_rule(profile, graph, {0, -1, -1},
                        {InputPressedTrigger{key_q}, ShowPanelAction{"main", false, {}}});
  const auto name = [&](const std::size_t rule) {
    return graph->automations[0].rules[rule].actions[0].name;
  };
  expect(name(0) == name(1) && name(0) != name(2), "one override name for each panel");
  auto validated = ValidatedAutomationProfile::validate(*graph, profile);
  AutomationRuntime runtime(std::get<ValidatedAutomationProfile>(std::move(validated)));
  const auto visible_after = [&](const InputToken &token) {
    (void)runtime.process(
        {.kind = AutomationEventKind::input_pressed, .source_id = input_source_id(token)});
    return resolve_panel_overrides(profile.panels[1], runtime.snapshot().overlay_overrides).visible;
  };
  expect(visible_after(key_e) == true && visible_after(key_q) == false &&
             visible_after(key_e) == true,
         "the newest rule wins");
}

// What one physical press does in a real session: the charges Dash has left.
std::uint32_t charges_after_press(const GameProfile &profile, const AutomationProfile &graph,
                                  const std::vector<InputToken> &held, const InputToken &press) {
  AutomationSession session(profile);
  InputMatcher matcher(profile.bindings);
  const TimePoint now{1s};
  (void)session.start(
      std::get<ValidatedAutomationProfile>(ValidatedAutomationProfile::validate(graph, profile)),
      {}, now);
  for (const auto &token : held) (void)session.feed_input(matcher, {token, true}, now);
  (void)session.feed_input(matcher, {press, true}, now);
  for (const auto &state : session.snapshot(now))
    if (state.id == "dash") return state.available_charges;
  return 99;
}

void double_trigger_warnings() {
  auto profile = base_profile();
  profile.bindings = {{.cooldown_id = "ability", .chord = {{key_e}}},
                      {.cooldown_id = "dash", .chord = {{key_e}}}};
  const auto on_e = rule_from("press", InputPressedTrigger{key_e}, TriggerCooldownAction{"dash"});
  const auto graph = graph_with({on_e});

  const auto warnings = automation_wiring(profile, graph);
  expect(warnings.size() == 1 && warnings[0].kind == WiringKind::double_trigger &&
             warnings[0].automation == 0 && warnings[0].rule == 0 && warnings[0].binding == 1U &&
             warnings[0].text == "This key already triggers Dash \u2014 one press may trigger it "
                                 "twice. Remove the binding or this rule.",
         "a bound key and a rule on it");
  expect(charges_after_press(profile, graph, {}, key_e) == 0,
         "the warning is true: one press spends two charges");

  const auto silent = [&](const GameProfile &base, const AutomationProfile &automation,
                          const std::string &message) {
    expect(automation_wiring(base, automation).empty(), message);
  };
  silent(profile,
         graph_with({rule_from("q", InputPressedTrigger{key_q}, TriggerCooldownAction{"dash"})}),
         "another key");
  silent(profile,
         graph_with({rule_from("other", InputPressedTrigger{key_e}, ResetCooldownAction{"dash"})}),
         "another action");
  auto other = profile;
  other.bindings.pop_back();
  silent(other, graph, "a binding for another cooldown");
  auto disabled = graph;
  disabled.automations[0].enabled = false;
  silent(profile, disabled, "a disabled automation");
  auto conditional = graph;
  conditional.automations[0].rules[0].condition = expr::variable("armed");
  silent(profile, conditional, "a condition may keep them apart");
  auto any_source = graph;
  any_source.automations[0].rules[0].source_filter.clear();
  silent(profile, any_source, "a rule for every input");

  for (const auto recovery : {RecoveryMode::single, RecoveryMode::sequential})
    for (const auto retrigger : {RetriggerPolicy::ignore, RetriggerPolicy::restart}) {
      auto once = profile;
      once.cooldowns[1].recovery = recovery;
      once.cooldowns[1].retrigger = retrigger;
      once.cooldowns[1].max_charges = recovery == RecoveryMode::single ? 2 : 1;
      silent(once, graph, "a cooldown that one press can only trigger once");
      expect(charges_after_press(once, graph, {}, key_e) == once.cooldowns[1].max_charges - 1U,
             "the silence is right: one press spends one charge");
    }
  auto pooled = profile;
  pooled.cooldowns[1].recovery = RecoveryMode::single;
  pooled.cooldown_groups = {{.id = "pool",
                             .name = "Pool",
                             .mode = CooldownGroupMode::shared_pool,
                             .cooldown_ids = {"dash"},
                             .duration = 5s,
                             .max_charges = 3,
                             .recovery = RecoveryMode::parallel}};
  expect(automation_wiring(pooled, graph).size() == 1 &&
             charges_after_press(pooled, graph, {}, key_e) == 1,
         "a shared pool's own settings decide");

  auto beaten = graph;
  beaten.automations[0].rules.push_back(
      rule_from("reset", InputPressedTrigger{key_e}, ResetCooldownAction{"dash"}));
  silent(profile, beaten, "another action on the cooldown may win the press");
  auto visual = profile;
  visual.modules.push_back({.kind = ProfileModuleKind::visual});
  silent(visual, graph, "a visual trigger may hold the binding back");

  auto chord = profile;
  chord.bindings = {{.cooldown_id = "dash", .chord = {{left_ctrl, key_e}}}};
  const auto completed = automation_wiring(chord, graph);
  expect(completed.size() == 1 &&
             completed[0].text.starts_with("This key completes a chord for Dash") &&
             charges_after_press(chord, graph, {left_ctrl}, key_e) == 0,
         "the key that completes a chord");
  silent(chord,
         graph_with(
             {rule_from("ctrl", InputPressedTrigger{left_ctrl}, TriggerCooldownAction{"dash"})}),
         "a modifier held before the chord completes");
  silent(chord,
         graph_with(
             {rule_from("right", InputPressedTrigger{right_ctrl}, TriggerCooldownAction{"dash"})}),
         "the other side's modifier is another key");
  chord.bindings = {{.cooldown_id = "dash", .chord = {{key_q, key_e}}}};
  silent(chord, graph, "two plain keys may be pressed in either order");
  silent(profile, graph_with({}), "no rules");
  expect(automation_wiring(profile, std::nullopt).empty(), "no automation module");

  profile.bindings = {
      {.cooldown_id = "dash", .chord = {{{.device = InputDevice::mouse, .code = 4}}}}};
  const auto mouse = automation_wiring(
      profile,
      graph_with({rule_from("m", InputPressedTrigger{{.device = InputDevice::mouse, .code = 4}},
                            TriggerCooldownAction{"dash"})}));
  expect(mouse.size() == 1 && mouse[0].text.starts_with("This button already"), "a mouse button");
}

void orphan_timer_warnings() {
  const auto profile = base_profile();
  const auto fired = rule_from("fired", TimerFiredTrigger{"pulse"}, TriggerCooldownAction{"dash"});
  auto graph = graph_with({fired});
  const auto warnings = automation_wiring(profile, graph);
  expect(warnings.size() == 1 && warnings[0].kind == WiringKind::orphan_timer &&
             !warnings[0].binding &&
             warnings[0].text == "No rule starts this timer \u2014 this rule never runs. Add a "
                                 "rule that starts it, or choose another timer.",
         "a timer nothing starts");
  graph.automations.push_back(
      {.id = "starter",
       .name = "Starter",
       .rules = {rule_from("start", SessionStartedTrigger{}, StartTimerAction{"pulse", 1s})}});
  expect(automation_wiring(profile, graph).empty(), "another automation starts it");
  graph.automations[1].enabled = false;
  expect(automation_wiring(profile, graph).size() == 1, "a disabled automation starts nothing");
  graph.automations[1].enabled = true;
  graph.automations[1].rules[0].actions[0].target = "pulse-2";
  expect(automation_wiring(profile, graph).size() == 1, "a timer with another name");
  graph.automations[0].enabled = false;
  expect(automation_wiring(profile, graph).empty(), "a disabled rule gets no warning");
  graph.automations[0].enabled = true;
  graph.automations[0].rules[0].source_filter.clear();
  expect(automation_wiring(profile, graph).empty(), "a rule for every timer names none");
}

TryResult try_rule(const SimpleTrigger &trigger, const SimpleAction &action,
                   std::vector<AutomationRule> others = {}) {
  others.insert(others.begin(), rule_from("tried", trigger, action));
  return try_simple_rule(base_profile(), graph_with(std::move(others)), {0, 0, -1});
}
void expect_try(const TryResult &result, const TryOutcome outcome, const std::string_view text) {
  expect(result.outcome == outcome && result.text == text,
         "expected \"" + std::string(text) + "\", got \"" + result.text + "\"");
}

void tries() {
  using enum TryOutcome;
  const InputPressedTrigger press{key_e};
  const auto counted = try_rule(press, AddToVariableAction{"attempts"});
  expect_try(counted, changed, "Attempts: 2 \u2192 3");
  const auto *variable = std::get_if<TriedVariable>(&counted.change);
  expect(variable != nullptr && variable->before == AutomationValue(std::int64_t{2}) &&
             variable->after == AutomationValue(std::int64_t{3}) &&
             counted.event.kind == AutomationEventKind::input_pressed &&
             counted.event.source_id == "keyboard:18",
         "the result carries the event and both values");
  for (const SimpleTrigger &trigger :
       {SimpleTrigger(CooldownReadyTrigger{"dash"}), SimpleTrigger(SessionStartedTrigger{}),
        SimpleTrigger(TimerFiredTrigger{"pulse"})})
    expect_try(try_rule(trigger, AddToVariableAction{"attempts"}), changed, "Attempts: 2 \u2192 3");

  expect_try(try_rule(press, SetVariableAction{"armed", AutomationValue(true)}), changed,
             "armed: off \u2192 on");
  expect_try(try_rule(press, SetVariableAction{"window", AutomationValue(DurationValue{2500ms})}),
             changed, "window: 1 s \u2192 2.5 s");
  expect_try(try_rule(press, SetVariableAction{"attempts", AutomationValue(std::int64_t{2})}),
             unchanged, "Nothing changed \u2014 Attempts is still 2.");
  expect_try(try_rule(press, TriggerCooldownAction{"dash"}), changed, "Dash charges: 2 \u2192 1");
  const auto ability = try_rule(press, TriggerCooldownAction{"ability"});
  expect_try(ability, changed, "Ability: ready \u2192 on cooldown");
  expect(std::get<TriedCooldown>(ability.change).after.next_charge_at.has_value(),
         "the cooldown is carried");
  expect_try(
      try_rule(press, TriggerCooldownAction{"ability"},
               {rule_from("first", SessionStartedTrigger{}, TriggerCooldownAction{"ability"})}),
      unchanged, "Nothing changed \u2014 Ability is already on cooldown.");
  expect_try(try_rule(press, ResetCooldownAction{"ability"}), unchanged,
             "Nothing changed \u2014 Ability is already ready.");
  expect_try(
      try_rule(press, ResetCooldownAction{"ability"},
               {rule_from("first", SessionStartedTrigger{}, TriggerCooldownAction{"ability"})}),
      changed, "Ability: on cooldown \u2192 ready");
  expect_try(try_rule(press, ShowPanelAction{"alert", true, 2s}), changed,
             "Alert panel: shown for 2 s");
  expect_try(try_rule(press, ShowPanelAction{"alert", false, {}}), changed,
             "Alert panel: hidden until changed");
  auto rival = rule_from("rival", SessionStartedTrigger{}, ShowPanelAction{"alert", true, {}});
  rival.priority = 5;
  rival.actions[0].name = "rival";
  expect_try(try_rule(press, ShowPanelAction{"alert", false, {}}, {rival}), unchanged,
             "Nothing changed \u2014 another rule keeps Alert panel shown.");
  expect_try(try_rule(press, StartTimerAction{"pulse", 5s, false}), changed,
             "pulse: started, fires in 5 s");
  const auto arm = rule_from("arm", SessionStartedTrigger{}, StartTimerAction{"pulse", 50ms});
  expect_try(try_rule(press, StartTimerAction{"pulse", 500ms, true}, {arm}), changed,
             "pulse: restarted, fires every 0.5 s");
  expect_try(try_rule(press, AddToVariableAction{"attempts"},
                      {arm, rule_from("tick", TimerFiredTrigger{"pulse"},
                                      AddToVariableAction{"attempts"})}),
             changed, "Attempts: 2 \u2192 3"); // the 50 ms timer must not fire first
}

void ineffective_tries() {
  const InputPressedTrigger press{key_e};
  const auto profile = base_profile();
  auto winner =
      rule_from("winner", press, SetVariableAction{"attempts", AutomationValue(std::int64_t{9})});
  winner.priority = 1;
  expect_try(try_rule(press, AddToVariableAction{"attempts"}, {winner}), TryOutcome::unchanged,
             "Nothing changed \u2014 another rule for this event goes first.");

  auto graph = graph_with({rule_from("tried", press, AddToVariableAction{"attempts"})});
  graph.automations[0].enabled = false;
  expect_try(try_simple_rule(profile, graph, {0, 0, -1}), TryOutcome::unchanged,
             "Nothing changed \u2014 this automation is off.");
  graph.automations[0].enabled = true;
  graph.variables[0].default_value = AutomationValue(std::numeric_limits<std::int64_t>::max());
  expect_try(try_simple_rule(profile, graph, {0, 0, -1}), TryOutcome::rejected,
             "Rejected \u2014 integer increment overflow.");
  graph.automations[0].rules[0].actions[0].target = "missing";
  const auto invalid = try_simple_rule(profile, graph, {0, 0, -1});
  expect(invalid.outcome == TryOutcome::rejected &&
             invalid.text.starts_with("Simulator reset failed: ") &&
             std::holds_alternative<std::monostate>(invalid.change),
         "a graph that does not compile says why");
  graph.automations[0].rules[0].condition = expr::variable("armed");
  expect_try(try_simple_rule(profile, graph, {0, 0, -1}), TryOutcome::rejected,
             not_simple_text(NotSimple::condition));
  expect_try(try_simple_rule(profile, std::nullopt, {0, 0, -1}), TryOutcome::rejected,
             "Select a rule first.");
}
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(corpus_round_trip), LAYERC_TEST_CASE(preset_round_trip),
                 LAYERC_TEST_CASE(excluded_shapes), LAYERC_TEST_CASE(supported_shapes),
                 LAYERC_TEST_CASE(edits_change_only_their_blank), LAYERC_TEST_CASE(graph_edits),
                 LAYERC_TEST_CASE(panel_rules_replace_each_other),
                 LAYERC_TEST_CASE(double_trigger_warnings), LAYERC_TEST_CASE(orphan_timer_warnings),
                 LAYERC_TEST_CASE(tries), LAYERC_TEST_CASE(ineffective_tries))
