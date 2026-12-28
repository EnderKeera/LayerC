#pragma once

#include "automation_graph.hpp"
#include "layerc/core/automation.hpp"
#include "layerc/core/profile.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace layerc::editor {

// One automation rule as a sentence: one trigger, one action, literal values.
// Every other rule stays in the fields and Advanced JSON, and nothing here
// rewrites it.

struct InputPressedTrigger {
  layerc::core::InputToken input; // code 0: not chosen yet
  bool operator==(const InputPressedTrigger &) const = default;
};
struct CooldownReadyTrigger {
  std::string cooldown_id;
  bool operator==(const CooldownReadyTrigger &) const = default;
};
struct SessionStartedTrigger {
  bool operator==(const SessionStartedTrigger &) const = default;
};
struct TimerFiredTrigger {
  std::string timer_id;
  bool operator==(const TimerFiredTrigger &) const = default;
};
using SimpleTrigger = std::variant<InputPressedTrigger, CooldownReadyTrigger, SessionStartedTrigger,
                                   TimerFiredTrigger>;

struct AddToVariableAction {
  std::string variable_id;
  layerc::core::AutomationValue amount{std::int64_t{1}}; // integer or number
  bool operator==(const AddToVariableAction &) const = default;
};
struct SetVariableAction {
  std::string variable_id;
  layerc::core::AutomationValue value{false}; // boolean, integer, number or duration
  bool operator==(const SetVariableAction &) const = default;
};
struct TriggerCooldownAction {
  std::string cooldown_id;
  bool operator==(const TriggerCooldownAction &) const = default;
};
struct ResetCooldownAction {
  std::string cooldown_id;
  bool operator==(const ResetCooldownAction &) const = default;
};
struct ShowPanelAction {
  std::string panel_id;
  bool visible{true};
  std::optional<layerc::core::Milliseconds> duration; // none: until changed
  bool operator==(const ShowPanelAction &) const = default;
};
struct StartTimerAction {
  std::string timer_id;
  layerc::core::Milliseconds interval{};
  bool repeating{};
  bool operator==(const StartTimerAction &) const = default;
};
using SimpleAction = std::variant<AddToVariableAction, SetVariableAction, TriggerCooldownAction,
                                  ResetCooldownAction, ShowPanelAction, StartTimerAction>;

struct SimpleForm {
  SimpleTrigger trigger;
  SimpleAction action;
  bool operator==(const SimpleForm &) const = default;
};

// Field ranges. A stored value outside them keeps its rule out of the form.
inline constexpr std::int64_t simple_number_limit = 1'000'000'000;
inline constexpr layerc::core::Milliseconds min_simple_timer =
    layerc::core::min_automation_timer_interval;
inline constexpr layerc::core::Milliseconds max_simple_duration =
    layerc::core::max_cooldown_duration;

enum class NotSimple : std::uint8_t {
  event,
  any_source,
  source,
  condition,
  action_count,
  action,
  expression,
  item,
  property,
  value_type,
  value_range,
};
// One sentence for the user.
[[nodiscard]] std::string_view not_simple_text(NotSimple reason) noexcept;

using SimpleFormResult = std::variant<SimpleForm, NotSimple>;
[[nodiscard]] SimpleFormResult recognize_simple_rule(const layerc::core::AutomationRule &rule);

// Names and values as the sentence, its lists and Try it write them. A variable
// or a timer takes the label of an item that shows it, else its id.
[[nodiscard]] std::string automation_variable_name(const layerc::core::GameProfile &profile,
                                                   const std::string &id);
[[nodiscard]] std::string automation_timer_name(const layerc::core::GameProfile &profile,
                                                const std::string &id);
[[nodiscard]] std::string automation_panel_name(const layerc::core::GameProfile &profile,
                                                const std::string &id);
[[nodiscard]] std::string automation_seconds_text(layerc::core::Milliseconds duration);
[[nodiscard]] std::string automation_value_text(const layerc::core::AutomationValue &value);

// The input an inputPressed source names; none for an axis or a text no input
// produces.
[[nodiscard]] std::optional<layerc::core::InputToken> input_source_token(std::string_view source);

// The first blank that is empty or out of range, as a sentence for the user.
[[nodiscard]] std::optional<std::string> simple_form_problem(const SimpleForm &form);

// The original with only the changed blanks written, so an unchanged form gives
// back an equal rule. Nothing when the original is not simple. The graph names
// the override of a newly chosen panel.
[[nodiscard]] std::optional<layerc::core::AutomationRule>
apply_simple_form(const layerc::core::AutomationRule &original, const SimpleForm &form,
                  const std::optional<layerc::core::AutomationProfile> &graph);
[[nodiscard]] layerc::core::AutomationRule
build_simple_rule(std::string rule_id, const SimpleForm &form,
                  const std::optional<layerc::core::AutomationProfile> &graph);

// The variable a counter item reads. When it does not exist yet, adding the
// rule creates it.
struct CounterVariable {
  std::string id;
  layerc::core::AutomationValueType type{layerc::core::AutomationValueType::integer};
  bool exists{};
};
[[nodiscard]] std::variant<CounterVariable, std::string>
counter_variable(const std::optional<layerc::core::AutomationProfile> &graph,
                 const layerc::core::OverlayItem &item);

// Graph edits like those in automation_graph.hpp. Both also declare the
// variable the action names if it is missing, starting at zero or off, and
// write the number as that variable's type.
//
// Adds to the selected automation, or to a new one when none is selected.
[[nodiscard]] AutomationEditResult
add_simple_rule(const layerc::core::GameProfile &profile,
                std::optional<layerc::core::AutomationProfile> &graph,
                AutomationSelection selection, const SimpleForm &form);
// Applies the form to the selected rule.
[[nodiscard]] AutomationEditResult
edit_simple_rule(std::optional<layerc::core::AutomationProfile> &graph,
                 AutomationSelection selection, const SimpleForm &form);

} // namespace layerc::editor
