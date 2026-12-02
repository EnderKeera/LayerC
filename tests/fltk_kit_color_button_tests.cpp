#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "diagnostics_window.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "editor_tools.hpp"
#include "kit/check_box.hpp"
#include "kit/color_button.hpp"
#include "kit/pointer_state.hpp"
#include "options_window.hpp"
#include "profile_mutations.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#endif

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Input.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

namespace editor = layerc::editor;
namespace kit = editor::kit;
using kit::Metric;
using layerc::test::expect;

std::filesystem::path capture_directory() {
  constexpr auto name = "LAYERC_TEST_KIT_COLOR_CAPTURES";
#ifdef _WIN32
  const auto size = GetEnvironmentVariableA(name, nullptr, 0);
  if (!size) return {};
  std::string value(size, '\0');
  const auto copied = GetEnvironmentVariableA(name, value.data(), size);
  if (!copied || copied >= size) return {};
  value.resize(copied);
  return value;
#else
  if (const auto *value = std::getenv(name)) return value;
  return {};
#endif
}

class PaintWindow final : public Fl_Double_Window {
public:
  using Fl_Double_Window::Fl_Double_Window;

  void paint() {
    clear_damage(FL_DAMAGE_ALL);
    draw();
  }
};

class Probe {
public:
  Probe(Fl_Window &window, std::string name, const std::filesystem::path &captures,
        PaintWindow *offscreen = nullptr)
      : name_(std::move(name)), width_(window.w()), height_(window.h()), stride_(width_ * 3) {
    Fl_Image_Surface surface(width_, height_);
    if (offscreen) {
      Fl_Surface_Device::push_current(&surface);
      offscreen->paint();
      Fl_Surface_Device::pop_current();
    } else {
      surface.draw(&window);
    }
    image_.reset(surface.image());
    if (image_ && image_->data_w() == width_ && image_->data_h() == height_ && image_->d() == 3) {
      data_ = image_->array;
      if (image_->ld()) stride_ = image_->ld();
    }
    if (!expect(data_ != nullptr, name_ + " produces an RGB image") || captures.empty()) return;
    auto file = captures / name_;
    std::ofstream ppm(file.replace_extension(".ppm"), std::ios::binary);
    ppm << "P6\n" << width_ << ' ' << height_ << "\n255\n";
    for (int y = 0; y < height_; ++y)
      ppm.write(reinterpret_cast<const char *>(data_ + y * stride_), width_ * 3);
    samples_.open(file.replace_extension(".samples"));
    expect(ppm.good() && samples_.is_open(), name_ + " writes capture and samples");
  }

  std::uint32_t at(const int x, const int y) const {
    if (!data_ || x < 0 || y < 0 || x >= width_ || y >= height_) return 0;
    const auto *p = data_ + y * stride_ + x * 3;
    return (static_cast<std::uint32_t>(p[0]) << 16U) |
           (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }

  void pixel(const std::string_view sample, const int x, const int y, const std::uint32_t expected) {
    const auto rgb = at(x, y);
    if (samples_.is_open()) samples_ << sample << '@' << x << ',' << y << '=' << editor::format_rgb(rgb) << '\n';
    if (rgb != expected)
      expect(false, name_ + " " + std::string(sample) + " at (" + std::to_string(x) + "," +
                    std::to_string(y) + "): expected " + editor::format_rgb(expected) +
                    ", got " + editor::format_rgb(rgb));
  }

private:
  std::string name_;
  int width_, height_, stride_;
  std::unique_ptr<Fl_RGB_Image> image_;
  const uchar *data_{};
  std::ofstream samples_;
};

int swatch_size(const Fl_Widget &widget) {
  return std::min(kit::metric(Metric::swatch), std::max(8, widget.h() - 10));
}

void swatch_pixels(Probe &probe, const kit::ColorButton &button,
                   const kit::ControlInk &ink, const std::uint32_t fill) {
  const int inset = kit::metric(Metric::swatch_inset);
  const int size = swatch_size(button);
  const int x = button.x() + inset, y = button.y() + (button.h() - size) / 2;
  const int mid = y + size / 2;
  const auto edge = button.active_r() ? ink.border : ink.disabled;
  probe.pixel("swatch-frame", x, mid, edge);
  probe.pixel("swatch-frame-right", x + size - 1, mid, edge);
  probe.pixel("swatch-frame-top", x + size / 2, y, edge);
  probe.pixel("swatch-frame-bottom", x + size / 2, y + size - 1, edge);
  probe.pixel("swatch-color", x + size / 2, mid, button.swatch());
  probe.pixel("before-swatch", x - 1, mid, fill);
  probe.pixel("after-swatch", x + size, mid, fill);
  probe.pixel("above-swatch", x + size / 2, y - 1, fill);
  probe.pixel("below-swatch", x + size / 2, y + size, fill);
}

void paint_contract(const editor::EditorAppearance &appearance, const std::string &id,
                    const bool state_outline, const std::filesystem::path &captures) {
  PaintWindow window(320, 60);
  kit::ColorButton button(12, 12, 294, kit::metric(Metric::control_height), "Choose color...");
  window.end();
  editor::apply_editor_appearance(appearance, window, nullptr, nullptr);
  const auto tokens = editor::current_editor_tokens();
  const auto ink = kit::control_ink(editor::EditorRole::button, kit::rgb_of(button.color()));
  const auto chip_color = editor::editor_tokens({}).yes;
  button.swatch(chip_color);
  expect(ink.state_outline == state_outline, id + " resolves its palette mode");
  const auto box = button.box();
  editor::primary_button(button);
  editor::refresh_primary_button(button);
  expect(!editor::is_primary_button(button) && button.box() == box &&
             kit::rgb_of(button.color()) == ink.fill,
         id + " stays neutral through both primary helpers");

  const int x = button.x(), y = button.y(), right = x + button.w() - 1, mid = y + button.h() / 2;
  const int inset = kit::metric(Metric::swatch_inset), size = swatch_size(button);
  const int left = x + size + 2 * inset;
  const auto probe_state = [&](const char *name, const bool hot, const bool pressed,
                               const std::uint32_t fill, const std::uint32_t outline) {
    kit::set_pointer_state_for_test(hot ? &button : nullptr, pressed ? &button : nullptr);
    button.value(pressed ? 1 : 0);
    Probe probe(window, id + "-" + name, captures, &window);
    probe.pixel("button-fill", right - 4, mid, fill);
    probe.pixel("button-outline", right, mid, outline);
    swatch_pixels(probe, button, ink, fill);
    if (std::string_view(name) == "rest") {
      const int swatch_y = y + (button.h() - size) / 2;
      bool before_label = true, label_ink = false;
      for (int row = y + 1; row < y + button.h() - 1; ++row) {
        for (int col = x + 1; col < left; ++col) {
          if (row < swatch_y || row >= swatch_y + size || col < x + inset || col >= x + inset + size)
            before_label &= probe.at(col, row) == fill;
        }
        for (int col = left; col < right; ++col)
          label_ink |= probe.at(col, row) != fill;
      }
      expect(before_label && label_ink, id + " has no label ink before the label starts");
    }
  };
  probe_state("rest", false, false, ink.fill, ink.border);
  probe_state("hot", true, false, state_outline ? ink.fill : tokens.button_hover,
              state_outline ? ink.accent : ink.border);
  probe_state("pressed", true, true, state_outline ? ink.fill : tokens.pressed,
              state_outline ? ink.accent : ink.border);
  button.deactivate();
  probe_state("disabled", false, false, ink.fill, ink.divider);
  button.activate();
  kit::clear_pointer_state_for_test();
  Fl::focus(&button);
  Probe focus(window, id + "-focus", captures, &window);
  focus.pixel("ring", right - 4, y, ink.accent);
  focus.pixel("ring-inner", right - 4, y + 1, ink.accent);
  focus.pixel("focused-fill", right - 4, mid, ink.fill);
  Fl::focus(nullptr);
}

int text_width(const char *label, const Fl_Font font, const Fl_Fontsize size) {
  fl_font(font, size);
  int width = 0, height = 0;
  fl_measure(label, width, height);
  return width;
}

void check_chooser(Fl_Window &window, const std::string_view field_label, const std::string_view button_label,
                   const std::string_view name, const bool appearance, const int body,
                   const std::uint32_t initial, const std::uint32_t fallback) {
  Fl_Input *field{};
  kit::ColorButton *button{};
  for (int i = 0; i < window.children(); ++i) {
    auto *child = window.child(i);
    if (!child->label()) continue;
    if (field_label == child->label()) field = dynamic_cast<Fl_Input *>(child);
    if (button_label == child->label()) button = dynamic_cast<kit::ColorButton *>(child);
  }
  const std::string id = (appearance ? "appearance" : "panel-colors") +
                         std::string(" body=") + std::to_string(body) + " " + std::string(button_label);
  if (!expect(button && field, id + " has its input and kit color button")) return;
  const int inset = kit::metric(Metric::swatch_inset);
  const int available = button->w() - (2 * inset + swatch_size(*button) + inset / 2);
  const int needed = text_width(button->label(), button->labelfont(), button->labelsize());
  expect(needed <= available && button->labelsize() == body, id + " label fits at its body size");
  std::cout << "FIT " << id << " need=" << needed << " available=" << available << " button=" << button->w();
  if (appearance) {
    const int field_min = text_width("#DDDDDD", field->textfont(), field->textsize()) + Fl::box_dw(field->box()) + 2;
    expect(field->x() == 150 && field->w() >= field_min && button->x() + button->w() == 505 &&
               field->x() + field->w() + 10 == button->x(), id + " keeps its hex input and right edge");
    std::cout << " field=" << field->w() << " field-min=" << field_min;
  } else {
    const auto layout = editor::panel_colors_layout();
    expect(button->x() == layout.button_x && button->w() == layout.button_width &&
               window.w() == layout.button_x + layout.button_width + 15, id + " uses the measured chooser column");
  }
  std::cout << '\n';
  const auto match = [&](const std::uint32_t color, const std::string_view state) {
    expect(button->swatch() == color && editor::accessibility::accessible_name(*button) ==
               editor::accessibility::color_button_name(name, editor::format_rgb(color)),
           id + " swatch/name " + std::string(state) + " expects " + editor::format_rgb(color));
  };
  match(initial, "initial agreement");
  const auto valid = editor::editor_tokens({}).warning;
  field->value(editor::format_rgb(valid).c_str());
  field->do_callback();
  match(valid, "after valid hex");
  field->value("");
  field->do_callback();
  match(fallback, "after empty hex");
  field->value("invalid");
  field->do_callback();
  match(fallback, "after invalid hex");
  field->value(appearance ? "" : editor::format_rgb(initial).c_str());
  field->do_callback();
}

struct DialogProbe {
  std::function<void(Fl_Window &)> inspect;
  bool delivered{};

  static void run(void *data) {
    auto &self = *static_cast<DialogProbe *>(data);
    if (auto *dialog = Fl::modal()) {
      self.delivered = true;
      self.inspect(*dialog);
      dialog->hide();
    }
  }
};

void chooser_screenshot(Fl_Window &window, const std::string &id,
                        const std::filesystem::path &captures) {
  if (captures.empty()) return;
  Probe probe(window, id, captures);
  for (int i = 0; i < window.children(); ++i)
    if (auto *button = dynamic_cast<kit::ColorButton *>(window.child(i))) {
      const auto ink = kit::control_ink(editor::EditorRole::button, kit::rgb_of(button->color()));
      swatch_pixels(probe, *button, ink, ink.fill);
    }
}

void dialog_contract(Fl_Window &root, const int body, const std::filesystem::path &captures) {
  const editor::EditorAppearance appearance{};
  const auto tokens = editor::editor_tokens(appearance);
  const auto colors = editor::theme_role_colors(appearance, editor::EditorRole::window);
  if (!expect(colors.has_value(), "Copper resolves the initial Appearance role")) return;
  const auto suffix = "-body-" + std::to_string(body);
  const std::array appearance_fields{"Accent #RRGGBB", "Role fill", "Role text", "Role selection"};
  const std::array appearance_labels{"Choose accent...", "Choose fill...", "Choose text...", "Choose selection..."};
  const std::array expected{tokens.accent, colors->fill, colors->text, colors->selection};
  DialogProbe appearance_probe{[&](Fl_Window &window) {
    chooser_screenshot(window, "dialog-appearance" + suffix, captures);
    for (std::size_t i = 0; i < expected.size(); ++i)
      check_chooser(window, appearance_fields[i], appearance_labels[i], appearance_labels[i],
                    true, body, expected[i], expected[i]);
  }};
  Fl::add_timeout(0, DialogProbe::run, &appearance_probe);
  const auto draft = editor::edit_editor_appearance(appearance, root, nullptr, nullptr);
  Fl::remove_timeout(DialogProbe::run, &appearance_probe);
  expect(appearance_probe.delivered && !draft, "Appearance probes its own modal and cancels");

  const editor::PanelColorValues panel{{tokens.yes, tokens.input, tokens.accent, tokens.text}};
  const std::array panel_names{"Fill", "Background", "Border", "Text"};
  DialogProbe panel_probe{[&](Fl_Window &window) {
    chooser_screenshot(window, "dialog-panel-colors" + suffix, captures);
    for (std::size_t i = 0; i < panel.values.size(); ++i) {
      const std::string name(panel_names[i]);
      check_chooser(window, name + " #RRGGBB", "Choose " + name + "...", name, false, body,
                    panel.values[i], editor::current_editor_tokens().disabled);
    }
  }};
  Fl::add_timeout(0, DialogProbe::run, &panel_probe);
  const auto edit = editor::edit_panel_colors(panel);
  Fl::remove_timeout(DialogProbe::run, &panel_probe);
  expect(panel_probe.delivered && !edit, "Panel colors probes its own modal and cancels");
}

void check_screenshot(Fl_Group &group, Probe &probe) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *check = dynamic_cast<kit::CheckBox *>(child)) {
      const auto ink = kit::control_ink(editor::EditorRole::checkbox, kit::rgb_of(check->color()));
      const int size = kit::metric(Metric::checkbox);
      probe.pixel("check-fill", check->x() + size / 2, check->y() + (check->h() - size) / 2 + 1,
                  check->value() ? ink.accent : ink.input);
    } else if (auto *radio = dynamic_cast<kit::RadioButton *>(child)) {
      const auto ink = kit::control_ink(editor::EditorRole::checkbox, kit::rgb_of(radio->color()));
      const int size = kit::metric(Metric::checkbox);
      probe.pixel("radio-center", radio->x() + size / 2, radio->y() + radio->h() / 2,
                  radio->value() ? ink.accent : ink.input);
    } else if (auto *nested = child->as_group()) {
      check_screenshot(*nested, probe);
    }
  }
}

void check_dialog_screenshots(const int body, const std::filesystem::path &captures) {
  if (captures.empty()) return;
  const auto suffix = "-body-" + std::to_string(body);
  editor::EditorOptions options{};
  options.visual_recognition = true;
  editor::OptionsWindow window(options, {}, 740, {}, {}, {});
  window.show();
  Fl::focus(nullptr);
  Probe options_image(window, "dialog-options" + suffix, captures);
  check_screenshot(window, options_image);
  window.hide();
  editor::DiagnosticsWindow diagnostics([] {
    editor::DaemonStatus snapshot;
    snapshot.running = true;
    snapshot.payload_json = R"({"schemaVersion":1})";
    return snapshot;
  });
  diagnostics.show();
  if (auto *dialog = Fl::first_window()) {
    Fl::focus(nullptr);
    Probe diagnostics_image(*dialog, "dialog-diagnostics" + suffix, captures);
    check_screenshot(*dialog, diagnostics_image);
  }
  diagnostics.hide();
}

} // namespace

void fltk_kit_color_button_contracts() {
  const layerc::test::EditorTestEnvironment store("layerc-kit-color-button", layerc::test::EditorTestScope::widget);
  editor::install_editor_style();
  const auto existing = editor::current_editor_style_appearance();
  const auto previous_size = FL_NORMAL_SIZE;
  const int previous_body = kit::body(), previous_focus = Fl::visible_focus();
  const auto captures = capture_directory();
  Fl_Double_Window root(100, 60);
  root.end();
  Fl::focus(nullptr);
  Fl::visible_focus(1);
  for (const int body : {12, 14}) {
    FL_NORMAL_SIZE = static_cast<Fl_Fontsize>(body);
    kit::set_body(body);
    const auto suffix = "-body-" + std::to_string(body) + "-color";
#ifdef _WIN32
    layerc::platform::set_native_high_contrast_override(false);
#endif
    for (const auto &[theme, name] : {std::pair{editor::EditorTheme::copper, "copper"},
                                     std::pair{editor::EditorTheme::teal, "teal"},
                                     std::pair{editor::EditorTheme::system, "system"}}) {
      editor::EditorAppearance appearance{};
      appearance.theme = theme;
      paint_contract(appearance, name + suffix, theme == editor::EditorTheme::system, captures);
    }
#ifdef _WIN32
    layerc::platform::set_native_high_contrast_override(true);
    paint_contract({}, "contrast" + suffix, true, captures);
    layerc::platform::set_native_high_contrast_override(false);
#endif
    editor::apply_editor_appearance({}, root, nullptr, nullptr);
    dialog_contract(root, body, captures);
    check_dialog_screenshots(body, captures);
  }
  Fl::visible_focus(previous_focus);
  FL_NORMAL_SIZE = previous_size;
  kit::set_body(previous_body);
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(std::nullopt);
#endif
  editor::apply_editor_appearance(existing, root, nullptr, nullptr);
}
