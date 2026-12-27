#pragma once

#include "layerc/core/automation.hpp"
#include "layerc/core/profile.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace layerc::editor {

enum class WiringKind : std::uint8_t {
  double_trigger,
  orphan_timer,
};

// A rule that is valid but does something its author probably did not mean.
// Never blocks saving; a doubtful case gives no warning.
struct WiringWarning {
  WiringKind kind{};
  std::size_t automation{};
  std::size_t rule{};
  std::optional<std::size_t> binding; // in the profile's bindings
  std::string text;                   // state, consequence, fix
};

// In rule order. Rules of disabled automations never run, so they have none.
[[nodiscard]] std::vector<WiringWarning>
automation_wiring(const layerc::core::GameProfile &profile,
                  const std::optional<layerc::core::AutomationProfile> &graph);

} // namespace layerc::editor
