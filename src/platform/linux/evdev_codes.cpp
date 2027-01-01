#include "evdev_codes.hpp"

#include <linux/input-event-codes.h>

namespace layerc::platform {
namespace {
struct KeyScanCode {
  std::uint16_t key;
  std::uint16_t scan_code;
};
// Keys whose Linux code differs from their scan code. Pause shares 0x45 with Num
// Lock, and the menu key of a PC keyboard is KEY_COMPOSE, as on X11.
constexpr KeyScanCode renumbered_keys[] = {
    {KEY_F13, 0x64},        {KEY_F14, 0x65},         {KEY_F15, 0x66},         {KEY_F16, 0x67},
    {KEY_F17, 0x68},        {KEY_F18, 0x69},         {KEY_F19, 0x6A},         {KEY_F20, 0x6B},
    {KEY_F21, 0x6C},        {KEY_F22, 0x6D},         {KEY_F23, 0x6E},         {KEY_F24, 0x76},
    {KEY_PAUSE, 0x45},      {KEY_KPENTER, 0xE01C},   {KEY_RIGHTCTRL, 0xE01D}, {KEY_KPSLASH, 0xE035},
    {KEY_SYSRQ, 0xE037},    {KEY_RIGHTALT, 0xE038},  {KEY_HOME, 0xE047},      {KEY_UP, 0xE048},
    {KEY_PAGEUP, 0xE049},   {KEY_LEFT, 0xE04B},      {KEY_RIGHT, 0xE04D},     {KEY_END, 0xE04F},
    {KEY_DOWN, 0xE050},     {KEY_PAGEDOWN, 0xE051},  {KEY_INSERT, 0xE052},    {KEY_DELETE, 0xE053},
    {KEY_LEFTMETA, 0xE05B}, {KEY_RIGHTMETA, 0xE05C}, {KEY_COMPOSE, 0xE05D},
};
} // namespace

std::optional<std::uint16_t> evdev_key_to_scan_code(const std::uint16_t key) noexcept {
  // Linux numbers the main block, F1-F12 and the keypad by their scan codes.
  if ((key >= KEY_ESC && key <= KEY_KPDOT) || (key >= KEY_102ND && key <= KEY_F12)) return key;
  for (const auto &entry : renumbered_keys)
    if (entry.key == key) return entry.scan_code;
  return std::nullopt;
}

std::optional<std::uint16_t> evdev_button_to_mouse_code(const std::uint16_t button) noexcept {
  switch (button) {
  case BTN_LEFT:
    return 1;
  case BTN_RIGHT:
    return 2;
  case BTN_MIDDLE:
    return 3;
  case BTN_SIDE:
  case BTN_BACK:
    return 4;
  case BTN_EXTRA:
  case BTN_FORWARD:
    return 5;
  default:
    return std::nullopt;
  }
}

std::optional<std::uint16_t> evdev_button_to_controller_code(const std::uint16_t button,
                                                             const std::uint16_t vendor) noexcept {
  constexpr std::uint16_t sony = 0x054C;
  constexpr std::uint16_t nintendo = 0x057E;
  const bool by_label = vendor != 0 && vendor != sony && vendor != nintendo;
  switch (button) {
  case BTN_DPAD_UP:
    return 1;
  case BTN_DPAD_DOWN:
    return 2;
  case BTN_DPAD_LEFT:
    return 3;
  case BTN_DPAD_RIGHT:
    return 4;
  case BTN_START:
    return 5;
  case BTN_SELECT:
    return 6;
  case BTN_THUMBL:
    return 7;
  case BTN_THUMBR:
    return 8;
  case BTN_TL:
    return 9;
  case BTN_TR:
    return 10;
  case BTN_MODE:
    return 11;
  case BTN_SOUTH:
    return 13;
  case BTN_EAST:
    return 14;
  case BTN_WEST:
    return by_label ? 16 : 15;
  case BTN_NORTH:
    return by_label ? 15 : 16;
  case BTN_TL2:
    return 17;
  case BTN_TR2:
    return 18;
  default:
    return std::nullopt;
  }
}
} // namespace layerc::platform
