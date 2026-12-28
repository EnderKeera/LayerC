#pragma once

// The editor positioning on a game window, with LayerD's edit session replaced
// by a recording fake. Shared by the sources of the position suite.
#include "kit/metrics.hpp"
#include "linux_editor_test_access.hpp"
#include "profile_edit.hpp"
#include "test_support.hpp"

#include "layerc/core/panel_geometry.hpp"
#include "layerc/core/profile.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <windows.h>

namespace layerc::test::position {

namespace editor = layerc::editor;
namespace core = layerc::core;
using Access = editor::EditorAppTestAccess;
using Event = editor::OnWindowEditEvent;

struct AnchorSend {
  std::string panel_id;
  double x{}, y{};
  bool final{};
  bool operator==(const AnchorSend &) const = default;
};

struct EditCalls {
  std::uint64_t target{};
  editor::OnWindowEditBegin begin;
  std::vector<std::string> profiles;
  std::vector<AnchorSend> anchors;
  std::vector<std::string> selected;
  std::vector<bool> direct_drag;
  std::vector<bool> end;
  std::vector<Event> events;

  void deliver(editor::EditorApp &app, Event event) {
    events.push_back(std::move(event));
    Access::on_window_ready(app);
  }
};

class FakeEdit final : public editor::OnWindowEdit {
public:
  explicit FakeEdit(EditCalls &calls) : calls_(calls) {}
  void begin(std::uint64_t target, editor::OnWindowEditBegin payload) override {
    calls_.target = target;
    calls_.begin = std::move(payload);
  }
  void live_profile(std::string json) override { calls_.profiles.push_back(std::move(json)); }
  void anchor(std::string panel, double x, double y, bool final) override {
    calls_.anchors.push_back({std::move(panel), x, y, final});
  }
  void select_panel(std::string panel) override { calls_.selected.push_back(std::move(panel)); }
  void direct_drag(bool value) override { calls_.direct_drag.push_back(value); }
  void end(bool notify) override { calls_.end.push_back(notify); }
  std::vector<Event> take_events() override { return std::exchange(calls_.events, {}); }

private:
  EditCalls &calls_;
};

class Fixture {
public:
  ~Fixture() {
    app_.reset();
    const auto removed = RegDeleteTreeW(HKEY_CURRENT_USER, key_.c_str());
    expect(removed == ERROR_SUCCESS || removed == ERROR_FILE_NOT_FOUND, "remove fixture key");
  }

  bool build() {
    if (!expect(settings_.applied() && profiles_.applied(), "isolate profile store and settings"))
      return false;
    auto profile = editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
    profile.id = "position-first";
    profile.name = "A Position fixture";
    if (!expect(layerc::test::write_file(first(), core::serialize_profile_json(profile)),
                "write the current-schema profile fixture"))
      return false;
    profile.id = "position-next";
    profile.name = "B Other fixture";
    if (!expect(layerc::test::write_file(directory_.path() / "next.json",
                                         core::serialize_profile_json(profile)),
                "write the switch-profile fixture"))
      return false;
    editor::install_editor_style();
    app_ = std::make_unique<editor::EditorApp>();
    app_->build();
    Access::set_on_window_edit(*app_, std::make_unique<FakeEdit>(edit));
    return expect(app_->session.has_document() && app_->session.document().path() == first(),
                  "open the disposable initial profile");
  }

  void start() { Access::position_on(app(), task); }
  void started() {
    edit.deliver(app(), {.kind = Event::Kind::started, .panel_id = {}, .text = {}});
  }
  std::filesystem::path first() const { return directory_.path() / "first.json"; }
  editor::EditorApp &app() const { return *app_; }
  const core::Panel &panel() const { return app().session.document().profile().panels.front(); }

  const editor::TaskCandidate task{.window = 0x1234,
                                   .title = "Position fixture",
                                   .class_name = {},
                                   .executable_name = "fixture.exe",
                                   .executable_path = {},
                                   .program_path = {},
                                   .pid = {},
                                   .width = 800,
                                   .height = 600};
  EditCalls edit;

private:
  static inline unsigned sequence_{};
  const std::wstring key_ = L"Software\\LayerC.FltkPositionTests." +
                            std::to_wstring(GetCurrentProcessId()) + L"." +
                            std::to_wstring(++sequence_);
  const layerc::test::TempDirectory directory_{"LayerC-FltkPositionTests"};
  const layerc::test::ScopedEnvironment settings_{"LAYERC_SETTINGS_KEY",
                                                  std::filesystem::path(key_)};
  const layerc::test::ScopedEnvironment profiles_{"LAYERC_PROFILE_DIR", directory_.path()};
  std::unique_ptr<editor::EditorApp> app_;
};

inline int preview_event(editor::PanelPreview &preview, const int event, const int x, const int y,
                         const bool button_down = true) {
  const int previous_x = Fl::e_x, previous_y = Fl::e_y, previous_key = Fl::e_keysym;
  const int previous_state = Fl::e_state;
  Fl::e_x = x;
  Fl::e_y = y;
  Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
  Fl::e_state = button_down ? FL_BUTTON1 : 0;
  const int handled = preview.handle(event);
  Fl::e_x = previous_x;
  Fl::e_y = previous_y;
  Fl::e_keysym = previous_key;
  Fl::e_state = previous_state;
  return handled;
}

// Where to press the first panel, a different place to drag it to, and the
// anchor that keeps the pressed point of the panel under the pointer.
struct DragPath {
  int from_x{}, from_y{}, x{}, y{};
  editor::Anchor moved;
};

inline std::optional<DragPath> drag_path(Fixture &fixture) {
  auto &app = fixture.app();
  // This fixture does not show the window. Give it a wide client area even
  // on a small CI desktop: a narrow layout hides the preview at zero width.
  auto &window = Access::window(app);
  window.resize(window.x(), window.y(), editor::kit::scaled(1500), editor::kit::scaled(900));
  auto &preview = *Access::preview(app);
  if (!expect(preview.visible() && preview.w() > 0 && preview.h() > 0,
              "wide layout exposes a drag surface"))
    return std::nullopt;
  const auto view = Access::preview_panel(app, fixture.panel());
  const auto geometry = core::panel_geometry(view.panel, view.presentation.items.size());
  const int actual_h = view.presentation.visible && !view.presentation.items.empty()
                           ? geometry.size.height +
                                 editor::kit::metric(editor::kit::Metric::profile_row) +
                                 editor::kit::metric(editor::kit::Metric::gap_dialog)
                           : 0;
  if (!expect(actual_h > 0 && Access::preview_strip_height(app) == actual_h,
              "the default panel has a full Actual size strip below the target"))
    return std::nullopt;
  const auto frame =
      editor::preview_corner(preview.x(), preview.y(), preview.w(), preview.h(), fixture.task.width,
                             fixture.task.height, editor::kit::metric(editor::kit::Metric::margin),
                             actual_h)
          .frame;
  const auto origin = editor::placed_origin(frame, view.panel.anchor_x, view.panel.anchor_y,
                                            static_cast<int>(geometry.size.width * frame.scale),
                                            static_cast<int>(geometry.size.height * frame.scale));
  const int x = frame.x + frame.width / 3, y = frame.y + frame.height / 2;
  const auto centre = editor::placed_origin(frame, view.panel.anchor_x, view.panel.anchor_y, 0, 0);
  const int from_x = origin.x + 1, from_y = origin.y + 1;
  return DragPath{from_x, from_y, x, y,
                  editor::anchor_at(frame, x - (from_x - centre.x), y - (from_y - centre.y))};
}

inline Fl_Button *find_pick_button(Fl_Group &group) {
  for (int index = 0; index < group.children(); ++index) {
    auto *const child = group.child(index);
    if (auto *button = dynamic_cast<Fl_Button *>(child);
        button && button->label() && std::string_view(button->label()) == "Pick &window")
      return button;
    if (auto *nested = child->as_group())
      if (auto *button = find_pick_button(*nested)) return button;
  }
  return nullptr;
}

} // namespace layerc::test::position
