#pragma once

// Names for the keys and buttons a profile binds, shared by LayerE and the
// overlay rows both daemons draw.

#include "layerc/core/types.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace layerc::core {

// The system's name for a scan code in the user's keyboard layout, or empty.
// Null uses the built-in names of a US keyboard.
using KeyNames = std::string (*)(std::uint16_t scan_code);

[[nodiscard]] std::string token_label(const InputToken &token, const GameProfile &profile,
                                      KeyNames names);
// "Left Ctrl + F".
[[nodiscard]] std::string chord_label(const InputChord &chord, const GameProfile &profile,
                                      KeyNames names);
// "Left Shift + C or Mouse button 4" for every binding of the cooldown.
[[nodiscard]] std::string bindings_label(const GameProfile &profile, std::string_view cooldown_id,
                                         KeyNames names);

} // namespace layerc::core
