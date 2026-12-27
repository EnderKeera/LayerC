#include "automation_try.hpp"

#include "automation_simulator.hpp"
#include "panel_items.hpp"

#include "layerc/core/panel_presentation.hpp"

#include <algorithm>
#include <chrono>
#include <utility>
#include <vector>

namespace layerc::editor {
namespace {
namespace core = layerc::core;
using core::AutomationEventKind;

constexpr std::string_view arrow = " \u2192 ";
constexpr std::string_view unchanged_text = "Nothing changed \u2014 ";
constexpr std::string_view rejected_text = "Rejected \u2014 ";

template <typename Items>
std::string name_of(const Items &items, const std::string_view id) {
  const auto found = std::ranges::find_if(items, [&](const auto &item) { return item.id == id; });
  return found == items.end() || found->name.empty() ? std::string(id) : found->name;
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

std::string variable_name(const core::GameProfile &profile, const std::string &id) {
  return item_name(profile, id, [&](const core::OverlayItem &item) {
    const auto *counter = std::get_if<core::CounterItem>(&item.content);
    const auto *indicator = std::get_if<core::IndicatorItem>(&item.content);
    return (counter != nullptr && counter->variable == id) ||
           (indicator != nullptr && indicator->variable == id);
  });
}

std::string timer_name(const core::GameProfile &profile, const std::string &id) {
  return item_name(profile, id, [&](const core::OverlayItem &item) {
    const auto *timer = std::get_if<core::AutomationTimerItem>(&item.content);
    return timer != nullptr && timer->timer_id == id;
  });
}

std::string seconds_text(const core::Milliseconds duration) {
  return core::automation_value_json(
             core::AutomationValue(std::chrono::duration<double>(duration).count())) +
         " s";
}

std::string value_text(const core::AutomationValue &value) {
  if (const auto *on = std::get_if<bool>(&value.storage)) return *on ? "on" : "off";
  if (const auto *duration = std::get_if<core::DurationValue>(&value.storage))
    return seconds_text(duration->value);
  return core::automation_value_json(value);
}

// The target of the action between two simulator steps; one member is used.
struct Reading {
  std::optional<core::AutomationValue> variable;
  std::optional<core::CooldownState> cooldown;
  std::optional<bool> panel_visible;
  std::optional<core::AutomationTimer> timer;
};

template <typename Items, typename Id>
auto find_copy(const Items &items, const std::string &id, Id member) {
  const auto found = std::ranges::find(items, id, member);
  return found == items.end() ? std::nullopt : std::optional(*found);
}

Reading read_target(const core::GameProfile &profile, const AutomationSimulator &simulator,
                    const SimpleAction &action) {
  Reading reading;
  const auto &state = simulator.runtime()->snapshot();
  const auto variable = [&](const std::string &id) {
    if (const auto found = state.variables.find(id); found != state.variables.end())
      reading.variable = found->second;
  };
  const auto cooldown = [&](const std::string &id) {
    reading.cooldown = find_copy(simulator.cooldowns(), id, &core::CooldownState::id);
  };
  if (const auto *add = std::get_if<AddToVariableAction>(&action)) variable(add->variable_id);
  if (const auto *set = std::get_if<SetVariableAction>(&action)) variable(set->variable_id);
  if (const auto *trigger = std::get_if<TriggerCooldownAction>(&action))
    cooldown(trigger->cooldown_id);
  if (const auto *reset = std::get_if<ResetCooldownAction>(&action)) cooldown(reset->cooldown_id);
  if (const auto *start = std::get_if<StartTimerAction>(&action))
    reading.timer = find_copy(state.timers, start->timer_id, &core::AutomationTimer::id);
  if (const auto *show = std::get_if<ShowPanelAction>(&action))
    if (const auto panel = find_copy(profile.panels, show->panel_id, &core::Panel::id))
      reading.panel_visible =
          core::resolve_panel_overrides(*panel, state.overlay_overrides).visible;
  return reading;
}

void unchanged(TryResult &result, const std::string_view reason) {
  result.outcome = TryOutcome::unchanged;
  result.text = std::string(unchanged_text) + std::string(reason);
}
void changed(TryResult &result, std::string text) {
  result.outcome = TryOutcome::changed;
  result.text = std::move(text);
}

void describe_variable(TryResult &result, const std::string &name, const Reading &before,
                       const Reading &after) {
  if (!before.variable || !after.variable) return;
  result.change = TriedVariable{*before.variable, *after.variable};
  if (*before.variable == *after.variable)
    unchanged(result, name + " is still " + value_text(*after.variable) + ".");
  else
    changed(result, name + ": " + value_text(*before.variable) + std::string(arrow) +
                        value_text(*after.variable));
}

std::string_view readiness(const core::CooldownState &state) {
  return core::cooldown_ready(state) ? "ready" : "on cooldown";
}

void describe_cooldown(TryResult &result, const std::string &name, const Reading &before,
                       const Reading &after) {
  if (!before.cooldown || !after.cooldown) return;
  const auto &from = *before.cooldown;
  const auto &to = *after.cooldown;
  result.change = TriedCooldown{from, to};
  if (from.available_charges != to.available_charges && to.max_charges > 1U)
    changed(result, name + " charges: " + std::to_string(from.available_charges) +
                        std::string(arrow) + std::to_string(to.available_charges));
  else if (core::cooldown_ready(from) != core::cooldown_ready(to))
    changed(result, name + ": " + std::string(readiness(from)) + std::string(arrow) +
                        std::string(readiness(to)));
  else if (from.next_charge_at != to.next_charge_at)
    changed(result, name + ": cooldown restarted");
  else
    unchanged(result, name + " is already " + std::string(readiness(to)) + ".");
}

void describe_panel(TryResult &result, const core::GameProfile &profile,
                    const ShowPanelAction &show, const Reading &before, const Reading &after) {
  result.change = TriedPanel{before.panel_visible, after.panel_visible};
  const auto name = name_of(profile.panels, show.panel_id) + " panel";
  const std::string state = show.visible ? "shown" : "hidden";
  if (after.panel_visible != show.visible)
    unchanged(result, "another rule keeps " + name + (show.visible ? " hidden." : " shown."));
  else if (show.duration)
    changed(result, name + ": " + state + " for " + seconds_text(*show.duration));
  else if (before.panel_visible == after.panel_visible)
    unchanged(result, name + " is already " + state + ".");
  else
    changed(result, name + ": " + state + " until changed");
}

void describe_timer(TryResult &result, const std::string &name, const Reading &before,
                    const Reading &after) {
  if (!after.timer) return;
  result.change = TriedTimer{before.timer, after.timer};
  changed(result, name + (before.timer ? ": restarted, fires " : ": started, fires ") +
                      (after.timer->repeating ? "every " : "in ") +
                      seconds_text(after.timer->interval));
}

// Why this automation failed, from its last error in the trace.
std::string fault_text(const core::AutomationRuntime &runtime, const std::string &automation_id) {
  const auto &trace = runtime.trace();
  const auto entry = std::find_if(trace.rbegin(), trace.rend(), [&](const auto &candidate) {
    return candidate.automation_id == automation_id && candidate.phase == "error";
  });
  return entry == trace.rend() ? "the action was refused" : entry->detail;
}
} // namespace

core::AutomationEvent sample_event(const SimpleTrigger &trigger) {
  const auto rule = build_simple_rule({}, {trigger, TriggerCooldownAction{}}, std::nullopt);
  core::AutomationEvent event;
  event.kind = rule.event;
  event.source_id = rule.source_filter;
  if (event.kind == AutomationEventKind::timer_fired)
    event.fields.emplace(core::automation_event_field::late_by,
                         core::AutomationValue(core::DurationValue{}));
  return event;
}

TryResult try_simple_rule(const core::GameProfile &profile,
                          const std::optional<core::AutomationProfile> &graph,
                          AutomationSelection selection) {
  TryResult result;
  selection = clamp_selection(graph, selection);
  if (selection.rule < 0) {
    result.text = "Select a rule first.";
    return result;
  }
  const auto &automation = graph->automations[static_cast<std::size_t>(selection.automation)];
  const auto &rule = automation.rules[static_cast<std::size_t>(selection.rule)];
  const auto recognized = recognize_simple_rule(rule);
  if (const auto *reason = std::get_if<NotSimple>(&recognized)) {
    result.text = not_simple_text(*reason);
    return result;
  }
  const auto &form = std::get<SimpleForm>(recognized);

  result.event = sample_event(form.trigger);
  std::vector<core::AutomationEvent> events;
  if (result.event.kind != AutomationEventKind::session_started)
    events.push_back({.kind = AutomationEventKind::session_started,
                      .timestamp = {},
                      .source_id = {},
                      .origin_token = 1,
                      .fields = {}});
  // Later than the session start, but before any timer that it starts can fire.
  result.event.timestamp = core::TimePoint(std::chrono::milliseconds(events.size()));
  result.event.origin_token = events.size() + 1U;
  events.push_back(result.event);

  AutomationSimulator simulator;
  simulator.load(std::move(events));
  if (auto failed = simulator.reset(automation_graph_json(graph), profile).error) {
    result.text = *std::move(failed);
    return result;
  }
  if (simulator.events().size() > 1U) (void)simulator.step({});
  const auto before = read_target(profile, simulator, form.action);
  (void)simulator.step({});
  const auto after = read_target(profile, simulator, form.action);

  if (simulator.runtime()->health().runtime_faults.contains(automation.id)) {
    result.text =
        std::string(rejected_text) + fault_text(*simulator.runtime(), automation.id) + ".";
    return result;
  }
  const auto &report = *simulator.last_step();
  if (report.rejection) {
    result.text = std::string(rejected_text) + *report.rejection + ".";
    return result;
  }
  const core::EffectOrder order{rule.priority, static_cast<std::size_t>(selection.automation),
                                static_cast<std::size_t>(selection.rule)};
  if (!automation.enabled) {
    unchanged(result, "this automation is off.");
    return result;
  }
  if (std::ranges::none_of(report.effects,
                           [&](const auto &effect) { return effect.order == order; })) {
    unchanged(result, "another rule for this event goes first.");
    return result;
  }
  unchanged(result, "a later step undid it."); // unless the target is there to compare
  if (const auto *add = std::get_if<AddToVariableAction>(&form.action))
    describe_variable(result, variable_name(profile, add->variable_id), before, after);
  else if (const auto *set = std::get_if<SetVariableAction>(&form.action))
    describe_variable(result, variable_name(profile, set->variable_id), before, after);
  else if (const auto *trigger = std::get_if<TriggerCooldownAction>(&form.action))
    describe_cooldown(result, name_of(profile.cooldowns, trigger->cooldown_id), before, after);
  else if (const auto *reset = std::get_if<ResetCooldownAction>(&form.action))
    describe_cooldown(result, name_of(profile.cooldowns, reset->cooldown_id), before, after);
  else if (const auto *show = std::get_if<ShowPanelAction>(&form.action))
    describe_panel(result, profile, *show, before, after);
  else if (const auto *start = std::get_if<StartTimerAction>(&form.action))
    describe_timer(result, timer_name(profile, start->timer_id), before, after);
  return result;
}

} // namespace layerc::editor
