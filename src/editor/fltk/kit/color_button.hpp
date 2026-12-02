#pragma once

#include <FL/Fl_Button.H>

#include <cstdint>
#include <string_view>

namespace layerc::editor {
struct EditorBounds;

namespace kit {
struct ControlInk;

[[nodiscard]] int color_button_label_padding(int height);
EditorBounds paint_color_swatch(const EditorBounds &button, std::uint32_t color, bool enabled,
                                const ControlInk &ink);

class ColorButton final : public Fl_Button {
public:
  using Fl_Button::Fl_Button;

  void swatch(std::uint32_t color);
  [[nodiscard]] std::uint32_t swatch() const { return swatch_; }

private:
  void draw() override;

  std::uint32_t swatch_{};
};

void set_color_button(ColorButton &button, std::string_view label, std::uint32_t color);

} // namespace kit
} // namespace layerc::editor
