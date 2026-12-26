#include "kit/text_scale.hpp"
#include "editor_commands.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <utility>

#ifndef _WIN32
#include "editor_app.hpp"
#include "editor_test_environment.hpp"
#include "linux_editor_test_access.hpp"
#include "platform/editor_options.hpp"
#include "platform/linux/editor_settings.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Window.H>

#include <cmath>
#include <vector>

namespace {
using namespace layerc;

// Deliver an FLTK shortcut only to this test's window. In particular, use the
// shifted text '+' with the physical '=' keysym the way FLTK delivers it.
int shortcut(Fl_Window &window, char key) {
  char text[]{key, '\0'};
  const auto old_key = std::exchange(Fl::e_keysym, key == '+' ? '=' : key);
  const auto old_state = std::exchange(Fl::e_state, FL_CTRL | (key == '+' ? FL_SHIFT : 0));
  auto *old_text = std::exchange(Fl::e_text, text);
  const auto old_length = std::exchange(Fl::e_length, 1);
  const int result = Fl::handle(FL_SHORTCUT, &window);
  Fl::e_keysym = old_key;
  Fl::e_state = old_state;
  Fl::e_text = old_text;
  Fl::e_length = old_length;
  return result;
}

void linux_text_size_menu() {
  const test::EditorTestEnvironment env("layerc-text-menu", test::EditorTestScope::widget);
  const float original_scale = Fl::screen_scale(0);
  const auto path = env.path() / "config/layerc/editor-settings.json";
  if (!test::expect(test::write_file(path, "{\"textScale\":115}\n"),
                    "seed a non-default editor text size")) return;
  editor::EditorApp app;
  app.build();
  const auto keys = editor::start_editor_text_scale(
      [&app](auto kind, auto text) { app.report(kind, std::move(text)); });
  app.show();
  auto &window = *app.main_window();
  const auto fits_work_area = [&window] {
    Fl::check();
    int x{}, y{}, width{}, height{};
    Fl::screen_work_area(x, y, width, height, window.screen_num());
    return window.x() >= x && window.y() >= y &&
           window.x() + window.w() <= x + width &&
           window.y() + window.h() <= y + height;
  };
  test::expect(fits_work_area(), "startup fits the desktop at the saved size");
  auto &bar = editor::EditorAppTestAccess::menus(app)->bar();
  const auto *normal = bar.find_item("&View/&Text size/&100 %");
  const auto *middle = bar.find_item("&View/&Text size/11&5 %");
  const auto *large = bar.find_item("&View/&Text size/1&30 %");
  if (test::expect(normal && middle && large && normal->radio() && middle->radio() && large->radio(),
                   "View exposes the three text-size radio choices")) {
    test::expect(!normal->value() && middle->value() && !large->value(),
                 "View reflects the startup size before any action");
    app.command(editor::EditorCommand::advanced_view);
    // Fill the current desktop before zooming, independent of the fixture DPI.
    window.resize(Fl::x(), Fl::y(), Fl::w(), Fl::h());
    Fl::check();
    large->do_callback(&bar);
    test::expect(fits_work_area(), "zoom keeps both edges of a full-size viewport on screen");
    test::expect(!normal->value() && !middle->value() && large->value() &&
                     editor::current_editor_text_scale() == 130 &&
                     test::read_file(path) == "{\"textScale\":130,\"showAdvanced\":true}\n",
                 "choosing a size persists it without losing the advanced view");
    test::expect(shortcut(window, '0') && normal->value() && !middle->value() && !large->value() &&
                     editor::read_linux_text_scale() == 100,
                 "the keyboard reset updates View and the stored size");
    app.command(editor::EditorCommand::advanced_view);
  }
  window.hide();
  editor::kit::apply_text_scale(100);
  // Avoid carrying fractional round-off into later one-pixel paint fixtures.
  Fl::screen_scale(0, original_scale);
}

void linux_scale_contracts() {
  const test::EditorTestEnvironment env("layerc-text-scale", test::EditorTestScope::widget);
  const auto path = env.path() / "config/layerc/editor-settings.json";
  test::expect(test::write_file(path, "{\"textScale\":115,\"showAdvanced\":\"yes\"}") &&
                   !editor::load_editor_advanced_view(),
               "a non-bool showAdvanced member loads as hidden");
  std::filesystem::remove(path);
  Fl_Window window(220, 100, "Text size fixture");
  window.end();
  window.show();
  const float original_scale = Fl::screen_scale(0);
  Fl::screen_scale(0, original_scale * 1.25F); // stand in for a larger desktop on Xvfb
  const float baseline = Fl::screen_scale(0);
  const auto at = [&](const int percent) {
    const float ratio = static_cast<float>(percent) / 100.0F;
    return editor::current_editor_text_scale() == percent &&
           std::abs(Fl::screen_scale(0) - ratio * baseline) < 1e-3F;
  };
  std::string message;
  editor::StatusKind kind{};
  const auto report = [&](editor::StatusKind severity, std::string text) {
    kind = severity;
    message = std::move(text);
  };
  {
    const auto keys = editor::start_editor_text_scale(report);
    test::expect(at(100) && message.empty() && !std::filesystem::exists(path),
                 "missing settings start at 100 percent without a status message or a write");
    test::expect(shortcut(window, '+') && at(115) && kind == editor::StatusKind::success &&
                     message == "Text size 115 %." && test::read_file(path) == "{\"textScale\":115}\n",
                 "one Ctrl+Plus applies exactly one step and publishes stable settings bytes");
    test::expect(shortcut(window, '+') && at(130) && shortcut(window, '+') && at(130),
                 "Ctrl+Plus stops at the upper bound");
    test::expect(shortcut(window, '-') && at(115) && shortcut(window, '-') && at(100),
                 "Ctrl+Minus follows both discrete steps back to the desktop baseline");
    Fl_Window popup(100, 50, "Grab fixture");
    popup.end();
    popup.show();
    Fl::grab(&popup);
    (void)shortcut(popup, '+');
    Fl::grab(nullptr);
    popup.hide();
    test::expect(at(100) && test::read_file(path) == "{\"textScale\":100}\n",
                 "a popup grab prevents both the scale change and the write");
    test::expect(shortcut(window, '+') && shortcut(window, '+') && shortcut(window, '0') && at(100),
                 "Ctrl+0 resets directly from 130 percent");
    test::expect(shortcut(window, '+') && at(115), "leave a saved non-default choice");
    // A held key repeats while the windows still take on the size before it.
    struct Repeating final : Fl_Window {
      Repeating() : Fl_Window(120, 60, "Key repeat fixture") { end(); }
      void resize(int x, int y, int w, int h) override {
        Fl_Window::resize(x, y, w, h);
        for (const char key : std::exchange(keys, {}))
          sizes.push_back(shortcut(*this, key) ? editor::current_editor_text_scale() : 0);
      }
      std::string keys;
      std::vector<int> sizes;
    } repeating;
    repeating.show();
    test::expect(shortcut(window, '0') && at(100), "start the held key at 100 percent");
    repeating.keys = "+";
    test::expect(shortcut(window, '+') && repeating.sizes == std::vector{115} && at(130) &&
                     message == "Text size 130 %." &&
                     test::read_file(path) == "{\"textScale\":130}\n",
                 "a step that arrives during another one follows it and is reported last");
    repeating.sizes.clear();
    test::expect(shortcut(window, '0') && at(100), "start the keys again at 100 percent");
    repeating.keys = "+-";
    test::expect(shortcut(window, '+') && repeating.sizes == std::vector{115, 115} && at(115) &&
                     test::read_file(path) == "{\"textScale\":115}\n",
                 "a step back counts from the step that still waits");
    repeating.hide();
    test::expect(at(115), "leave the saved choice as it was");
  }
  // The kit consumes recognized keys, which could mask a lower-priority FLTK
  // handler. With the owner gone, another Ctrl+Plus must NOT zoom or show its overlay.
  Fl::focus(&window);
  test::expect(!shortcut(window, '+') && at(115), "one-step zoom has no FLTK fallback after handler removal");
  editor::kit::apply_text_scale(100); // fresh process baseline; keep the actual saved bytes
  {
    const auto restarted = editor::start_editor_text_scale(report);
    test::expect(at(115), "startup reapplies the saved percentage over the screen baseline");
  }
  test::expect(test::write_file(path, "{\"future\":true,\"textScale\":130}"), "seed future settings member");
  {
    const auto keys = editor::start_editor_text_scale(report);
    test::expect(at(130) && shortcut(window, '-') && test::read_file(path) == "{\"textScale\":115}\n",
                 "unknown members are ignored on load and dropped on save");
  }
  for (const auto *invalid : {"{", "{}", "{\"textScale\":101}", "{\"textScale\":\"115\"}"}) {
    test::expect(test::write_file(path, invalid), "seed invalid text size");
    message.clear();
    const auto keys = editor::start_editor_text_scale(report);
    test::expect(at(100) && kind == editor::StatusKind::warning &&
                     message == "Could not load the text size. Using 100 %." && test::read_file(path) == invalid,
                 "invalid settings report the fallback and leave the original bytes alone");
  }
  // A non-directory component refuses the durable save even when CTest runs as root.
  std::filesystem::remove_all(path.parent_path());
  test::expect(test::write_file(path.parent_path(), "blocked"), "block the private settings directory");
  const auto keys = editor::start_editor_text_scale(report);
  test::expect(shortcut(window, '+') && at(115) && kind == editor::StatusKind::warning &&
                   message == "Could not save the text size." && test::read_file(path.parent_path()) == "blocked",
               "an unwritable settings directory reports the failure but the text size still applies");
  std::filesystem::remove(path.parent_path());
  std::filesystem::create_directories(path.parent_path());
  test::expect(editor::save_editor_advanced_view(true) &&
                   test::read_file(path) == "{\"textScale\":115,\"showAdvanced\":true}\n",
               "showing advanced settings publishes the flag beside the text size");
  test::expect(shortcut(window, '+') && at(130) &&
                   test::read_file(path) == "{\"textScale\":130,\"showAdvanced\":true}\n",
               "a text-size step keeps the advanced flag");
  test::expect(editor::save_editor_advanced_view(false) &&
                   test::read_file(path) == "{\"textScale\":130}\n",
               "hiding advanced settings drops the flag and keeps the text size");
  editor::kit::apply_text_scale(100);
  Fl::screen_scale(0, original_scale);
}
} // namespace
#endif

void fltk_kit_text_scale_contracts() {
  const auto help = layerc::editor::shortcut_help();
  for (const auto &[keys, action] : {std::pair{"Ctrl+Plus", "Increase text size"},
                                     std::pair{"Ctrl+Minus", "Decrease text size"},
                                     std::pair{"Ctrl+0", "Reset text size"}})
    layerc::test::expect(std::ranges::any_of(help, [&](const auto &row) {
      return row.group == layerc::editor::ShortcutGroup::view_tools_help &&
             row.keys == keys && row.action == action;
    }), "F1 lists each editor text-size key");
#ifndef _WIN32
  linux_scale_contracts();
  linux_text_size_menu();
#endif
}
