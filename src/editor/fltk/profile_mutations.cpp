#include "profile_mutations.hpp"

#include "panel_items.hpp"
#include "platform/services.hpp"
#include "profile_document.hpp"
#include "profile_edit.hpp"
#include "layerc/core/hid.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <utility>

namespace layerc::editor {
namespace {

namespace core = layerc::core;

bool has_cooldown(const core::GameProfile &profile, const std::string_view id) {
  return std::ranges::any_of(profile.cooldowns,
                             [&](const auto &cooldown) { return cooldown.id == id; });
}

core::Panel *find_panel(core::GameProfile &profile, const std::string_view id) {
  const auto found = std::ranges::find_if(profile.panels,
                                          [&](const core::Panel &panel) { return panel.id == id; });
  return found == profile.panels.end() ? nullptr : &*found;
}

// Readable names for the Windows scan-code set used by profile bindings (the
// X11 backend translates XKB physical key names into the same codes).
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

std::string scan_code_label(const std::uint16_t code) {
  if (auto name = keyboard_key_name(code); !name.empty()) return name;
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

// The first keyboard scan code no binding uses, letters before digits and F1/F2.
std::uint16_t unused_scan_code(const core::GameProfile &profile) {
  constexpr std::array<std::uint16_t, 36> preferred{
      0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1E, 0x1F, 0x20, 0x21,
      0x22, 0x23, 0x24, 0x25, 0x26, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32,
      0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x3B, 0x3C};
  const auto unused = [&](const std::uint16_t code) {
    return std::ranges::none_of(profile.bindings, [&](const core::InputBinding &binding) {
      return std::ranges::any_of(binding.chord.tokens, [&](const core::InputToken &token) {
        return token.device == core::InputDevice::keyboard && token.code == code;
      });
    });
  };
  if (const auto found = std::ranges::find_if(preferred, unused); found != preferred.end())
    return *found;
  for (std::uint16_t code = 1; code < 0x80; ++code)
    if (unused(code)) return code;
  return preferred.front(); // every key is taken: share E, which Capture key can change
}

} // namespace

std::string add_cooldown(core::GameProfile &profile) {
  // The id and the name carry the same number.
  int number = 1;
  while (has_cooldown(profile, "ability-" + std::to_string(number))) ++number;
  const auto id = "ability-" + std::to_string(number);
  core::CooldownDefinition cooldown;
  cooldown.id = id;
  cooldown.name = "Ability " + std::to_string(number);
  cooldown.duration = core::Milliseconds(5000);
  cooldown.max_charges = 1;
  cooldown.retrigger = core::RetriggerPolicy::ignore;
  profile.cooldowns.push_back(std::move(cooldown));
  profile.bindings.push_back(
      {.cooldown_id = id,
       .chord = core::InputChord{{{core::InputDevice::keyboard, unused_scan_code(profile), 0}}}});
  sync_bar_panels(profile, id);
  return id;
}

std::string duplicate_cooldown(core::GameProfile &profile, const std::string_view id) {
  const auto source = std::ranges::find(profile.cooldowns, id, &core::CooldownDefinition::id);
  if (source == profile.cooldowns.end()) return {};
  const auto original = *source; // add_cooldown may reallocate
  auto copy = add_cooldown(profile);
  auto &added = *std::ranges::find(profile.cooldowns, copy, &core::CooldownDefinition::id);
  added = original;
  added.id = copy;
  added.name = original.name + " copy";
  return copy;
}

std::string add_panel(core::GameProfile &profile) {
  core::Panel panel;
  panel.id = unique_panel_id("panel", profile.panels);
  panel.name = "Panel " + std::to_string(profile.panels.size() + 1);
  for (const auto &cooldown : profile.cooldowns) panel.cooldown_ids.push_back(cooldown.id);
  auto id = panel.id;
  profile.panels.push_back(std::move(panel));
  return id;
}

bool remove_panel(core::GameProfile &profile, const std::string_view panel_id) {
  return std::erase_if(profile.panels,
                       [&](const core::Panel &panel) { return panel.id == panel_id; }) > 0;
}

bool set_panel_member(core::GameProfile &profile, const std::string_view panel_id,
                      const std::string_view cooldown_id, const bool member) {
  auto *panel = find_panel(profile, panel_id);
  if (!panel || !has_cooldown(profile, cooldown_id)) return false;
  auto &ids = panel->cooldown_ids;
  const auto found = std::ranges::find(ids, cooldown_id);
  if (member == (found != ids.end())) return false;
  if (member) {
    // Keep the profile's cooldown order inside the panel.
    const auto rank = [&](const std::string &id) {
      return std::ranges::find_if(profile.cooldowns, [&](const auto &c) { return c.id == id; }) -
             profile.cooldowns.begin();
    };
    const auto position = std::ranges::find_if(
        ids, [&](const std::string &id) { return rank(id) > rank(std::string(cooldown_id)); });
    ids.insert(position, std::string(cooldown_id));
  } else {
    ids.erase(found);
  }
  return true;
}

void add_binding(core::GameProfile &profile, const std::string_view cooldown_id,
                 core::InputChord chord) {
  profile.bindings.push_back({std::string(cooldown_id), std::move(chord)});
}

std::size_t replace_binding(core::GameProfile &profile, const std::string_view cooldown_id,
                            core::InputChord chord, const BindingScope scope) {
  const auto is_controller = [](const core::InputToken &token) {
    return token.device == core::InputDevice::controller;
  };
  bool compact = false;
  const auto replaced = std::erase_if(profile.bindings, [&](const core::InputBinding &binding) {
    if (binding.cooldown_id != cooldown_id) return false;
    if (std::ranges::any_of(chord.tokens, is_controller))
      return !binding.chord.tokens.empty() &&
             std::ranges::all_of(binding.chord.tokens, is_controller);
    bool hid = false;
    for (const auto &token : binding.chord.tokens) {
      if (token.device == core::InputDevice::keyboard || token.device == core::InputDevice::mouse)
        continue;
      if (token.device != core::InputDevice::generic_hid ||
          scope != BindingScope::keyboard_mouse_hid)
        return false;
      hid = true;
    }
    compact |= hid;
    return true;
  });
  add_binding(profile, cooldown_id, std::move(chord));
  if (compact) core::compact_hid_bindings(profile);
  return replaced;
}

bool remove_binding(core::GameProfile &profile, const std::size_t index) {
  if (index >= profile.bindings.size()) return false;
  const bool had_hid =
      std::ranges::any_of(profile.bindings[index].chord.tokens, [](const core::InputToken &token) {
        return token.device == core::InputDevice::generic_hid;
      });
  profile.bindings.erase(profile.bindings.begin() + static_cast<std::ptrdiff_t>(index));
  if (had_hid) core::compact_hid_bindings(profile);
  return true;
}

core::GameProfile duplicate_profile(const core::GameProfile &profile,
                                    const std::function<bool(std::string_view)> &taken) {
  auto copy = profile;
  const auto base = (profile.id.empty() ? std::string("profile") : profile.id) + "-copy";
  copy.id = next_unique_id(base, [&](const std::string &id) { return taken(id); });
  copy.name = profile.name + " (copy)";
  return copy;
}

std::optional<double> parse_anchor(const std::string_view text) {
  if (text.empty()) return std::nullopt;
  double value{};
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(value) ||
      value < 0.0 || value > 1.0)
    return std::nullopt;
  return value;
}

std::optional<std::uint32_t> parse_rgb(std::string_view text) {
  if (text.starts_with('#')) text.remove_prefix(1);
  if (text.size() != 6) return std::nullopt;
  std::uint32_t value{};
  const auto [end, error] = std::from_chars(text.data(), text.data() + 6, value, 16);
  if (error != std::errc{} || end != text.data() + 6) return std::nullopt;
  return value;
}

std::optional<std::uint32_t> parse_count(const std::string_view text, const std::uint32_t minimum,
                                         const std::uint32_t maximum) {
  std::uint32_t value{};
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (text.empty() || error != std::errc{} || end != text.data() + text.size() || value < minimum ||
      value > maximum)
    return std::nullopt;
  return value;
}

std::string format_decimal(const double value) {
  char buffer[64];
  const auto [end, error] = std::to_chars(buffer, buffer + sizeof buffer, value);
  return error == std::errc{} ? std::string(buffer, end) : std::string{};
}

std::string format_seconds(const core::Milliseconds duration) {
  return format_decimal(static_cast<double>(duration.count()) / 1000.0);
}

std::string format_rgb(const std::uint32_t color) {
  char buffer[8];
  std::snprintf(buffer, sizeof buffer, "#%06X", static_cast<unsigned>(color & 0xFFFFFFU));
  return buffer;
}

std::string token_label(const core::InputToken &token, const core::GameProfile &profile) {
  switch (token.device) {
  case core::InputDevice::keyboard:
    return scan_code_label(token.code);
  case core::InputDevice::mouse:
    return "Mouse button " + std::to_string(token.code);
  case core::InputDevice::generic_hid:
    if (token.code == 0 || token.code > profile.hid_bindings.size())
      return "HID binding unavailable";
    return "HID - " + profile.hid_bindings[token.code - 1U].id;
  case core::InputDevice::controller:
    break;
  }
  return "Controller " + std::to_string(token.controller_index + 1U) + ", input " +
         std::to_string(token.code);
}

std::string chord_label(const core::InputChord &chord, const core::GameProfile &profile) {
  std::string label;
  for (const auto &token : chord.tokens) {
    if (!label.empty()) label += " + ";
    label += token_label(token, profile);
  }
  return label.empty() ? "(empty)" : label;
}

std::string bindings_label(const core::GameProfile &profile, const std::string_view cooldown_id) {
  std::string label;
  for (const auto &binding : profile.bindings) {
    if (binding.cooldown_id != cooldown_id) continue;
    if (!label.empty()) label += " or ";
    label += chord_label(binding.chord, profile);
  }
  return label;
}

std::string binding_codes_text(const core::GameProfile &profile,
                               const std::string_view cooldown_id) {
  std::string text;
  for (const auto &binding : profile.bindings) {
    if (binding.cooldown_id != cooldown_id) continue;
    for (const auto &token : binding.chord.tokens) {
      if (token.device != core::InputDevice::keyboard) continue;
      char code[16];
      std::snprintf(code, sizeof code, "0x%04X", static_cast<unsigned>(token.code));
      if (!text.empty()) text += '\n';
      text += token_label(token, profile) + ": scan code " + code;
    }
  }
  return text.empty() ? "Capture key records the key or chord." : text;
}

std::string cooldown_row_text(const core::CooldownDefinition &cooldown,
                              const core::GameProfile &profile) {
  auto text = cooldown.name + " \u00B7 " + format_seconds(cooldown.duration) + " s";
  if (const auto keys = bindings_label(profile, cooldown.id); !keys.empty())
    text += " \u00B7 " + keys;
  return text;
}

std::string panel_row_text(const core::Panel &panel, const core::GameProfile &profile) {
  std::string shown;
  for (const auto &id : panel_cooldown_members(panel)) {
    const auto cooldown = std::ranges::find(profile.cooldowns, id, &core::CooldownDefinition::id);
    if (cooldown == profile.cooldowns.end()) continue;
    if (!shown.empty()) shown += ", ";
    shown += cooldown->name;
  }
  return shown.empty() || shown == panel.name ? panel.name : panel.name + " \u00B7 " + shown;
}

} // namespace layerc::editor
