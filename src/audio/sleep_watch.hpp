#pragma once

#include "layerc/core/types.hpp"

#include <optional>

namespace layerc::audio {

// Notices sleep without any system notification: one clock counts the time
// the system slept, the other does not, so sleep moves them apart.
class SleepWatch {
public:
  // True when the system slept since the last call.
  [[nodiscard]] bool resumed(const core::Milliseconds with_sleep,
                             const core::Milliseconds without_sleep) noexcept {
    const auto slept = with_sleep - without_sleep;
    const bool grew = slept_ && slept - *slept_ > threshold;
    slept_ = slept;
    return grew;
  }

private:
  // Clear of the clocks' own steps, and shorter than any real sleep.
  static constexpr core::Milliseconds threshold{500};

  std::optional<core::Milliseconds> slept_;
};

} // namespace layerc::audio
