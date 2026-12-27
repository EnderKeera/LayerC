#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace layerc::editor {

struct PaletteColor {
  std::uint32_t value;
  std::string_view name;
};

// The editor-created bar defaults (profile_edit.cpp new_bar_appearance)
// reuse these authored samples instead of inventing new literals.
inline constexpr PaletteColor palette_gray{0x6E6E6E, "Gray"};
inline constexpr PaletteColor palette_ice_white{0xF1F5F7, "Ice white"};

// Choose color's samples are authored colors, not the live chrome palette.
// Keep their order and names stable.
inline constexpr std::array<PaletteColor, 24> color_palette{{
    {0x1F1F1F, "Graphite"},   {0x2D2D2D, "Charcoal"}, palette_gray,         {0xB8B8B8, "Silver"},
    {0xE9E4DD, "Warm white"}, palette_ice_white,      {0xD88E4B, "Copper"}, {0xE0A15A, "Amber"},
    {0xE85D5D, "Red"},        {0xF08A5D, "Coral"},    {0xE7C84B, "Gold"},   {0x8BC34A, "Lime"},
    {0x4FCB83, "Green"},      {0x5AB6AA, "Seafoam"},  {0x50BAC8, "Teal"},   {0x5DADE2, "Sky blue"},
    {0x4B7BEC, "Blue"},       {0x6C5CE7, "Indigo"},   {0x9B72E8, "Violet"}, {0xB382E2, "Plum"},
    {0xD65DB1, "Magenta"},    {0xF06292, "Pink"},     {0x8D6E63, "Brown"},  {0x607D8B, "Blue gray"},
}};

} // namespace layerc::editor
