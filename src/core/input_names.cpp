#include "layerc/core/input_names.hpp"

#include "layerc/core/hid.hpp"

#include <array>
#include <cstdio>

namespace layerc::core {
namespace {

// The scan codes profiles store, on every platform.
struct KeyName {
  std::uint16_t code;
  const char *name;
};
constexpr std::array key_names{
    KeyName{0x01, "Esc"},
    KeyName{0x0E, "Backspace"},
    KeyName{0x0F, "Tab"},
    KeyName{0x1C, "Enter"},
    KeyName{0x1D, "Left Ctrl"},
    KeyName{0x2A, "Left Shift"},
    KeyName{0x36, "Right Shift"},
    KeyName{0x38, "Left Alt"},
    KeyName{0x39, "Space"},
    KeyName{0x3A, "Caps Lock"},
    KeyName{0x0C, "-"},
    KeyName{0x0D, "="},
    KeyName{0x1A, "["},
    KeyName{0x1B, "]"},
    KeyName{0x27, ";"},
    KeyName{0x28, "'"},
    KeyName{0x29, "`"},
    KeyName{0x2B, "\\"},
    KeyName{0x33, ","},
    KeyName{0x34, "."},
    KeyName{0x35, "/"},
    KeyName{0xE01D, "Right Ctrl"},
    KeyName{0xE038, "Right Alt"},
    KeyName{0xE05B, "Left Super"},
    KeyName{0xE05C, "Right Super"},
    KeyName{0xE048, "Up"},
    KeyName{0xE050, "Down"},
    KeyName{0xE04B, "Left"},
    KeyName{0xE04D, "Right"},
    KeyName{0xE047, "Home"},
    KeyName{0xE04F, "End"},
    KeyName{0xE049, "Page Up"},
    KeyName{0xE051, "Page Down"},
    KeyName{0xE052, "Insert"},
    KeyName{0xE053, "Delete"},
    KeyName{0xE01C, "Keypad Enter"},
    KeyName{0x47, "Keypad 7"},
    KeyName{0x48, "Keypad 8"},
    KeyName{0x49, "Keypad 9"},
    KeyName{0x4B, "Keypad 4"},
    KeyName{0x4C, "Keypad 5"},
    KeyName{0x4D, "Keypad 6"},
    KeyName{0x4F, "Keypad 1"},
    KeyName{0x50, "Keypad 2"},
    KeyName{0x51, "Keypad 3"},
    KeyName{0x52, "Keypad 0"},
    KeyName{0x53, "Keypad ."},
    KeyName{0x4E, "Keypad +"},
    KeyName{0x4A, "Keypad -"},
    KeyName{0x37, "Keypad *"},
    KeyName{0xE035, "Keypad /"},
};

std::string scan_code_label(const std::uint16_t code, const KeyNames names) {
  if (names != nullptr)
    if (auto name = names(code); !name.empty()) return name;
  for (const auto &entry : key_names)
    if (entry.code == code) return entry.name;
  // Letter and digit rows of the scan-code set 1 layout.
  constexpr std::string_view row_q = "QWERTYUIOP", row_a = "ASDFGHJKL", row_z = "ZXCVBNM";
  if (code >= 0x10 && code < 0x10 + row_q.size()) return std::string(1, row_q[code - 0x10]);
  if (code >= 0x1E && code < 0x1E + row_a.size()) return std::string(1, row_a[code - 0x1E]);
  if (code >= 0x2C && code < 0x2C + row_z.size()) return std::string(1, row_z[code - 0x2C]);
  if (code >= 0x02 && code <= 0x0B) return std::string(1, "1234567890"[code - 0x02]);
  if (code >= 0x3B && code <= 0x44) return "F" + std::to_string(code - 0x3B + 1);
  if (code == 0x57 || code == 0x58) return "F" + std::to_string(code - 0x57 + 11);
  char buffer[16];
  std::snprintf(buffer, sizeof buffer, "Key 0x%X", static_cast<unsigned>(code));
  return buffer;
}

} // namespace

std::string token_label(const InputToken &token, const GameProfile &profile, const KeyNames names) {
  switch (token.device) {
  case InputDevice::keyboard:
    return scan_code_label(token.code, names);
  case InputDevice::mouse:
    return "Mouse button " + std::to_string(token.code);
  case InputDevice::generic_hid:
    if (token.code == 0 || token.code > profile.hid_bindings.size())
      return "HID binding unavailable";
    return "HID - " + profile.hid_bindings[token.code - 1U].id;
  case InputDevice::controller:
    break;
  }
  return "Controller " + std::to_string(token.controller_index + 1U) + ", input " +
         std::to_string(token.code);
}

std::string chord_label(const InputChord &chord, const GameProfile &profile, const KeyNames names) {
  std::string label;
  for (const auto &token : chord.tokens) {
    if (!label.empty()) label += " + ";
    label += token_label(token, profile, names);
  }
  return label.empty() ? "(empty)" : label;
}

std::string bindings_label(const GameProfile &profile, const std::string_view cooldown_id,
                           const KeyNames names) {
  std::string label;
  for (const auto &binding : profile.bindings) {
    if (binding.cooldown_id != cooldown_id) continue;
    if (!label.empty()) label += " or ";
    label += chord_label(binding.chord, profile, names);
  }
  return label;
}

} // namespace layerc::core
