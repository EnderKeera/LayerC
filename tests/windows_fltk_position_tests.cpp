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
#include <memory>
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

int preview_event(editor::PanelPreview &preview, const int event, const int x, const int y) {
  const int previous_x = Fl::e_x, previous_y = Fl::e_y, previous_key = Fl::e_keysym;
  Fl::e_x = x;
  Fl::e_y = y;
  Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
  const int handled = preview.handle(event);
  Fl::e_x = previous_x;
  Fl::e_y = previous_y;
  Fl::e_keysym = previous_key;
  return handled;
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

  auto &preview = *Access::preview(app);
  const auto view = Access::preview_panel(app, fixture.panel());
  const auto geometry = core::panel_geometry(view.panel, view.presentation.items.size());
  const int actual_h = view.presentation.visible && !view.presentation.items.empty()
      ? geometry.size.height + editor::kit::metric(editor::kit::Metric::profile_row) +
            editor::kit::metric(editor::kit::Metric::gap_dialog)
      : 0;
  const auto frame = editor::preview_corner(preview.x(), preview.y(), preview.w(), preview.h(),
      fixture.task.width, fixture.task.height, editor::kit::metric(editor::kit::Metric::margin),
      actual_h).frame;
  const auto origin = editor::placed_origin(frame, view.panel.anchor_x, view.panel.anchor_y,
      static_cast<int>(geometry.size.width * frame.scale),
      static_cast<int>(geometry.size.height * frame.scale));
  const int x = frame.x + frame.width / 3, y = frame.y + frame.height / 2;
  const auto moved = editor::anchor_at(frame, x, y);
  const auto panel_id = fixture.panel().id;
  if (!expect(preview_event(preview, FL_PUSH, origin.x + 1, origin.y + 1) &&
                  preview_event(preview, FL_DRAG, x, y) && preview_event(preview, FL_RELEASE, x, y),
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
             std::string_view(Access::position_button(app)->label()) == "Position on window...",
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
    if (std::string_view(window->label() ? window->label() : "") == "Detected Tasks — LayerE")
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

  app.command(editor::EditorCommand::tasks);
  auto *const tasks = Access::tasks_window(app);
  Fl_Window *chooser{};
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
    if (std::string_view(window->label() ? window->label() : "") == "Detected Tasks — LayerE")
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
    LAYERC_TEST_CASE(incoming_anchor_and_accepted_edit),
    LAYERC_TEST_CASE(remote_anchor_keeps_pending_buffers_on_their_panel),
    LAYERC_TEST_CASE(profile_id_edit_ends_live_session),
    LAYERC_TEST_CASE(end_reasons_and_expiry),
    LAYERC_TEST_CASE(ended_during_direct_drag_confirmation),
    LAYERC_TEST_CASE(direct_drag_terminal_paths),
    LAYERC_TEST_CASE(escape_and_edit_end_reach_both_modes),
    LAYERC_TEST_CASE(closing_main_window_closes_tool_windows_and_edit),
    LAYERC_TEST_CASE(switching_or_closing_profile_ends_edit),
    LAYERC_TEST_CASE(preview_corner_frame_and_strip))
