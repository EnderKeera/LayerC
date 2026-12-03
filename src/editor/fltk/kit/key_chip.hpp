#pragma once

#include <span>
#include <string_view>

namespace layerc::editor::kit {

enum class KeyChipSeparator { none, plus, slash };

struct KeyChip {
  std::string_view key;
  KeyChipSeparator before{KeyChipSeparator::none};
};

// The caller supplies the individual keys, so '+' and '/' can also be keys.
// The width includes separators; the height is metric(Metric::key_chip).
[[nodiscard]] int measure_key_chip(std::span<const KeyChip> keys);
void paint_key_chip(int x, int y, std::span<const KeyChip> keys);

} // namespace layerc::editor::kit
