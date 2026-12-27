#pragma once

// Modal dialog and appearance cases of the Linux editor widget suite, split from
// linux_editor_widget_tests.cpp to keep translation units focused.
#include "cooldown_groups_window.hpp"
#include "appearance_window.hpp"
#include "accessible_widgets.hpp"
#include "automation_simulator.hpp"
#include "editor_app.hpp"
#include "editor_appearance.hpp"
#include "editor_menus.hpp"
#include "export_selection_window.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/text.hpp"
#include "linux_editor_test_access.hpp"
#include "profile_edit.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "platform/services.hpp"
#include "steady_wake.hpp"
#include "tasks_window.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Window.H>
#ifdef _WIN32
#include <FL/platform.H>

#include <array>
#include <iostream>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace layerc::editor {

struct EditorFolderTestAccess {
  static void set_start(EditorApp &app, std::function<bool(const std::filesystem::path &)> start) {
    app.start_folder_for_test_ = std::move(start);
  }
};

} // namespace layerc::editor

namespace {
namespace editor = layerc::editor;
namespace core = layerc::core;
namespace platform = layerc::platform;
using layerc::test::expect;

class Fixture final {
public:
  Fixture()
      : temp_("layerc-editor-widget", layerc::test::EditorTestScope::widget,
              "fixture control namespace is private") {
    path = platform::profile_directory() / "fixture.json";
  }
  void store() {
    auto profile = editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
    expect(platform::write_profile_file(path, core::serialize_profile_json(profile)).ok(),
           "store only a private fixture");
  }
  std::filesystem::path path;

private:
  layerc::test::EditorTestEnvironment temp_;
};

template <class Widget = Fl_Button>
Widget *find_control(Fl_Group &group, const std::string_view label) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *control = dynamic_cast<Widget *>(child);
        control && control->visible_r() && control->label() && label == control->label())
      return control;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *control = find_control<Widget>(*nested, label)) return control;
  }
  return nullptr;
}

inline Fl_Button *find_button(Fl_Group &group, const std::string &label) {
  return find_control(group, label);
}
} // namespace
