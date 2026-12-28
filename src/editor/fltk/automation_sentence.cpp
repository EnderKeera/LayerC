#include "automation_sentence.hpp"

#include "panel_items.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace layerc::editor {
namespace {
namespace core = layerc::core;
using namespace std::chrono_literals;
using core::AutomationActionKind;
using core::AutomationValue;
using core::AutomationValueType;
using Graph = std::optional<core::AutomationProfile>;

constexpr const char *blank = "\u2026";

void add_unique(std::vector<std::string> &ids, const std::string &id) {
  if (!id.empty() && std::ranges::find(ids, id) == ids.end()) ids.push_back(id);
}

template <typename Visit>
void for_each_item(const core::GameProfile &profile, Visit &&visit) {
  for (const auto &panel : profile.panels)
    if (panel.items)
      for (const auto &item : *panel.items) visit(item);
}

const core::AutomationVariable *variable(const Graph &graph, const std::string_view id) {
  if (!graph) return nullptr;
  const auto found = std::ranges::find(graph->variables, id, &core::AutomationVariable::id);
  return found == graph->variables.end() ? nullptr : &*found;
}

bool is_number(const AutomationValueType type) {
  return type == AutomationValueType::integer || type == AutomationValueType::number;
}

// Item sources are free text, while automations accept only plain ids. The
// validator is the one that knows which.
bool usable_variable(const std::string &id) {
  core::AutomationProfile probe;
  probe.variables.push_back({.id = id});
  return validate_automation_graph(probe, {}).empty();
}

// Timers the profile names anywhere, started or not.
std::vector<std::string> known_timers(const core::GameProfile &profile, const Graph &graph) {
  std::vector<std::string> ids;
  if (graph)
    for (const auto &automation : graph->automations)
      for (const auto &rule : automation.rules) {
        if (rule.event == core::AutomationEventKind::timer_fired)
          add_unique(ids, rule.source_filter);
        for (const auto &action : rule.actions)
          if (action.kind == AutomationActionKind::create_timer) add_unique(ids, action.target);
      }
  for_each_item(profile, [&](const core::OverlayItem &item) {
    if (const auto *timer = std::get_if<core::AutomationTimerItem>(&item.content))
      add_unique(ids, timer->timer_id);
  });
  return ids;
}

std::vector<std::string> known_counters(const core::GameProfile &profile, const Graph &graph) {
  std::vector<std::string> ids;
  if (graph)
    for (const auto &item : graph->variables)
      if (is_number(item.type)) add_unique(ids, item.id);
  for_each_item(profile, [&](const core::OverlayItem &item) {
    const auto *counter = std::get_if<core::CounterItem>(&item.content);
    if (counter != nullptr && variable(graph, counter->variable) == nullptr &&
        usable_variable(counter->variable))
      add_unique(ids, counter->variable);
  });
  return ids;
}

std::string form_counter(const SimpleForm &form) {
  const auto *add = std::get_if<AddToVariableAction>(&form.action);
  return add == nullptr ? std::string{} : add->variable_id;
}

// The id a new thing has in the form already, or the next free one.
std::string fresh_id(const std::string_view base, const std::vector<std::string> &known,
                     const std::initializer_list<std::string> in_form, const Graph &graph) {
  const auto is_known = [&](const std::string_view id) {
    return std::ranges::find(known, id) != known.end();
  };
  for (const auto &id : in_form)
    if (!id.empty() && !is_known(id)) return id;
  return next_unique_id(base, [&](const std::string_view id) {
    return is_known(id) || variable(graph, id) != nullptr;
  });
}

std::string new_timer(const core::GameProfile &profile, const Graph &graph,
                      const SimpleForm &form) {
  const auto *fired = std::get_if<TimerFiredTrigger>(&form.trigger);
  const auto *start = std::get_if<StartTimerAction>(&form.action);
  return fresh_id("timer", known_timers(profile, graph),
                  {fired != nullptr ? fired->timer_id : std::string{},
                   start != nullptr ? start->timer_id : std::string{}},
                  graph);
}

std::string sole_id(const SentenceOptions &options) {
  return options.size() == 1U ? options.front().id : std::string{};
}

std::string cooldown_name(const core::GameProfile &profile, const std::string &id) {
  const auto found = std::ranges::find(profile.cooldowns, id, &core::CooldownDefinition::id);
  return found == profile.cooldowns.end() || found->name.empty() ? id : found->name;
}

AutomationValue starting_value(const AutomationValueType type) {
  switch (type) {
  case AutomationValueType::integer:
    return AutomationValue(std::int64_t{0});
  case AutomationValueType::number:
    return AutomationValue(0.0);
  case AutomationValueType::duration:
    return AutomationValue(core::DurationValue{1s});
  default:
    return AutomationValue(true);
  }
}
} // namespace

SentenceOptions input_options(const core::GameProfile &profile, const core::InputToken &chosen) {
  SentenceOptions options;
  const auto add = [&](const core::InputToken &token) {
    auto source = core::input_source_id(token);
    if (token.code == 0U ||
        std::ranges::any_of(options, [&](const auto &option) { return option.id == source; }))
      return;
    options.push_back({token_label(token, profile), std::move(source)});
  };
  for (const auto &binding : profile.bindings)
    for (const auto &token : binding.chord.tokens) add(token);
  add(chosen);
  return options;
}

SentenceOptions cooldown_options(const core::GameProfile &profile) {
  SentenceOptions options;
  for (const auto &item : profile.cooldowns)
    options.push_back({cooldown_name(profile, item.id), item.id});
  return options;
}

SentenceOptions panel_options(const core::GameProfile &profile) {
  SentenceOptions options;
  for (const auto &item : profile.panels)
    options.push_back({item.name.empty() ? item.id : item.name, item.id});
  return options;
}

SentenceOptions variable_options(const core::GameProfile &profile, const Graph &graph) {
  SentenceOptions options;
  if (graph)
    for (const auto &item : graph->variables)
      if (is_number(item.type) || item.type == AutomationValueType::boolean ||
          item.type == AutomationValueType::duration)
        options.push_back({automation_variable_name(profile, item.id), item.id});
  return options;
}

SentenceOptions counter_options(const core::GameProfile &profile, const Graph &graph,
                                const SimpleForm &form) {
  const auto known = known_counters(profile, graph);
  SentenceOptions options;
  for (const auto &id : known) options.push_back({automation_variable_name(profile, id), id});
  options.push_back({"New counter", fresh_id("counter", known, {form_counter(form)}, graph)});
  return options;
}

SentenceOptions timer_options(const core::GameProfile &profile, const Graph &graph,
                              const SimpleForm &form) {
  SentenceOptions options;
  for (const auto &id : known_timers(profile, graph))
    options.push_back({automation_timer_name(profile, id), id});
  options.push_back({"New timer", new_timer(profile, graph, form)});
  return options;
}

SimpleTrigger new_trigger(const core::GameProfile &profile, const Graph &graph,
                          const std::size_t kind) {
  switch (kind) {
  case 1:
    return CooldownReadyTrigger{sole_id(cooldown_options(profile))};
  case 2:
    return SessionStartedTrigger{};
  case 3: {
    const auto known = known_timers(profile, graph);
    return TimerFiredTrigger{known.size() == 1U ? known.front() : std::string{}};
  }
  default:
    return InputPressedTrigger{};
  }
}

SimpleAction new_action(const core::GameProfile &profile, const Graph &graph,
                        const SimpleForm &form, const std::size_t kind) {
  switch (kind) {
  case 1: {
    const auto options = variable_options(profile, graph);
    return set_action(graph, sole_id(options), AutomationValue(true));
  }
  case 2:
    return TriggerCooldownAction{sole_id(cooldown_options(profile))};
  case 3:
    return ResetCooldownAction{sole_id(cooldown_options(profile))};
  case 4:
    return ShowPanelAction{sole_id(panel_options(profile)), true, 2s};
  case 5: // Without a timer to restart, the action can only mean a new one.
    return StartTimerAction{sole_id(timer_options(profile, graph, form)), 5s, false};
  default:
    return AddToVariableAction{sole_id(counter_options(profile, graph, form))};
  }
}

SetVariableAction set_action(const Graph &graph, std::string variable_id,
                             const AutomationValue &old) {
  const auto *target = variable(graph, variable_id);
  const auto type = target == nullptr ? AutomationValueType::boolean : target->type;
  const bool fits = core::automation_value_type_compatible(core::value_type(old), type);
  return {std::move(variable_id), fits ? old : starting_value(type)};
}

std::string sentence_text(const core::GameProfile &profile, const Graph &graph,
                          const SimpleForm &form, const bool number_known) {
  const auto named = [](const std::string &id, const auto &name) {
    return id.empty() ? std::string(blank) : name(id);
  };
  const auto cooldown = [&](const std::string &id) {
    return named(id, [&](const auto &known) { return cooldown_name(profile, known); });
  };
  const auto timers = known_timers(profile, graph);
  const auto timer = [&](const std::string &id) {
    return named(id, [&](const auto &known) {
      return std::ranges::find(timers, known) == timers.end()
                 ? std::string("a new timer")
                 : "timer " + automation_timer_name(profile, known);
    });
  };
  const auto counters = known_counters(profile, graph);
  const auto counter = [&](const std::string &id) {
    return named(id, [&](const auto &known) {
      return std::ranges::find(counters, known) == counters.end()
                 ? std::string("a new counter")
                 : automation_variable_name(profile, known);
    });
  };
  const auto value = [&](const AutomationValue &known) {
    return number_known ? automation_value_text(known) : std::string(blank);
  };
  const auto seconds = [&](const core::Milliseconds known) {
    return number_known ? automation_seconds_text(known) : std::string(blank);
  };

  std::string text = "When ";
  if (const auto *input = std::get_if<InputPressedTrigger>(&form.trigger))
    text += (input->input.code == 0U ? blank : token_label(input->input, profile)) + " is pressed";
  else if (const auto *ready = std::get_if<CooldownReadyTrigger>(&form.trigger))
    text += cooldown(ready->cooldown_id) + " is ready";
  else if (const auto *fired = std::get_if<TimerFiredTrigger>(&form.trigger))
    text += timer(fired->timer_id) + " fires";
  else
    text += "the session starts";
  text += ", ";
  if (const auto *add = std::get_if<AddToVariableAction>(&form.action))
    text += "add " + value(add->amount) + " to " + counter(add->variable_id);
  else if (const auto *set = std::get_if<SetVariableAction>(&form.action))
    text += "set " +
            named(set->variable_id,
                  [&](const auto &id) { return automation_variable_name(profile, id); }) +
            " to " + value(set->value);
  else if (const auto *trigger = std::get_if<TriggerCooldownAction>(&form.action))
    text += "trigger " + cooldown(trigger->cooldown_id);
  else if (const auto *reset = std::get_if<ResetCooldownAction>(&form.action))
    text += "reset " + cooldown(reset->cooldown_id);
  else if (const auto *show = std::get_if<ShowPanelAction>(&form.action))
    text +=
        (show->visible ? "show " : "hide ") +
        named(show->panel_id, [&](const auto &id) { return automation_panel_name(profile, id); }) +
        (show->duration || !number_known
             ? " for " + seconds(show->duration.value_or(core::Milliseconds{}))
             : std::string(" until changed"));
  else if (const auto *start = std::get_if<StartTimerAction>(&form.action))
    text += "start " + timer(start->timer_id) + (start->repeating ? ", every " : " for ") +
            seconds(start->interval);
  return text + ".";
}

std::variant<ItemSentence, std::string> item_sentence(const core::GameProfile &profile,
                                                      const Graph &graph, const core::Panel &panel,
                                                      const core::OverlayItem &item) {
  SimpleForm form;
  if (std::holds_alternative<core::CounterItem>(item.content)) {
    const auto found = counter_variable(graph, item);
    if (const auto *refusal = std::get_if<std::string>(&found)) return *refusal;
    const auto &counter = std::get<CounterVariable>(found);
    if (!counter.exists && !usable_variable(counter.id))
      return "This counter reads \"" + counter.id +
             "\", which an automation cannot use as a name. Choose another variable for the "
             "counter.";
    form.action = AddToVariableAction{counter.id};
  } else if (const auto *timer = std::get_if<core::AutomationTimerItem>(&item.content)) {
    form.action = StartTimerAction{timer->timer_id, 5s, false};
  } else if (const auto *indicator = std::get_if<core::IndicatorItem>(&item.content)) {
    if (variable(graph, indicator->variable) == nullptr)
      return "This indicator reads \"" + indicator->variable +
             "\", which no automation declares. Choose another variable for the indicator.";
    form.action = set_action(graph, indicator->variable, AutomationValue(true));
  } else if (std::holds_alternative<core::InputItem>(item.content)) {
    return std::string("A key or button item shows what you press. Automations cannot change it.");
  } else {
    const auto *cooldown = std::get_if<core::CooldownItem>(&item.content);
    const auto *active = std::get_if<core::CooldownActiveTimerItem>(&item.content);
    if (cooldown == nullptr && active == nullptr)
      return std::string("This item kind is kept as it is and cannot be automated here.");
    form.trigger =
        CooldownReadyTrigger{cooldown != nullptr ? cooldown->cooldown_id : active->cooldown_id};
    form.action = ShowPanelAction{panel.id, true, 2s};
  }
  return ItemSentence{.form = std::move(form), .name = item_display_name(profile, item)};
}

int sentence_home(const Graph &graph, const SimpleForm &form) {
  if (!graph) return -1;
  const auto wanted = build_simple_rule({}, form, std::nullopt).actions.front();
  const auto *spec = core::automation_action_spec(wanted.kind);
  const auto acts_on_it = [&](const core::AutomationRule &rule) {
    return std::ranges::any_of(rule.actions, [&](const core::AutomationAction &action) {
      const auto *other = core::automation_action_spec(action.kind);
      return spec != nullptr && other != nullptr && action.target == wanted.target &&
             (other->target == spec->target ||
              (spec->domain == other->domain &&
               spec->domain == core::AutomationEffectDomain::internal));
    });
  };
  const auto found = std::ranges::find_if(graph->automations, [&](const auto &automation) {
    return automation.enabled && std::ranges::any_of(automation.rules, acts_on_it);
  });
  return found == graph->automations.end() ? -1
                                           : static_cast<int>(found - graph->automations.begin());
}

WiringLine wiring_line(const std::vector<WiringWarning> &warnings, const AutomationSelection shown,
                       const bool current) {
  WiringLine line;
  std::vector<AutomationSelection> others;
  for (const auto &warning : warnings) {
    const AutomationSelection place{static_cast<int>(warning.automation),
                                    static_cast<int>(warning.rule), -1};
    if (place.automation != shown.automation || place.rule != shown.rule) {
      if (std::ranges::find(others, place) == others.end()) others.push_back(place);
    } else if (current) {
      if (!line.text.empty()) line.text += '\n';
      line.text += warning.text;
      if (!line.binding) line.binding = warning.binding;
    }
  }
  if (line.text.empty() && !others.empty()) {
    line.text = others.size() == 1U ? "Another rule needs a look."
                                    : std::to_string(others.size()) + " other rules need a look.";
    line.other_rule = others.front();
  }
  return line;
}

} // namespace layerc::editor
