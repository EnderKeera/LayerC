#pragma once

#include "automation_simple.hpp"
#include "automation_wiring.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace layerc::editor {

// The words and lists around a sentence rule, without FLTK. Ids never reach the
// user unless they are the only name a thing has.

// One entry of a blank's list. An entry with no id stands for "not chosen yet".
struct SentenceOption {
  std::string label;
  std::string id; // for an input, its rule source
};
using SentenceOptions = std::vector<SentenceOption>;

[[nodiscard]] SentenceOptions input_options(const layerc::core::GameProfile &profile,
                                            const layerc::core::InputToken &chosen);
[[nodiscard]] SentenceOptions cooldown_options(const layerc::core::GameProfile &profile);
[[nodiscard]] SentenceOptions panel_options(const layerc::core::GameProfile &profile);
[[nodiscard]] SentenceOptions
variable_options(const layerc::core::GameProfile &profile,
                 const std::optional<layerc::core::AutomationProfile> &graph);
// Both end with a new one, under a free id or the one the form already took.
[[nodiscard]] SentenceOptions
counter_options(const layerc::core::GameProfile &profile,
                const std::optional<layerc::core::AutomationProfile> &graph,
                const SimpleForm &form);
[[nodiscard]] SentenceOptions
timer_options(const layerc::core::GameProfile &profile,
              const std::optional<layerc::core::AutomationProfile> &graph, const SimpleForm &form);

// The form after the user picks a trigger or an action by its place in the
// list: the new blanks are empty, or hold the only choice there is.
inline constexpr std::string_view simple_trigger_labels[]{
    "An input is pressed", "A cooldown is ready", "The session starts", "A timer fires"};
inline constexpr std::string_view simple_action_labels[]{"Add to a counter",     "Set a variable",
                                                         "Trigger a cooldown",   "Reset a cooldown",
                                                         "Show or hide a panel", "Start a timer"};
[[nodiscard]] SimpleTrigger new_trigger(const layerc::core::GameProfile &profile,
                                        const std::optional<layerc::core::AutomationProfile> &graph,
                                        std::size_t kind);
[[nodiscard]] SimpleAction new_action(const layerc::core::GameProfile &profile,
                                      const std::optional<layerc::core::AutomationProfile> &graph,
                                      const SimpleForm &form, std::size_t kind);
// A value of the variable's own type; the old value when that still fits.
[[nodiscard]] SetVariableAction
set_action(const std::optional<layerc::core::AutomationProfile> &graph, std::string variable_id,
           const layerc::core::AutomationValue &old);

// "When E is pressed, add 1 to Attempts." An empty blank reads as "…", and so
// does the number while its text is not one.
[[nodiscard]] std::string sentence_text(const layerc::core::GameProfile &profile,
                                        const std::optional<layerc::core::AutomationProfile> &graph,
                                        const SimpleForm &form, bool number_known = true);

// What "Automate..." starts for a panel item: counters, timers and indicators
// fill in the action, and a cooldown shows its panel when it is ready.
struct ItemSentence {
  SimpleForm form;
  std::string name; // for a new automation
};
[[nodiscard]] std::variant<ItemSentence, std::string>
item_sentence(const layerc::core::GameProfile &profile,
              const std::optional<layerc::core::AutomationProfile> &graph,
              const layerc::core::Panel &panel, const layerc::core::OverlayItem &item);
// The first automation that is on and has a rule that acts on the same thing,
// or -1. A rule added to one that is off would never run.
[[nodiscard]] int sentence_home(const std::optional<layerc::core::AutomationProfile> &graph,
                                const SimpleForm &form);

// The line under a rule: its own warnings, else that other rules have some.
struct WiringLine {
  std::string text;
  std::optional<std::size_t> binding; // of the rule's first warning about one
  std::optional<AutomationSelection> other_rule;
};
// `shown` is the rule on screen. Its warnings count only while they are about
// the text on screen; they never count as another rule's.
[[nodiscard]] WiringLine wiring_line(const std::vector<WiringWarning> &warnings,
                                     AutomationSelection shown, bool current);

} // namespace layerc::editor
