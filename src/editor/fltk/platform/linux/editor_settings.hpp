#pragma once

#include "kit/text_scale.hpp"

#include <optional>
#include <utility>

namespace layerc::editor {

// A missing settings file returns the default silently. A load failure returns
// nullopt so startup can warn. Neither case writes the file.
[[nodiscard]] std::optional<int> read_linux_text_scale();

[[nodiscard]] inline kit::TextScaleShortcuts start_editor_text_scale(kit::TextScaleShortcuts::Reporter report) {
  return kit::TextScaleShortcuts(std::move(report), read_linux_text_scale());
}

} // namespace layerc::editor
