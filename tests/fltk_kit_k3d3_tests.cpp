#include "appearance_window.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "kit/key_chip.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"
#include "kit/status.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#endif

#include <FL/Fl_Box.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Tooltip.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace {
namespace editor = layerc::editor;
namespace kit = editor::kit;
using editor::EditorRole;
using editor::EditorTheme;
using editor::StatusKind;
using kit::KeyChipSeparator;
using kit::Metric;
using kit::metric;
using layerc::test::expect;

constexpr auto toolbar = static_cast<std::size_t>(EditorRole::toolbar);
constexpr std::array kinds{StatusKind::success, StatusKind::failure, StatusKind::warning,
                           StatusKind::information, StatusKind::none};
constexpr std::array chord{kit::KeyChip{"Ctrl"}, kit::KeyChip{"Shift", KeyChipSeparator::plus},
                           kit::KeyChip{"S", KeyChipSeparator::plus}};
constexpr std::array alternative{kit::KeyChip{"Up"}, kit::KeyChip{"Down", KeyChipSeparator::slash}};
constexpr char tooltip_text[] =
    "Choose a profile before editing its cooldown timers or changing its appearance. "
    "Your saved settings are available when you switch back to that profile.";

#ifdef _WIN32
constexpr std::string_view platform_name = "windows";
#else
constexpr std::string_view platform_name = "linux";
#endif

std::filesystem::path capture_directory() {
#ifdef _WIN32
  constexpr auto variable = L"LAYERC_TEST_K3D3_CAPTURES";
  const auto size = GetEnvironmentVariableW(variable, nullptr, 0);
  if (size == 0) return {};
  std::wstring value(size, L'\0');
  const auto length = GetEnvironmentVariableW(variable, value.data(), size);
  if (length == 0 || length >= size) return {};
  value.resize(length);
  return value;
#else
  const auto *value = std::getenv("LAYERC_TEST_K3D3_CAPTURES");
  return value ? std::filesystem::path(value) : std::filesystem::path{};
#endif
}

class Pixels {
public:
  template <typename Draw>
  Pixels(const int width, const int height, Draw draw) : width_(width), height_(height) {
    Fl_Image_Surface surface(width, height);
    Fl_Surface_Device::push_current(&surface);
    draw(surface);
    Fl_Surface_Device::pop_current();
    image_.reset(surface.image());
    if (!expect(image_ && image_->data_w() == width && image_->data_h() == height && image_->d() == 3,
                "K3D3 captures one RGB sample per logical pixel"))
      image_.reset();
  }

  std::uint32_t at(const int x, const int y) const {
    if (!image_ || x < 0 || x >= width_ || y < 0 || y >= height_) return 0x1000000U;
    const auto *p = image_->array + y * stride() + x * 3;
    return (static_cast<std::uint32_t>(p[0]) << 16U) |
           (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }

  bool matches(const Pixels &other, int left, int right) const {
    if (!image_ || !other.image_) return false;
    for (int y = 0; y < height_; ++y)
      for (int x = left; x < right; ++x)
        if (at(x, y) != other.at(x, y)) return false;
    return true;
  }

  void capture(const std::filesystem::path &dir, const std::string &name) const {
    if (dir.empty() || !image_) return;
    std::ofstream file(dir / (name + ".ppm"), std::ios::binary);
    file << "P6\n" << width_ << ' ' << height_ << "\n255\n";
    for (int y = 0; y < height_; ++y)
      file.write(image_->data()[0] + y * stride(), width_ * 3);
    expect(file.good(), "K3D3 writes " + name);
  }

private:
  int stride() const { return image_->ld() ? image_->ld() : width_ * 3; }

  int width_, height_;
  std::unique_ptr<Fl_RGB_Image> image_;
};

struct RestoreStyle {
  Fl_Window &window;
  const editor::EditorAppearance appearance = editor::current_editor_style_appearance();
  const Fl_Fontsize font = FL_NORMAL_SIZE;
  const int body = kit::body();
  const float delay = Fl_Tooltip::delay(), hover_delay = Fl_Tooltip::hoverdelay();
  const int tips_enabled = Fl_Tooltip::enabled();
  const Fl_Color tip_fill = Fl_Tooltip::color(), tip_text = Fl_Tooltip::textcolor();
  const Fl_Fontsize tip_size = Fl_Tooltip::size();
  const int tip_wrap = Fl_Tooltip::wrap_width(), tip_margin_x = Fl_Tooltip::margin_width(),
            tip_margin_y = Fl_Tooltip::margin_height();

  ~RestoreStyle() {
    Fl_Tooltip::current(nullptr);
    Fl_Tooltip::enable(tips_enabled);
    Fl_Tooltip::delay(delay);
    Fl_Tooltip::hoverdelay(hover_delay);
    FL_NORMAL_SIZE = font;
    kit::set_body(body);
#ifdef _WIN32
    layerc::platform::set_native_high_contrast_override(std::nullopt);
#endif
    editor::apply_editor_appearance(appearance, window, nullptr, nullptr);
    Fl_Tooltip::color(tip_fill);
    Fl_Tooltip::textcolor(tip_text);
    Fl_Tooltip::size(tip_size);
    Fl_Tooltip::wrap_width(tip_wrap);
    Fl_Tooltip::margin_width(tip_margin_x);
    Fl_Tooltip::margin_height(tip_margin_y);
  }
};

void tooltip_metrics(const std::string &name) {
  const bool compact = kit::body() == 12;
  const int max_width = compact ? 360 : 420;
  const int margin_x = compact ? 8 : 9, margin_y = compact ? 3 : 4;
  expect(Fl_Tooltip::size() == FL_NORMAL_SIZE, name + " tooltip follows the body font size");
  expect(Fl_Tooltip::margin_width() == margin_x && Fl_Tooltip::margin_height() == margin_y,
         name + " tooltip scales both margins");
  expect(Fl_Tooltip::wrap_width() + 2 * Fl_Tooltip::margin_width() == max_width,
         name + " tooltip width budget includes both margins");
}

void tooltip_ink(const editor::RoleColors &ink, const std::string &name) {
  expect(kit::rgb_of(Fl_Tooltip::color()) == ink.fill &&
             kit::rgb_of(Fl_Tooltip::textcolor()) == ink.text,
         name + " tooltip takes toolbar fill and text");
}

void tooltip_popup(Fl_Widget &anchor, const std::string &name, const std::filesystem::path &captures) {
  Fl_Tooltip::enter_area(&anchor, 0, 0, anchor.w(), anchor.h(), tooltip_text);
  Fl::check();
  const auto *const target = Fl_Tooltip::current();
  auto *popup = Fl_Tooltip::current_window();
  if (expect(popup && popup->shown() && target == &anchor, name + " shows the actual FLTK tooltip")) {
    expect(popup->w() <= metric(Metric::tooltip_max), name + " long tooltip fits the outer width cap");
    fl_font(Fl_Tooltip::font(), Fl_Tooltip::size());
    expect(popup->h() > fl_height() + 2 * Fl_Tooltip::margin_height(), name + " long tooltip wraps");
    const Pixels pixels(popup->w(), popup->h(), [&](Fl_Image_Surface &surface) { surface.draw(popup); });
    const int margin = Fl_Tooltip::margin_width();
    expect(pixels.at(margin / 2, popup->h() / 2) == kit::rgb_of(Fl_Tooltip::color()),
           name + " tooltip paints the fill inside its margin");
    pixels.capture(captures, name + "-tooltip");
  }
  Fl_Tooltip::current(nullptr);
  expect(!popup || !popup->shown(), name + " tooltip hides when its target is cleared");
}

void legacy_status_glyph(const StatusKind kind, const int x, const int y, const int size) {
  if (kind == StatusKind::none || size <= 0) return;
  const auto tokens = editor::current_editor_tokens();
  const auto color = [&] {
    switch (kind) {
    case StatusKind::failure: return kit::fl_of(tokens.no);
    case StatusKind::warning: return kit::fl_of(tokens.warning);
    case StatusKind::success: return kit::fl_of(tokens.yes);
    default: return kit::fl_of(tokens.accent_2);
    }
  }();
  const int unit = std::max(1, size / 6);
  fl_color(color);
  fl_line_style(FL_SOLID, std::max(2, unit));
  const int left = x + unit, right = x + size - unit;
  const int top = y + unit, bottom = y + size - unit;
  const int middle = y + size / 2;
  switch (kind) {
  case StatusKind::success:
    fl_line(left, middle, x + size / 2, bottom);
    fl_line(x + size / 2, bottom, right, top + unit / 2);
    break;
  case StatusKind::failure:
    fl_line(left, top, right, bottom);
    fl_line(left, bottom, right, top);
    break;
  case StatusKind::warning:
    fl_line(x + size / 2, top, x + size / 2, bottom - unit * 2);
    fl_rectf(x + size / 2 - unit / 2, bottom - unit, unit, unit);
    break;
  default:
    for (int dot = 0; dot < 3; ++dot)
      fl_rectf(x + unit + dot * (size - 2 * unit) / 2 - unit / 2, middle - unit / 2,
               unit, unit);
    break;
  }
  fl_line_style(FL_SOLID, 0);
}

void status_contract(const std::string &name) {
  const int size = metric(Metric::status_glyph);
  expect(size == kit::body(), name + " status glyph uses the scaled 12 px metric");
  const int pad = metric(Metric::outline);
  const int extent = size + 2 * pad;
  const auto background = kit::fl_of(editor::current_editor_tokens().background);
  Fl_Window host(extent, extent);
  editor::EditorStatusMark mark(0, 0, extent, extent);
  mark.color(background);
  host.end();
  const int mark_top = std::max(0, (std::min(extent, FL_NORMAL_SIZE + 8) - size) / 2);
  for (std::size_t i = 0; i < kinds.size(); ++i) {
    const auto kind = kinds[i];
    const Pixels previous(extent, extent, [&](Fl_Image_Surface &) {
      fl_rectf(0, 0, extent, extent, background);
      legacy_status_glyph(kind, pad, pad, size);
    });
    const Pixels current(extent, extent, [&](Fl_Image_Surface &) {
      fl_rectf(0, 0, extent, extent, background);
      kit::paint_status_glyph(kind, pad, pad);
    });
    expect(current.matches(previous, 0, extent),
           name + " status glyph matches old pixels, kind " + std::to_string(i));
    mark.kind(kind);
    const Pixels widget(extent, extent, [&](Fl_Image_Surface &surface) { surface.draw(&mark); });
    const Pixels centered(extent, extent, [&](Fl_Image_Surface &) {
      fl_rectf(0, 0, extent, extent, background);
      kit::paint_status_glyph(kind, (extent - size) / 2, mark_top);
    });
    expect(widget.matches(centered, 0, extent),
           name + " EditorStatusMark delegates to kit::paint_status_glyph, kind " + std::to_string(i));
  }
}

int label_width(const std::string_view label) {
  return static_cast<int>(std::ceil(fl_width(label.data(), static_cast<int>(label.size()))));
}

void chips_contract(const std::string &name, std::span<const kit::KeyChip> keys,
                    std::span<const std::string_view> separators) {
  fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
  const auto tokens = editor::current_editor_tokens();
  const bool compact = kit::body() == 12;
  const int pad = compact ? 6 : 7, height = compact ? 20 : 23, sep_pad = compact ? 3 : 4;
  int width = 0;
  for (const auto &key : keys) width += label_width(key.key) + 2 * pad;
  for (const auto sep : separators) width += label_width(sep) + 2 * sep_pad;
  expect(kit::measure_key_chip(keys) == width, name + " width includes every chip and separator");

  const int left = 1, top = 1;
  const auto ground = kit::fl_of(tokens.background);
  const Pixels actual(width + 2, height + 2, [&](Fl_Image_Surface &) {
    fl_rectf(0, 0, width + 2, height + 2, ground);
    kit::paint_key_chip(left, top, keys);
  });
  int x = left;
  for (std::size_t i = 0; i < keys.size(); ++i) {
    const int right = x + label_width(keys[i].key) + 2 * pad - 1;
    expect(actual.at(x, top) == tokens.border && actual.at(right, top + height - 1) == tokens.border &&
               actual.at(x + 1, top + height / 2) == tokens.panel,
           name + " key has a 1 px border, panel fill and measured size");
    x = right + 1;
    if (i == separators.size()) break;
    const auto sep = separators[i];
    const int sep_width = label_width(sep) + 2 * sep_pad;
    const Pixels reference(width + 2, height + 2, [&](Fl_Image_Surface &) {
      fl_rectf(0, 0, width + 2, height + 2, ground);
      fl_color(kit::fl_of(tokens.secondary));
      fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
      const int baseline = top + (height - fl_height()) / 2 + fl_height() - fl_descent();
      fl_draw(sep.data(), static_cast<int>(sep.size()), x + sep_pad, baseline);
    });
    expect(actual.matches(reference, x, x + sep_width), name + " separator is unframed secondary ink");
    x += sep_width;
  }
  expect(actual.at(left + width, top) == tokens.background &&
             actual.at(left, top + height) == tokens.background,
         name + " drawing stays within the measured dimensions");
}

void gallery(const std::filesystem::path &captures, const std::string &name) {
  if (captures.empty()) return;
  const int gap = metric(Metric::gap_dialog), margin = metric(Metric::margin);
  const int cell = 3 * metric(Metric::control_height), glyph = metric(Metric::status_glyph);
  const int chip_height = metric(Metric::key_chip);
  const int width = 2 * margin + 4 * cell, height = 2 * margin + glyph + 2 * gap + 2 * chip_height;
  const Pixels image(width, height, [&](Fl_Image_Surface &) {
    const auto tokens = editor::current_editor_tokens();
    fl_rectf(0, 0, width, height, kit::fl_of(tokens.background));
    const std::array labels{"Success", "Failure", "Warning", "Information"};
    fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
    for (std::size_t i = 0; i < labels.size(); ++i) {
      const int left = margin + static_cast<int>(i) * cell;
      kit::paint_status_glyph(kinds[i], left, margin);
      fl_color(kit::fl_of(tokens.text));
      fl_draw(labels[i], left + glyph + gap, margin + glyph);
    }
    kit::paint_key_chip(margin, margin + glyph + gap, chord);
    kit::paint_key_chip(margin, margin + glyph + 2 * gap + chip_height, alternative);
  });
  image.capture(captures, name + "-gallery");
}

} // namespace

void fltk_kit_k3d3_contracts() {
  layerc::test::require_fltk_editor_window();
  editor::install_editor_style();
  Fl_Window window(180, 70, "K3D3 tooltip fixture");
  Fl_Box anchor(12, 12, 140, 24, "Tooltip target");
  window.end();
  const RestoreStyle restore{window};
  window.show();
  Fl::check();
  Fl_Tooltip::enable();
  Fl_Tooltip::delay(0);
  Fl_Tooltip::hoverdelay(0);
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(false);
#endif
  const auto apply = [&](const editor::EditorAppearance &appearance) {
    editor::apply_editor_appearance(appearance, window, nullptr, nullptr);
  };
  const auto captures = capture_directory();
  const std::array<std::string_view, 2> plus{"+", "+"};
  const std::array<std::string_view, 1> slash{"/"};
  for (const int body : {12, 14}) {
    FL_NORMAL_SIZE = body;
    kit::set_body(body);
    if (body == 14) tooltip_metrics("after a live body change");
    for (const auto theme : {EditorTheme::dark, EditorTheme::copper, EditorTheme::system}) {
      editor::EditorAppearance appearance;
      appearance.theme = theme;
      apply(appearance);
      const auto name = "k3d3-" + std::string(platform_name) + "-" +
                        std::string(editor::theme_name(theme)) + "-" + std::to_string(body);
      const auto preset = editor::theme_role_colors(appearance, EditorRole::toolbar);
      tooltip_ink(preset.value_or(editor::RoleColors{kit::rgb_of(FL_BACKGROUND_COLOR),
                                                   kit::rgb_of(FL_FOREGROUND_COLOR), 0}), name);
      tooltip_metrics(name);
      tooltip_popup(anchor, name, captures);
      status_contract(name);
      chips_contract(name + " Ctrl+Shift+S", chord, plus);
      chips_contract(name + " Up / Down", alternative, slash);
      gallery(captures, name);
    }
  }

  editor::EditorAppearance custom;
  const auto tokens = editor::editor_tokens(custom);
  custom.overrides[toolbar].fill = tokens.input;
  custom.overrides[toolbar].text = tokens.yes;
  apply(custom);
  tooltip_ink({tokens.input, tokens.yes, 0}, "preset override");
  custom.theme = EditorTheme::system;
  apply(custom);
  tooltip_ink({tokens.input, tokens.yes, 0}, "System override");
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(true);
  apply(custom);
  const auto contrast = layerc::platform::high_contrast_colors(layerc::platform::EditorControlRole::toolbar);
  tooltip_ink({layerc::platform::native_rgb_value(contrast.fill),
               layerc::platform::native_rgb_value(contrast.text), 0}, "Windows contrast seam");
#endif
}
