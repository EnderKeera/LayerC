#include "editor_popup.hpp"
#include "kit/metrics.hpp"
#include "linux_editor_test_access.hpp"
#include "profile_edit.hpp"
#include "test_support.hpp"

#include "layerc/core/panel_geometry.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/profile_store.hpp"

#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Window.H>
#include <FL/platform.H>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <windows.h>

// Link the frontend against a deliberately disconnected status/reload surface;
// the edit fake below and the private-pipe hub suite exercise its two clients.
namespace layerc::editor {
std::string DaemonStatus::summary() const { return "LayerD is not running"; }
StatusKind DaemonStatus::kind() const noexcept { return StatusKind::failure; }
bool DaemonStatus::wayland_session() const noexcept { return false; }
bool wayland_environment() { return false; }
std::string wayland_scope_note(const DaemonStatus &, bool) { return {}; }
DaemonStatus query_daemon_status() {
  DaemonStatus status;
  status.socket_missing = true;
  return status;
}
ReloadResult request_daemon_reload(const std::optional<CommittedProfile> &) { return {}; }
void shutdown_daemon_link() noexcept {}
} // namespace layerc::editor

namespace {
namespace editor = layerc::editor;
namespace core = layerc::core;
namespace platform = layerc::platform;
using Access = editor::EditorAppTestAccess;
using Event = editor::OnWindowEditEvent;
using layerc::test::expect;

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
                "write the current-schema profile fixture")) return false;
    profile.id = "position-next";
    profile.name = "B Other fixture";
    if (!expect(layerc::test::write_file(directory_.path() / "next.json",
                                        core::serialize_profile_json(profile)),
                "write the switch-profile fixture")) return false;
    editor::install_editor_style();
    app_ = std::make_unique<editor::EditorApp>();
    app_->build();
    Access::set_on_window_edit(*app_, std::make_unique<FakeEdit>(edit));
    return expect(app_->session.has_document() && app_->session.document().path() == first(),
                  "open the disposable initial profile");
  }

  void start() { Access::position_on(app(), task); }
  void started() { edit.deliver(app(), {.kind = Event::Kind::started, .panel_id = {}, .text = {}}); }
  std::filesystem::path first() const { return directory_.path() / "first.json"; }
  editor::EditorApp &app() const { return *app_; }
  const core::Panel &panel() const { return app().session.document().profile().panels.front(); }

  const editor::TaskCandidate task{.window = 0x1234, .title = "Position fixture", .class_name = {},
                                   .executable_name = "fixture.exe", .executable_path = {},
                                   .pid = {}, .width = 800, .height = 600};
  EditCalls edit;

private:
  static inline unsigned sequence_{};
  const std::wstring key_ = L"Software\\LayerC.FltkPositionTests." +
      std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(++sequence_);
  const layerc::test::TempDirectory directory_{"LayerC-FltkPositionTests"};
  const layerc::test::ScopedEnvironment settings_{"LAYERC_SETTINGS_KEY", std::filesystem::path(key_)};
  const layerc::test::ScopedEnvironment profiles_{"LAYERC_PROFILE_DIR", directory_.path()};
  std::unique_ptr<editor::EditorApp> app_;
};

int preview_event(editor::PanelPreview &preview, const int event, const int x, const int y,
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

std::optional<DragPath> drag_path(Fixture &fixture) {
  auto &app = fixture.app();
  // This fixture does not show the window. Give it a wide client area even
  // on a small CI desktop: a narrow layout hides the preview at zero width.
  auto &window = Access::window(app);
  window.resize(window.x(), window.y(), editor::kit::scaled(1500), editor::kit::scaled(900));
  auto &preview = *Access::preview(app);
  if (!expect(preview.visible() && preview.w() > 0 && preview.h() > 0,
              "wide layout exposes a drag surface")) return std::nullopt;
  const auto view = Access::preview_panel(app, fixture.panel());
  const auto geometry = core::panel_geometry(view.panel, view.presentation.items.size());
  const int actual_h = view.presentation.visible && !view.presentation.items.empty()
      ? geometry.size.height + editor::kit::metric(editor::kit::Metric::profile_row) +
            editor::kit::metric(editor::kit::Metric::gap_dialog)
      : 0;
  if (!expect(actual_h > 0 && Access::preview_strip_height(app) == actual_h,
              "the default panel has a full Actual size strip below the target")) return std::nullopt;
  const auto frame = editor::preview_corner(preview.x(), preview.y(), preview.w(), preview.h(),
      fixture.task.width, fixture.task.height, editor::kit::metric(editor::kit::Metric::margin),
      actual_h).frame;
  const auto origin = editor::placed_origin(frame, view.panel.anchor_x, view.panel.anchor_y,
      static_cast<int>(geometry.size.width * frame.scale),
      static_cast<int>(geometry.size.height * frame.scale));
  const int x = frame.x + frame.width / 3, y = frame.y + frame.height / 2;
  const auto centre =
      editor::placed_origin(frame, view.panel.anchor_x, view.panel.anchor_y, 0, 0);
  const int from_x = origin.x + 1, from_y = origin.y + 1;
  return DragPath{from_x, from_y, x, y,
                  editor::anchor_at(frame, x - (from_x - centre.x), y - (from_y - centre.y))};
}

void begin_toggle_and_preview_drag() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  auto *const drag = Access::direct_drag(app);
  if (!expect(Access::position_button(app) && drag && !drag->active() && !drag->value(), "Direct Drag starts disabled and off"))
    return;
  fixture.start();
  const auto &begin = fixture.edit.begin;
  expect(app.placement_active() && fixture.edit.target == fixture.task.window &&
             begin.profile_key == platform::canonical_profile_key(fixture.first()) &&
             begin.panel_id == app.selected_panel() && begin.panel_id == fixture.panel().id &&
             begin.profile_json == core::serialize_profile_json(app.session.document().profile()),
         "Position on window begins with the task, canonical key, selected panel and JSON");
  fixture.edit.deliver(app, {.kind = Event::Kind::awaiting, .panel_id = {}, .text = {}});
  expect(!drag->active() && !drag->value(), "Direct Drag is inactive while awaiting");
  fixture.started();
  expect(drag->active() && !drag->value(), "started enables Direct Drag but leaves it off");
  Access::acknowledge_direct_drag_notice(app);
  drag->value(1);
  drag->do_callback();
  drag->value(0);
  drag->do_callback();
  expect(fixture.edit.direct_drag == std::vector<bool>{true, false}, "Direct Drag sends both toggle values");
  expect(std::string_view(Access::status(app)->value()) ==
             "Turning Direct drag off. Waiting for LayerD to confirm.",
         "turning Direct Drag off waits for LayerD instead of claiming it is off");
  drag->value(1);
  drag->do_callback();
  expect(!drag->value() && fixture.edit.direct_drag == std::vector<bool>{true, false} &&
             std::string_view(Access::status(app)->value()) ==
                 "Direct drag is still turning off. Turn it on again once LayerD confirms.",
         "Direct Drag cannot turn on again before LayerD confirms the off");
  fixture.edit.deliver(app, {.kind = Event::Kind::direct_drag_off, .panel_id = {}, .text = {}});
  expect(std::string_view(Access::status(app)->value()) ==
             "Mirrored click-through editing restored.",
         "LayerD's confirmation restores mirrored editing");
  drag->value(1);
  drag->do_callback();
  expect(drag->value() && fixture.edit.direct_drag == std::vector<bool>{true, false, true},
         "Direct Drag turns on again once the off is confirmed");

  const auto path = drag_path(fixture);
  if (!path) return;
  auto &preview = *Access::preview(app);
  const auto &moved = path->moved;
  const auto panel_id = fixture.panel().id;
  if (!expect(preview_event(preview, FL_PUSH, path->from_x, path->from_y) &&
                  preview_event(preview, FL_DRAG, path->x, path->y) &&
                  preview_event(preview, FL_RELEASE, path->x, path->y),
              "the preview handles the real drag callbacks")) return;
  expect(fixture.edit.anchors == std::vector<AnchorSend>{{panel_id, moved.x, moved.y, false},
                                                       {panel_id, moved.x, moved.y, true}},
         "drag sends a non-final anchor then a final anchor at release");
  expect(fixture.edit.profiles.size() == 1 && fixture.edit.profiles.back() ==
             core::serialize_profile_json(app.session.document().profile()),
         "the accepted drag also publishes the live profile");
  Access::position_button(app)->do_callback();
  expect(!app.placement_active() && !drag->active() && !drag->value() &&
             fixture.edit.end == std::vector<bool>{true},
         "manual end notifies LayerD and turns off and disables Direct Drag");
}

// Another window can take the mouse mid-drag; FLTK then delivers no release.
void lost_release_ends_a_preview_drag() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  fixture.start();
  fixture.started();
  const auto path = drag_path(fixture);
  if (!path) return;
  auto &preview = *Access::preview(app);
  const auto original = fixture.panel();
  const auto at_moved = [&] {
    return fixture.panel().anchor_x == path->moved.x && fixture.panel().anchor_y == path->moved.y;
  };
  if (!expect(preview_event(preview, FL_PUSH, path->from_x, path->from_y) &&
                  preview_event(preview, FL_DRAG, path->x + 9, path->y + 9) &&
                  preview_event(preview, FL_DRAG, path->x, path->y) && at_moved(),
              "the panel follows the drag")) return;
  Fl::pushed(&preview);
  expect(preview_event(preview, FL_DRAG, path->x + 40, path->y + 20, false) == 1 && at_moved() &&
             Fl::pushed() == nullptr && !fixture.edit.anchors.empty() &&
             fixture.edit.anchors.back() ==
                 AnchorSend{fixture.panel().id, path->moved.x, path->moved.y, true},
         "motion with the button up ends the drag where it was and sends the final anchor");
  const auto sent = fixture.edit.anchors.size();
  (void)preview_event(preview, FL_DRAG, path->x + 60, path->y + 30);
  expect(at_moved() && fixture.edit.anchors.size() == sent, "later motion moves nothing");
  app.command(editor::EditorCommand::undo);
  expect(fixture.panel().anchor_x == original.anchor_x &&
             fixture.panel().anchor_y == original.anchor_y,
         "the whole drag is one undo step");
}

void incoming_anchor_and_accepted_edit() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  fixture.start();
  fixture.started();
  const auto original = fixture.panel();
  const auto generation = app.session.edit_generation();
  fixture.edit.deliver(app, {.kind = Event::Kind::anchor, .panel_id = original.id,
                            .x = .2, .y = .3, .text = {}});
  const auto preview = Access::preview_panel(app, fixture.panel());
  expect(preview.panel.anchor_x == .2 && preview.panel.anchor_y == .3 &&
             fixture.panel().anchor_x == original.anchor_x && fixture.panel().anchor_y == original.anchor_y &&
             app.session.edit_generation() == generation && !app.session.can_undo() &&
             fixture.edit.anchors.empty() && fixture.edit.profiles.empty(),
         "non-final anchor only changes the painted preview");
  fixture.edit.deliver(app, {.kind = Event::Kind::anchor, .panel_id = original.id,
                            .x = .4, .y = .6, .final = true, .text = {}});
  expect(fixture.panel().anchor_x == .4 && fixture.panel().anchor_y == .6 &&
             app.session.edit_generation() == generation + 1 && fixture.edit.anchors.empty(),
         "final anchor commits once without echoing an anchor");
  app.command(editor::EditorCommand::undo);
  expect(!app.session.can_undo() && app.session.can_redo() &&
             fixture.panel().anchor_x == original.anchor_x && fixture.panel().anchor_y == original.anchor_y &&
             Access::preview_panel(app, fixture.panel()).panel.anchor_x == original.anchor_x,
         "one undo restores the document and preview with no stale temporary anchor");
  Access::show_page(app, Access::panel_tab(app));
  fixture.edit.profiles.clear();
  auto *const name = Access::panel_name(app);
  name->value("Renamed panel");
  name->do_callback();
  expect(fixture.panel().name == "Renamed panel" && fixture.edit.profiles.size() == 1 &&
             fixture.edit.profiles.back() == core::serialize_profile_json(app.session.document().profile()),
         "accepted field edit publishes the latest live JSON");
}

// Review N1: a remote drag of another panel must not move the pending field
// buffers onto it, and a committed drag must not be replayed by stale X/Y.
void remote_anchor_keeps_pending_buffers_on_their_panel() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  const auto first = fixture.panel();
  app.command(editor::EditorCommand::add_panel);
  const auto &added = app.session.document().profile().panels;
  if (!expect(added.size() == 2 && app.selected_panel() == added.back().id,
              "Add panel selects the second panel")) return;
  const auto second_id = added.back().id;
  const auto panel_by_id = [&](const std::string &id) -> const core::Panel & {
    for (const auto &panel : app.session.document().profile().panels)
      if (panel.id == id) return panel;
    return app.session.document().profile().panels.front();
  };
  auto *const name = Access::panel_name(app);
  name->value("Second");
  name->do_callback();
  const auto second = panel_by_id(second_id);
  auto *const panels = Access::panels(app);
  panels->value(1);
  app.selection_changed(panels);
  if (!expect(app.selected_panel() == first.id && second.name == "Second",
              "the first panel is selected with distinct values")) return;
  fixture.start();
  fixture.started();

  auto *const width = Access::bar_width(app);
  width->value("1");
  width->do_callback();
  expect(Access::pending(app), "an invalid width leaves the first panel's buffers pending");
  fixture.edit.deliver(app, {.kind = Event::Kind::anchor, .panel_id = second_id,
                            .x = .15, .y = .2, .text = {}});
  expect(app.selected_panel() == first.id,
         "a remote drag of another panel keeps the pending selection");
  fixture.edit.deliver(app, {.kind = Event::Kind::anchor, .panel_id = second_id,
                            .x = .25, .y = .35, .final = true, .text = {}});
  expect(panel_by_id(second_id).anchor_x == .25 && panel_by_id(second_id).anchor_y == .35 &&
             app.selected_panel() == first.id,
         "the other panel's final anchor commits without changing the selection");
  width->value("300");
  width->do_callback();
  const auto &after = panel_by_id(second_id);
  expect(!Access::pending(app) && panel_by_id(first.id).bar.width == 300 &&
             after.name == "Second" && after.bar.width == second.bar.width &&
             after.anchor_x == .25 && after.anchor_y == .35 &&
             panel_by_id(first.id).name == first.name,
         "correcting the field writes only the first panel; the dragged panel keeps its values");

  width->value("1");
  width->do_callback();
  fixture.edit.deliver(app, {.kind = Event::Kind::anchor, .panel_id = first.id,
                            .x = .7, .y = .8, .final = true, .text = {}});
  width->value("310");
  width->do_callback();
  expect(panel_by_id(first.id).anchor_x == .7 && panel_by_id(first.id).anchor_y == .8 &&
             panel_by_id(first.id).bar.width == 310,
         "a same-panel final drag is not undone by the buffered X and Y");
  app.command(editor::EditorCommand::undo);
  expect(panel_by_id(first.id).bar.width == 300 && panel_by_id(first.id).anchor_x == .7 &&
             panel_by_id(first.id).anchor_y == .8,
         "Undo reverts only the corrected width, keeping the committed drag");
}

// Review N2: an in-place Profile ID edit must end the live session at once,
// ignore late anchors, and leave End positioning able to end, not restart.
void profile_id_edit_ends_live_session() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  fixture.start();
  fixture.started();
  auto *const drag = Access::direct_drag(app);
  Access::acknowledge_direct_drag_notice(app);
  drag->value(1);
  drag->do_callback();
  if (!expect(app.placement_active() && fixture.edit.direct_drag == std::vector<bool>{true},
              "Direct drag is on inside the live session")) return;
  const auto original = fixture.panel();
  auto *const id = Access::profile_id(app);
  id->value("position-renamed");
  id->do_callback();
  expect(app.session.document().profile().id == "position-renamed" &&
             !app.placement_active() && fixture.edit.end == std::vector<bool>{true} &&
             !drag->active() && !drag->value() &&
             std::string_view(Access::position_button(app)->label()) == "&Position on window...",
         "an accepted Profile ID edit ends the session, notifies LayerD and turns Direct drag off");
  fixture.edit.deliver(app, {.kind = Event::Kind::anchor, .panel_id = original.id,
                            .x = .9, .y = .9, .final = true, .text = {}});
  expect(fixture.panel().anchor_x == original.anchor_x &&
             fixture.panel().anchor_y == original.anchor_y,
         "a late anchor after the identity change is ignored");
  const auto ends = fixture.edit.end.size();
  const auto target = fixture.edit.target;
  Access::position_button(app)->do_callback();
  expect(fixture.edit.end.size() == ends && fixture.edit.target == target,
         "the button does not end twice or start an edit from the stale session");
}

void end_reasons_and_expiry() {
  Fixture fixture;
  if (!fixture.build()) return;
  struct EndCase { Event event; std::string_view text; editor::StatusKind status; };
  using Reason = Event::EndReason;
  using Kind = editor::StatusKind;
  const auto ended = [](Reason reason, std::string text = {}) -> Event {
    return {.reason = reason, .panel_id = {}, .text = std::move(text)};
  };
  const std::array<EndCase, 9> cases{{
      {ended(Reason::connection_lost), "On-window editing ended — the LayerD connection closed.", Kind::warning},
      {ended(Reason::daemon_error, "rejected"), "LayerD ended editing: rejected", Kind::failure},
      {ended(Reason::daemon_ended), "LayerD ended the on-window edit session.", Kind::information},
      {ended(Reason::daemon_ended, "finished"), "LayerD ended editing: finished", Kind::information},
      {ended(Reason::target_closed), "Edit target closed or minimized.", Kind::information},
      {ended(Reason::unavailable, "missing pipe"), "On-window editing is unavailable: missing pipe", Kind::failure},
      {ended(Reason::direct_drag_unsent),
          "On-window editing ended — Direct drag off could not reach LayerD. "
          "Pick window waits until LayerD confirms its panels are click-through.", Kind::warning},
      {ended(Reason::direct_drag_unconfirmed),
          "On-window editing ended — LayerD did not confirm Direct drag off. "
          "Pick window waits until LayerD confirms its panels are click-through.", Kind::warning},
      {{.kind = Event::Kind::expired, .panel_id = {}, .text = {}},
          "Live editing is unavailable: LayerD did not expose the live-edit "
          "service. Exit the older LayerD from its tray icon, then try Position on window again.", Kind::failure},
  }};
  for (const auto &[event, text, status] : cases) {
    fixture.start();
    if (event.kind != Event::Kind::expired) fixture.started();
    auto *const drag = Access::direct_drag(fixture.app());
    if (drag->active()) drag->value(1);
    fixture.edit.deliver(fixture.app(), event);
    expect(!fixture.app().placement_active() && !drag->active() && !drag->value() &&
               std::string_view(Access::status(fixture.app())->value()) == text &&
               Access::status_kind(fixture.app()) == status && !fixture.edit.end.empty() &&
               !fixture.edit.end.back(), text);
  }
  expect(fixture.edit.end == std::vector<bool>(cases.size(), false),
         "peer-ended and expired sessions are detached once without notifying LayerD");
}

void ended_during_direct_drag_confirmation() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  fixture.start();
  fixture.started();
  auto *drag = Access::direct_drag(app);
  if (!expect(drag && drag->active(), "Direct drag is available before the prompt")) return;
  Access::set_direct_drag_confirmation(app, [&] {
    fixture.edit.deliver(app, {.kind = Event::Kind::ended,
                               .reason = Event::EndReason::connection_lost,
                               .panel_id = {}, .text = {}});
    return 1;
  });
  drag->value(1);
  drag->do_callback();
  expect(!app.placement_active() && !drag->active() && !drag->value() &&
             fixture.edit.direct_drag.empty(),
         "Continue cannot enable direct drag in an ended session");
}

Fl_Button *find_pick_button(Fl_Group &group) {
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

int send_escape(Fl_Window *window) {
  const int previous_key = Fl::e_keysym;
  Fl::e_keysym = FL_Escape;
  const int handled = Fl::handle(FL_SHORTCUT, window);
  Fl::e_keysym = previous_key;
  return handled;
}

// Direct drag ends on LayerD's capture loss, on Esc in the editor and when
// Pick window starts; each keeps the edit session and the editor open.
void direct_drag_terminal_paths() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  app.show();
  fixture.start();
  fixture.started();
  auto *const drag = Access::direct_drag(app);
  if (!expect(drag && drag->active(), "Direct drag is available in a started edit")) return;
  Access::acknowledge_direct_drag_notice(app);
  const auto enable = [&] {
    drag->value(1);
    drag->do_callback();
    return drag->value() != 0 && !fixture.edit.direct_drag.empty() &&
           fixture.edit.direct_drag.back();
  };
  const auto ended_off = [&](const std::size_t sends) {
    return app.placement_active() && drag->active() && !drag->value() &&
           fixture.edit.direct_drag.size() == sends && !fixture.edit.direct_drag.back() &&
           fixture.edit.end.empty();
  };

  const auto confirm_off = [&] {
    fixture.edit.deliver(app, {.kind = Event::Kind::direct_drag_off, .panel_id = {}, .text = {}});
  };
  const auto status = [&] { return std::string_view(Access::status(app)->value()); };

  expect(enable(), "Direct drag turns on");
  fixture.edit.deliver(app, {.kind = Event::Kind::direct_drag_ended, .panel_id = {}, .text = {}});
  expect(ended_off(2) &&
             status() == "Direct drag ended: LayerD no longer has pointer capture. Waiting "
                         "for LayerD to confirm click-through editing." &&
             Access::status_kind(app) == editor::StatusKind::warning,
         "LayerD ending Direct drag unchecks it, echoes the end and keeps the edit");
  fixture.edit.deliver(app, {.kind = Event::Kind::direct_drag_ended, .panel_id = {}, .text = {}});
  expect(ended_off(2), "a second end while the off is outstanding sends nothing more");
  confirm_off();
  expect(status() == "Direct drag ended: LayerD no longer has pointer capture. Mirrored "
                     "click-through editing restored." &&
             Access::status_kind(app) == editor::StatusKind::warning,
         "LayerD's confirmation restores mirrored editing after the capture loss");

  expect(enable(), "Direct drag turns on again");
  expect(send_escape(app.main_window()) == 1 && app.main_window()->shown() && ended_off(4),
         "Esc in the editor ends Direct drag, not the editor or the edit");
  confirm_off();

  expect(enable(), "Direct drag turns on before Pick window");
  app.command(editor::EditorCommand::tasks);
  auto *const tasks = Access::tasks_window(app);
  Fl_Window *chooser{};
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
    if (std::string_view(window->label() ? window->label() : "") == "Detected tasks — LayerE")
      chooser = window;
  auto *const pick = chooser ? find_pick_button(*chooser) : nullptr;
  if (!expect(tasks && pick, "the editor opens a chooser with Pick window")) return;
  constexpr std::string_view refused =
      "Pick window unavailable — LayerD has not confirmed its panels are "
      "click-through. Choose the window from the list, or try again.";
  pick->do_callback();
  expect(ended_off(6) && !Fl::grab() && tasks->shown() && status() == refused,
         "choosing Pick window ends Direct drag but waits for LayerD's confirmation");
  pick->do_callback();
  expect(ended_off(6) && !Fl::grab() && tasks->shown(),
         "Pick window keeps waiting while the off is unconfirmed, sending nothing more");
  confirm_off();
  pick->do_callback();
  expect(ended_off(6) && Fl::grab() == app.main_window(),
         "once LayerD confirms, Pick window takes the pointer");
  expect(send_escape(app.main_window()) == 1 && !Fl::grab() && tasks->shown() &&
             app.main_window()->shown() && app.placement_active(),
         "Esc then cancels only the pick");

  struct Release {
    bool confirmed{};
    Release() { editor::set_on_window_release_for_test([this] { return confirmed; }); }
    ~Release() { editor::set_on_window_release_for_test({}); }
  } release;
  expect(enable(), "Direct drag turns on before an unconfirmed off");
  drag->value(0);
  drag->do_callback();
  fixture.edit.deliver(app, {.kind = Event::Kind::ended,
                             .reason = Event::EndReason::direct_drag_unconfirmed,
                             .panel_id = {}, .text = {}});
  expect(!app.placement_active() && !drag->value() &&
             fixture.edit.end == std::vector<bool>{false},
         "an unconfirmed off ends the edit");
  pick->do_callback();
  expect(!Fl::grab() && tasks->shown() && status() == refused,
         "Pick window refuses an unproven release even after its edit ends");
  std::this_thread::sleep_for(std::chrono::milliseconds(2100));
  pick->do_callback();
  expect(!Fl::grab() && tasks->shown() && status() == refused,
         "time alone never makes an unproven release safe for Pick window");
  release.confirmed = true;
  pick->do_callback();
  expect(Fl::grab() == app.main_window(), "only release proof lets Pick window take the pointer");
  expect(send_escape(app.main_window()) == 1 && !Fl::grab(), "Esc cancels that pick");
  fixture.start();
  fixture.started();
  app.main_window()->do_callback();
  expect(!app.shown() && !tasks->shown() && fixture.edit.end == std::vector<bool>{false, true},
         "closing the editor after Pick ends the edit");
}

// Presses Esc once at whichever window runs the current popup or modal loop.
void escape_in_loop(void *data) {
  Fl_Window *const target = Fl::grab() ? Fl::grab() : Fl::modal();
  if (!target) return;
  const int previous_key = Fl::e_keysym, previous_state = Fl::e_state;
  Fl::e_keysym = FL_Escape;
  Fl::e_state = 0;
  *static_cast<int *>(data) = Fl::handle(FL_KEYDOWN, target);
  Fl::e_keysym = previous_key;
  Fl::e_state = previous_state;
}

// Ends a loop whose Esc was not handled, so a failure cannot hang the suite.
void end_stuck_loop(void *window) {
  if (auto *const modal = Fl::modal()) modal->hide();
  if (window) static_cast<Fl_Window *>(window)->hide();
}

// R2: confirmation prompts and targeted popups keep acting on the row
// they opened for; a remote drag pumped by Fl::wait must not retarget them.
std::string stripped_label(const char *label) {
  std::string result;
  if (label)
    for (const char *at = label; *at; ++at)
      if (*at != '&') result.push_back(*at);
  return result;
}

Fl_Button *find_labeled_button(Fl_Group &group, const std::string_view label) {
  for (int index = 0; index < group.children(); ++index) {
    auto *const child = group.child(index);
    if (auto *button = dynamic_cast<Fl_Button *>(child);
        button && stripped_label(button->label()) == label)
      return button;
    if (auto *nested = child->as_group())
      if (auto *button = find_labeled_button(*nested, label)) return button;
  }
  return nullptr;
}

struct PromptStep {
  Fixture *fixture{};
  editor::EditorApp *app{};
  std::optional<Event> anchor;
  bool clicked{};
  int attempts{};
};

// Delivers the queued anchor (once), then clicks Remove in the modal.
// Bounded retries; the caller's rescue timeout hides a stuck modal.
void prompt_step(void *data) {
  auto &step = *static_cast<PromptStep *>(data);
  if (step.anchor && step.attempts == 0)
    step.fixture->edit.deliver(*step.app, *step.anchor);
  ++step.attempts;
  if (auto *modal = Fl::modal())
    if (auto *remove = find_labeled_button(*modal, "Remove")) {
      remove->do_callback();
      step.clicked = true;
      return;
    }
  if (step.attempts < 200) Fl::add_timeout(.05, prompt_step, data);
}

struct PanelPair {
  std::string a_id, b_id, a_cooldown, b_cooldown;
};

PanelPair make_two_panel_fixture(Fixture &fixture) {
  auto &app = fixture.app();
  PanelPair pair;
  const auto &first = fixture.panel();
  if (!expect(!first.cooldown_ids.empty(), "fixture panel has a cooldown")) return pair;
  pair.a_id = first.id;
  pair.a_cooldown = first.cooldown_ids.front();
  app.command(editor::EditorCommand::add_panel);
  const auto &panels = app.session.document().profile().panels;
  if (!expect(panels.size() == 2, "Add panel creates the second panel")) return pair;
  pair.b_id = panels.back().id;
  pair.b_cooldown = "second";
  const auto error = app.session.edit([&](core::GameProfile &profile) {
    core::CooldownDefinition second;
    second.id = pair.b_cooldown;
    second.name = "Second";
    second.duration = core::Milliseconds(3000);
    profile.cooldowns.push_back(second);
    // Removing either cooldown must leave a valid binding for the other.
    profile.bindings.push_back({.cooldown_id = second.id,
        .chord = core::InputChord{{{core::InputDevice::keyboard, 0x13, 0}}}});
    auto &bar = profile.panels.back();
    bar.style = core::PanelStyle::bar;
    bar.bar = editor::new_bar_appearance();
    bar.cooldown_ids = {pair.b_cooldown};
  });
  expect(!error, "give the second panel its own cooldown");
  expect(app.session.save([] { return true; }).saved(), "save the two-panel baseline");
  app.refresh();
  return pair;
}

void select_panel_row(editor::EditorApp &app, const int row) {
  if (auto *panels = Access::panels(app)) {
    panels->value(row);
    app.selection_changed(panels);
  }
}

struct Baseline {
  core::GameProfile profile;
  std::uint64_t generation{};
  bool can_undo{};
  std::optional<std::string> bytes;
};

Baseline take_baseline(Fixture &fixture, editor::EditorApp &app) {
  return {app.session.document().profile(), app.session.edit_generation(),
          app.session.can_undo(), layerc::test::read_file(fixture.first())};
}

bool unchanged_since(Fixture &fixture, editor::EditorApp &app, const Baseline &base) {
  return app.session.document().profile() == base.profile &&
         app.session.edit_generation() == base.generation &&
         app.session.can_undo() == base.can_undo &&
         layerc::test::read_file(fixture.first()) == base.bytes;
}

void anchor_panel(core::GameProfile &profile, const std::string &id, const double x,
                  const double y) {
  for (auto &panel : profile.panels)
    if (panel.id == id) {
      panel.anchor_x = x;
      panel.anchor_y = y;
    }
}

void erase_panel(core::GameProfile &profile, const std::string &id) {
  std::erase_if(profile.panels, [&](const core::Panel &panel) { return panel.id == id; });
}

void remove_prompts_keep_pinned_target_during_remote_drag() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  app.show();
  Fl::check();
  const auto pair = make_two_panel_fixture(fixture);
  if (!expect(!pair.b_id.empty(), "fixture has two independent panels")) return;
  fixture.start();
  fixture.started();
  const auto run_prompt = [&](PromptStep &step, const editor::EditorCommand command) {
    Fl::add_timeout(.05, prompt_step, &step);
    Fl::add_timeout(5.0, end_stuck_loop, nullptr);
    app.command(command);
    Fl::remove_timeout(end_stuck_loop, nullptr);
    Fl::remove_timeout(prompt_step, &step);
  };
  const auto anchor = [&](const bool final) {
    return Event{.kind = Event::Kind::anchor, .panel_id = pair.b_id,
                 .x = final ? .25 : .15, .y = final ? .35 : .2,
                 .final = final, .text = {}};
  };

  {
    select_panel_row(app, 1);
    if (!expect(app.selected_panel() == pair.a_id, "panel A is selected")) return;
    const auto base = take_baseline(fixture, app);
    PromptStep step{&fixture, &app, anchor(false)};
    run_prompt(step, editor::EditorCommand::delete_panel);
    const auto &panels = app.session.document().profile().panels;
    expect(step.clicked && app.selected_panel() == pair.b_id && panels.size() == 2 &&
               Access::preview_panel(app, panels[1]).panel.anchor_x == .15 &&
               Access::preview_panel(app, panels[1]).panel.anchor_y == .2 &&
               unchanged_since(fixture, app, base),
           "R2: selection-only anchor inside Remove panel refuses the removal");
  }
  {
    select_panel_row(app, 1);
    const auto base = take_baseline(fixture, app);
    PromptStep step{&fixture, &app, anchor(true)};
    run_prompt(step, editor::EditorCommand::delete_panel);
    auto expected = base.profile;
    anchor_panel(expected, pair.b_id, .25, .35);
    expect(step.clicked && app.session.document().profile() == expected &&
               app.session.edit_generation() == base.generation + 1 &&
               (layerc::test::read_file(fixture.first()) == base.bytes ||
                layerc::test::read_file(fixture.first()) ==
                    std::optional<std::string>{core::serialize_profile_json(expected)}),
           "R2: final anchor inside Remove panel commits only the anchor");
    app.command(editor::EditorCommand::undo);
    expect(app.session.document().profile() == base.profile, "Undo reverts only the anchor");
  }
  {
    select_panel_row(app, 1);
    app.panel_item_cooldown_selected(pair.a_cooldown);
    if (!expect(Access::selected_cooldown_id(app) == pair.a_cooldown,
                "panel A's cooldown drives the cooldown selection")) return;
    const auto base = take_baseline(fixture, app);
    PromptStep step{&fixture, &app, anchor(false)};
    run_prompt(step, editor::EditorCommand::delete_cooldown);
    expect(step.clicked && Access::selected_cooldown_id(app) == pair.b_cooldown &&
               unchanged_since(fixture, app, base),
           "R2: selection-only anchor inside Remove cooldown refuses; both cooldowns stay");
  }
  {
    select_panel_row(app, 1);
    const auto base = take_baseline(fixture, app);
    PromptStep step{&fixture, &app, std::nullopt};
    run_prompt(step, editor::EditorCommand::delete_panel);
    auto expected = base.profile;
    erase_panel(expected, pair.a_id);
    expect(step.clicked && app.session.document().profile() == expected &&
               app.session.edit_generation() == base.generation + 1,
           "unchanged Remove panel removes panel A only");
    app.command(editor::EditorCommand::undo);
    expect(app.session.document().profile() == base.profile, "Undo restores the removed panel");
  }
  {
    select_panel_row(app, 1);
    app.panel_item_cooldown_selected(pair.a_cooldown);
    const auto base = take_baseline(fixture, app);
    PromptStep step{&fixture, &app, std::nullopt};
    run_prompt(step, editor::EditorCommand::delete_cooldown);
    auto expected = base.profile;
    std::erase_if(expected.cooldowns,
                  [&](const core::CooldownDefinition &c) { return c.id == pair.a_cooldown; });
    std::erase_if(expected.bindings,
                  [&](const auto &binding) { return binding.cooldown_id == pair.a_cooldown; });
    erase_panel(expected, pair.a_id);
    expect(step.clicked && app.session.document().profile() == expected,
           "unchanged Remove cooldown removes A's cooldown and its emptied panel");
    app.command(editor::EditorCommand::undo);
    expect(app.session.document().profile() == base.profile,
           "Undo restores the removed cooldown and panel");
  }
}

struct PopupProbe {
  Fl_Window &document;
  std::function<void(Fl_Menu_ &, Fl_Window &)> inspect{};
  bool ran{};
  bool rescue_fired{};
  static void rescue(void *data) {
    auto &probe = *static_cast<PopupProbe *>(data);
    probe.rescue_fired = true;
    end_stuck_loop(&probe.document);
  }
  static void run(void *context) {
    auto &probe = *static_cast<PopupProbe *>(context);
    auto *owner = editor::popup_owner();
    auto *popup = Fl::grab();
    probe.ran = owner && popup;
    if (!probe.ran) { probe.document.hide(); return; }
    probe.inspect(*owner, *popup);
    if (Fl::grab() == popup) {
      const int key = Fl::e_keysym;
      Fl::e_keysym = FL_Escape;
      popup->handle(FL_KEYBOARD);
      Fl::e_keysym = key;
    }
  }
  void track(const std::function<void()> &open) {
    ran = rescue_fired = false;
    Fl::add_timeout(0.0, run, this);
    Fl::add_timeout(5.0, rescue, this);
    open();
    Fl::remove_timeout(run, this); Fl::remove_timeout(rescue, this);
  }
};

int popup_index(Fl_Menu_ &owner, const std::string_view text) {
  for (int index = 0; index + 1 < owner.size(); ++index)
    if (stripped_label(owner.menu()[index].label()).find(text) !=
        std::string::npos)
      return index;
  return -1;
}

void targeted_popups_reject_stale_remote_drag() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  app.show();
  Fl::check();
  const auto pair = make_two_panel_fixture(fixture);
  if (!expect(!pair.b_id.empty(), "fixture has two independent panels")) return;
  fixture.start();
  fixture.started();
  PopupProbe probe{*app.main_window()};
  const auto open_menu = [&](const editor::EditorMenuContext context) {
    probe.track([&] { app.show_context_menu(context, true, editor::EditorBounds{70, 72, 0, 0}); });
  };
  const auto stale_pick = [&](const editor::EditorMenuContext context, const Event &event,
                             const char *label) {
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) {
      fixture.edit.deliver(app, event);
      const auto index = popup_index(owner, "Remove");
      expect(index >= 0, label);
      if (index >= 0) expect(editor::popup_pick(owner, index), "the tracked popup accepts the pick");
    };
    open_menu(context);
  };
  {
    select_panel_row(app, 1);
    const auto base = take_baseline(fixture, app);
    stale_pick(editor::EditorMenuContext::panels,
               {.kind = Event::Kind::anchor, .panel_id = pair.b_id, .x = .15, .y = .2, .text = {}},
               "the panel popup offers Remove");
    expect(probe.ran && !probe.rescue_fired && app.selected_panel() == pair.b_id &&
               unchanged_since(fixture, app, base),
           "R2: picking Remove panel after a remote reselection removes nothing");
  }
  {
    select_panel_row(app, 1);
    app.panel_item_cooldown_selected(pair.a_cooldown);
    const auto base = take_baseline(fixture, app);
    stale_pick(editor::EditorMenuContext::cooldowns,
               {.kind = Event::Kind::anchor, .panel_id = pair.b_id, .x = .25, .y = .35, .final = true, .text = {}},
               "the cooldown popup offers Remove (Re&move...)");
    auto expected = base.profile;
    anchor_panel(expected, pair.b_id, .25, .35);
    expect(probe.ran && !probe.rescue_fired && app.session.document().profile() == expected &&
               app.session.edit_generation() == base.generation + 1,
           "R2: picking Remove cooldown after a final anchor commits only the anchor");
    app.command(editor::EditorCommand::undo);
    expect(app.session.document().profile() == base.profile, "Undo reverts only the anchor");
  }
  {
    select_panel_row(app, 1);
    const auto base = take_baseline(fixture, app);
    PromptStep step{&fixture, &app, std::nullopt};
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) {
      Fl::add_timeout(.05, prompt_step, &step);
      const auto index = popup_index(owner, "Remove");
      expect(index >= 0, "the panel popup offers Remove");
      if (index >= 0) expect(editor::popup_pick(owner, index), "the tracked popup accepts the pick");
    };
    open_menu(editor::EditorMenuContext::panels);
    Fl::remove_timeout(prompt_step, &step);
    const auto &panels = app.session.document().profile().panels;
    expect(probe.ran && !probe.rescue_fired && step.clicked && panels.size() == 1 &&
               panels.front().id == pair.b_id,
           "the unchanged panel popup removes panel A through its confirmation");
    app.command(editor::EditorCommand::undo);
    expect(app.session.document().profile() == base.profile, "Undo restores the removed panel");
  }
}

// layer57 L57-02: Esc as a real key press in Options, in an open popup and in
// the main window ends Direct drag, and the dialog or popup still closes. The
// end of the edit, by LayerD or by a profile switch, cancels an armed Pick
// window and gives back the pointer.
void escape_and_edit_end_reach_both_modes() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  app.show();
  fixture.start();
  fixture.started();
  auto *const drag = Access::direct_drag(app);
  if (!expect(drag && drag->active(), "Direct drag is available in a started edit")) return;
  Access::acknowledge_direct_drag_notice(app);
  const auto enable = [&] {
    drag->value(1);
    drag->do_callback();
    return drag->value() != 0 && !fixture.edit.direct_drag.empty() &&
           fixture.edit.direct_drag.back();
  };
  const auto off = [&] {
    return app.placement_active() && drag->active() && !drag->value() &&
           !fixture.edit.direct_drag.back() && fixture.edit.end.empty();
  };

  expect(enable(), "Direct drag turns on before Options");
  int handled = 0;
  Fl::add_timeout(0.05, escape_in_loop, &handled);
  Fl::add_timeout(5.0, end_stuck_loop, nullptr);
  app.command(editor::EditorCommand::options);
  Fl::remove_timeout(end_stuck_loop, nullptr);
  expect(handled == 1 && !Fl::modal() && off(),
         "Esc in Options ends Direct drag and still closes Options");
  const auto confirm_off = [&] {
    fixture.edit.deliver(app, {.kind = Event::Kind::direct_drag_off, .panel_id = {}, .text = {}});
  };
  confirm_off();

  expect(enable(), "Direct drag turns on before a popup");
  {
    Fl_Window menu_owner(40, 40, 200, 80, "LayerC popup fixture");
    Fl_Menu_Bar bar(0, 0, 200, 25);
    bar.add("&File/&Probe", 0, nullptr);
    menu_owner.end();
    menu_owner.show();
    Fl::check();
    handled = 0;
    Fl::add_timeout(0.05, escape_in_loop, &handled);
    Fl::add_timeout(5.0, end_stuck_loop, &menu_owner);
    editor::track_editor_popup(bar, 0);
    Fl::remove_timeout(end_stuck_loop, &menu_owner);
    expect(handled == 1 && !Fl::grab() && menu_owner.shown() && off(),
           "Esc in an open popup ends Direct drag and still closes the popup");
  }
  confirm_off();

  expect(enable(), "Direct drag turns on before Esc in the main window");
  {
    const int previous_key = Fl::e_keysym;
    Fl::e_keysym = FL_Escape;
    expect(Fl::handle(FL_KEYDOWN, app.main_window()) == 1 && app.main_window()->shown() && off(),
           "an Esc key press in the main window ends only Direct drag");
    Fl::e_keysym = previous_key;
  }
  confirm_off();

  // The preview needs a wide window, which a small CI desktop does not allow.
  if (GetSystemMetrics(SM_CXSCREEN) >= 1600 && GetSystemMetrics(SM_CYSCREEN) >= 1000) {
    expect(enable(), "Direct drag turns on before a drag in the preview");
    if (const auto path = drag_path(fixture)) {
      auto &preview = *Access::preview(app);
      const auto original = fixture.panel();
      expect(preview.take_focus() && Fl::focus() == &preview, "the preview takes the keyboard");
      expect(preview_event(preview, FL_PUSH, path->from_x, path->from_y) && preview.dragging(),
             "a press on a bar starts a drag while Direct drag is on");
      expect(preview_event(preview, FL_DRAG, path->x, path->y) && preview.dragging(),
             "the drag goes on while the pointer moves");
      expect(fixture.panel().anchor_x == path->moved.x && fixture.panel().anchor_y == path->moved.y &&
                 fixture.panel() != original,
             "the dragged bar follows the pointer");
      const int previous_key = Fl::e_keysym;
      Fl::e_keysym = FL_Escape;
      expect(Fl::handle(FL_KEYDOWN, app.main_window()) == 1 && app.main_window()->shown() &&
                 off() && !preview.dragging() && fixture.panel() == original,
             "one Esc ends Direct drag and puts the dragged bar back");
      Fl::e_keysym = previous_key;
    }
    confirm_off();
  } else {
    std::puts("Not applicable: the desktop is too small to show the preview");
  }

  app.command(editor::EditorCommand::tasks);
  auto *const tasks = Access::tasks_window(app);
  Fl_Window *chooser{};
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
    if (std::string_view(window->label() ? window->label() : "") == "Detected tasks — LayerE")
      chooser = window;
  auto *const pick = chooser ? find_pick_button(*chooser) : nullptr;
  if (!expect(tasks && pick, "the editor opens a chooser with Pick window")) return;
  const auto prior = Fl::event_dispatch();
  const HWND main = fl_xid(app.main_window());
  pick->do_callback();
  if (!expect(Fl::grab() == app.main_window() && GetCapture() == main,
              "Pick window holds the editor's capture during the edit")) return;
  fixture.edit.deliver(app, {.kind = Event::Kind::ended,
                             .reason = Event::EndReason::target_closed,
                             .panel_id = {}, .text = {}});
  expect(!Fl::grab() && GetCapture() != main && Fl::event_dispatch() == prior &&
             tasks->shown() && !app.placement_active(),
         "LayerD ending the edit cancels Pick window and gives back capture");
  expect(std::string_view(Access::status(app)->value()) == "Edit target closed or minimized.",
         "the end of the edit stays the reported status");

  fixture.start();
  fixture.started();
  pick->do_callback();
  if (!expect(Fl::grab() == app.main_window() && GetCapture() == main,
              "Pick window arms in the next edit")) return;
  auto *const profiles = Access::profiles(app);
  profiles->value(2);
  app.selection_changed(profiles);
  expect(!Fl::grab() && GetCapture() != main && Fl::event_dispatch() == prior &&
             !app.placement_active() && fixture.edit.end == std::vector<bool>{false, true},
         "switching profiles ends the edit, notifies LayerD and cancels Pick window");
  tasks->hide();
}

// LayerD outlines the selected bar, so every selection made here reaches it once.
void panel_selection_reaches_layerd() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  const auto pair = make_two_panel_fixture(fixture);
  if (!expect(!pair.b_id.empty(), "fixture has two independent panels")) return;
  const auto &sent = fixture.edit.selected;
  using Sent = std::vector<std::string>;
  select_panel_row(app, 1);
  expect(sent.empty(), "nothing is sent before positioning");
  fixture.start();
  expect(fixture.edit.begin.panel_id == pair.a_id, "the edit begins with the selected panel");
  select_panel_row(app, 2);
  expect(sent.empty(), "a selection waits until LayerD has started the edit");
  fixture.started();
  expect(sent == Sent{pair.b_id}, "a selection made while LayerD started is sent then");
  select_panel_row(app, 2);
  app.refresh();
  expect(sent == Sent{pair.b_id}, "the same selection is not sent again");
  auto *const cooldowns = Access::cooldowns(app);
  cooldowns->value(1);
  app.selection_changed(cooldowns);
  expect(app.selected_panel() == pair.a_id && sent == Sent{pair.b_id, pair.a_id},
         "a panel selected through its cooldown is sent too");
  fixture.edit.deliver(app, {.kind = Event::Kind::anchor, .panel_id = pair.b_id,
                            .x = .25, .y = .35, .final = true, .text = {}});
  expect(app.selected_panel() == pair.b_id && sent.size() == 2,
         "a selection that came from LayerD is not sent back");
  expect(Access::selected_cooldown_id(app) == pair.b_cooldown,
         "a bar dragged in the game brings a cooldown it shows");
  select_panel_row(app, 1);
  expect(sent == Sent{pair.b_id, pair.a_id, pair.a_id},
         "selecting another panel after LayerD's own selection is sent");
  Access::end_placement(app);
  select_panel_row(app, 2);
  expect(sent.size() == 3, "nothing is sent after positioning ends");
}

// An arrow key moves the bar by one pixel of the window the preview stands for.
void ended_positioning_keeps_the_window_shape() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  const auto step_is = [&](const int width) {
    auto &preview = *Access::preview(app);
    const auto before = fixture.panel().anchor_x;
    const int previous_key = Fl::e_keysym, previous_state = Fl::e_state;
    Fl::focus(&preview);
    Fl::e_keysym = FL_Right;
    Fl::e_state = 0;
    (void)preview.handle(FL_KEYDOWN);
    Fl::e_keysym = previous_key;
    Fl::e_state = previous_state;
    return std::abs(fixture.panel().anchor_x - before - 1.0 / width) < 1e-9;
  };
  expect(!app.preview_target() && step_is(1920), "the preview starts with the reference size");
  fixture.start();
  fixture.started();
  expect(app.preview_target() && *app.preview_target() == fixture.task && step_is(fixture.task.width),
         "positioning gives the preview the window's shape");
  Access::end_placement(app);
  expect(!app.placement_active() && app.preview_target() && step_is(fixture.task.width),
         "the preview keeps that shape after positioning ends");
}

// What LayerD and the user do while calibration waits for the capture notice.
struct CalibrationStep {
  Fixture &fixture;
  const PanelPair &pair;
  editor::TaskCandidate target;
  core::GameProfile before;
  std::uint64_t generation{};
  int attempts{};
  bool ran{}, held{}, refused{};

  static void run(void *data) {
    auto &step = *static_cast<CalibrationStep *>(data);
    auto *modal = Fl::modal();
    auto *cancel = modal ? find_labeled_button(*modal, "Cancel") : nullptr;
    if (!cancel) {
      if (++step.attempts < 100) Fl::add_timeout(.02, run, data);
      return;
    }
    step.ran = true;
    auto &app = step.fixture.app();
    const auto drag = [&](const std::string &panel, const double x, const double y, const bool final) {
      step.fixture.edit.deliver(app, {.kind = Event::Kind::anchor, .panel_id = panel,
                                      .x = x, .y = y, .final = final, .text = {}});
    };
    drag(step.pair.b_id, .1, .1, false);
    drag(step.pair.b_id, .15, .2, true);
    drag(step.pair.a_id, .6, .65, true);
    drag(step.pair.b_id, .25, .35, true);
    step.held = app.session.document().profile() == step.before &&
                app.session.edit_generation() == step.generation &&
                app.selected_panel() == step.pair.a_id;
    Access::visual(app)->calibrate_task(step.target);
    step.refused = Fl::modal() == modal && std::string_view(Access::status(app)->value()) ==
                                               "LayerC Calibration is already open.";
    cancel->do_callback();
  }
};

// A finished Direct drag would change the document and refuse the result.
void calibration_holds_direct_drag_anchors() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  app.show();
  Fl::check();
  const auto pair = make_two_panel_fixture(fixture);
  if (!expect(!pair.b_id.empty(), "fixture has two independent panels")) return;
  select_panel_row(app, 1);
  fixture.start();
  fixture.started();
  Fl_Window game(240, 100, "Calibration target");
  game.end();
  game.show();
  auto target = fixture.task;
  target.window = reinterpret_cast<std::uintptr_t>(fl_xid(&game));
  CalibrationStep step{.fixture = fixture, .pair = pair, .target = target,
                       .before = app.session.document().profile(),
                       .generation = app.session.edit_generation()};
  Fl::add_timeout(.02, CalibrationStep::run, &step);
  Fl::add_timeout(5.0, end_stuck_loop, nullptr);
  Access::visual(app)->calibrate_task(target);
  Fl::remove_timeout(end_stuck_loop, nullptr);
  Fl::remove_timeout(CalibrationStep::run, &step);
  expect(step.ran && step.held, "Direct drag changes nothing while calibration is open");
  expect(step.refused, "a second calibration is refused while one is open");
  auto expected = step.before;
  anchor_panel(expected, pair.a_id, .6, .65);
  anchor_panel(expected, pair.b_id, .25, .35);
  expect(app.session.document().profile() == expected,
         "afterwards each bar is where its last finished drag left it");
  app.command(editor::EditorCommand::undo);
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile() == step.before, "each held drag is one undo step");
}

// Runs once while calibration waits for the capture notice, then declines it.
struct WhileCalibrating {
  std::function<void()> act;
  int attempts{};
  bool ran{};

  static void run(void *data) {
    auto &step = *static_cast<WhileCalibrating *>(data);
    auto *modal = Fl::modal();
    auto *cancel = modal ? find_labeled_button(*modal, "Cancel") : nullptr;
    if (!cancel) {
      if (++step.attempts < 100) Fl::add_timeout(.02, run, data);
      return;
    }
    step.ran = true;
    step.act();
    cancel->do_callback();
  }
};

void held_drags_stay_with_their_profile() {
  for (const bool leaves : {true, false}) {
    Fixture fixture;
    if (!fixture.build()) return;
    auto &app = fixture.app();
    app.show();
    Fl::check();
    fixture.start();
    fixture.started();
    Fl_Window game(240, 100, "Calibration target");
    game.end();
    game.show();
    auto target = fixture.task;
    target.window = reinterpret_cast<std::uintptr_t>(fl_xid(&game));
    const auto before = fixture.panel();
    const auto anchor_is = [&](const double x, const double y) {
      return fixture.panel().anchor_x == x && fixture.panel().anchor_y == y;
    };
    bool held = false, done = false;
    WhileCalibrating step{.act = [&] {
      fixture.edit.deliver(app, {.kind = Event::Kind::anchor, .panel_id = before.id,
                                 .x = .6, .y = .65, .final = true, .text = {}});
      held = anchor_is(before.anchor_x, before.anchor_y);
      if (leaves)
        done = app.may_leave() && anchor_is(.6, .65) && !app.session.has_unsaved_changes();
      else
        done = !app.session.open_path(fixture.first().parent_path() / "next.json");
    }};
    Fl::add_timeout(.02, WhileCalibrating::run, &step);
    Fl::add_timeout(5.0, end_stuck_loop, nullptr);
    Access::visual(app)->calibrate_task(target);
    Fl::remove_timeout(end_stuck_loop, nullptr);
    Fl::remove_timeout(WhileCalibrating::run, &step);
    if (!expect(step.ran && held, "the finished drag waits for calibration")) return;
    if (leaves)
      expect(done && app.session.document().path() == fixture.first() && anchor_is(.6, .65),
             "leaving the profile applies and saves the drag first");
    else
      expect(done && app.session.document().path() != fixture.first() &&
                 fixture.panel().id == before.id && anchor_is(before.anchor_x, before.anchor_y),
             "a drag of one profile never moves the same bar of another");
  }
}

void closing_main_window_closes_tool_windows_and_edit() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  app.show();
  fixture.start();
  fixture.started();
  app.command(editor::EditorCommand::diagnostics);
  app.command(editor::EditorCommand::tasks);
  auto *diagnostics = Access::diagnostics(app);
  auto *tasks = Access::tasks_window(app);
  if (!expect(diagnostics && diagnostics->shown() && tasks && tasks->shown(),
              "both tool windows are open")) return;
  app.main_window()->do_callback();
  expect(!diagnostics->shown() && !tasks->shown() && !app.shown() &&
             !Fl::first_window() && fixture.edit.end == std::vector<bool>{true},
         "closing the main window closes both tools and notifies LayerD once");
}

void preview_corner_frame_and_strip() {
  // 16:9 target in a 320x240 corner inset by 10: scale fits width, centred.
  const auto plain = editor::preview_corner(0, 0, 320, 240, 1920, 1080, 10, 0);
  expect(plain.frame.width == 300 && plain.frame.height == 168 && plain.frame.x == 10 &&
             plain.frame.y == 36 && plain.strip_height == 0,
         "the corner frames a 16:9 target centred at its own shape");
  // The Actual size strip reserves its height under the frame when it fits.
  const auto stripped = editor::preview_corner(0, 0, 320, 240, 1920, 1080, 10, 40);
  expect(stripped.strip_height == 40 && stripped.strip_top == 190 &&
             stripped.frame.height == 168 && stripped.frame.y == 16,
         "the Actual size strip reserves its height under the frame");
  expect(editor::preview_corner(0, 0, 320, 240, 1920, 1080, 10, 120).strip_height == 120 &&
             editor::preview_corner(0, 0, 320, 240, 1920, 1080, 10, 121).strip_height == 0,
         "the strip is reserved only when twice its height fits the corner");
  // A 4:3 target fills the height and centres horizontally.
  const auto square = editor::preview_corner(0, 0, 320, 240, 800, 600, 10, 0);
  expect(square.frame.width == 293 && square.frame.height >= 219 && square.frame.height <= 220 &&
             square.frame.x == 13 && square.frame.y == 10,
         "a 4:3 target fills the height and centres across the corner");
}

void switching_or_closing_profile_ends_edit() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  fixture.start();
  fixture.started();
  auto *const profiles = Access::profiles(app);
  profiles->value(2);
  app.selection_changed(profiles);
  expect(!app.placement_active() && app.session.document().profile().id == "position-next" &&
             fixture.edit.end == std::vector<bool>{true}, "switching profiles notifies LayerD");
  fixture.start();
  fixture.started();
  app.session.close_document();
  app.refresh();
  expect(!app.placement_active() && fixture.edit.end == std::vector<bool>{true, true},
         "closing the profile notifies LayerD");
}
} // namespace

LAYERC_TEST_MAIN(
    LAYERC_TEST_CASE(begin_toggle_and_preview_drag),
    LAYERC_TEST_CASE(lost_release_ends_a_preview_drag),
    LAYERC_TEST_CASE(incoming_anchor_and_accepted_edit),
    LAYERC_TEST_CASE(remote_anchor_keeps_pending_buffers_on_their_panel),
    LAYERC_TEST_CASE(profile_id_edit_ends_live_session),
    LAYERC_TEST_CASE(end_reasons_and_expiry),
    LAYERC_TEST_CASE(ended_during_direct_drag_confirmation),
    LAYERC_TEST_CASE(direct_drag_terminal_paths),
    LAYERC_TEST_CASE(escape_and_edit_end_reach_both_modes),
    LAYERC_TEST_CASE(closing_main_window_closes_tool_windows_and_edit),
    LAYERC_TEST_CASE(switching_or_closing_profile_ends_edit),
    LAYERC_TEST_CASE(remove_prompts_keep_pinned_target_during_remote_drag),
    LAYERC_TEST_CASE(targeted_popups_reject_stale_remote_drag),
    LAYERC_TEST_CASE(panel_selection_reaches_layerd),
    LAYERC_TEST_CASE(ended_positioning_keeps_the_window_shape),
    LAYERC_TEST_CASE(calibration_holds_direct_drag_anchors),
    LAYERC_TEST_CASE(held_drags_stay_with_their_profile),
    LAYERC_TEST_CASE(preview_corner_frame_and_strip))
