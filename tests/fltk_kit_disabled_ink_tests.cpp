#include "appearance_window.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "fltk_pixel_capture.hpp"
#include "kit/access_keys.hpp"
#include "kit/check_box.hpp"
#include "kit/disabled_ink.hpp"
#include "kit/layout.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#endif

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Item.H>
#include <FL/fl_draw.H>
#include <FL/platform.H>

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>

namespace {
namespace editor = layerc::editor;
namespace kit = editor::kit;
using editor::EditorRole;
using editor::EditorTheme;
using kit::Metric;
using layerc::test::expect;
using layerc::test::fltk_pixels::Pixels;
using layerc::test::fltk_pixels::rgb_hex;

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
  expect(false, name + ": expected " + rgb_hex(expected) +
                    (actual ? ", drew " + rgb_hex(*actual)
                            : ", no enabled label pixel in " + rgb_hex(active_ink)));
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
  Fl_Button button{172, 12, 128, kit::metric(Metric::control_height), "MMMM"};
  kit::CheckBox check{12, 62, 128, kit::metric(Metric::control_height), "MMMM"};
  kit::RadioButton radio{172, 62, 128, kit::metric(Metric::control_height), "MMMM"};
  Fl_Button primary{12, 102, 128, kit::metric(Metric::control_height), "MMMM"};
  Fl_Double_Window menu_window{152, 56, "FLTK disabled menu fixture"};
  MenuProbe menu{12, 12, 128, kit::metric(Metric::control_height)};
  const PaletteGuard restore{.window = window};

  Fixture() {
    menu_window.end();
    window.end();
    menu_window.set_menu_window();
    editor::primary_button(primary);
    for (auto *widget :
         std::initializer_list<Fl_Widget *>{&label, &button, &check, &radio, &primary}) {
      widget->labelfont(FL_HELVETICA_BOLD);
      widget->labelsize(kit::body());
    }
    label.shortcut_label(1);
    menu.item.label("MMMM");
    menu.item.labelfont(FL_HELVETICA_BOLD);
    menu.item.labelsize(kit::body());
    window.show();
    window.wait_for_expose();
    menu_window.show();
    menu_window.wait_for_expose();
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
        expect(false, name + " access-key underline in " + rgb_hex(expected) + ": expected pixel " +
                          rgb_hex(reference) + ", drew " + rgb_hex(pixel));
        return;
      }
    }
  }
  expect(saw_underline, name + " access-key underline has distinct pixels");
}

void palette_contract(Fixture &f, const EditorTheme theme, const bool high_contrast,
                      const bool with_overrides, const std::string &state) {
  const std::string name = state + '-' + std::to_string(kit::body());
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(high_contrast);
#endif
  editor::EditorAppearance appearance;
  appearance.theme = theme;
  const auto override_for = [&](EditorRole role) -> editor::RoleOverride & {
    return appearance.overrides[static_cast<std::size_t>(role)];
  };
  const bool system = theme == EditorTheme::system && !high_contrast;
  if (with_overrides) {
    override_for(EditorRole::button).disabled = system ? 0x254763 : 0x83B5D2;
    if (!system) {
      override_for(EditorRole::label).disabled = 0xC7A872;
      override_for(EditorRole::checkbox).disabled = 0x96BE87;
      override_for(EditorRole::toolbar).disabled = 0xD6A99E;
    }
  }
  auto &label_role = override_for(EditorRole::label);
  if (theme == EditorTheme::teal && !high_contrast)
    label_role.text = editor::editor_tokens(appearance).accent;
  editor::apply_editor_appearance(appearance, f.window, nullptr, nullptr);
  expect(editor::editor_style_contrast_palette().has_value() == high_contrast,
         name + " uses the requested contrast palette");
  if (label_role.text)
    expect(f.label.labelcolor() == kit::fl_of(*label_role.text),
           name + " applies the Labels-role text override");
  const auto toolbar = editor::current_editor_toolbar_colors();
  f.menu_window.color(kit::fl_of(toolbar.fill));
  f.menu.item.labelcolor(kit::fl_of(toolbar.text));

  const auto tokens = editor::current_editor_tokens();
  const auto expected_for = [&](const Fl_Color ink, const EditorRole role) {
    if (!high_contrast)
      if (const auto disabled = override_for(role).disabled) return *disabled;
    return system ? kit::rgb_of(fl_inactive(ink)) : tokens.disabled;
  };
  const auto exact = fl_inactive(f.label.labelcolor());
  const auto mapped = kit::disabled_label_ink(exact);
  expect(system ? !mapped
                : mapped &&
                      kit::rgb_of(*mapped) == expected_for(f.label.labelcolor(), EditorRole::label),
         name + " matches the exact FLTK inactive label colour");
  if (system && with_overrides)
    expect(kit::disabled_label_ink(exact, EditorRole::button) ==
               kit::fl_of(*override_for(EditorRole::button).disabled),
           name + " only the overridden role remaps FLTK System ink");
  const auto near_ink = kit::fl_of(kit::rgb_of(exact) ^ 1U);
  expect(exact != near_ink && !kit::disabled_label_ink(near_ink),
         name + " does not remap a near colour");

  Fl::focus(nullptr);
  const Pixels enabled(f.window);
  const Pixels menu_enabled(f.menu_window);
  f.label.deactivate();
  f.check.deactivate();
  f.radio.deactivate();
  f.button.deactivate();
  f.primary.deactivate();
  f.menu.item.deactivate();
  Fl::focus(nullptr);
  const Pixels disabled(f.window);
  const Pixels menu_disabled(f.menu_window);
  const int pad = kit::metric(Metric::focus_width);
  const auto sample = [&](const Fl_Widget &widget, EditorRole role, int inset, const char *what) {
    probe_ink(enabled, disabled, widget, widget.labelcolor(),
              expected_for(widget.labelcolor(), role), inset, name + ' ' + what);
  };
  sample(f.label, EditorRole::label, pad, "Fl_Box label");
  sample(f.button, EditorRole::button, pad, "neutral button label");
  sample(f.primary, EditorRole::button, pad, "primary button label");
  sample(f.check, EditorRole::checkbox, kit::check_label_offset(), "check-box label");
  sample(f.radio, EditorRole::checkbox, kit::check_label_offset(), "radio label");
  const auto menu_ink = f.menu.item.labelcolor();
  probe_ink(menu_enabled, menu_disabled, f.menu, menu_ink,
            expected_for(menu_ink, EditorRole::toolbar), pad, name + " menu-item label");
  probe_access_key(f, disabled, expected_for(f.label.labelcolor(), EditorRole::label), name);
  f.label.activate();
  f.check.activate();
  f.radio.activate();
  f.button.activate();
  f.primary.activate();
  f.menu.item.activate();
}

} // namespace

void fltk_kit_disabled_ink_contracts() {
  const layerc::test::EditorTestEnvironment store("layerc-kit-disabled-ink",
                                                  layerc::test::EditorTestScope::widget);
  fl_open_display();
  Fl_Box measured(0, 0, 100, kit::metric(Metric::control_height), "&Measure MMM");
  // Use a face the editor doesn't remap, so this isolates label dispatch.
  measured.labelfont(FL_TIMES);
  measured.labelsize(FL_NORMAL_SIZE);
  measured.shortcut_label(1);
  int old_w = 0, old_h = 0, new_w = 0, new_h = 0;
  measured.measure_label(old_w, old_h);
  editor::install_editor_style();
  measured.measure_label(new_w, new_h);
  expect(old_w > 0 && old_h > 0 && old_w == new_w && old_h == new_h,
         "normal-label measurement keeps width and height after editor style install");

  const int old_body = kit::body();
  // The underline probe needs drawn cues. Windows hides them until Alt unless
  // SPI_GETKEYBOARDCUES is on, so pin that setting rather than the host's.
  kit::set_access_key_cue_query_for_test(+[]() noexcept { return true; });
  for (const int body : {12, 14}) {
    kit::set_body(body);
    Fixture fixture;
    palette_contract(fixture, EditorTheme::copper, false, true, "copper-overrides");
    palette_contract(fixture, EditorTheme::teal, false, false, "teal-label-text");
    palette_contract(fixture, EditorTheme::system, false, false, "system-default");
    palette_contract(fixture, EditorTheme::system, false, true, "system-button-override");
#ifdef _WIN32
    palette_contract(fixture, EditorTheme::copper, true, true, "contrast-overrides");
#endif
  }
  kit::set_access_key_cue_query_for_test(nullptr);
  kit::set_body(old_body);
}
