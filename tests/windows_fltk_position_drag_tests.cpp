// How the edit's end and a new document drop state that belonged to it, and how
// a drag in the preview enters history.
#include "windows_fltk_position_fixture.hpp"

#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/platform.H>

namespace {
using namespace layerc::test::position;
using layerc::test::expect;

Fl_Window *find_tasks_chooser() {
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
    if (window->label() && std::string_view(window->label()) == "Detected tasks — LayerE")
      return window;
  return nullptr;
}
} // namespace

// LayerD never answered: the edit expires while Pick window holds the pointer.
void expired_edit_cancels_an_armed_pick() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  app.show();
  fixture.start();
  fixture.edit.deliver(app, {.kind = Event::Kind::awaiting, .panel_id = {}, .text = {}});
  app.command(editor::EditorCommand::tasks);
  auto *const tasks = Access::tasks_window(app);
  auto *const chooser = find_tasks_chooser();
  auto *const pick = chooser ? find_pick_button(*chooser) : nullptr;
  if (!expect(tasks && pick, "the editor opens a chooser with Pick window")) return;
  const auto prior = Fl::event_dispatch();
  const HWND main = fl_xid(app.main_window());
  pick->do_callback();
  if (!expect(app.placement_active() && Fl::grab() == app.main_window() && GetCapture() == main,
              "Pick window holds the editor's capture while the edit awaits LayerD"))
    return;
  fixture.edit.deliver(app, {.kind = Event::Kind::expired, .panel_id = {}, .text = {}});
  expect(!Fl::grab() && GetCapture() != main && Fl::event_dispatch() == prior && tasks->shown() &&
             !app.placement_active(),
         "the edit expiring cancels Pick window and gives back capture");
  expect(fixture.edit.end == std::vector<bool>{false} &&
             Access::status_kind(app) == editor::StatusKind::failure &&
             std::string_view(Access::status(app)->value())
                 .starts_with("Live editing is unavailable: LayerD did not expose"),
         "the expiry stays the reported status and ends the edit once");
  tasks->hide();
}

// Every fixture profile names its panel "main", so a leftover remote anchor
// would move the next document's bar too.
void ended_edit_or_new_document_drops_a_remote_anchor() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  const auto original = app.session.document().profile();
  const auto shows = [&](const double x, const double y) {
    const auto shown = Access::preview_panel(app, fixture.panel()).panel;
    return shown.anchor_x == x && shown.anchor_y == y;
  };
  const auto drag_in_game = [&] {
    fixture.start();
    fixture.started();
    fixture.edit.deliver(app, {.kind = Event::Kind::anchor,
                               .panel_id = fixture.panel().id,
                               .x = .9,
                               .y = .1,
                               .text = {}});
    return expect(app.placement_active() && shows(.9, .1) && !app.session.can_undo(),
                  "an unreleased in-game drag shows in the preview only");
  };
  const auto stored_anchor = [&] {
    const auto &panel = fixture.panel();
    return shows(panel.anchor_x, panel.anchor_y) && panel.anchor_x == .5 && panel.anchor_y == .75;
  };

  if (!drag_in_game()) return;
  fixture.edit.deliver(app, {.kind = Event::Kind::ended,
                             .reason = Event::EndReason::daemon_ended,
                             .panel_id = {},
                             .text = {}});
  expect(!app.placement_active() && stored_anchor() &&
             app.session.document().profile() == original && !app.session.can_undo(),
         "LayerD ending the edit drops the unreleased anchor instead of committing it");

  if (!drag_in_game()) return;
  Access::position_button(app)->do_callback();
  expect(!app.placement_active() && stored_anchor() &&
             app.session.document().profile() == original && !app.session.can_undo(),
         "End positioning drops the unreleased anchor instead of committing it");

  if (!drag_in_game()) return;
  auto *const profiles = Access::profiles(app);
  profiles->value(2);
  app.selection_changed(profiles);
  expect(app.session.document().profile().id == "position-next" &&
             fixture.panel().id == original.panels.front().id && stored_anchor() &&
             !app.session.can_undo(),
         "another profile does not inherit the anchor of a panel with the same ID");

  if (!drag_in_game()) return;
  app.command(editor::EditorCommand::new_profile);
  expect(app.session.is_draft() && !app.placement_active() &&
             fixture.panel().id == original.panels.front().id && stored_anchor() &&
             !app.session.can_undo(),
         "a new profile does not inherit the anchor of a panel with the same ID");
}

void local_drag_is_one_undo_step() {
  Fixture fixture;
  if (!fixture.build()) return;
  auto &app = fixture.app();
  fixture.start();
  fixture.started();
  const auto path = drag_path(fixture);
  if (!path) return;
  auto &preview = *Access::preview(app);
  const auto before = app.session.document().profile();
  const auto generation = app.session.edit_generation();
  if (!expect(preview_event(preview, FL_PUSH, path->from_x, path->from_y) &&
                  preview_event(preview, FL_DRAG, path->x + 9, path->y + 9) &&
                  preview_event(preview, FL_DRAG, path->x + 18, path->y + 4) &&
                  preview_event(preview, FL_DRAG, path->x, path->y) &&
                  app.session.edit_generation() == generation + 3,
              "each move of the drag edits the panel"))
    return;
  expect(preview_event(preview, FL_RELEASE, path->x, path->y, false) == 1 &&
             fixture.panel().anchor_x == path->moved.x && fixture.panel().anchor_y == path->moved.y,
         "the release keeps the last position");
  const auto after = app.session.document().profile();
  const auto sent = fixture.edit.anchors;
  expect(sent.size() == 4 && !sent[0].final && !sent[1].final && !sent[2].final &&
             sent[3] == AnchorSend{fixture.panel().id, path->moved.x, path->moved.y, true},
         "LayerD gets each move and one final anchor");

  (void)preview_event(preview, FL_DRAG, path->x + 40, path->y + 20);
  (void)preview_event(preview, FL_MOVE, path->x + 50, path->y + 25, false);
  (void)preview_event(preview, FL_RELEASE, path->x + 50, path->y + 25, false);
  expect(app.session.document().profile() == after &&
             app.session.edit_generation() == generation + 3 && fixture.edit.anchors == sent,
         "movement and a repeated release after the drag change and send nothing");

  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile() == before && !app.session.can_undo(),
         "one undo restores the profile from before the whole drag");
  app.command(editor::EditorCommand::redo);
  expect(app.session.document().profile() == after && !app.session.can_redo(),
         "one redo restores the released position");
}
