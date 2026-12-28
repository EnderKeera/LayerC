#pragma once

#include "test_support.hpp"

#include "layerc/core/cooldown_engine.hpp"
#include "layerc/core/cue_tracker.hpp"

#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace layerc::test {

[[nodiscard]] inline core::CooldownDefinition
cue_cooldown(std::string id, const core::Milliseconds duration, const std::uint32_t charges = 1,
             const core::RecoveryMode recovery = core::RecoveryMode::single,
             const core::RetriggerPolicy retrigger = core::RetriggerPolicy::ignore) {
  core::CooldownDefinition result;
  result.id = id;
  result.name = std::move(id);
  result.duration = duration;
  result.max_charges = charges;
  result.recovery = recovery;
  result.retrigger = retrigger;
  return result;
}

[[nodiscard]] inline core::CooldownGroup cue_pool(std::vector<std::string> members,
                                                  const core::Milliseconds duration) {
  core::CooldownGroup result;
  result.id = "pool";
  result.name = "Pool";
  result.mode = core::CooldownGroupMode::shared_pool;
  result.cooldown_ids = std::move(members);
  result.duration = duration;
  return result;
}

[[nodiscard]] inline core::CueDefinition cue_at(const core::CueAnchor anchor,
                                                const core::Milliseconds offset,
                                                const std::optional<core::Milliseconds> length,
                                                const double pitch = 880.0) {
  core::CueDefinition result;
  result.anchor = anchor;
  result.offset = offset;
  result.length = length;
  result.shape.pitch_hz = result.shape.pitch_end_hz = pitch;
  return result;
}

} // namespace layerc::test
