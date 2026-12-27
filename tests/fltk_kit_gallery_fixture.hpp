#pragma once

// A native, offscreen specimen from the same painters the editor uses.
// LAYERC_KIT_GALLERY_DIR optionally saves the rendered device pixels.
#include "appearance_window.hpp"
#include "accessible_widgets.hpp"
#include "diagnostics_window.hpp"
#include "editor_app.hpp"
#include "editor_file_chooser.hpp"
#include "platform/window_chrome.hpp"
#include "editor_menus.hpp"
#include "editor_popup.hpp"
#include "editor_test_environment.hpp"
#include "editor_tools.hpp"
#include "linux_editor_test_access.hpp"
#include "panel_item_dialog.hpp"
#include "prompt_dialog.hpp"
#include <FL/Fl_Input.H>
#include "binding_capture.hpp"
#include "hid_binding_dialog.hpp"
#include "cooldown_groups_window.hpp"
#include "export_selection_window.hpp"
#include "import_review.hpp"
#include "profile_edit.hpp"
#include "shortcuts_window.hpp"
#include "tasks_window.hpp"
#ifndef _WIN32
#include "calibration_window.hpp"
#endif
#include "layerc/core/profile.hpp"
#include "layerc/platform/text.hpp"
#include "layerc/platform/profile_store.hpp"
#include "kit/access_keys.hpp"
#include "kit/check_box.hpp"
#include "kit/color_button.hpp"
#include "kit/key_chip.hpp"
#include "kit/list_browser.hpp"
#include "kit/menus.hpp"
#include "kit/number_field.hpp"
#include "kit/scrollbar.hpp"
#include "kit/status.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#include "platform/services.hpp"
#include "layerc/platform/window_query.hpp"
#include "platform/win32/window_chrome.hpp"
#include "platform/win32/window_settings.hpp"
#endif

#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Round_Button.H>
#include <FL/Fl_Scrollbar.H>
#include <FL/Fl_Tooltip.H>
#include <FL/fl_draw.H>
#include <FL/platform.H>
#include <miniz.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace layerc::test::gallery {
namespace editor = layerc::editor;
namespace kit = editor::kit;
using editor::EditorBounds;
using editor::EditorRole;
using editor::EditorTheme;
using editor::StatusKind;
using kit::Metric;
using kit::metric;
using Access = editor::EditorAppTestAccess;
using layerc::test::expect;

class Image {
public:
  Image(int width, int height, float scale)
      : surface_(width, height, 1), width_(width), height_(height), scale_(scale) {}

  template <class Draw>
  void draw(Draw paint) {
    Fl_Surface_Device::push_current(&surface_);
    paint(surface_);
    Fl_Surface_Device::pop_current();
    pixels_.reset(surface_.image());
    expect(pixels_ && pixels_->d() == 3 &&
               pixels_->data_w() == int(static_cast<float>(width_) * scale_) &&
               pixels_->data_h() == int(static_cast<float>(height_) * scale_),
           "gallery surface contains RGB device pixels at the requested scale");
  }

  std::uint32_t rgb(int x, int y) const {
    if (!pixels_ || x < 0 || y < 0 || x >= pixels_->data_w() || y >= pixels_->data_h())
      return 0x1000000U;
    const auto *p = pixels_->array + y * stride() + x * 3;
    return (static_cast<std::uint32_t>(p[0]) << 16U) | (static_cast<std::uint32_t>(p[1]) << 8U) |
           p[2];
  }

  bool save(const std::filesystem::path &file) const {
    if (!pixels_ || pixels_->d() != 3) return false;
    const int width = pixels_->data_w(), height = pixels_->data_h(), row = width * 3;
    std::vector<unsigned char> tight;
    const unsigned char *data = pixels_->array;
    if (stride() != row) {
      tight.reserve(static_cast<std::size_t>(row) * static_cast<std::size_t>(height));
      for (int y = 0; y < height; ++y)
        tight.insert(tight.end(), data + y * stride(), data + y * stride() + row);
      data = tight.data();
    }
    std::size_t size{};
    const std::unique_ptr<void, decltype(&mz_free)> png(
        tdefl_write_image_to_png_file_in_memory(data, width, height, 3, &size), mz_free);
    if (!png) return false;
    std::ofstream stream(file, std::ios::binary);
    stream.write(static_cast<const char *>(png.get()), static_cast<std::streamsize>(size));
    return stream.good();
  }

private:
  int stride() const { return pixels_->ld() ? pixels_->ld() : pixels_->data_w() * pixels_->d(); }
  Fl_Image_Surface surface_;
  int width_, height_;
  float scale_;
  std::unique_ptr<Fl_RGB_Image> pixels_;
};

class Gallery {
public:
  Gallery(const std::filesystem::path &directory, std::ostream &index, int body, int percent,
          std::string_view theme)
      : dir_(directory), index_(index), body_(body), percent_(percent), theme_(theme),
        scale_(static_cast<float>(percent) / 100.0F) {}

  template <class Draw>
  void page(std::string_view name, std::string_view states, int width, int height,
            Draw paint) const {
    // FLTK sizes the X11 surface pixmap by truncating extent * scale but reads
    // it back through a floor with a 0.001 epsilon. Where the two disagree
    // (710 px at 130%), XGetImage fails and image() returns null, so widen
    // that extent by one logical pixel; every other page keeps its size.
    const auto agree = [this](int extent) {
      const float device = static_cast<float>(extent) * scale_;
      return static_cast<int>(device) == static_cast<int>(device + 0.001F) ? extent : extent + 1;
    };
    width = agree(width);
    height = agree(height);
    Image image(width, height, scale_);
    image.draw([&](Fl_Image_Surface &surface) {
      fl_rectf(0, 0, width, height, kit::fl_of(editor::current_editor_tokens().background));
      paint(surface);
    });
    if (dir_.empty()) return;
    const auto filename = std::string(name) + '-' + std::string(theme_) + '-' +
                          std::to_string(body_) + '-' + std::to_string(percent_) + ".png";
    if (expect(image.save(dir_ / filename), "write gallery PNG " + filename))
      index_ << name << '\t' << theme_ << '\t' << body_ << '\t' << percent_ << '\t' << states
             << '\t' << filename << '\n';
  }

  float scale() const { return scale_; }

private:
  const std::filesystem::path &dir_;
  std::ostream &index_;
  int body_, percent_;
  std::string_view theme_;
  float scale_;
};

void dialog_and_preview(const Gallery &gallery, Fl_Window &owner,
                        const editor::EditorAppearance &appearance);
} // namespace layerc::test::gallery
