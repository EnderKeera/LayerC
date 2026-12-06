#pragma once

#include "status_kind.hpp"

namespace layerc::editor { enum class FixedInk : std::uint8_t; }

namespace layerc::editor::kit {

[[nodiscard]] FixedInk status_ink(StatusKind kind) noexcept;

// Draws only the glyph, at the status_glyph metric; the caller owns the text.
void paint_status_glyph(StatusKind kind, int x, int y);

} // namespace layerc::editor::kit
