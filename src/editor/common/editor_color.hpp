#pragma once

#include <array>
#include <cstdint>

namespace layerc::editor {

// The two values of `accent_2`; rgb_accent_2 picks the one whose hue keeps
// clear of the accent.
inline constexpr std::uint32_t accent_2_blue = 0x60B0FF;
inline constexpr std::uint32_t accent_2_violet = 0xB99BFF;

// The dark ink: the on-accent rule's text on light accents and lit cards,
// and the Readability rule's suggestion for light overlay text that fails.
inline constexpr std::uint32_t dark_ink = 0x141414U;

// The editor-preview backdrops (DesignSystem "Editor preview"): preview
// constants, not editor tokens - the Dark and Bright gradients painted
// behind overlay previews on every surface.
inline constexpr std::array<std::uint32_t, 3> preview_backdrop_dark{0x152029U, 0x1F2D27U,
                                                                    0x3A3324U};
inline constexpr std::array<std::uint32_t, 3> preview_backdrop_bright{0xA9CBE5U, 0xDCE8D4U,
                                                                      0xCDB88BU};

// WCAG 2 relative luminance, 0 to 1.
[[nodiscard]] double rgb_relative_luminance(std::uint32_t color) noexcept;
// WCAG 2 contrast ratio of two colors, 1 to 21, in either order.
[[nodiscard]] double rgb_contrast_ratio(std::uint32_t first, std::uint32_t second) noexcept;
// Hue in degrees, [0, 360); 0 for a gray.
[[nodiscard]] double rgb_hue_degrees(std::uint32_t color) noexcept;
// `accent_2` for an accent: violet when the accent's hue lies within 45
// degrees of the blue's (Teal, Slate, the default Windows blue), else blue.
[[nodiscard]] std::uint32_t rgb_accent_2(std::uint32_t accent) noexcept;
// Ink on an accent fill: #141414 on light accents (weighted luma
// r*299 + g*587 + b*114 >= 140000), else white.
[[nodiscard]] std::uint32_t rgb_on_accent(std::uint32_t accent) noexcept;
[[nodiscard]] std::uint32_t rgb_blend(std::uint32_t base, std::uint32_t over,
                                      unsigned amount) noexcept;

} // namespace layerc::editor
