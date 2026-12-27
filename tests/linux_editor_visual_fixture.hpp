#pragma once

// Structural regression evidence for the two completion-audit repairs:
// the calibration form's full-precision layout and a black accent that is
// distinct from the preset. Rendered judgement stays with the lead; these
// cases only assert the widget contract on a private X11 display.
#include "accessible_widgets.hpp"
#include "appearance_preview.hpp"
#include "appearance_window.hpp"
#include "calibration_window.hpp"
#include "diagnostics_window.hpp"
#include "editor_app.hpp"
#include "editor_color.hpp"
#include "editor_menus.hpp"
#include "editor_style.hpp"
#include "kit/list_browser.hpp"
#include "kit/painters.hpp"
#include "kit/pointer_state.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"
#include "linux_editor_test_access.hpp"
#include "options_window.hpp"
#include "platform/editor_appearance_store.hpp"
#include "editor_test_environment.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/profile_store.hpp"

#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#endif

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Multiline_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace editor = layerc::editor;
namespace core = layerc::core;
namespace platform = layerc::platform;
using layerc::test::expect;

namespace {

// First widget with exactly this label, through nested groups.
inline Fl_Widget *control(Fl_Group &group, const char *label) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    const auto *buddy = editor::accessibility::accessible_label(*child);
    if (label && ((child->label() && std::string_view(child->label()) == label) ||
                  (buddy && buddy->label() && std::string_view(buddy->label()) == label)))
      return child;
    if (auto *nested = child->as_group())
      if (auto *found = control(*nested, label)) return found;
  }
  return nullptr;
}

// Visits every widget below `group`, depth first.
inline void visit(Fl_Group &group, const std::function<void(Fl_Widget &)> &visit_widget) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    visit_widget(*child);
    if (auto *nested = child->as_group()) visit(*nested, visit_widget);
  }
}

// The status mark and the line that follows it, wherever the dialog's
// content group nests them.
inline editor::EditorStatusMark *status_mark(Fl_Group &group) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(child)) return mark;
    if (auto *nested = child->as_group())
      if (auto *found = status_mark(*nested)) return found;
  }
  return nullptr;
}

inline Fl_Widget *status_line_widget(Fl_Group &group) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    if (dynamic_cast<editor::EditorStatusMark *>(child))
      return index + 1 < group.children() ? group.child(index + 1) : nullptr;
    if (auto *nested = child->as_group())
      if (auto *found = status_line_widget(*nested)) return found;
  }
  return nullptr;
}

// Private store matching the widget suite's fixture environment: the main
// window needs one open profile before its demand-created pages exist.
class PrivateStore final {
public:
  PrivateStore()
      : temp_("layerc-editor-visual-contract", layerc::test::EditorTestScope::widget,
              "fixture control namespace is private") {
    auto profile = editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
    expect(platform::write_profile_file(platform::profile_directory() / "fixture.json",
                                        core::serialize_profile_json(profile))
               .ok(),
           "store only a private fixture");
  }

private:
  layerc::test::EditorTestEnvironment temp_;
};

// Drives the real modal once FLTK has mapped it, then stops retrying.
class ModalAction final {
public:
  explicit ModalAction(std::function<void(Fl_Window &)> action) : action_(std::move(action)) {
    Fl::add_timeout(.01, tick, this);
  }
  ~ModalAction() { Fl::remove_timeout(tick, this); }
  ModalAction(const ModalAction &) = delete;
  ModalAction &operator=(const ModalAction &) = delete;

  [[nodiscard]] bool delivered() const { return delivered_; }

  static void tick(void *data) {
    auto &self = *static_cast<ModalAction *>(data);
    if (auto *modal = Fl::modal()) {
      self.delivered_ = true;
      self.action_(*modal);
      return;
    }
    if (++self.attempts_ < 100) Fl::add_timeout(.01, tick, &self);
  }

private:
  std::function<void(Fl_Window &)> action_;
  bool delivered_{};
  int attempts_{};
};

class ClipboardText final : public Fl_Widget {
public:
  ClipboardText() : Fl_Widget(0, 0, 0, 0) {}
  void draw() override {}
  int handle(int event) override {
    if (event != FL_PASTE) return Fl_Widget::handle(event);
    text.assign(Fl::event_text(), static_cast<std::size_t>(Fl::event_length()));
    received = true;
    return 1;
  }
  std::string text;
  bool received{};
};

inline std::string read_clipboard() {
  auto *group = Fl_Group::current();
  Fl_Group::current(nullptr);
  ClipboardText target;
  Fl_Group::current(group);
  Fl::paste(target, 1);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
  while (!target.received && std::chrono::steady_clock::now() < deadline) Fl::wait(.01);
  expect(target.received, "FLTK delivered the clipboard paste");
  return target.text;
}

[[nodiscard]] inline unsigned selection_rgb(const Fl_Widget &widget) {
  return Fl::get_color(widget.selection_color());
}

} // namespace
