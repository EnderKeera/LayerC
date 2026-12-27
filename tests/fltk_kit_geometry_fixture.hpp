#pragma once

#include "kit/metrics.hpp"
#include "test_support.hpp"

#include <array>

namespace {
namespace kit = layerc::editor::kit;
using kit::Metric;
using layerc::test::expect;
} // namespace
#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "binding_capture.hpp"
#include "cooldown_groups_window.hpp"
#include "diagnostics_window.hpp"
#include "editor_commands.hpp"
#include "editor_color_chooser.hpp"
#include "editor_file_chooser.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "layerc/core/calibration_readiness.hpp"
#include <FL/fl_draw.H>
#include "editor_test_environment.hpp"
#include "editor_tools.hpp"
#include "export_selection_window.hpp"
#include "hid_binding_dialog.hpp"
#include "layerc/platform/profile_store.hpp"
#include "linux_editor_test_access.hpp"
#include "options_window.hpp"
#include "item_preview.hpp"
#include "overlay_preview_draw.hpp"
#include "panel_item_dialog.hpp"
#include "platform/services.hpp"
#include "profile_edit.hpp"
#ifdef _WIN32
#include "platform/win32/window_chrome.hpp"
#include "platform/win32/window_settings.hpp"
#else
#include "calibration_window.hpp"
#endif

#include "kit/layout.hpp"
#include <FL/Fl_Window.H>
#include <FL/Fl_Browser.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Spinner.H>
#include <FL/Fl_Value_Input.H>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace layerc::test {
void press_dialog_key(Fl_Window &, int);
}

namespace {
namespace editor = layerc::editor;
namespace core = layerc::core;
namespace platform = layerc::platform;
using Access = editor::EditorAppTestAccess;

struct Edges {
  int left, top, right, bottom;
};

inline Edges edges(const Fl_Widget &widget) {
  const auto *window = dynamic_cast<const Fl_Window *>(&widget);
  const int x = window ? 0 : widget.x();
  const int y = window ? 0 : widget.y();
  return {x, y, x + widget.w(), y + widget.h()};
}

inline bool contains(Edges parent, Edges child) {
  return parent.left <= child.left && parent.top <= child.top && child.right <= parent.right &&
         child.bottom <= parent.bottom;
}

inline bool intersects(Edges a, Edges b) {
  return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

inline std::string name(const Fl_Widget &widget) {
  return widget.label()
             ? widget.label()
             : "(" + std::to_string(widget.x()) + ", " + std::to_string(widget.y()) + ")";
}

inline std::optional<Metric> control_metric(const Fl_Widget &widget) {
  if (dynamic_cast<const Fl_Choice *>(&widget)) return Metric::combo_height;
  if (const auto *input = dynamic_cast<const Fl_Input_ *>(&widget);
      input && input->input_type() != FL_MULTILINE_INPUT)
    return Metric::control_height;
  if (const auto *button = dynamic_cast<const Fl_Button *>(&widget);
      button && button->type() == FL_RADIO_BUTTON && button->parent() &&
      editor::accessibility::accessible_name(*button->parent()) == "Palette")
    return Metric::palette_swatch_height;
  if (dynamic_cast<const Fl_Button *>(&widget) || dynamic_cast<const Fl_Spinner *>(&widget) ||
      dynamic_cast<const Fl_Value_Input *>(&widget))
    return Metric::control_height;
  return std::nullopt;
}

inline bool is_control(const Fl_Widget &widget) {
  return control_metric(widget).has_value() || dynamic_cast<const Fl_Input_ *>(&widget);
}

inline int inspect(Fl_Group &parent, const std::string &surface) {
  int count = 0;
  for (int i = 0; i < parent.children(); ++i) {
    const auto &child = *parent.child(i);
    if (!child.visible_r()) continue;
    const auto metric = control_metric(child);
    if (const auto *caption =
            dynamic_cast<const kit::RowLabel *>(editor::accessibility::accessible_label(child));
        caption && caption->visible_r() && caption->y() + caption->h() <= child.y())
      expect(child.y() - (caption->y() + caption->h()) == kit::metric(Metric::gap_dialog) / 2,
             surface + ": " + name(child) + ": the caption box above does not touch the control");
    if (child.labeltype() != FL_NO_LABEL && child.label() && *child.label() &&
        (child.align() & FL_ALIGN_TOP) && !(child.align() & FL_ALIGN_INSIDE))
      expect(parent.child(i)->vertical_label_margin() == kit::metric(Metric::gap_dialog) / 2,
             surface + ": " + name(child) + ": the caption above does not touch the control");
    if (is_control(child)) {
      const auto here = surface + ": " + name(child);
      if (metric) {
        ++count;
        const int height = kit::metric(*metric);
        expect(child.h() == height, here + ": height " + std::to_string(child.h()) + ", expected " +
                                        std::to_string(height));
      }
      // A scroll viewport clips its content; the content can extend past it.
      if (!dynamic_cast<const Fl_Scroll *>(&parent))
        expect(contains(edges(parent), edges(child)), here + ": stays inside its parent");
      for (int j = i + 1; j < parent.children(); ++j) {
        const auto &sibling = *parent.child(j);
        if (sibling.visible_r() && is_control(sibling))
          expect(!intersects(edges(child), edges(sibling)),
                 here + ": clears sibling " + name(sibling));
      }
    }
    if (auto *group = dynamic_cast<Fl_Group *>(parent.child(i)); group && !metric)
      count += inspect(*group, surface);
  }
  return count;
}

inline void inspect_surface(Fl_Window &window, const std::string &surface) {
  expect(window.shown(), surface + ": real FLTK window is shown");
  expect(inspect(window, surface) != 0, surface + ": exercises visible single-line controls");
}

inline void show_and_inspect(Fl_Window &window) {
  window.show();
  Fl::check();
  inspect_surface(window, name(window));
  window.hide();
}

class ModalProbe {
public:
  ModalProbe(std::string title, std::function<void(Fl_Window &)> inspect_window)
      : title_(std::move(title)), inspect_(std::move(inspect_window)), prior_(Fl::modal()) {
    Fl::add_timeout(.01, inspect_modal, this);
  }
  ~ModalProbe() {
    Fl::remove_timeout(inspect_modal, this);
    expect(delivered_, title_ + ": expected modal opened and was inspected");
  }
  ModalProbe(const ModalProbe &) = delete;
  ModalProbe &operator=(const ModalProbe &) = delete;

private:
  static void inspect_modal(void *data) {
    auto &self = *static_cast<ModalProbe *>(data);
    auto *window = Fl::modal();
    if (window && window != self.prior_ && window->shown() && name(*window) == self.title_) {
      self.delivered_ = true;
      self.inspect_(*window);
      if (window->shown()) window->do_callback();
    } else if (++self.attempts_ < 100) {
      Fl::add_timeout(.01, inspect_modal, data);
    } else if (window && window != self.prior_) {
      window->hide();
    }
  }

  std::string title_;
  std::function<void(Fl_Window &)> inspect_;
  Fl_Window *prior_;
  int attempts_{};
  bool delivered_{};
};

template <typename Open>
void inspect_modal(std::string title, Open open) {
  ModalProbe probe(title, [&](Fl_Window &window) { inspect_surface(window, title); });
  open();
}

inline core::GameProfile write_fixture() {
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  auto cooldown = profile.cooldowns.front();
  cooldown.id = "second";
  cooldown.name = "Second";
  profile.cooldowns.push_back(std::move(cooldown));
  const auto file = platform::profile_directory() / "fixture.json";
  expect(platform::write_profile_file(file, core::serialize_profile_json(profile)).ok(),
         "save only the private metric test fixture");
  return profile;
}

template <class Widget>
Widget *control(Fl_Group &group, const char *label = nullptr) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *widget = dynamic_cast<Widget *>(child); widget && (!label || name(*widget) == label))
      return widget;
    if (auto *nested = child->as_group())
      if (auto *widget = control<Widget>(*nested, label)) return widget;
  }
  return nullptr;
}

inline void close_by_key(Fl_Window &window, Fl_Widget *focus, int key) {
  if (!expect(focus != nullptr, name(window) + ": key fixture found its control")) return;
  Fl::focus(focus);
  const auto original = window.callback();
  // An unwired Esc would call the window's default callback and also hide it.
  window.callback(
      [](Fl_Widget *, void *) { expect(false, "key fell back to the window callback"); });
  layerc::test::press_dialog_key(window, key);
  window.callback(original);
  expect(!window.shown(), name(window) + ": the button action hid the dialog");
}
} // namespace
