#pragma once

#include <cstdint>
#include <optional>

namespace layerc::platform {

// Linux key code to the profile's physical scan code (MakeCode | 0xE000), the
// result xkb_key_name_to_scan_code gives for the same key on X11. The keyboard
// layout plays no part. Keys that X11 leaves unmapped have no code here either.
[[nodiscard]] std::optional<std::uint16_t> evdev_key_to_scan_code(std::uint16_t key) noexcept;

// Profile mouse codes as button_to_mouse_code gives them on X11: left 1, right
// 2, middle 3, side (back) 4, extra (forward) 5. The input source turns
// REL_WHEEL into 6 (up) and 7 (down).
[[nodiscard]] std::optional<std::uint16_t>
evdev_button_to_mouse_code(std::uint16_t button) noexcept;

// Windows poll_controllers publishes XInput wButtons bit index + 1, then
// left/right triggers as 17/18. Positions count, not printed ABXY labels:
// SOUTH(A)=13, EAST(B)=14, WEST(X)=15, NORTH(Y)=16, TL=9, TR=10,
// TL2=17, TR2=18, SELECT(Back)=6, START=5, THUMBL=7, THUMBR=8,
// DPAD_UP=1, DOWN=2, LEFT=3, RIGHT=4. MODE(Guide)=11 is the reserved
// XInput bit 10; like Windows' bit loop it can be emitted, but current profile
// validation rejects 11/12. Unknown buttons have no mapping.
//
// The kernel names BTN_NORTH and BTN_WEST after positions, and its Sony and
// Nintendo drivers report them so. xpad and the other drivers report the button
// printed X as BTN_X, which is BTN_NORTH, although X is on the left of a pad
// they serve. The USB vendor tells them apart; 0 (unknown) keeps the names.
[[nodiscard]] std::optional<std::uint16_t>
evdev_button_to_controller_code(std::uint16_t button, std::uint16_t vendor = 0) noexcept;

} // namespace layerc::platform
