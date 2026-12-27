#include "automation_pending.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace core = layerc::core;

AutomationSelection locate_pending(const AutomationPendingBase &base,
                                   const std::optional<core::AutomationProfile> &graph) {
  const auto was = clamp_selection(base.graph, base.selection);
  if (was.automation < 0 || !graph) return {};
  const auto &before = base.graph->automations[static_cast<std::size_t>(was.automation)];
  const auto item =
      std::ranges::find(graph->automations, before.id, &core::AutomationDefinition::id);
  if (item == graph->automations.end()) return {};
  AutomationSelection now{static_cast<int>(item - graph->automations.begin()), -1, -1};
  if (was.rule < 0) return now;

  const auto &old_rule = before.rules[static_cast<std::size_t>(was.rule)];
  const auto rule = std::ranges::find(item->rules, old_rule.id, &core::AutomationRule::id);
  if (rule == item->rules.end()) return now;
  now.rule = static_cast<int>(rule - item->rules.begin());
  if (was.action < 0) return now;

  // Actions have no ID: keep the position only while it still holds the same
  // kind and target, else follow the one identical action.
  const auto index = static_cast<std::size_t>(was.action);
  const auto &old_action = old_rule.actions[index];
  if (rule->actions.size() == old_rule.actions.size() &&
      rule->actions[index].kind == old_action.kind &&
      rule->actions[index].target == old_action.target)
    now.action = was.action;
  else if (std::ranges::count(rule->actions, old_action) == 1)
    now.action =
        static_cast<int>(std::ranges::find(rule->actions, old_action) - rule->actions.begin());
  return now;
}

bool automation_fields_pending(const AutomationPendingBase &base,
                               const AutomationPendingFields &typed) {
  const auto was = clamp_selection(base.graph, base.selection);
  if (was.automation < 0) return false;
  const auto &before = base.graph->automations[static_cast<std::size_t>(was.automation)];
  return typed.name != before.name || typed.enabled != before.enabled;
}

bool node_fields_pending(const AutomationPendingBase &base, const AutomationPendingFields &typed) {
  const auto was = clamp_selection(base.graph, base.selection);
  if (was.rule < 0) return false;
  const auto old = automation_node_fields(*base.graph, was);
  const auto &now = typed.node;
  return now.rule_id != old.rule_id || now.event_index != old.event_index ||
         now.source_filter != old.source_filter || now.priority != old.priority ||
         now.action_kind_index != old.action_kind_index || now.target != old.target ||
         now.value != old.value || now.repeating != old.repeating;
}

std::optional<std::string> merge_automation_fields(std::optional<core::AutomationProfile> &graph,
                                                   const AutomationPendingBase &base,
                                                   const AutomationPendingFields &typed) {
  const auto was = clamp_selection(base.graph, base.selection);
  if (was.automation < 0) return "Select an automation first.";
  const auto now = locate_pending(base, graph);
  if (now.automation < 0)
    return "The automation these changes were typed for is no longer in the profile.";
  const auto &before = base.graph->automations[static_cast<std::size_t>(was.automation)];
  auto &item = graph->automations[static_cast<std::size_t>(now.automation)];
  if (typed.name != before.name) item.name = typed.name;
  if (typed.enabled != before.enabled) item.enabled = typed.enabled;
  return std::nullopt;
}

void accept_automation_fields(AutomationPendingBase &base, const AutomationPendingFields &typed) {
  const auto was = clamp_selection(base.graph, base.selection);
  if (was.automation < 0) return;
  auto &item = base.graph->automations[static_cast<std::size_t>(was.automation)];
  item.name = typed.name;
  item.enabled = typed.enabled;
}

void follow_automation_fields(AutomationPendingBase &base, AutomationPendingFields &typed,
                              const std::optional<core::AutomationProfile> &graph) {
  const auto was = clamp_selection(base.graph, base.selection);
  const auto now = locate_pending(base, graph);
  if (was.automation < 0 || now.automation < 0) return;
  auto &before = base.graph->automations[static_cast<std::size_t>(was.automation)];
  const auto &item = graph->automations[static_cast<std::size_t>(now.automation)];
  if (typed.name == before.name) typed.name = before.name = item.name;
  if (typed.enabled == before.enabled) typed.enabled = before.enabled = item.enabled;
}

std::optional<std::string> merge_pending_fields(std::optional<core::AutomationProfile> &graph,
                                                const AutomationPendingBase &base,
                                                const AutomationPendingFields &typed) {
  if (auto refusal = merge_automation_fields(graph, base, typed)) return refusal;
  const auto was = clamp_selection(base.graph, base.selection);
  const auto now = locate_pending(base, graph);
  if ((was.rule >= 0 && now.rule < 0) || (was.action >= 0 && now.action < 0))
    return "The rule or action these changes were typed for was changed or removed.";

  if (now.rule < 0) return std::nullopt;

  const auto old = automation_node_fields(*base.graph, was);
  auto fields = automation_node_fields(*graph, now);
  const auto take = [](auto &current, const auto &text, const auto &original) {
    if (text != original) current = text;
  };
  take(fields.rule_id, typed.node.rule_id, old.rule_id);
  take(fields.event_index, typed.node.event_index, old.event_index);
  take(fields.source_filter, typed.node.source_filter, old.source_filter);
  take(fields.priority, typed.node.priority, old.priority);
  take(fields.action_kind_index, typed.node.action_kind_index, old.action_kind_index);
  take(fields.target, typed.node.target, old.target);
  take(fields.value, typed.node.value, old.value);
  take(fields.repeating, typed.node.repeating, old.repeating);
  return apply_automation_node_fields(*graph, now, fields,
                                      fields.value == advanced_expression_text);
}

std::optional<std::string> replace_with_pending_json(std::optional<core::AutomationProfile> &graph,
                                                     const AutomationPendingBase &base,
                                                     const core::GameProfile &profile,
                                                     const std::string_view text,
                                                     JsonErrorLocation &json_error) {
  auto parsed = core::parse_automation_profile_json(text, profile);
  if (const auto *failure = std::get_if<core::AutomationError>(&parsed)) {
    json_error = locate_json_error(text, *failure);
    return "Invalid automation JSON: " + json_error.message;
  }
  auto &replacement = std::get<core::AutomationProfile>(parsed);
  if (graph != base.graph && graph != replacement)
    return "The automation changed after this JSON was typed. "
           "Reverse that change, or discard the JSON.";
  graph = std::move(replacement);
  return std::nullopt;
}

} // namespace layerc::editor
