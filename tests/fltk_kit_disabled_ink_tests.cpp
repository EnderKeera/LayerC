#include "appearance_window.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "kit/disabled_ink.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#endif

#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Menu_Item.H>
#include <FL/fl_draw.H>
#include <FL/platform.H>

#include <cstdint>
#include <iomanip>
#include <initializer_list>
#include <memory>
#include <optional>
#include <sstream>
#include <string>

namespace {
namespace editor = layerc::editor;
namespace kit = editor::kit;
using editor::EditorRole;
using editor::EditorTheme;
using kit::Metric;
using layerc::test::expect;

class Pixels {
public:
  explicit Pixels(Fl_Window &window) {
    Fl_Image_Surface surface(window.w(), window.h());
    surface.draw(&window);
    image_.reset(surface.image());
    if (!expect(image_ && image_->data_w() == window.w() && image_->data_h() == window.h() &&
                image_->d() == 3, "capture disabled labels at one RGB sample per logical pixel"))
      image_.reset();
  }

  std::uint32_t at(int x, int y) const {
    if (!image_) return 0x1000000U;
    const int stride = image_->ld() ? image_->ld() : image_->data_w() * image_->d();
    const auto *p = image_->array + y * stride + x * image_->d();
    return (static_cast<std::uint32_t>(p[0]) << 16U) |
           (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }

private:
  std::unique_ptr<Fl_RGB_Image> image_;
};

std::string rgb(const std::uint32_t color) {
  std::ostringstream out;
  out << '#' << std::hex << std::setw(6) << std::setfill('0') << color;
  return out.str();
}

void probe_ink(const Pixels &enabled, const Pixels &disabled, const Fl_Widget &widget,
               const Fl_Color source, const std::uint32_t expected, const int inset,
               const std::string &name) {
  const auto active_ink = kit::rgb_of(source);
  const int pad = kit::metric(Metric::focus_width);
  std::optional<std::uint32_t> actual;
  for (int y = widget.y() + pad; y < widget.y() + widget.h() - pad; ++y) {
    for (int x = widget.x() + inset; x < widget.x() + widget.w() - pad; ++x) {
      if (enabled.at(x, y) != active_ink) continue;
      const auto pixel = disabled.at(x, y);
      if (pixel == expected) return;
      if (!actual) actual = pixel;
    }
  }
  expect(false, name + ": expected " + rgb(expected) +
      (actual ? ", drew " + rgb(*actual) : ", no enabled label pixel in " + rgb(active_ink)));
}

class MenuProbe : public Fl_Box {
public:
  using Fl_Box::Fl_Box;
  Fl_Menu_Item item{};
protected:
  void draw() override {
    draw_box();
    item.draw(x(), y(), w(), h(), nullptr);
  }
};

struct PaletteGuard {
  const editor::EditorAppearance appearance = editor::current_editor_style_appearance();
  Fl_Window &window;

  ~PaletteGuard() {
#ifdef _WIN32
    layerc::platform::set_native_high_contrast_override(std::nullopt);
#endif
    editor::apply_editor_appearance(appearance, window, nullptr, nullptr);
  }
};

struct Fixture {
  Fl_Double_Window window{320, 144, "FLTK disabled label fixture"};
  Fl_Box label{12, 12, 128, kit::metric(Metric::control_height), "MMMM"};
  Fl_Check_Button check{172, 12, 128, kit::metric(Metric::control_height), "MMMM"};
  Fl_Button button{12, 62, 128, kit::metric(Metric::control_height), "MMMM"};
  MenuProbe menu{172, 62, 128, kit::metric(Metric::control_height)};
  const PaletteGuard restore{.window = window};

  Fixture() {
    window.end();
    for (auto *widget : std::initializer_list<Fl_Widget *>{&label, &check, &button}) {
      widget->labelfont(FL_HELVETICA_BOLD);
      widget->labelsize(FL_NORMAL_SIZE);
    }
    label.shortcut_label(1);
    menu.item.label("MMMM");
    menu.item.labelfont(FL_HELVETICA_BOLD);
    menu.item.labelsize(FL_NORMAL_SIZE);
    window.show();
    window.wait_for_expose();
  }
};

void probe_access_key(Fixture &f, const Pixels &plain, const std::uint32_t expected,
                      const std::string &name) {
  auto &label = f.label;
  label.label("&MMMM");
  const Pixels marked(f.window);
  const auto old_ink = label.labelcolor();
  label.activate();
  label.labelcolor(kit::fl_of(expected));
  const Pixels reference_marked(f.window);
  label.label("MMMM");
  const Pixels reference_plain(f.window);
  label.labelcolor(old_ink);
  label.deactivate();

  bool saw_underline = false;
  for (int y = label.y(); y < label.y() + label.h(); ++y) {
    for (int x = label.x(); x < label.x() + label.w(); ++x) {
      const auto reference = reference_marked.at(x, y);
      if (reference == reference_plain.at(x, y)) continue;
      saw_underline = true;
      const auto pixel = marked.at(x, y);
      if (pixel != reference || pixel == plain.at(x, y)) {
        expect(false, name + " access-key underline in " + rgb(expected) +
            ": expected pixel " + rgb(reference) + ", drew " + rgb(pixel));
        return;
      }
    }
  }
  expect(saw_underline, name + " access-key underline has distinct pixels");
}

void palette_contract(Fixture &f, const EditorTheme theme, const bool high_contrast,
                      const std::string &name) {
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(high_contrast);
#endif
  editor::EditorAppearance appearance;
  appearance.theme = theme;
  auto &role = appearance.overrides[static_cast<std::size_t>(EditorRole::label)];
  if (theme == EditorTheme::teal && !high_contrast) role.text = editor::editor_tokens(appearance).accent;
  editor::apply_editor_appearance(appearance, f.window, nullptr, nullptr);
  expect(editor::editor_style_contrast_palette().has_value() == high_contrast,
         name + " uses the requested contrast palette");
  if (role.text)
    expect(f.label.labelcolor() == kit::fl_of(*role.text), name + " applies the Labels-role text override");
  f.menu.item.labelcolor(kit::fl_of(editor::current_editor_toolbar_colors().text));

  const auto tokens = editor::current_editor_tokens();
  const bool system = theme == EditorTheme::system && !high_contrast;
  const auto expected_for = [&](const Fl_Color ink) {
    return system ? kit::rgb_of(fl_inactive(ink)) : tokens.disabled;
  };
  const auto exact = fl_inactive(f.label.labelcolor());
  const auto mapped = kit::disabled_label_ink(exact);
  expect(system ? !mapped : mapped && *mapped == kit::fl_of(tokens.disabled),
         name + " matches the exact FLTK inactive label colour");
  const auto near_ink = kit::fl_of(kit::rgb_of(exact) ^ 1U);
  expect(exact != near_ink && !kit::disabled_label_ink(near_ink), name + " does not remap a near colour");

  Fl::focus(nullptr);
  const Pixels enabled(f.window);
  f.label.deactivate();
  f.check.deactivate();
  f.button.deactivate();
  f.menu.item.deactivate();
  Fl::focus(nullptr);
  const Pixels disabled(f.window);
  const int pad = kit::metric(Metric::focus_width);
  probe_ink(enabled, disabled, f.label, f.label.labelcolor(), expected_for(f.label.labelcolor()),
            pad, name + " Fl_Box label");
  probe_ink(enabled, disabled, f.check, f.check.labelcolor(), expected_for(f.check.labelcolor()),
            f.check.labelsize() + kit::metric(Metric::swatch_inset), name + " check-box label");
  probe_ink(enabled, disabled, f.button, f.button.labelcolor(), expected_for(f.button.labelcolor()),
            pad, name + " neutral button label");
  const auto menu_ink = f.menu.item.labelcolor();
  probe_ink(enabled, disabled, f.menu, menu_ink, expected_for(menu_ink), pad, name + " menu-item label");
  probe_access_key(f, disabled, expected_for(f.label.labelcolor()), name);
  f.label.activate();
  f.check.activate();
  f.button.activate();
  f.menu.item.activate();
}

} // namespace

void fltk_kit_disabled_ink_contracts() {
  const layerc::test::EditorTestEnvironment store("layerc-kit-disabled-ink", layerc::test::EditorTestScope::widget);
  fl_open_display();
  Fl_Box measured(0, 0, 100, kit::metric(Metric::control_height), "&Measure MMM");
  measured.labelfont(FL_COURIER);
  measured.labelsize(FL_NORMAL_SIZE);
  measured.shortcut_label(1);
  int old_w = 0, old_h = 0, new_w = 0, new_h = 0;
  measured.measure_label(old_w, old_h);
  editor::install_editor_style();
  measured.measure_label(new_w, new_h);
  expect(old_w > 0 && old_h > 0 && old_w == new_w && old_h == new_h,
         "normal-label measurement keeps width and height after editor style install");

  Fixture fixture;
  palette_contract(fixture, EditorTheme::copper, false, "Copper");
  palette_contract(fixture, EditorTheme::teal, false, "Teal with Labels-role override");
  palette_contract(fixture, EditorTheme::system, false, "System");
#ifdef _WIN32
  palette_contract(fixture, EditorTheme::teal, true, "Windows contrast");
#endif
}
