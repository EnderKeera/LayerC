#pragma once

#include <array>
#include <cstdint>

namespace layerc::editor {

inline constexpr int default_editor_text_scale = 100;
inline constexpr std::array text_scale_choices{90, 100, 115, 130};

[[nodiscard]] constexpr int normalize_editor_text_scale(std::uint32_t percent) noexcept {
  for (const int choice : text_scale_choices)
    if (percent == static_cast<std::uint32_t>(choice)) return choice;
  return default_editor_text_scale;
}

} // namespace layerc::editor
