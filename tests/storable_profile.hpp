#pragma once

#include "layerc/core/profile.hpp"

#include <chrono>
#include <utility>

namespace layerc::test {

// `profile` with the cooldown, panel and binding that every stored profile
// needs. A store with a base file that cannot be parsed has no owner for state.
[[nodiscard]] inline core::GameProfile
storable_profile(core::GameProfile profile) {
  if (profile.cooldowns.empty())
    profile.cooldowns.push_back({.id = "stored",
                                 .name = "Stored",
                                 .duration = std::chrono::seconds{5}});
  const auto &cooldown = profile.cooldowns.front().id;
  if (profile.panels.empty())
    profile.panels.push_back({.id = "stored",
                              .name = "Stored",
                              .bar = {},
                              .cooldown_ids = {cooldown}});
  if (profile.bindings.empty())
    profile.bindings.push_back(
        {.cooldown_id = cooldown,
         .chord = {{{core::InputDevice::keyboard, 88, 0}}}});
  return profile;
}

} // namespace layerc::test
