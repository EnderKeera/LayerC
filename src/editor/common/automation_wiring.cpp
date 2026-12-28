#include "automation_wiring.hpp"

#include "layerc/core/cooldown_groups.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace layerc::editor {
namespace {
namespace core = layerc::core;
using core::AutomationActionKind;
using core::AutomationEventKind;

// Both platforms report physical keys by scan code, so left and right are
// different tokens and there is no plain Ctrl, Shift or Alt.
bool is_modifier(const core::InputToken &token) {
  constexpr std::array<std::uint16_t, 8> codes{0x1D, 0xE01D, 0x2A,   0x36,
                                               0x38, 0xE038, 0xE05B, 0xE05C};
  return token.device == core::InputDevice::keyboard &&
         std::ranges::find(codes, token.code) != codes.end();
}

// A chord fires on the press that leaves all of it down, whichever input that
// is. Only modifiers held first make it certain which one people press last.
bool completes_chord(const core::InputChord &chord, const std::string_view source) {
  const auto is_source = [&](const core::InputToken &token) {
    return core::input_source_id(token) == source;
  };
  if (std::ranges::count_if(chord.tokens, is_source) != 1) return false;
  return chord.tokens.size() == 1U ||
         std::ranges::all_of(chord.tokens, [&](const core::InputToken &token) {
           return is_modifier(token) != is_source(token);
         });
}

// The rule and the binding trigger at the same instant with separate origins.
// Single recovery ignores the second trigger or restarts to the same time;
// only a cooldown that keeps recharging can spend a second charge.
bool spends_twice(const core::GameProfile &profile, const std::string_view cooldown_id) {
  const auto owner =
      core::CooldownGroupTopology(profile.cooldown_groups).owner(profile.cooldowns, cooldown_id);
  return owner && owner->recovery != core::RecoveryMode::single && owner->max_charges > 1U;
}

// One effect per cooldown survives an event, so another action on it from the
// same press can replace the trigger.
bool trigger_can_lose(const core::AutomationProfile &graph, const std::string_view source,
                      const std::string_view cooldown_id) {
  for (const auto &automation : graph.automations) {
    if (!automation.enabled) continue;
    for (const auto &rule : automation.rules) {
      if (rule.event != AutomationEventKind::input_pressed ||
          (!rule.source_filter.empty() && rule.source_filter != source))
        continue;
      for (const auto &action : rule.actions) {
        const auto *spec = core::automation_action_spec(action.kind);
        if (spec != nullptr && spec->target == core::ActionTargetRole::cooldown &&
            action.kind != AutomationActionKind::trigger_cooldown && action.target == cooldown_id)
          return true;
      }
    }
  }
  return false;
}

std::string double_trigger_text(const core::GameProfile &profile, const core::InputBinding &binding,
                                const std::string_view source) {
  const auto cooldown =
      std::ranges::find(profile.cooldowns, binding.cooldown_id, &core::CooldownDefinition::id);
  std::string text =
      core::source_filter_names_device(source, core::InputDevice::keyboard)      ? "This key "
      : core::source_filter_names_device(source, core::InputDevice::generic_hid) ? "This control "
                                                                                 : "This button ";
  text += binding.chord.tokens.size() == 1U ? "already triggers " : "completes a chord for ";
  text += cooldown->name;
  return text + " \u2014 one press may trigger it twice. Remove the binding or this rule.";
}

// Why no rule can start the timer, or nothing. Timers are shared by the whole
// session: any automation that is on can start one for a rule in another.
std::optional<std::string> orphan_timer_text(const core::AutomationProfile &graph,
                                             const std::string_view timer_id) {
  const core::AutomationDefinition *off{};
  for (const auto &automation : graph.automations) {
    const bool starts = std::ranges::any_of(automation.rules, [&](const auto &rule) {
      return std::ranges::any_of(rule.actions, [&](const auto &action) {
        return action.kind == AutomationActionKind::create_timer && action.target == timer_id;
      });
    });
    if (!starts) continue;
    if (automation.enabled) return std::nullopt;
    if (off == nullptr) off = &automation;
  }
  if (off == nullptr)
    return "No rule starts this timer \u2014 this rule never runs. Add a rule that starts it, or "
           "choose another timer.";
  return "The automation \"" + (off->name.empty() ? off->id : off->name) +
         "\" starts this timer but is off \u2014 this rule never runs. Turn that automation on, or "
         "choose another timer.";
}
} // namespace

std::vector<WiringWarning> automation_wiring(const core::GameProfile &profile,
                                             const std::optional<core::AutomationProfile> &graph) {
  std::vector<WiringWarning> warnings;
  if (!graph) return warnings;
  // A visual trigger can hold back or replace a binding's direct trigger.
  const bool bindings_trigger = std::ranges::none_of(profile.modules, [](const auto &module) {
    return module.kind == core::ProfileModuleKind::visual;
  });
  const core::AutomationExpression always = core::expr::literal(core::AutomationValue(true));
  for (std::size_t a{}; a < graph->automations.size(); ++a) {
    const auto &automation = graph->automations[a];
    if (!automation.enabled) continue;
    for (std::size_t r{}; r < automation.rules.size(); ++r) {
      const auto &rule = automation.rules[r];
      const auto &source = rule.source_filter;
      if (source.empty()) continue;
      if (rule.event == AutomationEventKind::timer_fired)
        if (auto text = orphan_timer_text(*graph, source))
          warnings.push_back({.kind = WiringKind::orphan_timer,
                              .automation = a,
                              .rule = r,
                              .binding = std::nullopt,
                              .text = *std::move(text)});
      if (rule.event != AutomationEventKind::input_pressed || !bindings_trigger ||
          rule.condition != always)
        continue;
      for (std::size_t b{}; b < profile.bindings.size(); ++b) {
        const auto &binding = profile.bindings[b];
        const bool triggers = std::ranges::any_of(rule.actions, [&](const auto &action) {
          return action.kind == AutomationActionKind::trigger_cooldown &&
                 action.target == binding.cooldown_id;
        });
        if (triggers && completes_chord(binding.chord, source) &&
            spends_twice(profile, binding.cooldown_id) &&
            !trigger_can_lose(*graph, source, binding.cooldown_id))
          warnings.push_back({.kind = WiringKind::double_trigger,
                              .automation = a,
                              .rule = r,
                              .binding = b,
                              .text = double_trigger_text(profile, binding, source)});
      }
    }
  }
  return warnings;
}

} // namespace layerc::editor
