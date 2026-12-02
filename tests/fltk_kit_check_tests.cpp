#include "appearance_window.hpp"
#include "editor_appearance.hpp"
#include "editor_color.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "kit/check_box.hpp"
#include "kit/layout.hpp"
#include "kit/pointer_state.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#endif

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace {

namespace editor = layerc::editor;
namespace kit = editor::kit;
using kit::Metric;
using layerc::test::expect;

std::filesystem::path capture_directory() {
  constexpr auto name = "LAYERC_TEST_KIT_CHECK_CAPTURES";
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

std::string hex(const std::uint32_t rgb) {
  std::ostringstream out;
  out << '#' << std::hex << std::setfill('0') << std::setw(6) << rgb;
  return out.str();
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
  Probe(PaintWindow &window, std::string id, const std::filesystem::path &captures)
      : id_(std::move(id)) {
    Fl_Image_Surface surface(window.w(), window.h());
    Fl_Surface_Device::push_current(&surface);
    window.paint();
    Fl_Surface_Device::pop_current();
    image_.reset(surface.image());
    if (!expect(image_ && image_->data_w() == window.w() && image_->data_h() == window.h() &&
                image_->d() == 3, id_ + " offscreen RGB image")) {
      image_.reset();
      return;
    }
    stride_ = image_->ld() ? image_->ld() : image_->data_w() * image_->d();
    if (!captures.empty()) {
      auto file = captures / id_;
      std::ofstream ppm(file.replace_extension(".ppm"), std::ios::binary);
      ppm << "P6\n" << image_->data_w() << ' ' << image_->data_h() << "\n255\n";
      for (int y = 0; y < image_->data_h(); ++y)
        ppm.write(image_->data()[0] + y * stride_, image_->data_w() * image_->d());
      samples_.open(file.replace_extension(".samples"));
      expect(ppm.good() && samples_.is_open(), id_ + " writes capture and pixel samples");
    }
  }

  std::uint32_t at(const int x, const int y) const {
    if (!image_) return 0;
    const auto *p = image_->array + y * stride_ + x * 3;
    return (static_cast<std::uint32_t>(p[0]) << 16U) |
           (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }

  std::uint32_t sample(const std::string_view what, const int x, const int y) {
    const auto rgb = at(x, y);
    if (samples_.is_open()) samples_ << what << '@' << x << ',' << y << '=' << hex(rgb) << '\n';
    return rgb;
  }

  void pixel(const std::string_view what, const int x, const int y, const std::uint32_t expected) {
    const auto rgb = sample(what, x, y);
    if (rgb != expected)
      expect(false, id_ + " " + std::string(what) + " at (" + std::to_string(x) + "," +
                        std::to_string(y) + "): expected " + hex(expected) + ", got " + hex(rgb));
  }

  void check(const bool good, const std::string_view what) const {
    expect(good, id_ + " " + std::string(what));
  }

private:
  std::string id_;
  std::unique_ptr<Fl_RGB_Image> image_;
  int stride_{};
  std::ofstream samples_;
};

struct RestorePaint {
  Fl_Window &window;
  editor::EditorAppearance appearance = editor::current_editor_style_appearance();
  Fl_Fontsize font = FL_NORMAL_SIZE;
  int body = kit::body(), focus = Fl::visible_focus();
  int x = Fl::e_x, y = Fl::e_y, event = Fl::e_number;

  ~RestorePaint() {
    kit::clear_pointer_state_for_test();
    Fl::belowmouse(nullptr);
    Fl::focus(nullptr);
    Fl::visible_focus(focus);
    Fl::e_x = x;
    Fl::e_y = y;
    Fl::e_number = event;
    FL_NORMAL_SIZE = font;
    kit::set_body(body);
#ifdef _WIN32
    layerc::platform::set_native_high_contrast_override(std::nullopt);
#endif
    editor::apply_editor_appearance(appearance, window, nullptr, nullptr);
  }
};

struct LabelSize {
  int width, height, line;
};

LabelSize label_size(const Fl_Widget &widget, const char *text, int width = 0) {
  fl_font(widget.labelfont(), widget.labelsize());
  const auto shortcut = fl_draw_shortcut;
  fl_draw_shortcut = widget.shortcut_label() != 0;
  int height = 0;
  fl_measure(text, width, height);
  fl_draw_shortcut = shortcut;
  return {width, height, fl_height()};
}

void pointer_state(Fl_Window &window, Fl_Widget &widget,
                   const bool hot, const bool pressed, const bool inside = true) {
  if (pressed) {
    Fl::e_x = inside ? widget.x() + widget.w() / 2 : widget.x() - 1;
    Fl::e_y = widget.y() + widget.h() / 2;
    Fl::handle(FL_MOVE, &window);
  }
  kit::set_pointer_state_for_test(hot ? &widget : nullptr, pressed ? &widget : nullptr);
}

struct Palette {
  editor::EditorTokens tokens;
  editor::RoleColors role;
  std::uint32_t border, divider, disabled;
  bool outline;
};

Palette palette(const editor::EditorAppearance &appearance) {
  constexpr auto role = editor::EditorRole::checkbox;
  const auto tokens = editor::current_editor_tokens();
  if (const auto &contrast = editor::editor_style_contrast_palette()) {
    return {tokens, contrast->roles[static_cast<std::size_t>(role)],
            tokens.border, tokens.divider, tokens.disabled, true};
  }
  const auto preset = editor::theme_role_colors(appearance, role);
  const auto colors = preset.value_or(editor::RoleColors{
      kit::rgb_of(FL_BACKGROUND_COLOR), kit::rgb_of(FL_FOREGROUND_COLOR),
      kit::rgb_of(FL_SELECTION_COLOR)});
  const auto disabled = preset ? tokens.disabled : kit::rgb_of(fl_inactive(FL_FOREGROUND_COLOR));
  return {tokens, colors, editor::control_border(colors.fill),
          preset ? tokens.divider : disabled, disabled, !preset};
}

void box_geometry(Probe &probe, const int x, const int y, const int size,
                  const std::uint32_t border, const std::uint32_t background) {
  probe.pixel("left", x, y + size / 2, border);
  probe.pixel("right", x + size - 1, y + size / 2, border);
  probe.pixel("bottom", x + size / 2, y + size - 1, border);
  probe.pixel("before", x - 1, y + size / 2, background);
  probe.pixel("after", x + size, y + size / 2, background);
  probe.pixel("above", x + size / 2, y - 1, background);
  probe.pixel("below", x + size / 2, y + size, background);
}

void focus_ring(Probe &probe, const Fl_Widget &widget, const std::uint32_t accent,
                const std::uint32_t background) {
  const int left = widget.x(), top = widget.y();
  const int label = label_size(widget, widget.label()).width;
  const int right = left + kit::check_label_offset() + label + kit::check_ring_margin();
  probe.check(right < left + widget.w(), "fixture is wider than the label focus ring");
  for (int y : {top, top + 1}) {
    bool continuous = true;
    for (int x = left; x < right; ++x) continuous &= probe.at(x, y) == accent;
    probe.check(continuous, "focus ring is continuous from the box through the label margin");
    probe.pixel("ring-left", left, y, accent);
    probe.pixel("ring-end", right - 1, y, accent);
    probe.pixel("beyond-ring", right, y, background);
    probe.pixel("widget-edge", left + widget.w() - 1, y, background);
  }
  probe.pixel("ring-bottom", right - 1, top + widget.h() - 1, accent);
}

void check_states(PaintWindow &window, kit::CheckBox &check, kit::CheckBox &wrapped,
                  const Palette &p, const std::string &prefix,
                  const std::filesystem::path &captures) {
  const auto &t = p.tokens;
  const auto hover_fill = p.outline ? t.input : t.button_hover;
  const auto hover_border = p.outline ? t.accent : p.role.text;
  const auto pressed_fill = p.outline ? t.input : t.pressed;
  const auto pressed_border = p.outline ? t.accent : p.border;
  const auto checked_hot = p.outline ? t.accent : editor::rgb_blend(t.accent, p.role.text, 40);
  const auto checked_pressed = p.outline ? t.accent : editor::rgb_blend(t.accent, p.role.fill, 60);
  const struct {
    const char *name;
    kit::CheckState state;
    std::uint32_t fill, border;
    bool inside = true;
  } cases[] = {
      {"rest", {}, t.input, p.border},
      {"hot", {.hot = true}, hover_fill, hover_border},
      {"pressed", {.hot = true, .pressed = true}, pressed_fill, pressed_border},
      {"drag-out", {.hot = true, .pressed = true}, hover_fill, hover_border, false},
      {"checked", {.checked = true}, t.accent, t.accent},
      {"checked-hot", {.checked = true, .hot = true}, checked_hot, checked_hot},
      {"checked-pressed", {.checked = true, .hot = true, .pressed = true},
       checked_pressed, checked_pressed},
      {"disabled", {.enabled = false}, p.role.fill, p.divider},
      {"disabled-checked", {.checked = true, .enabled = false}, p.divider, p.divider},
  };
  const int size = kit::metric(Metric::checkbox);
  const int x = check.x(), y = check.y() + (check.h() - size) / 2;
  for (const auto &c : cases) {
    check.value(c.state.checked);
    if (c.state.enabled) check.activate(); else check.deactivate();
    pointer_state(window, check, c.state.hot, c.state.pressed, c.inside);
    Fl::focus(nullptr);
    Probe probe(window, prefix + "check-" + c.name, captures);
    probe.pixel("fill", x + size / 2, y + 2, c.fill);
    probe.pixel("outline", x, y + size / 2, c.border);
    if (c.state.checked) {
      const int start_x = size * 7 / 16, start_y = size * 12 / 16;
      const int dx = size * 12 / 16 - start_x, dy = start_y - size * 5 / 16;
      const int tx = dx / 2;
      const int ty = start_y - (tx * dy + dx / 2) / dx;
      probe.pixel("tick", x + start_x + tx, y + ty, c.state.enabled ? t.on_accent : p.disabled);
    }
    if (std::string_view(c.name) == "rest") {
      box_geometry(probe, x, y, size, p.border, t.background);
      const int lx = x + kit::check_label_offset();
      bool clear_gap = true, has_label_ink = false;
      for (int row = check.y(); row < check.y() + check.h(); ++row) {
        for (int col = x + size; col < lx; ++col)
          clear_gap &= probe.at(col, row) == t.background;
        for (int col = lx; col < x + check.w(); ++col)
          has_label_ink |= probe.at(col, row) != t.background;
      }
      probe.check(clear_gap && has_label_ink, "label starts at or after check_label_offset");
      probe.pixel("label-gap", lx - 1, y + size / 2, t.background);
    }
  }

  check.activate();
  check.value(0);
  kit::clear_pointer_state_for_test();
  Fl::focus(&check);
  Probe focused(window, prefix + "check-focused", captures);
  focus_ring(focused, check, t.accent, t.background);
  Fl::focus(nullptr);

  const auto text = label_size(wrapped, wrapped.label(), wrapped.w() - kit::check_label_offset());
  const int wrap_size = std::min(size, text.line);
  const int top = wrapped.y() + (wrapped.h() - text.height) / 2 + (text.line - wrap_size) / 2;
  Probe wrap(window, prefix + "check-wrapped", captures);
  wrap.check(text.height == 2 * text.line, "fixture label wraps to exactly two lines");
  box_geometry(wrap, wrapped.x(), top, wrap_size, p.border, t.background);
  wrap.pixel("fill", wrapped.x() + wrap_size / 2, top + wrap_size / 2, t.input);
}

void radio_states(PaintWindow &window, kit::RadioButton &radio, const Palette &p,
                  const std::string &prefix, const std::filesystem::path &captures) {
  const auto &t = p.tokens;
  const int size = kit::metric(Metric::checkbox), dot = kit::metric(Metric::gap_dialog);
  const int x = radio.x(), top = radio.y() + (radio.h() - size) / 2, y = top + size / 2;
  radio.value(0);
  Probe rest(window, prefix + "radio-rest", captures);
  rest.check(rest.sample("outline", x, y) != t.input, "circle is outlined at its left edge");
  rest.pixel("input", x + 2, y, t.input);
  rest.pixel("centre", x + size / 2, y, t.input);
  rest.pixel("outside-left", x - 1, y, t.background);
  rest.pixel("outside-right", x + size, y, t.background);
  rest.pixel("square-corner", x, top, t.background);
  radio.value(1);
  Probe checked(window, prefix + "radio-checked", captures);
  checked.pixel("input", x + 2, y, t.input);
  checked.pixel("dot", x + size / 2, y, t.accent);
  const int dot_left = x + (size - dot) / 2;
  bool diameter = true;
  for (int col = x; col < x + size; ++col)
    diameter &= (checked.at(col, y) != rest.at(col, y)) == (col >= dot_left && col < dot_left + dot);
  checked.check(diameter, "radio dot spans exactly gap_dialog pixels at the centre");
  checked.sample("dot-left", dot_left, y);
  checked.sample("dot-right", dot_left + dot - 1, y);
  checked.pixel("after-dot", dot_left + dot, y, t.input);
  radio.deactivate();
  Fl::focus(nullptr);
  Probe disabled(window, prefix + "radio-disabled-checked", captures);
  disabled.pixel("dot", x + size / 2, y, p.disabled);
  disabled.pixel("disabled-fill", x + 2, y, p.role.fill);
  disabled.check(disabled.sample("outline", x, y) != p.role.fill, "disabled circle has an outline");
  radio.activate();
}

} // namespace

void fltk_kit_check_contracts() {
  const layerc::test::EditorTestEnvironment store("layerc-kit-checks", layerc::test::EditorTestScope::widget);
  editor::install_editor_style();
  const auto captures = capture_directory();
  for (const int body : {12, 14}) {
    PaintWindow window(312, 172, "FLTK check paint fixture");
    const RestorePaint restore{window};
    kit::set_body(body);
    FL_NORMAL_SIZE = static_cast<Fl_Fontsize>(body);
    Fl::visible_focus(1);
    const int h = kit::metric(Metric::control_height);
    kit::CheckBox check(12, 12, 288, h, "&Track cooldowns");
    kit::RadioButton radio(12, 56, 288, h, "&Summary");
    radio.type(FL_RADIO_BUTTON);
    kit::CheckBox wrapped(12, 100, 0, 0, "&MMMM MMMM");
    wrapped.align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_WRAP);
    for (auto *widget : {static_cast<Fl_Widget *>(&check), static_cast<Fl_Widget *>(&radio),
                         static_cast<Fl_Widget *>(&wrapped)})
      widget->labelsize(FL_NORMAL_SIZE);
    const auto word = label_size(wrapped, "MMMM");
    wrapped.size(kit::check_label_offset() + word.width + kit::check_ring_margin(),
                 2 * word.line + kit::check_ring_margin());
    window.end();

    const auto run = [&](const editor::EditorTheme theme, const bool contrast, const char *name) {
#ifdef _WIN32
      layerc::platform::set_native_high_contrast_override(contrast);
#endif
      editor::EditorAppearance appearance;
      appearance.theme = theme;
      if (theme == editor::EditorTheme::teal) {
        const auto t = editor::editor_tokens(appearance);
        auto &parts = appearance.overrides[static_cast<std::size_t>(editor::EditorRole::checkbox)];
        parts.fill = t.panel;
        parts.text = t.secondary;
        parts.selection = t.warning;
      }
      editor::apply_editor_appearance(appearance, window, nullptr, nullptr);
      expect(editor::editor_style_contrast_palette().has_value() == contrast,
             "check probes use the requested palette");
      const auto p = palette(appearance);
      const auto prefix = std::string(name) + "-body-" + std::to_string(body) + '-';
      radio.value(0);
      check_states(window, check, wrapped, p, prefix, captures);
      radio_states(window, radio, p, prefix, captures);
    };
    run(editor::EditorTheme::copper, false, "copper");
    run(editor::EditorTheme::teal, false, "teal");
    run(editor::EditorTheme::system, false, "system");
#ifdef _WIN32
    run(editor::EditorTheme::teal, true, "contrast");
#endif
  }
}
