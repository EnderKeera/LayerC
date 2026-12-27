#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class Fl_Widget;

namespace layerc::editor {

struct ColorSample {
  std::uint32_t fill;
  std::uint32_t text;
  std::optional<std::uint32_t> border{};
  std::string text_label{"Sample text"};
  std::string note{};
};

struct ColorCheck {
  std::string partner;
  double ratio;
  double minimum;
  bool required; // A failed Appearance pair, not an advisory overlay/outline.
  // Where the colour is measured, for Appearance's row line "14.8:1 on fill"
  // (DesignSystem.md, AppearanceRoles). Empty outside Appearance.
  std::string surface{};
};

struct ColorPreview {
  ColorSample sample;
  std::vector<ColorCheck> checks;
};

struct ColorChoice {
  std::string target;
  std::string location;
  std::uint32_t initial;
  std::function<ColorPreview(std::uint32_t)> preview;
};

// An owned, modal edit of a value only. Consumers retain their current value
// on cancel and own all changes to the editor appearance or profile.
[[nodiscard]] std::optional<std::uint32_t> choose_color(Fl_Widget &opener,
                                                        const ColorChoice &choice);

enum class OverlayColorPart : std::uint8_t { fill, background, border, text };
struct OverlayColorChoice {
  std::uint32_t fill, background, border, text;
  bool show_text;
};

[[nodiscard]] ColorChoice overlay_color_choice(OverlayColorChoice colors, OverlayColorPart part,
                                               std::string location);

} // namespace layerc::editor
