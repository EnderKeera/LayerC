#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "diagnostics_window.hpp"
#include "editor_color.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "editor_tools.hpp"
#include "kit/check_box.hpp"
#include "kit/color_button.hpp"
#include "kit/layout.hpp"
#include "kit/list_browser.hpp"
#include "kit/pointer_state.hpp"
#include "options_window.hpp"
#include "platform/editor_appearance_store.hpp"
#include "profile_mutations.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#endif

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Scrollbar.H>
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

template <class Widget>
Widget *appearance_child(Fl_Group &group, std::string_view label);

void check_chooser(Fl_Window &window, const std::string_view field_label, const std::string_view button_label,
                   const std::string_view name, const bool appearance, const int body,
                   const std::uint32_t initial, const std::uint32_t fallback) {
  auto *field = appearance_child<Fl_Input>(window, field_label);
  auto *button = appearance_child<kit::ColorButton>(window, button_label);
  const std::string id = (appearance ? "appearance" : "panel-colors") +
                         std::string(" body=") + std::to_string(body) + " " + std::string(button_label);
  if (!expect(button && field, id + " has its input and kit color button")) return;
  const int inset = kit::metric(Metric::swatch_inset);
  const int available = button->w() - (swatch_size(*button) + 3 * inset);
  expect(editor::kit::color_button_label_padding(button->h()) ==
             swatch_size(*button) + 3 * inset,
         id + " label padding is the swatch plus three insets");
  const int needed = text_width(button->label(), button->labelfont(), button->labelsize());
  expect(needed <= available && button->labelsize() == body, id + " label fits at its body size");
  std::cout << "FIT " << id << " need=" << needed << " available=" << available << " button=" << button->w();
  if (appearance) {
    const int field_min = text_width("#DDDDDD", field->textfont(), field->textsize()) + Fl::box_dw(field->box()) + 2;
    const int gap = kit::metric(Metric::gap_dialog), margin = kit::metric(Metric::margin);
    const int left = field_label == "Accent #RRGGBB" ? margin : margin + kit::scaled(168) + gap;
    const auto *buddy = editor::accessibility::accessible_label(*field);
    expect(buddy && buddy->label() && buddy->x() == left && buddy->y() == field->y() &&
               field->y() == button->y() && buddy->w() >= kit::text_width(buddy->label()) &&
               buddy->x() + buddy->w() + gap == field->x() && field->textfont() == FL_COURIER &&
               field->w() >= field_min && field->x() + field->w() + gap == button->x() &&
               button->w() == kit::scaled(132) && button->x() + button->w() < window.w() - margin,
           id + " keeps its buddy label, mono hex input and chooser, with room to its right");
    std::cout << " field=" << field->w() << " field-min=" << field_min;
  } else {
    const auto *label = editor::accessibility::accessible_label(*field);
    const int gap = kit::metric(Metric::gap_dialog), margin = kit::metric(Metric::margin);
    const int hex = text_width("#FFFFFF", field->textfont(), field->textsize()) + Fl::box_dw(field->box());
    expect(label && label->x() == margin && label->y() == field->y() && field->y() == button->y() &&
               label->x() + label->w() + gap == field->x() && label->w() >= kit::text_width(label->label()) &&
               field->w() >= hex && field->textsize() == body && field->textfont() == FL_COURIER &&
               field->x() + field->w() + gap == button->x() && button->x() + button->w() + margin <= window.w(),
           id + " fits the label, mono Hex and chooser in the measured row");
  }
  std::cout << '\n';
  const auto match = [&](const std::uint32_t color, const std::string_view state) {
    expect(button->swatch() == color && editor::accessibility::accessible_name(*button) ==
               editor::accessibility::color_button_name(name, editor::format_rgb(color)) &&
               (!appearance || (button->label() && std::string(button->label()) == editor::format_rgb(color))),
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

void check_color_swatches(Fl_Group &group, Probe &probe) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *button = dynamic_cast<kit::ColorButton *>(child)) {
      const auto ink = kit::control_ink(editor::EditorRole::button, kit::rgb_of(button->color()));
      swatch_pixels(probe, *button, ink, ink.fill);
    } else if (auto *nested = child->as_group()) {
      check_color_swatches(*nested, probe);
    }
  }
}

void chooser_screenshot(Fl_Window &window, const std::string &id,
                        const std::filesystem::path &captures) {
  if (captures.empty()) return;
  Probe probe(window, id, captures);
  check_color_swatches(window, probe);
}

constexpr std::array appearance_fields{"Accent #RRGGBB", "Role fill", "Role text", "Role border",
                                       "Role hover", "Role selection", "Role disabled"};
constexpr std::array appearance_choosers{"Choose accent...", "Choose fill...", "Choose text...", "Choose border...",
                                         "Choose hover...", "Choose selection...", "Choose disabled..."};

template <class Widget = Fl_Widget>
Widget *appearance_child(Fl_Group &group, std::string_view label) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    auto *buddy = editor::accessibility::accessible_label(*child);
    bool chooser = false;
    if (auto *color_button = dynamic_cast<kit::ColorButton *>(child)) {
      const auto registered = editor::accessibility::accessible_name(*child);
      chooser = registered && *registered == editor::accessibility::color_button_name(
                                      label, editor::format_rgb(color_button->swatch()));
    }
    if (auto *typed = dynamic_cast<Widget *>(child);
        typed && (chooser || (child->label() && child->label() == label) ||
                  (buddy && buddy->label() && buddy->label() == label)))
      return typed;
    if (auto *nested = child->as_group())
      if (auto *found = appearance_child<Widget>(*nested, label)) return found;
  }
  return nullptr;
}

// The role band is progressive disclosure: open it before reading its rows.
void reveal_advanced(Fl_Window &window) {
  if (auto *toggle = appearance_child<Fl_Button>(window, "Show &advanced colors")) {
    toggle->do_callback();
    expect(appearance_child<Fl_Button>(window, "Hide &advanced colors") == toggle,
           "Show advanced colors turns into Hide advanced colors");
  }
}

void appearance_geometry(Fl_Window &window) {
  // Read with the role band open (reveal_advanced), so the toggle offers Hide.
  const std::array order{"&Preset", "Hide &advanced colors", "Acce&nt", appearance_choosers[0],
      "Preview \xC2\xB7 click a part to pick its role", "Control &role",
      "&Fill", appearance_choosers[1], "&Text", appearance_choosers[2],
      "&Border", appearance_choosers[3], "&Hover", appearance_choosers[4],
      "&Selection", appearance_choosers[5], "&Disabled", appearance_choosers[6],
      "Reset s&elected", "Reset a&ll", "OK", "Cancel", "Appl&y"};
  std::size_t index{};
  // Rows inside the dialog's scroll viewport may extend below the window on a
  // small work area (the form scrolls); they must still fit horizontally.
  const std::function<void(Fl_Group &, bool)> collect = [&](Fl_Group &group, const bool scrolled) {
    for (int i = 0; i < group.children(); ++i) {
      auto *widget = group.child(i);
      const auto &child = *widget;
      if (dynamic_cast<Fl_Scrollbar *>(widget)) continue;
      const bool across = child.x() >= 0 && child.x() + child.w() <= window.w();
      const bool inside =
          across && (scrolled || (child.y() >= 0 && child.y() + child.h() <= window.h()));
      const std::string detail =
          "Appearance contains every child: " +
          std::string(child.label() ? child.label() : "<nolabel>") + " x=" + std::to_string(child.x()) +
          " y=" + std::to_string(child.y()) + " w=" + std::to_string(child.w()) +
          " h=" + std::to_string(child.h()) + " win=" + std::to_string(window.w()) + "x" +
          std::to_string(window.h());
      expect(inside, inside ? std::string_view("Appearance contains every child") : std::string_view(detail));
      if (auto *nested = widget->as_group(); nested && !dynamic_cast<kit::ListBrowser *>(widget)) {
        collect(*nested, scrolled || dynamic_cast<Fl_Scroll *>(widget) != nullptr);
        continue;
      }
      if (dynamic_cast<const Fl_Box *>(&child)) continue;
      const auto *buddy = editor::accessibility::accessible_label(child);
      const auto *label = buddy ? buddy->label() : child.label();
      const auto *color_button = dynamic_cast<const kit::ColorButton *>(widget);
      const auto registered =
          color_button ? editor::accessibility::accessible_name(child) : std::nullopt;
      const std::string actual = color_button ? registered.value_or("<nolabel>")
                                              : (label ? label : "<nolabel>");
      const std::string wanted =
          index < order.size() && color_button
              ? editor::accessibility::color_button_name(order[index],
                                                         editor::format_rgb(color_button->swatch()))
              : std::string(index < order.size() ? order[index] : "<end>");
      const std::string order_detail =
          "Appearance creates the controls in tab order: at " + std::to_string(index) +
          " actual='" + actual + "' expected='" + wanted + "'";
      expect(index < order.size() && actual == wanted,
             actual == wanted ? std::string_view("Appearance creates the controls in tab order")
                              : std::string_view(order_detail));
      ++index;
    }
  };
  collect(window, false);
  const int margin = kit::metric(Metric::margin);
  auto *cancel = appearance_child(window, "Cancel");
  const std::string size_detail =
      "Appearance has exactly the expected controls and fixed window width: index=" +
      std::to_string(index) + "/" + std::to_string(order.size()) + " win=" +
      std::to_string(window.w()) + "x" + std::to_string(window.h()) + " cancel_y=" +
      std::to_string(cancel ? cancel->y() : -1) + " cancel_h=" +
      std::to_string(cancel ? cancel->h() : -1) + " margin=" + std::to_string(margin);
  expect(index == order.size() && window.w() == kit::scaled(720) && cancel &&
             cancel->y() + cancel->h() + margin == window.h(),
         index == order.size() && window.w() == kit::scaled(720) && cancel &&
                 cancel->y() + cancel->h() + margin == window.h()
             ? std::string_view("Appearance has exactly the expected controls and fixed window width")
             : std::string_view(size_detail));
  int bottom{}, prev_y{-1}, pitch{-1};
  for (std::size_t i = 1; i < appearance_fields.size(); ++i) {
    auto *field = appearance_child(window, appearance_fields[i]);
    auto *chooser = appearance_child(window, appearance_choosers[i]);
    if (!expect(field && chooser, "Appearance has both controls in the row")) continue;
    const int y = field->y();
    expect(chooser->y() == y && y >= bottom &&
               field->h() == kit::metric(Metric::control_height) && field->h() == chooser->h(),
           "Appearance rows share their row and do not overlap");
    if (prev_y >= 0) {
      if (pitch < 0) pitch = y - prev_y;
      expect(y - prev_y == pitch, "Appearance rows keep a uniform pitch");
    }
    prev_y = y;
    bottom = y + field->h();
  }
}

void appearance_picker(Fl_Window &window, const std::size_t row, const char *title,
                       const std::uint32_t expected) {
  auto *button = appearance_child(window, appearance_choosers[row]);
  if (!expect(button, "Appearance owns the chooser being opened")) return;
  DialogProbe picker{[&](Fl_Window &dialog) {
    const auto *hex = appearance_child<Fl_Input>(dialog, "He&x");
    expect(dialog.label() && std::string_view(dialog.label()) == "Choose color — LayerE" &&
               appearance_child(dialog, title), "the picker names its target role part");
    expect(hex && editor::parse_rgb(hex->value()) == expected,
           "the picker opens at the painted default shown in its swatch");
  }};
  Fl::add_timeout(0, DialogProbe::run, &picker);
  button->do_callback();
  Fl::remove_timeout(DialogProbe::run, &picker);
  expect(picker.delivered && Fl::focus() == button, "the picker returns focus to its opener");
}

void appearance_contract(const editor::EditorTheme theme, const char *name, const int body,
                         const std::filesystem::path &captures) {
  using editor::EditorRole;
  PaintWindow root(240, 155);
  const int h = kit::metric(Metric::control_height);
  Fl_Button button(10, 10, 150, h, "MMMM");
  editor::EditorChoice choice(10, 46, 150, kit::metric(Metric::combo_height), "Choice");
  editor::EditorField<Fl_Input> field(10, 82, 150, h);
  kit::CheckBox check(10, 118, 150, h, "MMMM");
  root.end();
  choice.add("MMMM");
  choice.value(0);
  choice.textfont(FL_HELVETICA_BOLD);
  choice.textsize(kit::body());
  for (auto *widget : std::array<Fl_Widget *, 2>{&button, &check}) {
    widget->labelfont(FL_HELVETICA_BOLD);
    widget->labelsize(kit::body());
  }
  editor::EditorAppearance appearance{};
  appearance.theme = theme;
  const auto id = std::string("dialog-appearance-") + name + "-body-" + std::to_string(body);
  DialogProbe probe{[&](Fl_Window &window) {
    Fl::focus(nullptr);
    reveal_advanced(window);
    chooser_screenshot(window, id, captures);
    appearance_geometry(window);
    auto *role = appearance_child<kit::ListBrowser>(window, "Control &role");
    if (!expect(role && role->size() == static_cast<int>(editor::editor_role_count) &&
                    role->value() == 1 && role->w() == kit::scaled(168),
                "Control role starts on Window and lists every role")) return;
    auto *first = appearance_child(window, appearance_fields[1]);
    expect(first && role->x() + role->w() < first->x() && first->y() >= role->y() &&
               first->y() < role->y() + role->h(), "Control role sits beside the part rows");
    const bool system = theme == editor::EditorTheme::system;
    for (std::size_t index = 0; index < editor::editor_role_count; ++index) {
      const auto selected = static_cast<EditorRole>(index);
      role->value(static_cast<int>(selected) + 1);
      role->do_callback();
      const auto role_name = std::string(editor::role_label(selected));
      expect(role->value() == static_cast<int>(index) + 1 && role_name == role->text(role->value()) &&
                 appearance_child(window, role_name + " colors"),
             "the selected row and part heading name the same role");
      const auto tokens = editor::current_editor_tokens();
      const bool input = selected == EditorRole::edit || selected == EditorRole::list ||
                         selected == EditorRole::sidebar || selected == EditorRole::preview ||
                         selected == EditorRole::status;
      const auto colors = editor::theme_role_colors(appearance, selected).value_or(editor::RoleColors{
          input ? tokens.input : tokens.background, tokens.text,
          selected == EditorRole::button || selected == EditorRole::window ? tokens.background :
          selected == EditorRole::checkbox ? tokens.text : tokens.selection});
      const auto ink = kit::control_ink(selected, colors.fill);
      const auto system_hover = selected == EditorRole::edit ? tokens.background :
                                selected == EditorRole::checkbox ? tokens.input : colors.fill;
      const std::array defaults{editor::preset_accent(theme), colors.fill, colors.text, ink.border,
                               system ? system_hover : ink.hover, colors.selection, ink.disabled};
      if (selected == EditorRole::window) {
        for (std::size_t i = 0; i < defaults.size(); ++i)
          check_chooser(window, appearance_fields[i], appearance_choosers[i], appearance_choosers[i],
                        true, body, defaults[i], defaults[i]);
      } else {
        for (const std::size_t i : {3U, 4U, 6U}) {
          auto *chooser = dynamic_cast<kit::ColorButton *>(appearance_child(window, appearance_choosers[i]));
          expect(chooser && chooser->swatch() == defaults[i], "the role's new chooser shows its default ink");
        }
      }
      Fl_Widget *hot = selected == EditorRole::button ? static_cast<Fl_Widget *>(&button) :
                       selected == EditorRole::edit ? static_cast<Fl_Widget *>(&choice) :
                       selected == EditorRole::checkbox ? static_cast<Fl_Widget *>(&check) : nullptr;
      if (!hot) continue;
      const int y = hot->y() + hot->h() / 2;
      const auto &outlined = selected == EditorRole::edit ? static_cast<Fl_Widget &>(field) : *hot;
      const Probe rest(root, id + "-rest", {}, &root);
      expect(rest.at(outlined.x(), outlined.y() + outlined.h() / 2) == defaults[3],
             "the Border fallback matches the actual control outline");
      kit::set_pointer_state_for_test(hot, nullptr);
      const Probe hovered(root, id + "-hover", {}, &root);
      expect(hovered.at(hot->x() + 4, y) == defaults[4],
             "the Hover fallback matches the button, drop-down or unchecked indicator pixels");
      kit::clear_pointer_state_for_test();
      hot->deactivate();
      const Probe dim(root, id + "-disabled", {}, &root);
      hot->activate();
      const int left = hot->x() + (selected == EditorRole::checkbox ? kit::check_label_offset() : 2);
      std::optional<std::uint32_t> actual;
      bool same_ink{};
      for (int dy = hot->y() + 2; dy < hot->y() + hot->h() - 2 && !same_ink; ++dy)
        for (int dx = left; dx < hot->x() + hot->w() - 2 && !same_ink; ++dx) {
          if (rest.at(dx, dy) != colors.text) continue;
          actual = dim.at(dx, dy);
          same_ink = actual == defaults[6];
        }
      expect(same_ink, id + " " + role->text(role->value()) + " Disabled fallback " + editor::format_rgb(defaults[6]) +
                 (actual ? ", drew " + editor::format_rgb(*actual)
                         : ", no opaque enabled text in " + editor::format_rgb(colors.text)));
      if (selected == EditorRole::button) {
        appearance_picker(window, 3, "Buttons border", defaults[3]);
        appearance_picker(window, 4, "Buttons hover", defaults[4]);
        appearance_picker(window, 6, "Buttons disabled", defaults[6]);
      }
    }
  }};
  Fl::add_timeout(0, DialogProbe::run, &probe);
  const auto draft = editor::edit_editor_appearance(appearance, root, nullptr, nullptr);
  Fl::remove_timeout(DialogProbe::run, &probe);
  expect(probe.delivered && !draft, "Appearance probes its own modal and cancels");
}

void appearance_refusal_contract(Fl_Window &root, const int body, const std::filesystem::path &captures) {
  using editor::ContrastPairKind;
  using editor::EditorRole;
  using editor::RoleOverride;
  for (const auto &[pair, part] : std::array{
           std::pair{ContrastPairKind::text_fill, &RoleOverride::text},
           std::pair{ContrastPairKind::disabled_fill, &RoleOverride::disabled},
           std::pair{ContrastPairKind::text_hover, &RoleOverride::hover},
           std::pair{ContrastPairKind::text_selection, &RoleOverride::selection}}) {
    const auto focus = editor::role_contrast_focus({}, {EditorRole::button, pair, 2.0, {}});
    expect(focus.role == EditorRole::button && focus.part == part,
           "a preset failure with neither part overridden uses the Win32 default field");
  }
  DialogProbe probe{[&](Fl_Window &window) {
    reveal_advanced(window);
    auto *role = appearance_child<kit::ListBrowser>(window, "Control &role");
    auto *fill = dynamic_cast<Fl_Input *>(appearance_child(window, "Role fill"));
    auto *hover = dynamic_cast<Fl_Input *>(appearance_child(window, "Role hover"));
    auto *disabled = dynamic_cast<Fl_Input *>(appearance_child(window, "Role disabled"));
    auto *apply = appearance_child(window, "OK");
    if (!expect(role && fill && hover && disabled && apply, "Appearance has the refusal focus targets")) return;
    const auto select = [&](const EditorRole selected) {
      role->value(static_cast<int>(selected) + 1);
      role->do_callback();
    };
    const auto refuse = [&](const EditorRole expected_role, Fl_Input &field, const std::string_view message,
                            const char *test) {
      apply->do_callback();
      expect(window.shown() && role->value() == static_cast<int>(expected_role) + 1 &&
                 Fl::focus() == &field && editor::accessibility::accessible_description(field).starts_with(message),
             test);
    };
    select(EditorRole::button);
    disabled->value("#5B5B5B");
    disabled->do_callback();
    for (const auto &controls : {appearance_fields, appearance_choosers})
      for (const auto label : controls) {
        const auto *control = appearance_child(window, label);
        expect(control && editor::accessibility::accessible_description(*control).starts_with("Buttons: Disabled / Fill"),
               "all seven fields and choosers describe the refusal");
      }
    refuse(EditorRole::button, *disabled, "Buttons: Disabled / Fill contrast is 2.0:1",
           "Buttons Disabled / Fill refusal focuses Role disabled");
    chooser_screenshot(window, "dialog-appearance-copper-refusal-body-" + std::to_string(body), captures);
    disabled->value("");
    hover->value("#F3F3F3");
    hover->do_callback();
    refuse(EditorRole::button, *hover, "Buttons: Text / Hover",
           "a hover-only refusal focuses Role hover");
    hover->value("");
    hover->do_callback();
    select(EditorRole::window);
    disabled->value("#FFFFFF");
    fill->value("#484848");
    fill->do_callback();
    select(EditorRole::button);
    refuse(EditorRole::window, *fill, "Labels: Disabled / Fill",
           "a Labels disabled failure without a Labels override focuses the Window fill");
  }};
  Fl::add_timeout(0, DialogProbe::run, &probe);
  const auto draft = editor::edit_editor_appearance({}, root, nullptr, nullptr);
  Fl::remove_timeout(DialogProbe::run, &probe);
  expect(probe.delivered && !draft, "none of the refusals applies the draft");
}

void appearance_hover_contract(Fl_Window &root) {
  using editor::EditorRole;
  using editor::EditorTheme;
  // The real dialog previews the invalid candidate but returns a draft only
  // after Apply succeeds. Nothing on the rejected path reaches the store.
  for (const auto theme : {EditorTheme::copper, EditorTheme::system}) {
    editor::EditorAppearance base;
    base.theme = theme;
    for (const auto role : {EditorRole::toolbar, EditorRole::list, EditorRole::sidebar}) {
      const auto before = editor::load_platform_appearance().appearance;
      const auto index = static_cast<std::size_t>(role);
      auto accepted = base;
      auto &parts = accepted.overrides[index];
      DialogProbe probe{[&](Fl_Window &window) {
        reveal_advanced(window);
        auto *choice = appearance_child<kit::ListBrowser>(window, "Control &role");
        auto *hover = dynamic_cast<Fl_Input *>(appearance_child(window, "Role hover"));
        auto *text = dynamic_cast<Fl_Input *>(appearance_child(window, "Role text"));
        auto *apply = appearance_child(window, "OK");
        if (!expect(choice && hover && text && apply, "Appearance exposes the hover fields")) return;
        choice->value(static_cast<int>(index) + 1);
        choice->do_callback();
        const auto ink = kit::control_ink(role);
        const auto choose = [&](Fl_Input &field, std::uint32_t color) {
          field.value(editor::format_rgb(color).c_str());
          field.do_callback();
        };
        const auto refuse = [&](std::string_view message) {
          apply->do_callback();
          return expect(window.shown() && Fl::focus() == hover &&
                     editor::accessibility::accessible_description(*hover).starts_with(message) &&
                     editor::load_platform_appearance().appearance == before,
                 std::string(editor::theme_name(theme)) + " " + std::string(message) +
                     " focuses Hover and keeps the saved appearance");
        };
        choose(*hover, ink.text);
        if (!refuse(std::string(editor::role_label(role)) + ": Text / Hover contrast is 1.0:1")) return;
        if (theme == EditorTheme::copper && role == EditorRole::toolbar) {
          parts.text = 0xFFFFFFU;
          choose(*text, *parts.text);
          choose(*hover, 0x666666U);
          if (!refuse("Menu bar: menu shortcut contrast is 2.8:1 on the hover fill")) return;
        }
        parts.hover = editor::rgb_contrast_ratio(ink.text, 0x000000U) >= 4.5 ? 0x000000U : 0xFFFFFFU;
        choose(*hover, *parts.hover);
        apply->do_callback();
        expect(!window.shown(), "a readable menu or list hover can be applied");
      }};
      Fl::add_timeout(0, DialogProbe::run, &probe);
      const auto draft = editor::edit_editor_appearance(base, root, nullptr, nullptr);
      Fl::remove_timeout(DialogProbe::run, &probe);
      if (expect(probe.delivered && draft == accepted, "the readable draft keeps the authored Hover"))
        expect(!editor::save_platform_appearance(*draft, false) &&
                   editor::load_platform_appearance().appearance == accepted,
               "only the accepted draft is persisted");
    }
  }
}

void dialog_contract(Fl_Window &root, const int body, const std::filesystem::path &captures) {
  const auto tokens = editor::editor_tokens({});
  const auto suffix = "-body-" + std::to_string(body);
  appearance_contract(editor::EditorTheme::copper, "copper", body, captures);
  appearance_contract(editor::EditorTheme::system, "system", body, captures);
  appearance_refusal_contract(root, body, captures);
  appearance_hover_contract(root);
  editor::apply_editor_appearance({}, root, nullptr, nullptr);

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
  const auto edit = editor::edit_panel_colors(root, panel, "panel fixture", true);
  Fl::remove_timeout(DialogProbe::run, &panel_probe);
  expect(panel_probe.delivered && !edit, "Panel colors probes its own modal and cancels");

  constexpr auto refusal = "Background must be #RRGGBB; nothing was changed.";
  DialogProbe correction{[&](Fl_Window &window) {
    auto *background = appearance_child<Fl_Input>(window, "Background #RRGGBB");
    auto *ok = appearance_child<Fl_Button>(window, "OK");
    auto *cancel = appearance_child<Fl_Button>(window, "Cancel");
    if (!expect(background && ok && cancel, "Panel colors has labelled fields and both actions")) return;
    expect(editor::is_primary_button(*ok) && ok->x() + ok->w() + kit::metric(Metric::gap_dialog) == cancel->x(),
           "primary OK comes before Cancel in the shared action row");
    const int before = window.h();
    background->value("#123");
    background->do_callback();
    ok->do_callback();
    const auto *message = appearance_child(window, refusal);
    expect(window.shown() && window.h() > before && Fl::focus() == background && message && message->visible_r() &&
               editor::accessibility::accessible_description(*background) == refusal &&
               message->y() + message->h() < ok->y() && ok->y() + ok->h() + kit::metric(Metric::margin) == window.h(),
           "refusal focuses the bad Hex, describes it and fits above accessible actions");
    chooser_screenshot(window, "dialog-panel-colors-refusal" + suffix, captures);
    background->value("#123456");
    background->do_callback();
    expect(window.h() == before && editor::accessibility::accessible_description(*background).empty(),
           "corrected Hex clears the refusal and restores the measured height");
    ok->do_callback();
  }};
  Fl::add_timeout(0, DialogProbe::run, &correction);
  const auto applied = editor::edit_panel_colors(root, panel, "panel fixture", true);
  Fl::remove_timeout(DialogProbe::run, &correction);
  auto expected = panel.values;
  expected[1] = 0x123456;
  expect(correction.delivered && applied && applied->values == expected,
         "only successful acceptance returns the corrected color and preserves the other values");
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
  Fl_Double_Window root(180, 60);
  Fl_Box label(12, 12, 120, kit::metric(Metric::control_height), "Unboxed label");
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
