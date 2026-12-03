#pragma once

#include <FL/Enumerations.H>

#include <cstdint>
#include <optional>

struct Fl_Label;

namespace layerc::editor {
struct ContrastPalette;
struct EditorAppearance;
struct EditorBounds;
enum class EditorRole : std::uint8_t;

namespace kit {

struct ControlInk {
  std::uint32_t fill, text, border, hover, pressed, disabled, divider;
  std::uint32_t accent, on_accent, background, input, primary_hover, primary_pressed;
  std::uint32_t button_fill, primary_focus, secondary;
  bool state_outline, hover_override;
};

struct ControlState {
  bool enabled{true}, hot{}, pressed{}, focused{}, open{}, primary{};
};

struct PrimaryFills {
  std::uint32_t rest, hover, pressed;
};

[[nodiscard]] std::uint32_t rgb_of(Fl_Color color);
[[nodiscard]] Fl_Color fl_of(std::uint32_t rgb);
[[nodiscard]] ControlInk control_ink(const EditorAppearance &appearance,
                                     const std::optional<ContrastPalette> &contrast,
                                     EditorRole role, std::uint32_t rest_fill);
[[nodiscard]] ControlInk control_ink(EditorRole role, std::uint32_t rest_fill);
[[nodiscard]] ControlInk control_ink(EditorRole role);
[[nodiscard]] PrimaryFills primary_button_fills(const EditorAppearance &appearance,
                                                const std::optional<ContrastPalette> &contrast);
[[nodiscard]] std::uint32_t neutral_button_hover_fill(const EditorAppearance &appearance,
                                                      const std::optional<ContrastPalette> &contrast);
[[nodiscard]] std::uint32_t painted_neutral_hover_fill(const ControlInk &ink);
[[nodiscard]] std::uint32_t focus_ring_color(const ControlInk &ink, bool primary);

void paint_control_box(const EditorBounds &box, std::uint32_t fill, std::uint32_t outline);
void paint_control_outline(const EditorBounds &box, std::uint32_t outline);
void paint_button(const EditorBounds &box, ControlState state, const ControlInk &ink);
void paint_field(const EditorBounds &box, ControlState state, const ControlInk &ink);
void paint_dropdown(const EditorBounds &box, ControlState state, const ControlInk &ink,
                    Fl_Label value);
void paint_focus_ring(const EditorBounds &box, std::uint32_t color);

} // namespace kit
} // namespace layerc::editor
