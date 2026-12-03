#pragma once

#include "status_kind.hpp"

namespace layerc::editor::kit {

// Draws only the glyph, at the status_glyph metric; the caller owns the text.
void paint_status_glyph(StatusKind kind, int x, int y);

} // namespace layerc::editor::kit
