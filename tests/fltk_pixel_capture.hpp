#pragma once

#include "test_support.hpp"

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_RGB_Image.H>
#include <FL/Fl_Widget.H>

#include <cstdint>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>

namespace layerc::test::fltk_pixels {

class PaintWindow final : public Fl_Double_Window {
public:
  using Fl_Double_Window::Fl_Double_Window;
  void paint() { clear_damage(FL_DAMAGE_ALL); draw(); }
};

class Pixels {
public:
  explicit Pixels(Fl_Widget &widget) {
    Fl_Image_Surface surface(widget.w(), widget.h());
    surface.draw(&widget);
    image_.reset(surface.image());
    if (!expect(image_ && image_->data_w() == widget.w() &&
                    image_->data_h() == widget.h() && image_->d() == 3,
                "capture one RGB sample per logical pixel"))
      image_.reset();
  }

  explicit Pixels(Fl_Image_Surface &surface) : image_(surface.image()) {
    // Without this, a check that a color is absent would pass on no capture.
    if (!expect(valid(), "capture an RGB image of the surface")) image_.reset();
  }

  template <typename Draw>
  Pixels(const int width, const int height, Draw draw) {
    Fl_Image_Surface surface(width, height);
    Fl_Surface_Device::push_current(&surface);
    draw(surface);
    Fl_Surface_Device::pop_current();
    image_.reset(surface.image());
    if (!expect(image_ && image_->data_w() == width &&
                    image_->data_h() == height && image_->d() == 3,
                "capture one RGB sample per logical pixel"))
      image_.reset();
  }

  [[nodiscard]] bool valid() const noexcept {
    return image_ && image_->data_w() > 0 && image_->data_h() > 0 &&
           image_->d() == 3;
  }

  [[nodiscard]] int width() const noexcept {
    return valid() ? image_->data_w() : 0;
  }

  [[nodiscard]] int height() const noexcept {
    return valid() ? image_->data_h() : 0;
  }

  [[nodiscard]] std::uint32_t at(const int x, const int y) const noexcept {
    if (!valid() || x < 0 || y < 0 || x >= image_->data_w() ||
        y >= image_->data_h())
      return 0x1000000U;
    const auto *p = image_->array + y * stride() + x * 3;
    return (static_cast<std::uint32_t>(p[0]) << 16U) |
           (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }

  [[nodiscard]] bool has(const std::uint32_t color, const int left,
                         const int right, const int top,
                         const int bottom) const noexcept {
    if (!valid()) return false;
    for (int y = top; y < bottom; ++y)
      for (int x = left; x < right; ++x)
        if (at(x, y) == color) return true;
    return false;
  }

  [[nodiscard]] bool matches(const Pixels &other, const int left,
                             const int right) const noexcept {
    if (!valid() || !other.valid() || height() != other.height()) return false;
    for (int y = 0; y < height(); ++y)
      for (int x = left; x < right; ++x)
        if (at(x, y) != other.at(x, y)) return false;
    return true;
  }

private:
  [[nodiscard]] int stride() const noexcept {
    return image_->ld() ? image_->ld() : image_->data_w() * 3;
  }

  std::unique_ptr<Fl_RGB_Image> image_;
};

[[nodiscard]] inline std::string rgb_hex(const std::uint32_t color) {
  std::ostringstream out;
  out << '#' << std::hex << std::setfill('0') << std::setw(6) << color;
  return out.str();
}

} // namespace layerc::test::fltk_pixels
