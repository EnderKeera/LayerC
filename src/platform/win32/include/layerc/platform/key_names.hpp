#pragma once

#include <cstdint>
#include <string>

namespace layerc::platform {

// Windows' name for a scan code (MakeCode | 0xE000) in the current keyboard
// layout; empty when it has none. LayerE and LayerD label keys with it alike.
[[nodiscard]] std::string keyboard_key_name(std::uint16_t scan_code);

} // namespace layerc::platform
