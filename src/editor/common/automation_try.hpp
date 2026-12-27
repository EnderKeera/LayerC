#pragma once

#include "automation_simple.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <variant>

namespace layerc::editor {

// The rule's target before and after the sample event.
struct TriedVariable {
  layerc::core::AutomationValue before, after;
};
struct TriedCooldown {
  layerc::core::CooldownState before, after;
};
struct TriedPanel {
  // The winning visibility override; none leaves the panel to its own rules.
  std::optional<bool> before, after;
};
struct TriedTimer {
  std::optional<layerc::core::AutomationTimer> before, after;
};
using TriedChange =
    std::variant<std::monostate, TriedVariable, TriedCooldown, TriedPanel, TriedTimer>;

enum class TryOutcome : std::uint8_t {
  changed,
  unchanged, // it ran, or another rule or setting kept it from acting
  rejected,  // the simulator refused the graph, the event or the action
};

struct TryResult {
  TryOutcome outcome{TryOutcome::rejected};
  std::string text; // one line for the user
  layerc::core::AutomationEvent event;
  TriedChange change;
};

// The event that starts the form's rule. For "timer fired" and "cooldown
// ready" it is that event itself: it does not show that the timer or the
// cooldown would get there.
[[nodiscard]] layerc::core::AutomationEvent sample_event(const SimpleTrigger &trigger);

// Runs the selected simple rule of a draft graph in the simulator: a new
// session with default values, then the sample event. No clock, no input and
// no LayerD.
[[nodiscard]] TryResult try_simple_rule(const layerc::core::GameProfile &profile,
                                        const std::optional<layerc::core::AutomationProfile> &graph,
                                        AutomationSelection selection);

} // namespace layerc::editor
