#include "automation_simple.hpp"

#include "panel_items.hpp"
#include "profile_edit.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <system_error>
#include <utility>

namespace layerc::editor {
namespace {
namespace core = layerc::core;
using core::AutomationActionKind;
using core::AutomationEventKind;
using core::AutomationValue;
using core::AutomationValueType;
using core::Milliseconds;
using core::expr::literal;

constexpr std::string_view visible_property = "visible";
constexpr const char *number_range_text = "Enter a number from -1000000000 to 1000000000.";

template <typename... Visitors>
struct Overloaded : Visitors... {
  using Visitors::operator()...;
};
template <typename... Visitors>
Overloaded(Visitors...) -> Overloaded<Visitors...>;

template <typename Number>
std::optional<Number> read_whole(std::string_view &text) {
  Number number{};
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
  if (error != std::errc{}) return std::nullopt;
  text.remove_prefix(static_cast<std::size_t>(end - text.data()));
  return number;
}

const AutomationValue *literal_value(const std::optional<core::AutomationExpression> &expression) {
  return expression && expression->kind == core::ExpressionKind::literal ? &expression->literal
                                                                         : nullptr;
}

bool number_in_range(const AutomationValue &value) {
  if (const auto *whole = std::get_if<std::int64_t>(&value.storage))
    return *whole >= -simple_number_limit && *whole <= simple_number_limit;
  if (const auto *number = std::get_if<double>(&value.storage))
    return std::abs(*number) <= static_cast<double>(simple_number_limit); // false for NaN
  return false;
}

bool is_number(const AutomationValue &value) {
  return std::holds_alternative<std::int64_t>(value.storage) ||
         std::holds_alternative<double>(value.storage);
}

bool duration_in_range(const Milliseconds duration) {
  return duration >= Milliseconds::zero() && duration <= max_simple_duration;
}

bool timer_in_range(const Milliseconds interval) {
  return interval >= min_simple_timer && interval <= max_simple_duration;
}

std::variant<SimpleTrigger, NotSimple> recognize_trigger(const core::AutomationRule &rule) {
  const auto &source = rule.source_filter;
  switch (rule.event) {
  case AutomationEventKind::session_started:
    // The runtime's event has no source, so a filter here never matches.
    if (!source.empty()) return NotSimple::source;
    return SessionStartedTrigger{};
  case AutomationEventKind::input_pressed:
    if (source.empty()) return NotSimple::any_source;
    if (const auto input = input_source_token(source)) return InputPressedTrigger{*input};
    return NotSimple::source;
  case AutomationEventKind::cooldown_ready:
    if (source.empty()) return NotSimple::any_source;
    return CooldownReadyTrigger{source};
  case AutomationEventKind::timer_fired:
    if (source.empty()) return NotSimple::any_source;
    return TimerFiredTrigger{source};
  default:
    return NotSimple::event;
  }
}

std::variant<SimpleAction, NotSimple> recognize_variable(const core::AutomationAction &action) {
  const auto *value = literal_value(action.value);
  if (value == nullptr) return NotSimple::expression;
  if (is_number(*value)) {
    if (!number_in_range(*value)) return NotSimple::value_range;
  } else if (action.kind == AutomationActionKind::increment_variable) {
    return NotSimple::value_type;
  } else if (const auto *duration = std::get_if<core::DurationValue>(&value->storage)) {
    if (!duration_in_range(duration->value)) return NotSimple::value_range;
  } else if (!std::holds_alternative<bool>(value->storage)) {
    return NotSimple::value_type;
  }
  if (action.kind == AutomationActionKind::increment_variable)
    return AddToVariableAction{action.target, *value};
  return SetVariableAction{action.target, *value};
}

std::variant<SimpleAction, NotSimple> recognize_panel(const core::AutomationAction &action) {
  if (!action.item_id.empty()) return NotSimple::item;
  if (action.property != visible_property) return NotSimple::property;
  const auto *value = literal_value(action.value);
  if (value == nullptr || (action.secondary && literal_value(action.secondary) == nullptr))
    return NotSimple::expression;
  const auto *visible = std::get_if<bool>(&value->storage);
  if (visible == nullptr) return NotSimple::value_type;
  ShowPanelAction show{action.target, *visible, std::nullopt};
  if (action.secondary) {
    const auto duration = core::as_duration(action.secondary->literal);
    if (!duration || !duration_in_range(*duration)) return NotSimple::value_range;
    // The runtime never expires a zero duration.
    if (*duration > Milliseconds::zero()) show.duration = *duration;
  }
  return show;
}

std::variant<SimpleAction, NotSimple> recognize_action(const core::AutomationAction &action) {
  switch (action.kind) {
  case AutomationActionKind::increment_variable:
  case AutomationActionKind::set_variable:
    return recognize_variable(action);
  case AutomationActionKind::trigger_cooldown:
    return TriggerCooldownAction{action.target};
  case AutomationActionKind::reset_cooldown:
    return ResetCooldownAction{action.target};
  case AutomationActionKind::set_overlay_override:
    return recognize_panel(action);
  case AutomationActionKind::create_timer: {
    const auto *value = literal_value(action.value);
    if (value == nullptr) return NotSimple::expression;
    const auto interval = core::as_duration(*value);
    if (!interval || !timer_in_range(*interval)) return NotSimple::value_range;
    return StartTimerAction{action.target, *interval, action.repeating};
  }
  default:
    return NotSimple::action;
  }
}

AutomationEventKind trigger_event(const SimpleTrigger &trigger) {
  return std::visit(
      Overloaded{[](const InputPressedTrigger &) { return AutomationEventKind::input_pressed; },
                 [](const CooldownReadyTrigger &) { return AutomationEventKind::cooldown_ready; },
                 [](const SessionStartedTrigger &) { return AutomationEventKind::session_started; },
                 [](const TimerFiredTrigger &) { return AutomationEventKind::timer_fired; }},
      trigger);
}

std::string trigger_source(const SimpleTrigger &trigger) {
  return std::visit(Overloaded{[](const InputPressedTrigger &input) {
                                 return core::input_source_id(input.input);
                               },
                               [](const CooldownReadyTrigger &ready) { return ready.cooldown_id; },
                               [](const SessionStartedTrigger &) { return std::string{}; },
                               [](const TimerFiredTrigger &timer) { return timer.timer_id; }},
                    trigger);
}

// Overrides with one name replace each other; under different names the rule
// that comes first wins. So the rules built for one panel share a name:
// otherwise "hide until changed" could not undo an earlier "show until changed".
std::string panel_override_name(const std::optional<core::AutomationProfile> &graph,
                                const std::string_view panel_id) {
  constexpr std::string_view base = "panel-visibility";
  std::vector<std::string_view> used;
  if (graph)
    for (const auto &automation : graph->automations)
      for (const auto &rule : automation.rules)
        for (const auto &action : rule.actions) {
          if (action.kind == AutomationActionKind::clear_overlay_override)
            used.push_back(action.target);
          if (action.kind != AutomationActionKind::set_overlay_override) continue;
          if (action.target == panel_id && action.item_id.empty() &&
              action.property == visible_property && action.name.starts_with(base))
            return action.name;
          used.push_back(action.name);
        }
  return next_unique_id(
      base, [&](const std::string_view id) { return std::ranges::find(used, id) != used.end(); });
}

core::AutomationAction build_action(const SimpleAction &form,
                                    const std::optional<core::AutomationProfile> &graph) {
  core::AutomationAction action;
  std::visit(Overloaded{[&](const AddToVariableAction &add) {
                          action.kind = AutomationActionKind::increment_variable;
                          action.target = add.variable_id;
                          action.value = literal(add.amount);
                        },
                        [&](const SetVariableAction &set) {
                          action.kind = AutomationActionKind::set_variable;
                          action.target = set.variable_id;
                          action.value = literal(set.value);
                        },
                        [&](const TriggerCooldownAction &trigger) {
                          action.kind = AutomationActionKind::trigger_cooldown;
                          action.target = trigger.cooldown_id;
                        },
                        [&](const ResetCooldownAction &reset) {
                          action.kind = AutomationActionKind::reset_cooldown;
                          action.target = reset.cooldown_id;
                        },
                        [&](const ShowPanelAction &show) {
                          action.kind = AutomationActionKind::set_overlay_override;
                          action.target = show.panel_id;
                          action.name = panel_override_name(graph, show.panel_id);
                          action.property = visible_property;
                          action.value = literal(AutomationValue(show.visible));
                          if (show.duration)
                            action.secondary =
                                literal(AutomationValue(core::DurationValue{*show.duration}));
                        },
                        [&](const StartTimerAction &timer) {
                          action.kind = AutomationActionKind::create_timer;
                          action.target = timer.timer_id;
                          action.value =
                              literal(AutomationValue(core::DurationValue{timer.interval}));
                          action.repeating = timer.repeating;
                        }},
             form);
  return action;
}

// 1 and 1.0 read the same in a field, so neither replaces the other.
bool same_value(const AutomationValue &left, const AutomationValue &right) {
  auto a = left;
  auto b = right;
  if (is_number(a) && is_number(b)) {
    (void)core::normalize_automation_value(a, AutomationValueType::number);
    (void)core::normalize_automation_value(b, AutomationValueType::number);
  }
  return a == b;
}

void apply_action(core::AutomationAction &action, const SimpleAction &before,
                  const SimpleAction &after, const std::optional<core::AutomationProfile> &graph) {
  auto built = build_action(after, graph);
  if (built.kind != action.kind) {
    action = std::move(built);
    return;
  }
  // An override's name is scoped to its panel, so only a new panel needs one.
  if (action.kind == AutomationActionKind::set_overlay_override && action.target != built.target)
    action.name = std::move(built.name);
  action.target = std::move(built.target);
  std::visit(Overloaded{[&](const AddToVariableAction &add) {
                          if (!same_value(std::get<AddToVariableAction>(before).amount, add.amount))
                            action.value = std::move(built.value);
                        },
                        [&](const SetVariableAction &set) {
                          if (!same_value(std::get<SetVariableAction>(before).value, set.value))
                            action.value = std::move(built.value);
                        },
                        [](const TriggerCooldownAction &) {}, [](const ResetCooldownAction &) {},
                        [&](const ShowPanelAction &show) {
                          const auto &old = std::get<ShowPanelAction>(before);
                          if (old.visible != show.visible) action.value = std::move(built.value);
                          if (old.duration != show.duration)
                            action.secondary = std::move(built.secondary);
                        },
                        [&](const StartTimerAction &timer) {
                          if (std::get<StartTimerAction>(before).interval != timer.interval)
                            action.value = std::move(built.value);
                          action.repeating = timer.repeating;
                        }},
             after);
}

// The label of the first item that shows a variable or a timer, else its id.
template <typename Matches>
std::string item_name(const core::GameProfile &profile, const std::string &id, Matches &&matches) {
  for (const auto &panel : profile.panels)
    if (panel.items)
      for (const auto &item : *panel.items)
        if (item.label && !item.label->empty() && matches(item))
          return item_display_name(profile, item);
  return id;
}

struct VariableUse {
  const std::string *id{};
  AutomationValue *value{};
};
VariableUse variable_use(SimpleForm &form) {
  if (auto *add = std::get_if<AddToVariableAction>(&form.action))
    return {&add->variable_id, &add->amount};
  if (auto *set = std::get_if<SetVariableAction>(&form.action))
    return {&set->variable_id, &set->value};
  return {};
}

std::string_view expected_value_text(const AutomationValueType type) {
  switch (type) {
  case AutomationValueType::boolean:
    return "This variable is on or off.";
  case AutomationValueType::integer:
    return "This variable takes a whole number.";
  case AutomationValueType::number:
    return "This variable takes a number.";
  case AutomationValueType::duration:
    return "This variable takes seconds.";
  default:
    return "Change this variable in Advanced JSON.";
  }
}

// Declares the variable the form names, or writes the form's number as the
// declared type.
std::optional<std::string> settle_variable(core::AutomationProfile &graph, SimpleForm &form) {
  const auto use = variable_use(form);
  if (use.id == nullptr) return std::nullopt;
  const auto found = std::ranges::find(graph.variables, *use.id, &core::AutomationVariable::id);
  if (found == graph.variables.end()) {
    auto initial =
        std::visit([]<typename T>(const T &) { return AutomationValue(T{}); }, use.value->storage);
    graph.variables.push_back({.id = *use.id,
                               .type = core::value_type(initial),
                               .default_value = std::move(initial),
                               .persistent = false});
    return std::nullopt;
  }
  if (const auto *number = std::get_if<double>(&use.value->storage);
      number != nullptr && found->type == AutomationValueType::integer &&
      std::trunc(*number) == *number)
    *use.value = AutomationValue(static_cast<std::int64_t>(*number));
  if (!core::automation_value_type_compatible(core::value_type(*use.value), found->type))
    return std::string(expected_value_text(found->type));
  return std::nullopt;
}
} // namespace

std::string automation_variable_name(const core::GameProfile &profile, const std::string &id) {
  return item_name(profile, id, [&](const core::OverlayItem &item) {
    const auto *counter = std::get_if<core::CounterItem>(&item.content);
    const auto *indicator = std::get_if<core::IndicatorItem>(&item.content);
    return (counter != nullptr && counter->variable == id) ||
           (indicator != nullptr && indicator->variable == id);
  });
}

std::string automation_timer_name(const core::GameProfile &profile, const std::string &id) {
  return item_name(profile, id, [&](const core::OverlayItem &item) {
    const auto *timer = std::get_if<core::AutomationTimerItem>(&item.content);
    return timer != nullptr && timer->timer_id == id;
  });
}

std::string automation_seconds_text(const core::Milliseconds duration) {
  return core::automation_value_json(
             core::AutomationValue(std::chrono::duration<double>(duration).count())) +
         " s";
}

std::string automation_value_text(const core::AutomationValue &value) {
  if (const auto *on = std::get_if<bool>(&value.storage)) return *on ? "on" : "off";
  if (const auto *duration = std::get_if<core::DurationValue>(&value.storage))
    return automation_seconds_text(duration->value);
  return core::automation_value_json(value);
}

std::string automation_panel_name(const core::GameProfile &profile, const std::string &id) {
  const auto found = std::ranges::find(profile.panels, id, &core::Panel::id);
  return (found == profile.panels.end() || found->name.empty() ? id : found->name) + " panel";
}

std::string_view not_simple_text(const NotSimple reason) noexcept {
  switch (reason) {
  case NotSimple::event:
    return "This rule starts from an event the sentence does not offer.";
  case NotSimple::any_source:
    return "This rule runs for every source, and the sentence names one.";
  case NotSimple::source:
    return "This rule's source is not one the sentence can name.";
  case NotSimple::condition:
    return "This rule has a condition.";
  case NotSimple::action_count:
    return "This rule does not have exactly one action.";
  case NotSimple::action:
    return "This rule's action is not one the sentence offers.";
  case NotSimple::expression:
    return "This rule calculates a value.";
  case NotSimple::item:
    return "This rule changes one item, and the sentence changes the whole panel.";
  case NotSimple::property:
    return "This rule changes how a panel looks, not whether it shows.";
  case NotSimple::value_type:
    return "This rule's value is not a number, a time, or on or off.";
  case NotSimple::value_range:
    return "This rule's value is outside the range of the sentence's field.";
  }
  return "";
}

SimpleFormResult recognize_simple_rule(const core::AutomationRule &rule) {
  auto trigger = recognize_trigger(rule);
  if (const auto *reason = std::get_if<NotSimple>(&trigger)) return *reason;
  if (rule.condition != literal(AutomationValue(true))) return NotSimple::condition;
  if (rule.actions.size() != 1U) return NotSimple::action_count;
  auto action = recognize_action(rule.actions.front());
  if (const auto *reason = std::get_if<NotSimple>(&action)) return *reason;
  return SimpleForm{std::get<SimpleTrigger>(std::move(trigger)),
                    std::get<SimpleAction>(std::move(action))};
}

std::optional<core::InputToken> input_source_token(const std::string_view source) {
  for (const auto &entry : core::input_device_wire) {
    if (!core::source_filter_names_device(source, entry.value)) continue;
    auto rest = source.substr(core::input_device_label(entry.value).size() + 1U);
    core::InputToken token{.device = entry.value};
    const auto code = read_whole<std::uint16_t>(rest);
    if (!code || *code == 0U) return std::nullopt;
    token.code = *code;
    if (entry.value == core::InputDevice::controller && rest.starts_with(':')) {
      rest.remove_prefix(1U);
      const auto index = read_whole<std::uint8_t>(rest);
      if (!index) return std::nullopt;
      token.controller_index = *index;
    }
    // Filters match exactly, so only the canonical text names the input.
    return core::input_source_id(token) == source ? std::optional(token) : std::nullopt;
  }
  return std::nullopt;
}

std::optional<std::string> simple_form_problem(const SimpleForm &form) {
  auto problem = std::visit(
      Overloaded{[](const InputPressedTrigger &input) {
                   return input.input.code == 0U ? "Choose an input." : nullptr;
                 },
                 [](const CooldownReadyTrigger &ready) {
                   return ready.cooldown_id.empty() ? "Choose the cooldown to wait for." : nullptr;
                 },
                 [](const SessionStartedTrigger &) -> const char * { return nullptr; },
                 [](const TimerFiredTrigger &timer) {
                   return timer.timer_id.empty() ? "Choose the timer to wait for." : nullptr;
                 }},
      form.trigger);
  if (problem == nullptr)
    problem = std::visit(
        Overloaded{[](const AddToVariableAction &add) -> const char * {
                     if (add.variable_id.empty()) return "Choose a counter.";
                     return number_in_range(add.amount) ? nullptr : number_range_text;
                   },
                   [](const SetVariableAction &set) -> const char * {
                     if (set.variable_id.empty()) return "Choose a variable.";
                     if (std::holds_alternative<bool>(set.value.storage)) return nullptr;
                     if (const auto *duration =
                             std::get_if<core::DurationValue>(&set.value.storage))
                       return duration_in_range(duration->value)
                                  ? nullptr
                                  : "Enter a time from 0 to 86400 s.";
                     return number_in_range(set.value) ? nullptr : number_range_text;
                   },
                   [](const TriggerCooldownAction &trigger) -> const char * {
                     return trigger.cooldown_id.empty() ? "Choose a cooldown to trigger." : nullptr;
                   },
                   [](const ResetCooldownAction &reset) -> const char * {
                     return reset.cooldown_id.empty() ? "Choose a cooldown to reset." : nullptr;
                   },
                   [](const ShowPanelAction &show) -> const char * {
                     if (show.panel_id.empty()) return "Choose a panel.";
                     return !show.duration || (*show.duration > Milliseconds::zero() &&
                                               duration_in_range(*show.duration))
                                ? nullptr
                                : "Enter a time above 0, up to 86400 s.";
                   },
                   [](const StartTimerAction &timer) -> const char * {
                     if (timer.timer_id.empty()) return "Name the timer to start.";
                     return timer_in_range(timer.interval) ? nullptr
                                                           : "Enter a time from 0.05 to 86400 s.";
                   }},
        form.action);
  return problem == nullptr ? std::nullopt : std::optional<std::string>(problem);
}

std::optional<core::AutomationRule>
apply_simple_form(const core::AutomationRule &original, const SimpleForm &form,
                  const std::optional<core::AutomationProfile> &graph) {
  const auto recognized = recognize_simple_rule(original);
  const auto *before = std::get_if<SimpleForm>(&recognized);
  if (before == nullptr) return std::nullopt;
  auto rule = original;
  rule.event = trigger_event(form.trigger);
  rule.source_filter = trigger_source(form.trigger);
  if (before->action != form.action)
    apply_action(rule.actions.front(), before->action, form.action, graph);
  return rule;
}

core::AutomationRule build_simple_rule(std::string rule_id, const SimpleForm &form,
                                       const std::optional<core::AutomationProfile> &graph) {
  core::AutomationRule rule;
  rule.id = std::move(rule_id);
  rule.event = trigger_event(form.trigger);
  rule.source_filter = trigger_source(form.trigger);
  rule.actions.push_back(build_action(form.action, graph));
  return rule;
}

std::variant<CounterVariable, std::string>
counter_variable(const std::optional<core::AutomationProfile> &graph,
                 const core::OverlayItem &item) {
  const auto *counter = std::get_if<core::CounterItem>(&item.content);
  if (counter == nullptr) return std::string("Select a counter item first.");
  CounterVariable result{.id = counter->variable};
  if (!graph) return result;
  const auto found =
      std::ranges::find(graph->variables, counter->variable, &core::AutomationVariable::id);
  if (found == graph->variables.end()) return result;
  if (found->type != AutomationValueType::integer && found->type != AutomationValueType::number)
    return "This counter reads \"" + counter->variable +
           "\", which is not a number. Choose another variable for the counter.";
  result.type = found->type;
  result.exists = true;
  return result;
}

AutomationEditResult add_simple_rule(const core::GameProfile &profile,
                                     std::optional<core::AutomationProfile> &graph,
                                     const AutomationSelection selection, const SimpleForm &form) {
  if (auto problem = simple_form_problem(form)) return *std::move(problem);
  // Edit a copy so a refused form leaves the graph unchanged.
  auto candidate = graph;
  if (!candidate) {
    candidate.emplace();
    candidate->profile_id = profile.id;
  }
  auto settled = form;
  if (auto refusal = settle_variable(*candidate, settled)) return *std::move(refusal);
  auto &automations = candidate->automations;
  auto index = static_cast<std::size_t>(std::max(0, selection.automation));
  if (selection.automation < 0 || index >= automations.size()) {
    index = automations.size();
    automations.push_back(make_automation_preset(AutomationPreset::blank,
                                                 numbered_unique_id("automation", automations)));
  }
  auto &rules = automations[index].rules;
  rules.push_back(build_simple_rule(numbered_unique_id("rule", rules), settled, graph));
  const AutomationSelection added{static_cast<int>(index), static_cast<int>(rules.size()) - 1, -1};
  graph = std::move(candidate);
  return added;
}

AutomationEditResult edit_simple_rule(std::optional<core::AutomationProfile> &graph,
                                      AutomationSelection selection, const SimpleForm &form) {
  selection = clamp_selection(graph, selection);
  if (selection.rule < 0) return std::string("Select a rule first.");
  auto candidate = *graph;
  auto &rule = candidate.automations[static_cast<std::size_t>(selection.automation)]
                   .rules[static_cast<std::size_t>(selection.rule)];
  const auto recognized = recognize_simple_rule(rule);
  if (const auto *reason = std::get_if<NotSimple>(&recognized))
    return std::string(not_simple_text(*reason));
  if (std::get<SimpleForm>(recognized) == form) return selection;
  if (auto problem = simple_form_problem(form)) return *std::move(problem);
  auto settled = form;
  if (auto refusal = settle_variable(candidate, settled)) return *std::move(refusal);
  rule = *apply_simple_form(rule, settled, graph);
  graph = std::move(candidate);
  return selection;
}

} // namespace layerc::editor
