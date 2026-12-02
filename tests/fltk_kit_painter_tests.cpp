#include "appearance_window.hpp"
#include "editor_app.hpp"
#include "editor_color.hpp"
#include "editor_popup.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "kit/check_box.hpp"
#include "kit/color_button.hpp"
#include "kit/painters.hpp"
#include "kit/pointer_state.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#include <windows.h>
#endif

#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Return_Button.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace {
namespace editor = layerc::editor;
namespace kit = editor::kit;
using editor::EditorRole;
using editor::EditorTheme;
using kit::Metric;
using layerc::test::expect;

struct PaintSettings {
  const editor::EditorAppearance appearance = editor::current_editor_style_appearance();
  const Fl_Fontsize font = FL_NORMAL_SIZE;
  const int body = kit::body(), visible_focus = Fl::visible_focus();
  Fl_Window &window;

  ~PaintSettings() {
    kit::clear_pointer_state_for_test();
    Fl::focus(nullptr);
    Fl::visible_focus(visible_focus);
    FL_NORMAL_SIZE = font;
    kit::set_body(body);
#ifdef _WIN32
    layerc::platform::set_native_high_contrast_override(std::nullopt);
#endif
    editor::apply_editor_appearance(appearance, window, nullptr, nullptr);
  }
};

std::filesystem::path capture_directory() {
#ifdef _WIN32
  constexpr auto name = L"LAYERC_TEST_KIT_ROLE_CAPTURES";
  const auto size = GetEnvironmentVariableW(name, nullptr, 0);
  if (!size) return {};
  std::wstring value(size, L'\0');
  const auto copied = GetEnvironmentVariableW(name, value.data(), size);
  if (!copied || copied >= size) return {};
  value.resize(copied);
  return value;
#else
  const auto *value = std::getenv("LAYERC_TEST_KIT_ROLE_CAPTURES");
  return value ? std::filesystem::path(value) : std::filesystem::path{};
#endif
}

struct PixelTap {
  const char *name;
  int x, y;
};

class Pixels {
public:
  explicit Pixels(Fl_Window &window) {
    Fl_Image_Surface surface(window.w(), window.h());
    surface.draw(&window);
    image_.reset(surface.image());
    if (!expect(image_ && image_->data_w() == window.w() && image_->data_h() == window.h() &&
                image_->d() == 3, "capture the fixture at one RGB sample per logical pixel"))
      image_.reset();
  }

  std::uint32_t at(int x, int y) const {
    if (!image_ || x < 0 || y < 0 || x >= image_->data_w() || y >= image_->data_h())
      return 0x1000000U;
    const int stride = image_->ld() ? image_->ld() : image_->data_w() * image_->d();
    const auto *p = image_->array + y * stride + x * image_->d();
    return (static_cast<std::uint32_t>(p[0]) << 16U) |
           (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }

  bool has(std::uint32_t color, int left, int right, int top, int bottom) const {
    for (int y = top; y < bottom; ++y)
      for (int x = left; x < right; ++x)
        if (at(x, y) == color) return true;
    return false;
  }

  void capture(const std::filesystem::path &dir, const std::string &id,
               std::initializer_list<PixelTap> taps) const {
    if (dir.empty() || !image_) return;
    std::ofstream ppm(dir / (id + ".ppm"), std::ios::binary);
    const int width = image_->data_w(), height = image_->data_h();
    const int stride = image_->ld() ? image_->ld() : width * image_->d();
    ppm << "P6\n" << width << ' ' << height << "\n255\n";
    for (int y = 0; y < height; ++y)
      ppm.write(image_->data()[0] + y * stride, width * image_->d());
    std::ofstream samples(dir / (id + ".samples"));
    for (const auto &tap : taps)
      samples << std::dec << tap.name << '@' << tap.x << ',' << tap.y << "=#" << std::uppercase
              << std::hex << std::setfill('0') << std::setw(6) << at(tap.x, tap.y) << '\n';
    expect(ppm.good() && samples.good(), id + " writes the RGB capture and samples");
  }

private:
  std::unique_ptr<Fl_RGB_Image> image_;
};

std::string rgb(std::uint32_t color) {
  std::ostringstream out;
  out << '#' << std::hex << std::setfill('0') << std::setw(6) << color;
  return out.str();
}

void equal_pixel(std::uint32_t actual, std::uint32_t expected, std::string_view where) {
  if (actual != expected)
    expect(false, std::string(where) + ": expected " + rgb(expected) + ", drew " + rgb(actual));
}

void frame(const Pixels &pixels, const Fl_Widget &widget, std::uint32_t fill, std::uint32_t edge,
           Metric thickness, std::string_view where) {
  const int width = kit::metric(thickness);
  for (int i = 0; i < width; ++i) {
    equal_pixel(pixels.at(widget.x() + i, widget.y() + i), edge, where);
    equal_pixel(pixels.at(widget.x() + widget.w() - 1 - i, widget.y() + widget.h() - 1 - i),
                edge, where);
  }
  equal_pixel(pixels.at(widget.x() + widget.w() / 2, widget.y() + width), fill, where);
}

bool text_pixel(const Pixels &pixels, const Fl_Widget &widget, std::uint32_t color,
                int left, int right) {
  const int inset = kit::metric(Metric::focus_width);
  return pixels.has(color, widget.x() + left, widget.x() + right,
                    widget.y() + inset, widget.y() + widget.h() - inset);
}

void button_label(const Pixels &pixels, const Fl_Button &button, std::uint32_t expected,
                  std::string_view where) {
  const int inset = kit::metric(Metric::focus_width);
  if (text_pixel(pixels, button, expected, inset, button.w() - inset)) return;
  const auto alternate = kit::rgb_of(fl_contrast(button.labelcolor(), button.selection_color()));
  std::string details = std::string(where) + ": expected label " + rgb(expected);
  if (button.active_r() && button.value() && alternate != expected)
    details += "; FLTK fl_contrast maps it to " + rgb(alternate) +
        " against selection " + rgb(kit::rgb_of(button.selection_color()));
  expect(false, details);
}

struct PainterFixture {
  Fl_Double_Window window{300, 192, "FLTK painter fixture"};
  Fl_Button button{12, 12, 124, kit::metric(Metric::control_height), "MMMM"};
  Fl_Button primary{160, 12, 124, kit::metric(Metric::control_height), "MMMM"};
  editor::EditorChoice choice{160, 60, 124, kit::metric(Metric::combo_height)};
  Fl_Box unrelated{12, 110, 124, kit::metric(Metric::control_height)};
  kit::CheckBox check{160, 110, 124, kit::metric(Metric::control_height), "Check"};
  kit::ColorButton color{12, 150, 124, kit::metric(Metric::control_height), "Color"};
  Fl_Group field_group{10, 58, 128, kit::metric(Metric::control_height) + 4};
  editor::EditorField<Fl_Input> field{12, 60, 124, kit::metric(Metric::control_height)};
  const PaintSettings restore{.window = window};

  PainterFixture() {
    field_group.end();
    window.end();
    Fl::visible_focus(1);
    editor::primary_button(primary);
    for (auto *control : {&button, &primary}) {
      control->labelsize(FL_NORMAL_SIZE);
      control->labelfont(FL_HELVETICA_BOLD);
    }
    field.textsize(FL_NORMAL_SIZE);
    field.textfont(FL_HELVETICA_BOLD);
    field.value("MMMM");
    choice.textsize(FL_NORMAL_SIZE);
    choice.textfont(FL_HELVETICA_BOLD);
    choice.add("MMMM", 0, [](Fl_Widget *, void *) {});
    choice.value(0);
    unrelated.box(FL_DOWN_BOX);
    window.show();
    Fl::check();
  }
};

void button_contract(PainterFixture &f, const std::string &name) {
  auto &button = f.button;
  auto &primary = f.primary;
  const auto tokens = editor::current_editor_tokens();
  const auto &appearance = editor::current_editor_style_appearance();
  const auto &contrast = editor::editor_style_contrast_palette();
  const bool system = !contrast && appearance.theme == EditorTheme::system;
  const bool outline_states = contrast || system;
  const auto fill = kit::rgb_of(button.color()), text = kit::rgb_of(button.labelcolor());
  const auto border = contrast ? tokens.border : editor::control_border(fill);
  const auto divider = system ? kit::rgb_of(fl_inactive(FL_FOREGROUND_COLOR)) : tokens.divider;
  const auto disabled_label = [&](const Fl_Button &widget) {
    return system ? kit::rgb_of(fl_inactive(widget.labelcolor())) : tokens.disabled;
  };
  const auto idle_and_hot_edge = outline_states ? tokens.accent : border;
  const auto primary_fills = kit::primary_button_fills(appearance, contrast);
  expect(primary_fills.rest == tokens.accent &&
             primary_fills.hover == (outline_states ? tokens.accent : editor::rgb_blend(tokens.accent, text, 40)) &&
             primary_fills.pressed == (outline_states ? tokens.accent : editor::rgb_blend(tokens.accent, fill, 60)),
         name + " primary fills resolve the Buttons role before blending, not the accent passed by FLTK");
  expect(kit::rgb_of(primary.selection_color()) == (contrast ? tokens.accent
      : editor::rgb_blend(tokens.accent, fill, 60)), name + " FLTK selection uses kit primary_pressed");
  Fl::focus(nullptr);
  kit::clear_pointer_state_for_test();
  {
    const Pixels pixels(f.window);
    frame(pixels, button, fill, border, Metric::outline, name + " neutral rest");
    button_label(pixels, button, text, name + " neutral rest");
    frame(pixels, primary, primary_fills.rest, tokens.accent, Metric::outline, name + " primary rest");
    button_label(pixels, primary, tokens.on_accent, name + " primary rest");
  }
  kit::set_pointer_state_for_test(&button, nullptr);
  {
    const Pixels pixels(f.window);
    const auto hot_fill = kit::neutral_button_hover_fill(appearance, contrast);
    expect(hot_fill == (outline_states ? fill : tokens.button_hover), name + " Appearance neutral hover fill");
    frame(pixels, button, hot_fill, idle_and_hot_edge, Metric::outline, name + " neutral hot");
    button_label(pixels, button, text, name + " neutral hot");
  }
  button.value(1);
  kit::set_pointer_state_for_test(&button, &button);
  {
    const Pixels pixels(f.window);
    frame(pixels, button, outline_states ? fill : tokens.pressed, idle_and_hot_edge,
          Metric::outline, name + " neutral pressed, not selection_color");
    button_label(pixels, button, text, name + " neutral pressed");
  }
  button.value(0);
  kit::set_pointer_state_for_test(nullptr, &button);
  frame(Pixels(f.window), button, fill, border, Metric::outline, name + " drag outside releases the painted press");
  kit::clear_pointer_state_for_test();
  button.value(1);
  Fl::focus(&button);
  frame(Pixels(f.window), button, outline_states ? fill : tokens.pressed, tokens.accent,
        Metric::focus_width, name + " focused neutral key press without pushed widget");
  button.value(0);
  Fl::focus(nullptr);
  button.deactivate();
  {
    const Pixels pixels(f.window);
    frame(pixels, button, fill, divider, Metric::outline, name + " disabled neutral keeps its undimmed fill");
    button_label(pixels, button, disabled_label(button), name + " disabled neutral");
  }
  button.activate();
  Fl::focus(nullptr);

  kit::set_pointer_state_for_test(&primary, nullptr);
  {
    const Pixels pixels(f.window);
    frame(pixels, primary, primary_fills.hover, tokens.accent, Metric::outline, name + " primary hot");
    button_label(pixels, primary, tokens.on_accent, name + " primary hot");
  }
  primary.value(1);
  kit::set_pointer_state_for_test(&primary, &primary);
  {
    const Pixels pixels(f.window);
    frame(pixels, primary, primary_fills.pressed, tokens.accent, Metric::outline, name + " primary pressed");
    button_label(pixels, primary, tokens.on_accent, name + " primary pressed");
  }
  primary.value(0);
  kit::clear_pointer_state_for_test();
  Fl::focus(&primary);
  {
    const Pixels pixels(f.window);
    frame(pixels, primary, primary_fills.rest, outline_states ? tokens.on_accent : tokens.text,
          Metric::focus_width, name + " primary inside focus ring");
  }
  Fl::focus(&button);
  frame(Pixels(f.window), button, fill, tokens.accent, Metric::focus_width, name + " neutral inside focus ring");
  Fl::focus(nullptr);
  primary.deactivate();
  {
    const Pixels pixels(f.window);
    frame(pixels, primary, fill, divider, Metric::outline, name + " disabled primary paints the Buttons role fill");
    button_label(pixels, primary, disabled_label(primary), name + " disabled primary label");
  }
  primary.activate();
}

void field_contract(PainterFixture &f, const std::string &name) {
  auto &field = f.field;
  const auto tokens = editor::current_editor_tokens();
  const auto &contrast = editor::editor_style_contrast_palette();
  const bool system = !contrast && editor::current_editor_style_appearance().theme == EditorTheme::system;
  const auto fill = kit::rgb_of(field.color());
  const auto disabled = system ? kit::rgb_of(fl_inactive(FL_FOREGROUND_COLOR)) : tokens.disabled;
  const auto divider = system ? disabled : tokens.divider;
  Fl::focus(&field);
  frame(Pixels(f.window), field, fill, tokens.accent, Metric::focus_width, name + " field focus replaces the outline");
  Fl::focus(&f.button);
  for (auto *target : std::initializer_list<Fl_Widget *>{&field, &f.field_group}) {
    target->deactivate();
    const auto text = field.textcolor();
    const Pixels pixels(f.window);
    frame(pixels, field, fill, divider, Metric::outline, name + " disabled field preserves input fill");
    expect(text_pixel(pixels, field, disabled, 2, field.w() / 2), name + " field paints disabled ink without FLTK dimming");
    expect(field.parent() == &f.field_group && field.textcolor() == text && !field.active_r() &&
               (field.active() != 0) == (target != &field) && Fl::focus() == &f.button,
           name + " disabled draw preserves parent, activity, text and focus");
    target->activate();
  }
  Fl::focus(nullptr);
  f.unrelated.deactivate();
  f.check.deactivate();
  const Pixels pixels(f.window);
  frame(pixels, f.unrelated, kit::rgb_of(fl_inactive(f.unrelated.color())), divider,
        Metric::outline, name + " unmatched box retains FLTK-dimmed fill and takes divider outline");
  const int check_x = f.check.x();
  const int check_y = f.check.y() + (f.check.h() - kit::metric(Metric::checkbox)) / 2;
  equal_pixel(pixels.at(check_x, check_y), divider, name + " check box takes the disabled divider");
  equal_pixel(pixels.at(check_x + 1, check_y + 1), kit::rgb_of(f.check.color()),
              name + " check box takes the disabled role fill");
  f.check.activate();
  f.unrelated.activate();
}

struct OpenChoiceProbe {
  PainterFixture &f;
  std::uint32_t fill, accent;
  const std::string &name;
  bool ran{};

  static void capture_open(void *context) {
    auto &probe = *static_cast<OpenChoiceProbe *>(context);
    auto &choice = probe.f.choice;
    probe.ran = true;
    expect(editor::popup_owner() == &choice && kit::hot_widget() != &choice && Fl::focus() != &choice,
           probe.name + " actual popup is open without hot or focus input");
    frame(Pixels(probe.f.window), choice, probe.fill, probe.accent, Metric::focus_width,
          probe.name + " open drop-down fill and ring");
    if (!editor::popup_pick(choice, 0)) probe.f.window.hide();
  }
};

void dropdown_contract(PainterFixture &f, const std::string &name) {
  auto &choice = f.choice;
  const auto tokens = editor::current_editor_tokens();
  const auto &contrast = editor::editor_style_contrast_palette();
  const bool outline_states = contrast || editor::current_editor_style_appearance().theme == EditorTheme::system;
  const auto rest = kit::rgb_of(choice.color());
  const auto hover = outline_states ? rest : tokens.row_hover;
  Fl::focus(nullptr);
  kit::set_pointer_state_for_test(&choice, nullptr);
  frame(Pixels(f.window), choice, hover, outline_states ? tokens.accent : editor::control_border(rest),
        Metric::outline, name + " hot drop-down");
  kit::clear_pointer_state_for_test();
  OpenChoiceProbe probe{f, hover, tokens.accent, name};
  Fl::add_timeout(0.0, OpenChoiceProbe::capture_open, &probe);
  editor::track_editor_popup(choice);
  Fl::remove_timeout(OpenChoiceProbe::capture_open, &probe);
  expect(probe.ran && !editor::popup_owner(), name + " tracked drop-down test ran and dismissed its popup");

  choice.deactivate();
  const Pixels pixels(f.window);
  const auto disabled = outline_states && !contrast ? kit::rgb_of(fl_inactive(FL_FOREGROUND_COLOR)) : tokens.disabled;
  frame(pixels, choice, tokens.background, outline_states && !contrast ? disabled : tokens.divider,
        Metric::outline, name + " disabled drop-down fill and outline");
  const int inset = kit::metric(Metric::swatch_inset), zone = kit::metric(Metric::chevron_zone);
  expect(!text_pixel(pixels, choice, disabled, inset - 2, inset) &&
             text_pixel(pixels, choice, disabled, inset, inset + kit::scaled(5)),
         name + " disabled drop-down value paints in disabled ink at the value inset");
  const int zone_left = choice.x() + choice.w() - zone, center = zone_left + (zone + 1) / 2;
  int left = choice.x() + choice.w(), right = zone_left;
  for (int x = zone_left; x < choice.x() + choice.w() - kit::metric(Metric::outline); ++x) {
    if (pixels.has(disabled, x, x + 1, choice.y() + 3, choice.y() + choice.h() - 3)) {
      left = std::min(left, x);
      right = std::max(right, x);
    }
  }
  expect(left < center && center < right && (left + right) / 2 >= center - 1 &&
             (left + right) / 2 <= center + 1,
         name + " disabled chevron paints around the center of the scaled chevron zone");
  choice.activate();
}

void role_parts_contract(PainterFixture &f, editor::EditorAppearance appearance, const bool contrast,
                         const std::string &id, const std::filesystem::path &captures) {
  constexpr std::uint32_t button_hover = 0x32644B, button_border = 0xBD8848, edit_hover = 0x3D6693,
                          edit_border = 0x5B8399, disabled = 0xA53655, window_fill = 0x344E61,
                          check_hover = 0x6B4475;
  auto &parts = appearance.overrides;
  parts[static_cast<std::size_t>(EditorRole::button)].hover = button_hover;
  parts[static_cast<std::size_t>(EditorRole::button)].border = button_border;
  parts[static_cast<std::size_t>(EditorRole::edit)].hover = edit_hover;
  parts[static_cast<std::size_t>(EditorRole::edit)].border = edit_border;
  parts[static_cast<std::size_t>(EditorRole::edit)].disabled = disabled;
  parts[static_cast<std::size_t>(EditorRole::window)].fill = window_fill;
  parts[static_cast<std::size_t>(EditorRole::checkbox)].hover = check_hover;
  editor::apply_editor_appearance(appearance, f.window, nullptr, nullptr);
  Fl::focus(nullptr);
  kit::clear_pointer_state_for_test();
  const auto tokens = editor::current_editor_tokens();
  const bool system = appearance.theme == EditorTheme::system;
  const bool outline = contrast || system;
  const auto border = contrast ? tokens.border : button_border;
  const auto hot_edge = outline ? tokens.accent : border;
  const auto pad = kit::metric(Metric::outline);
  const auto sample = [&](Fl_Widget &widget, const char *state, const bool hot,
                          const std::uint32_t fill, const std::uint32_t edge) {
    if (hot) kit::set_pointer_state_for_test(&widget, nullptr);
    const auto name = id + '-' + state;
    const Pixels pixels(f.window);
    frame(pixels, widget, fill, edge, Metric::outline, name);
    pixels.capture(captures, name, {{"fill", widget.x() + widget.w() / 2, widget.y() + pad},
                                   {"outline", widget.x(), widget.y()}});
  };
  const auto rest = kit::rgb_of(f.button.color());
  sample(f.button, "button-rest", false, rest, border);
  sample(f.button, "button-hot", true, contrast ? rest : button_hover, hot_edge);
  sample(f.color, "color-hot", true, contrast ? kit::rgb_of(f.color.color()) : button_hover, hot_edge);
  sample(f.choice, "edit-hot", true, contrast ? kit::rgb_of(f.choice.color()) : edit_hover,
         outline ? tokens.accent : edit_border);
  kit::clear_pointer_state_for_test();
  f.choice.deactivate();
  {
    const Pixels pixels(f.window);
    const auto divider = system ? kit::rgb_of(fl_inactive(FL_FOREGROUND_COLOR)) : tokens.divider;
    const auto ink = contrast ? tokens.disabled : disabled;
    const auto name = id + "-edit-disabled";
    frame(pixels, f.choice, contrast ? tokens.background : window_fill, divider, Metric::outline, name);
    const int inset = kit::metric(Metric::swatch_inset), focus = kit::metric(Metric::focus_width);
    int ink_x = -1, ink_y = -1;
    for (int y = f.choice.y() + focus; y < f.choice.y() + f.choice.h() - focus && ink_x < 0; ++y)
      for (int x = f.choice.x() + inset; x < f.choice.x() + inset + kit::scaled(5); ++x)
        if (pixels.at(x, y) == ink) {
          ink_x = x;
          ink_y = y;
          break;
        }
    expect(ink_x >= 0, name + " draws the resolved disabled value ink");
    if (ink_x >= 0)
      pixels.capture(captures, name,
                     {{"fill", f.choice.x() + f.choice.w() / 2, f.choice.y() + pad},
                      {"base-divider", f.choice.x(), f.choice.y()}, {"value-ink", ink_x, ink_y}});
  }
  f.choice.activate();
  kit::set_pointer_state_for_test(&f.check, nullptr);
  const Pixels pixels(f.window);
  const int size = std::min(kit::metric(Metric::checkbox), f.check.h());
  const int x = f.check.x(), y = f.check.y() + (f.check.h() - size) / 2;
  const auto name = id + "-check-hot";
  equal_pixel(pixels.at(x + size / 2, y + size / 2), contrast ? tokens.input : check_hover, name);
  equal_pixel(pixels.at(x, y), outline ? tokens.accent : kit::rgb_of(f.check.labelcolor()), name);
  pixels.capture(captures, name, {{"fill", x + size / 2, y + size / 2}, {"outline", x, y}});
  kit::clear_pointer_state_for_test();
}

struct CountButton : Fl_Button {
  using Fl_Button::Fl_Button;
  int draws{};
  void draw() override { ++draws; Fl_Button::draw(); }
};

struct CountBox : Fl_Box {
  using Fl_Box::Fl_Box;
  int draws{};
  void draw() override { ++draws; Fl_Box::draw(); }
};

void pointer_contract() {
  editor::EditorApp app;
  Fl_Double_Window window(240, 150, "FLTK hover fixture");
  CountButton left(12, 12, 72, kit::metric(Metric::control_height), "Left");
  CountButton right(112, 12, 72, kit::metric(Metric::control_height), "Right");
  Fl_Check_Button check(12, 56, 100, kit::metric(Metric::control_height), "Check");
  CountBox passive(112, 56, 72, kit::metric(Metric::control_height), "Box");
  Fl_Group return_group(110, 98, 100, kit::metric(Metric::control_height) + 4);
  Fl_Return_Button key(112, 100, 96, kit::metric(Metric::control_height), "Enter");
  return_group.end();
  const PaintSettings restore{.window = window};
  window.end();
  editor::apply_editor_appearance({}, window, nullptr, nullptr);
  window.show();
  window.wait_for_expose();
  Fl::check();
  Fl::flush();
  kit::set_pointer_state_for_test(&left, nullptr);
  Fl::flush();
  const int left_draws = left.draws, right_draws = right.draws;
  kit::set_pointer_state_for_test(&right, nullptr);
  Fl::flush();
  expect(left.draws == left_draws + 1 && right.draws == right_draws + 1,
         "moving seam hot repaints the old and new button once each");

  window.begin();
  auto *doomed = new CountButton(12, 100, 72, kit::metric(Metric::control_height));
  window.end();
  kit::set_pointer_state_for_test(doomed, doomed, doomed);
  delete doomed;
  expect(!kit::hot_widget() && !kit::pressed_widget() && !kit::keyed_widget(),
         "deleted hot, pressed and keyed widgets are dropped safely");

  kit::set_pointer_state_for_test(&check, nullptr);
  Fl::flush();
  expect(check.box() == FL_NO_BOX && !(window.damage() & FL_DAMAGE_ALL), "no-box check probe starts without window damage");
  kit::set_pointer_state_for_test(&passive, nullptr);
  expect((window.damage() & FL_DAMAGE_ALL) != 0, "leaving a no-box check damages the window region (redraw_label)");
  Fl::flush();
  const int passive_draws = passive.draws;
  kit::clear_pointer_state_for_test();
  kit::set_pointer_state_for_test(&passive, nullptr);
  Fl::flush();
  expect(passive.draws == passive_draws, "moving on and off a passive Fl_Box does not repaint it");

  kit::clear_pointer_state_for_test();
  Fl::belowmouse(nullptr);
  Fl::focus(nullptr);
  const int old_x = Fl::e_x, old_y = Fl::e_y;
  Fl::e_x = left.x() + left.w() / 2;
  Fl::e_y = left.y() + left.h() / 2;
  Fl::handle(FL_MOVE, &window);
  Fl::e_x = old_x;
  Fl::e_y = old_y;
  expect(Fl::belowmouse() == &left, "FLTK dispatched movement to the fixture button");
  const auto tokens = editor::current_editor_tokens();
  frame(Pixels(window), left, tokens.button_hover, editor::control_border(kit::rgb_of(left.color())),
        Metric::outline, "EditorWindow dispatch paints hover after Fl::handle_");
  Fl::belowmouse(nullptr);
  kit::clear_pointer_state_for_test();
  const int old_key = Fl::e_keysym, old_state = Fl::e_state;
  Fl::e_keysym = FL_Enter;
  Fl::e_state = 0;
  const auto press_return = [&] {
    expect(Fl::handle(FL_SHORTCUT, &window) && key.value() && kit::keyed_widget() == &key &&
               Fl::focus() != &key && kit::hot_widget() != &key && !Fl::pushed(),
           "handled Enter tracks an unfocused Return button in the child group");
  };
  press_return();
  frame(Pixels(window), key, tokens.pressed, editor::control_border(kit::rgb_of(key.color())),
        Metric::outline, "unfocused neutral shortcut press, not selection_color");
  editor::primary_button(key);
  press_return();
  const auto fills = kit::primary_button_fills(editor::current_editor_style_appearance(),
                                               editor::editor_style_contrast_palette());
  frame(Pixels(window), key, fills.pressed, tokens.accent, Metric::outline, "primary shortcut press");
  Fl::e_keysym = old_key;
  Fl::e_state = old_state;
  window.hide();
}

} // namespace

void fltk_kit_check_contracts();

void fltk_kit_painter_contracts() {
  fltk_kit_check_contracts();
  const layerc::test::EditorTestEnvironment store("layerc-kit-painters", layerc::test::EditorTestScope::widget);
  editor::install_editor_style();
  const auto captures = capture_directory();
  for (const int body : {12, 14}) {
    const auto old_body = kit::body();
    const auto old_font = FL_NORMAL_SIZE;
    kit::set_body(body);
    FL_NORMAL_SIZE = static_cast<Fl_Fontsize>(body);
    {
      PainterFixture fixture;
      const auto run = [&](EditorTheme theme, bool high_contrast, std::string_view label) {
        editor::EditorAppearance appearance;
        appearance.theme = theme;
        if (theme == EditorTheme::teal) {
          const auto tokens = editor::editor_tokens(appearance);
          auto &button = appearance.overrides[static_cast<std::size_t>(EditorRole::button)];
          button.fill = tokens.background;
          button.text = tokens.secondary;
        }
#ifdef _WIN32
        layerc::platform::set_native_high_contrast_override(high_contrast);
#else
        (void)high_contrast;
#endif
        editor::apply_editor_appearance(appearance, fixture.window, nullptr, nullptr);
        expect(editor::editor_style_contrast_palette().has_value() == high_contrast,
               "the probe is running in its requested palette");
        const auto name = std::string(label) + " body " + std::to_string(body);
        button_contract(fixture, name);
        field_contract(fixture, name);
        dropdown_contract(fixture, name);
        if (theme != EditorTheme::teal || high_contrast) {
          const auto state = high_contrast ? "contrast" : theme == EditorTheme::system ? "system" : "copper";
          role_parts_contract(fixture, appearance, high_contrast,
                              std::string(state) + '-' + std::to_string(body), captures);
        }
      };
      run(EditorTheme::copper, false, "Copper");
      run(EditorTheme::teal, false, "Teal with button overrides");
      run(EditorTheme::system, false, "System");
#ifdef _WIN32
      run(EditorTheme::teal, true, "Windows contrast");
#endif
    }
    FL_NORMAL_SIZE = old_font;
    kit::set_body(old_body);
  }
  pointer_contract();
}
