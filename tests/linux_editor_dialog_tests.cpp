#include "linux_editor_dialog_fixture.hpp"
#include "cue_window.hpp"
#include <FL/fl_draw.H>
#include "empty_state_list.hpp"
#include "kit/list_browser.hpp"
#include "kit/metrics.hpp"
#include "main_layout.hpp"
#include "kit/text_scale.hpp"
#include "platform/editor_options.hpp"

namespace {
using namespace std::chrono_literals;
using Timer = editor::SteadyTimeout;

class FakeTimerQueue final {
public:
  struct Call {
    double delay{};
    Fl_Timeout_Handler handler{};
    void *data{};

    void invoke() const {
      if (expect(handler != nullptr, "the fake scheduler has a callback to deliver")) handler(data);
    }
  };

  FakeTimerQueue() { active_ = this; }
  ~FakeTimerQueue() { active_ = nullptr; }

  static Timer::Clock::time_point now() { return active_->now_; }
  static Timer::Scheduler scheduler() { return {add, remove}; }
  void advance(Timer::Clock::duration elapsed) { now_ += elapsed; }
  [[nodiscard]] bool pending() const { return call_.handler != nullptr; }
  [[nodiscard]] bool waiting_for(std::chrono::milliseconds delay) const {
    return pending() && std::abs(call_.delay - std::chrono::duration<double>(delay).count()) < 1e-8;
  }
  [[nodiscard]] Call take() { return std::exchange(call_, {}); }
  [[nodiscard]] Call queued() const { return call_; }

private:
  static inline FakeTimerQueue *active_{};
  Timer::Clock::time_point now_{};
  Call call_{};

  static bool add(double delay, Fl_Timeout_Handler handler, void *data) {
    expect(!active_->pending(), "a one-shot must dequeue or cancel before arming again");
    active_->call_ = {delay, handler, data};
    return true;
  }
  static void remove(Fl_Timeout_Handler handler, void *data) {
    expect(active_->call_.handler == handler && active_->call_.data == data,
           "cancel must remove the matching pending callback");
    active_->call_ = {};
  }
};

} // namespace

void linux_editor_steady_timeout() {
  FakeTimerQueue queue;
  int fired{};
  {
    Timer timer([&] { ++fired; }, FakeTimerQueue::now, FakeTimerQueue::scheduler());
    timer.start(400ms);
    expect(timer.pending() && queue.waiting_for(400ms), "start arms the requested delay");
    queue.advance(150ms);
    queue.take().invoke();
    expect(fired == 0 && timer.pending() && queue.waiting_for(250ms),
           "an early wake re-arms just the steady remainder");
    queue.advance(-200ms);
    queue.take().invoke();
    expect(fired == 0 && timer.pending() && queue.waiting_for(450ms),
           "a backward clock reading cannot fire the callback before the deadline");
    queue.advance(450ms);
    const auto due = queue.take();
    due.invoke();
    due.invoke();
    expect(fired == 1 && !timer.pending() && !queue.pending(),
           "the due callback fires exactly once");

    timer.start(10ms);
    const auto cancelled = queue.queued();
    timer.cancel();
    cancelled.invoke();
    expect(fired == 1 && !timer.pending() && !queue.pending(), "cancel leaves no pending callback");

    timer.start(10ms);
    timer.start(30ms);
    expect(timer.pending() && queue.waiting_for(30ms), "restart replaces the pending callback");
    queue.advance(10ms);
    queue.take().invoke();
    expect(fired == 1 && queue.waiting_for(20ms), "the replaced deadline is no longer due");
    queue.advance(20ms);
    queue.take().invoke();
    expect(fired == 2 && !timer.pending() && !queue.pending(), "only the replacement fires");
    timer.start(10ms);
  }
  expect(fired == 2 && !queue.pending(), "destruction cancels a pending callback");
}

void steady_wake_delivers_on_monotonic_deadline() {
  struct State {
    int calls{};
    Timer::Clock::time_point fired_at{};
  } state;
  const Fl_Timeout_Handler handler = [](void *data) {
    auto &s = *static_cast<State *>(data);
    if (++s.calls == 1) s.fired_at = Timer::Clock::now();
  };
  const auto wait_until = [](auto deadline, auto done) {
    while (!done() && Timer::Clock::now() < deadline) Fl::wait(0.05);
  };
  const auto started = Timer::Clock::now();
  expect(editor::steady_wake_add(0.08, handler, &state), "a positive delay is accepted");
  expect(editor::steady_wake_armed(handler, &state), "positive delay armed an OS wake");
  expect(!Fl::has_timeout(handler, &state), "no wall-clock FLTK timeout while waiting");
  wait_until(started + 3s, [&] { return state.calls != 0; });
  expect(state.calls == 1 && state.fired_at - started >= 64ms && state.fired_at - started <= 1080ms,
         "the 80 ms wake fired once within one tick early and one second late");
  expect(!editor::steady_wake_armed(handler, &state) && !Fl::has_timeout(handler, &state),
         "delivery leaves neither an OS wake nor a posted deferral");

  expect(editor::steady_wake_add(0.08, handler, &state), "a second positive delay is accepted");
  editor::steady_wake_remove(handler, &state);
  wait_until(Timer::Clock::now() + 250ms, [] { return false; });
  expect(state.calls == 1 && !editor::steady_wake_armed(handler, &state) &&
             !Fl::has_timeout(handler, &state),
         "remove cancels a waiting OS wake");

  expect(editor::steady_wake_add(0.15, handler, &state) &&
             editor::steady_wake_add(0.05, handler, &state),
         "a replacing positive delay is accepted");
  expect(editor::steady_wake_armed(handler, &state) && !Fl::has_timeout(handler, &state),
         "replacement waits outside the wall-clock queue");
  wait_until(Timer::Clock::now() + 250ms, [] { return false; });
  expect(state.calls == 2 && !editor::steady_wake_armed(handler, &state) &&
             !Fl::has_timeout(handler, &state),
         "only the replacement wakes the handler");

  expect(editor::steady_wake_add(0.0, handler, &state), "a zero delay is accepted");
  expect(!editor::steady_wake_armed(handler, &state) && Fl::has_timeout(handler, &state) &&
             state.calls == 2,
         "zero delay posts to FLTK without an OS wait");
  Fl::wait(0.05);
  expect(state.calls == 3 && !Fl::has_timeout(handler, &state),
         "zero delay runs on the next FLTK wait");
  expect(editor::steady_wake_add(0.0, handler, &state), "a zero delay is accepted again");
  editor::steady_wake_remove(handler, &state);
  Fl::wait(0.05);
  expect(state.calls == 3 && !Fl::has_timeout(handler, &state), "remove cancels a posted deferral");
}

void steady_timeout_default_uses_monotonic_wake() {
  int fired{};
  Timer::Clock::time_point fired_at{};
  std::optional<Timer> timer(std::in_place, [&] {
    ++fired;
    fired_at = Timer::Clock::now();
  });
  const auto handler = editor::EditorAppTestAccess::steady_timeout_handler();
  void *const data = &*timer;
  const auto idle = [&] {
    return !editor::steady_wake_armed(handler, data) && !Fl::has_timeout(handler, data);
  };
  const auto start = Timer::Clock::now();
  timer->start(60ms);
  expect(timer->pending() && editor::steady_wake_armed(handler, data) &&
             !Fl::has_timeout(handler, data),
         "the default scheduler arms a monotonic OS wake");
  while (fired == 0 && Timer::Clock::now() < start + 3s) Fl::wait(0.05);
  expect(fired == 1 && fired_at >= start + 60ms && !timer->pending() && idle(),
         "the default timeout fires only once at or after the steady deadline");

  timer->start(5s);
  expect(editor::steady_wake_armed(handler, data), "default timeout armed before cancel");
  timer->cancel();
  expect(!timer->pending() && idle(), "cancel leaves no wake or FLTK deferral");

  timer->start(5s);
  expect(editor::steady_wake_armed(handler, data), "default timeout armed before destruction");
  timer.reset();
  expect(idle(), "destruction leaves no wake or FLTK deferral");
}

void linux_editor_autosave_steady_deadline() {
  Fixture fixture;
  fixture.store();
  FakeTimerQueue queue;
  using Access = editor::EditorAppTestAccess;
  auto app = Access::with_timer_scheduler(FakeTimerQueue::now, FakeTimerQueue::scheduler());
  app.build();
  app.main_window()->show();
  Fl::check();
  const auto original = layerc::test::read_file(fixture.path);
  if (!expect(original && app.session.has_document(), "open the private autosave fixture")) return;
  const auto edit_name = [&](const char *name) {
    auto *field = Access::name(app);
    field->value(name);
    app.field_changed(field);
  };
  edit_name("Monotonic autosave edit");
  expect(Access::autosave_pending(app) && queue.waiting_for(400ms), "text edits arm the debounce");
  queue.advance(100ms);
  queue.take().invoke();
  expect(queue.waiting_for(300ms) && layerc::test::read_file(fixture.path) == original &&
             app.session.has_unsaved_changes(),
         "an early toolkit wake does not save");
  queue.advance(300ms);
  const auto due = queue.take();
  due.invoke();
  const auto saved = layerc::test::read_file(fixture.path);
  expect(saved && saved->find("Monotonic autosave edit") != std::string::npos &&
             !app.session.has_unsaved_changes() && !Access::autosave_pending(app) &&
             !queue.pending(),
         "at 400 ms the debounced edit saves and leaves no second callback");
  due.invoke();
  expect(layerc::test::read_file(fixture.path) == saved && !queue.pending(),
         "duplicate delivery does not change the committed profile or re-arm");

  edit_name("Modal autosave edit");
  Fl_Window modal(160, 80, "Autosave fixture dialog");
  modal.end();
  modal.set_modal();
  modal.show();
  expect(Fl::modal() == &modal, "the autosave fixture has a shown modal window");
  queue.advance(400ms);
  queue.take().invoke();
  expect(Access::autosave_pending(app) && queue.waiting_for(100ms) &&
             layerc::test::read_file(fixture.path) == saved && app.session.has_unsaved_changes(),
         "a due autosave defers while the modal is shown");
  modal.hide();

  app.main_window()->hide();
  queue.advance(100ms);
  queue.take().invoke();
  expect(!Access::autosave_pending(app) && !queue.pending() &&
             layerc::test::read_file(fixture.path) == saved,
         "a hidden main window cancels without saving");

  app.main_window()->show();
  edit_name("Explicit close autosave edit");
  const auto before_close = queue.queued();
  app.main_window()->do_callback();
  const auto closed = layerc::test::read_file(fixture.path);
  expect(!app.shown() && !Access::autosave_pending(app) && !queue.pending() && closed &&
             closed->find("Explicit close autosave edit") != std::string::npos,
         "normal close still flushes explicitly and cancels the pending timer");
  queue.advance(400ms);
  before_close.invoke();
  expect(layerc::test::read_file(fixture.path) == closed && !queue.pending(),
         "no scheduled autosave runs after close");
}

void linux_editor_playback_steady_deadline() {
  Fixture fixture;
  fixture.store();
  FakeTimerQueue queue;
  using Access = editor::EditorAppTestAccess;
  auto app = Access::with_timer_scheduler(FakeTimerQueue::now, FakeTimerQueue::scheduler());
  app.build();
  app.main_window()->show();
  Fl::check();
  app.command(editor::EditorCommand::automation);
  auto &page = *Access::automation(app)->group();
  auto *view = find_control<Fl_Choice>(page, "Automation view");
  if (!expect(view != nullptr, "the playback fixture can select the simulator")) return;
  view->value(1);
  view->do_callback();
  auto *state = find_control<Fl_Multiline_Output>(page, "Simulator state");
  auto *play = find_button(page, "Pla&y");
  if (!expect(play && state && std::string_view(state->value()).starts_with("Events: 0/1"),
              "the playback fixture starts with an unplayed root"))
    return;

  const auto interval = editor::simulator_interval(1);
  play->do_callback();
  expect(queue.waiting_for(interval), "Play arms its simulator interval");
  queue.advance(interval / 2);
  queue.take().invoke();
  expect(std::string_view(state->value()).starts_with("Events: 0/1") &&
             queue.waiting_for(interval - interval / 2),
         "an early wake does not advance playback");
  queue.advance(interval - interval / 2);
  queue.take().invoke();
  expect(std::string_view(state->value()).starts_with("Events: 1/1") &&
             std::string_view(play->label()) == "Pla&y" && !queue.pending(),
         "the due wake advances exactly one root and playback goes idle");
  app.main_window()->hide();
}

namespace {
struct CueDialogDrive {
  bool cancel{};
  bool ran{};
  static void drive(void *data) {
    auto &self = *static_cast<CueDialogDrive *>(data);
    auto *dialog = Fl::modal();
    if (!expect(dialog != nullptr, "sound editor opens modally")) return;
    self.ran = true;
    Fl_Choice *row{};
    Fl_Input *offset{};
    const auto find = [&](auto &visit, Fl_Group &group) -> void {
      for (int i = 0; i < group.children(); ++i) {
        auto *widget = group.child(i);
        const auto *label = editor::accessibility::accessible_label(*widget);
        if (label && label->label()) {
          const std::string_view text(label->label());
          if (text == "&Cue") row = dynamic_cast<Fl_Choice *>(widget);
          if (text == "O&ffset (ms)") offset = dynamic_cast<Fl_Input *>(widget);
        }
        if (auto *nested = widget->as_group()) visit(visit, *nested);
      }
    };
    find(find, *dialog);
    auto *action = find_button(*dialog, self.cancel ? "Cancel" : "OK");
    if (!expect(row && offset && action, "cue fields have accessible labels and dialog actions")) {
      dialog->hide();
      return;
    }
    if (!self.cancel) {
      expect(!offset->active(), "no cues starts silent with disabled fields");
      row->value(3);
      row->do_callback();
      expect(offset->active() && std::string_view(offset->value()) == "-3000",
             "warning and chime starts with an editable early cue");
      offset->value("-1250");
      row->value(1);
      row->do_callback();
      expect(std::string_view(offset->value()) == "0", "second cue starts at ready");
    } else {
      offset->value("-2000");
    }
    action->do_callback();
    if (dialog->shown()) dialog->hide();
  }
};

void cue_dialog_transactions(editor::EditorSession &session) {
  editor::EditorApp app;
  app.build();
  const auto original = session.document().profile();
  const auto run = [&](bool cancel) {
    CueDialogDrive drive{cancel};
    Fl::add_timeout(0.01, CueDialogDrive::drive, &drive);
    const bool saved = editor::edit_sound_cues(app, session, *app.main_window(), 0);
    Fl::remove_timeout(CueDialogDrive::drive, &drive);
    expect(drive.ran && saved != cancel, "cue editor respects OK and Cancel");
  };
  run(false);
  const auto edited = session.document().profile();
  const auto &cues = edited.cooldowns.front().cues;
  expect(cues.size() == 2 && cues[0].offset == -1250ms && cues[1].offset == 0ms &&
             cues[0].shape.sound != cues[1].shape.sound,
         "switching rows stages both sounds in one draft");
  run(true);
  expect(session.document().profile() == edited, "Cancel leaves the cue timeline intact");
  expect(session.undo() && session.document().profile() == original,
         "one undo removes the entire cue edit");
}
} // namespace

void linux_editor_cooldown_group_dialog_transactions() {
  Fixture fixture;
  fixture.store();
  editor::EditorSession session(fixture.path.parent_path());
  if (!expect(!session.open(0), "open the private group fixture")) return;
  cue_dialog_transactions(session);
  if (!expect(!session.open(0), "reset history after the cue dialog")) return;
  const auto original = session.document().profile();
  const std::function<editor::EditorStatusMark *(Fl_Group &)> find_group_mark =
      [&find_group_mark](Fl_Group &group) -> editor::EditorStatusMark * {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(child)) return mark;
      if (auto *nested = dynamic_cast<Fl_Group *>(child))
        if (auto *mark = find_group_mark(*nested)) return mark;
    }
    return nullptr;
  };
  {
    editor::CooldownGroupsDialog dialog(session);
    dialog.show();
    Fl::check();
    auto *save_button = find_button(dialog, "&Save groups");
    auto *cancel_button = find_button(dialog, "&Cancel");
    expect(save_button && cancel_button && save_button->x() < cancel_button->x() &&
               save_button->y() == cancel_button->y(),
           "the groups footer orders Save groups before Cancel on one row");
    auto *add_group = find_button(dialog, "&Add group");
    auto *remove_group = find_button(dialog, "&Remove group");
    expect(!remove_group->active() &&
               editor::accessibility::accessible_description(*remove_group) == "Add a group first.",
           "without a group, Remove group is off and says why");
    const auto *empty_list =
        dynamic_cast<editor::EmptyStateList<editor::kit::ListBrowser> *>(dialog.groups);
    const auto list_says = [&] {
      return editor::accessibility::accessible_description(*dialog.groups);
    };
    expect(empty_list && empty_list->empty_state() &&
               std::string_view(empty_list->empty_state()->title) == "No groups" &&
               list_says() == "Press Add group to create one.",
           "an empty group list says so in its own place");
    add_group->do_callback();
    expect(!empty_list->empty_state() && list_says().empty(), "a group replaces the empty text");
    expect(remove_group->active() &&
               editor::accessibility::accessible_description(*remove_group).empty(),
           "a group turns Remove group on");
    remove_group->take_focus();
    remove_group->do_callback();
    expect(!remove_group->active() && Fl::focus() == add_group,
           "removing the last group turns Remove group off and moves the focus to Add group");
    expect(empty_list->empty_state() != nullptr,
           "removing the last group brings the empty text back");
    add_group->do_callback();
    dialog.mode->value(1);
    dialog.mode->do_callback();
    dialog.duration->value("nan");
    save_button->do_callback();
    expect(dialog.shown() && !dialog.applied && session.document().profile() == original,
           "invalid group timing leaves the dialog and document intact");
    auto *mark = find_group_mark(dialog);
    expect(mark && mark->visible_r() && mark->kind() == editor::StatusKind::failure &&
               Fl::focus() == dialog.duration,
           "the refusal shows the failure mark and focuses the offending seconds field");
    dialog.duration->value("2.5");
    dialog.charges->value("3");
    dialog.recovery->value(1);
    dialog.retrigger->value(1);
    dialog.name->value("Shared charges");
    save_button->do_callback();
    expect(dialog.applied, "valid complete group edit applies");
  }
  const auto grouped = session.document().profile();
  expect(grouped.cooldown_groups.size() == 1 &&
             grouped.cooldown_groups.front().duration == core::Milliseconds(2500) &&
             grouped.cooldown_groups.front().max_charges == 3 &&
             grouped.cooldown_groups.front().recovery == core::RecoveryMode::sequential &&
             grouped.cooldown_groups.front().retrigger == core::RetriggerPolicy::restart,
         "the group dialog edits shared timing, charges, recovery and retrigger");
  expect(session.undo() && session.document().profile() == original && session.redo() &&
             session.document().profile() == grouped,
         "the entire group dialog is one undoable session edit");
  {
    editor::CooldownGroupsDialog dialog(session);
    dialog.show();
    Fl::check();
    find_button(dialog, "&Add group")->do_callback();
    dialog.mode->value(1);
    dialog.mode->do_callback();
    find_button(dialog, "&Save groups")->do_callback();
    expect(dialog.shown() && !dialog.applied && session.document().profile() == grouped,
           "overlapping shared pools are refused without changing the document");
    auto *mark = find_group_mark(dialog);
    expect(mark && mark->visible_r(), "the overlapping-pool refusal shows its mark in place");
    find_button(dialog, "&Cancel")->do_callback();
  }
  expect(!session.edit([](auto &profile) {
    profile.cooldown_groups.front().extra_fields.emplace("future", core::json::Value(true));
  }),
         "add opaque group metadata to the fixture");
  {
    editor::CooldownGroupsDialog dialog(session);
    dialog.show();
    Fl::check();
    dialog.name->value("Renamed group");
    find_button(dialog, "&Save groups")->do_callback();
    expect(dialog.applied &&
               session.document().profile().cooldown_groups.front().extra_fields.contains("future"),
           "group field edits retain opaque metadata");
  }
  {
    editor::CooldownGroupsDialog dialog(session);
    dialog.show();
    Fl::check();
    find_button(dialog, "&Remove group")->do_callback();
    find_button(dialog, "&Save groups")->do_callback();
    expect(dialog.applied && session.document().profile().cooldown_groups.empty(),
           "removing a group is an explicit validated edit");
  }
  {
    const auto before = session.document().profile();
    editor::CooldownGroupsDialog dialog(session);
    dialog.show();
    Fl::check();
    find_button(dialog, "&Add group")->do_callback();
    dialog.mode->value(1);
    dialog.mode->do_callback();
    dialog.duration->value("nan");
    find_button(dialog, "&Save groups")->do_callback();
    auto *mark = find_group_mark(dialog);
    expect(dialog.shown() && mark && mark->visible_r() && Fl::focus() == dialog.duration,
           "the seconds refusal is showing with its field focused");
    dialog.mode->value(0);
    dialog.mode->do_callback();
    expect(dialog.shown() && !dialog.applied && mark && !mark->visible_r(),
           "a later successful edit clears the refusal");
    find_button(dialog, "&Cancel")->do_callback();
    expect(session.document().profile() == before,
           "the cleared refusal never changed the document");
  }
  {
    const auto before = session.document().profile();
    editor::CooldownGroupsDialog dialog(session);
    dialog.show();
    Fl::check();
    find_button(dialog, "&Add group")->do_callback();
    find_button(dialog, "&Add group")->do_callback();
    dialog.mode->value(1);
    dialog.mode->do_callback();
    dialog.groups->value(1);
    dialog.groups->do_callback();
    dialog.mode->value(1);
    dialog.mode->do_callback();
    find_button(dialog, "&Save groups")->do_callback();
    auto *mark = find_group_mark(dialog);
    expect(dialog.shown() && !dialog.applied && mark && mark->visible_r() &&
               session.document().profile() == before,
           "an overlap reported in the unselected group refuses in place without changing the "
           "document");
    expect(Fl::focus() != dialog.members.front(),
           "an error in another group does not focus this group's member field");
    find_button(dialog, "&Cancel")->do_callback();
  }
  {
    editor::CooldownGroupsDialog dialog(session);
    dialog.show();
    Fl::check();
    find_button(dialog, "&Add group")->do_callback();
    dialog.name->value("@b Raid");
    dialog.groups->value(1);
    dialog.groups->do_callback();
    const char *text = dialog.groups->text(1);
    expect(text && std::string(text).starts_with("@b Raid ("),
           "the groups browser shows a leading '@' in a group name literally");
    find_button(dialog, "&Cancel")->do_callback();
  }
}

void linux_editor_export_profile_checklist() {
  Fixture fixture;
  std::vector<platform::StoredProfile> entries(3);
  for (std::size_t i{}; i < entries.size(); ++i) {
    entries[i].profile.id = "profile-" + std::to_string(i);
    entries[i].profile.name = "Same visible name";
  }
  const std::function<editor::EditorStatusMark *(Fl_Group &)> find_mark =
      [&find_mark](Fl_Group &group) -> editor::EditorStatusMark * {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(child)) return mark;
      if (auto *nested = dynamic_cast<Fl_Group *>(child))
        if (auto *mark = find_mark(*nested)) return mark;
    }
    return nullptr;
  };
  const std::function<Fl_Widget *(Fl_Group &, const std::string &)> find_label =
      [&find_label](Fl_Group &group, const std::string &label) -> Fl_Widget * {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (child->label() && label == child->label()) return child;
      if (auto *nested = dynamic_cast<Fl_Group *>(child))
        if (auto *found = find_label(*nested, label)) return found;
    }
    return nullptr;
  };
  {
    editor::ExportSelectionDialog dialog(entries, 1);
    dialog.show();
    Fl::check();
    expect(dialog.profiles.size() == 3 && dialog.profiles[1]->value() &&
               !dialog.profiles[0]->value(),
           "the export checklist defaults to the selected saved profile");
    auto *export_button = find_button(dialog, "&Export");
    auto *cancel_button = find_button(dialog, "&Cancel");
    if (!expect(export_button && cancel_button && export_button->x() < cancel_button->x() &&
                    export_button->y() == cancel_button->y(),
                "the export footer orders Export before Cancel on one row"))
      return;
    auto *mark = find_mark(dialog);
    if (!expect(mark && !mark->visible_r(), "the status mark is hidden until an export refusal"))
      return;
    auto *select_none = find_button(dialog, "Select &none");
    if (!expect(select_none != nullptr, "the export checklist has Select none")) return;
    select_none->do_callback();
    export_button->do_callback();
    expect(dialog.shown() && !dialog.selection, "an empty export selection is refused");
    expect(mark->visible_r() && mark->kind() == editor::StatusKind::failure &&
               find_label(dialog, "Select at least one saved profile.") != nullptr,
           "the refusal shows the failure mark and its reason in place");
    dialog.profiles[0]->value(1);
    dialog.profiles[0]->do_callback();
    expect(dialog.shown() && !mark->visible_r(), "checking a profile clears the refusal");
    dialog.profiles[2]->value(1);
    export_button->do_callback();
    expect(dialog.selection == std::vector<std::size_t>({0, 2}),
           "the export checklist accepts an arbitrary noncontiguous subset");
  }
  {
    editor::ExportSelectionDialog dialog(entries, 1);
    dialog.show();
    Fl::check();
    auto *select_none = find_button(dialog, "Select &none");
    auto *export_button = find_button(dialog, "&Export");
    auto *select_all = find_button(dialog, "Select &all");
    if (!expect(select_none && export_button && select_all, "the export checklist has its buttons"))
      return;
    select_none->do_callback();
    export_button->do_callback();
    auto *mark = find_mark(dialog);
    if (!expect(dialog.shown() && mark && mark->visible_r(), "the empty export refusal is showing"))
      return;
    select_all->do_callback();
    expect(std::ranges::all_of(dialog.profiles, [](auto *item) { return item->value(); }) &&
               !mark->visible_r(),
           "Select all includes every profile and clears the refusal");
    find_button(dialog, "&Cancel")->do_callback();
    expect(!dialog.selection, "Cancel never returns an export intent");
  }
  {
    std::vector<platform::StoredProfile> literal(3);
    literal[0].profile.name = "Raid @ home & away";
    literal[0].profile.id = "raid-1";
    literal[1].profile.name = "Line\nbreak";
    literal[1].profile.id = "line-2";
    literal[2].profile.name = "Plain";
    literal[2].profile.id = "plain-3";
    editor::ExportSelectionDialog dialog(literal, 0);
    dialog.show();
    Fl::check();
    const auto at_name = editor::accessibility::accessible_name(*dialog.profiles[0]);
    expect(at_name && *at_name == "Raid @ home & away (raid-1)" && dialog.profiles[0]->label() &&
               std::string(dialog.profiles[0]->label()) == "Raid @@ home & away (raid-1)",
           "'@' and '&' in a profile name stay literal text, never symbol or mnemonic syntax");
    const auto control_name = editor::accessibility::accessible_name(*dialog.profiles[1]);
    expect(control_name && *control_name == "\"Line\\nbreak (line-2)\"",
           "control characters in a profile name are quoted, not drawn raw");
    find_button(dialog, "&Cancel")->do_callback();
  }
}

void linux_editor_system_theme_restores_tab_class_colors() {
  // FLTK picks its backend once per process; the first case must pin X11.
  Fixture fixture;
  Fl_Window window(400, 300);
  Fl_Tabs tabs(0, 0, 400, 300);
  Fl_Group first(0, 25, 400, 275, "First");
  Fl_Hold_Browser list(10, 60, 100, 100);
  first.end();
  Fl_Group second(0, 25, 400, 275, "Second");
  second.end();
  tabs.end();
  window.end();
  editor::EditorAppearance themed;
  themed.theme = editor::EditorTheme::teal;
  editor::apply_editor_appearance(themed, window);
  editor::EditorAppearance system;
  system.theme = editor::EditorTheme::system;
  editor::apply_editor_appearance(system, window);
  // Earlier cases may have shown the (Graphite) default; System restores
  // FLTK's startup palette, which these now hold.
  const auto background = Fl::get_color(FL_BACKGROUND_COLOR);
  const auto foreground = Fl::get_color(FL_FOREGROUND_COLOR);
  const auto selection = Fl::get_color(FL_SELECTION_COLOR);
  Fl_Widget *tab_widgets[]{&tabs, &first, &second};
  for (auto *widget : tab_widgets) {
    expect(Fl::get_color(widget->selection_color()) == background,
           "System restores the default tab background, not the list selection colour");
    expect(Fl::get_color(widget->labelcolor()) == foreground,
           "System restores readable foreground text on every tab");
  }
  expect(Fl::get_color(list.selection_color()) == selection,
         "System preserves the native list highlight colour");
}

void panel_contrast_line_follows_colors() {
  using Access = editor::EditorAppTestAccess;
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  app.build();
  Access::window(app).show();
  Fl::check();
  auto *panel = Access::panel_tab(app);
  if (!expect(panel, "the Panels page exists")) return;
  Access::show_page(app, panel);
  auto *line = Access::contrast_line(app);
  auto *panels = Access::panels(app);
  if (!expect(line && panels, "the Panels page owns a contrast line")) return;
  // fill_lists selects the first panel whenever none is chosen yet.
  expect(panels->value() == 1, "the Panels page opens on its first panel");
  Fl_Input *fields[]{Access::fill(app), Access::background(app), Access::border(app),
                     Access::text_color(app)};
  if (!expect(fields[0] && fields[1] && fields[2] && fields[3],
              "all four panel colour fields exist"))
    return;
  const auto type = [&](const char *fill, const char *background, const char *border,
                        const char *text) {
    const char *values[]{fill, background, border, text};
    for (std::size_t i = 0; i < 4; ++i) {
      fields[i]->value(values[i]);
      app.field_changed(fields[i]);
    }
  };
  const auto described = [&](const std::string &text) {
    return std::ranges::all_of(fields, [&](const Fl_Input *field) {
      return editor::accessibility::accessible_description(*field) == text;
    });
  };
  auto *show_text = Access::show_text(app);
  if (!expect(show_text != nullptr, "the Show bar text checkbox exists")) return;
  show_text->value(1);
  app.field_changed(show_text);
  type("#606060", "#5A5A5A", "#646464", "#707070");
  const std::string faint =
      "Low contrast. Text is 1.2:1 on Fill and 1.3:1 on Background; aim for 4.5:1. "
      "Border is 1.1:1 on Background; aim for 3:1.";
  expect(line->visible() && line->label() && faint == line->label() && described(faint),
         "faint colours show the exact line and describe all four colour fields");
  // The three-pair warning must fit wrapped at the minimum wide slot
  // (260 scaled) at body 12, body 14 and 130% text scale: place() sizes
  // the line from its measured wrapped height and aligns the mark with
  // its first line. Restore style and layout afterwards.
  {
    auto *mark = Access::contrast_mark(app);
    auto *group = Access::panel_fields(app);
    const auto original_size = line->labelsize();
    const int original_body = editor::kit::body();
    const int original_scale = editor::current_editor_text_scale();
    const auto fits_at_minimum_slot = [&](const char *what) {
      const int slot_min = editor::kit::metric(editor::kit::Metric::slot_min);
      line->labelsize(editor::kit::body());
      editor::RowFlow measure(0, 0, slot_min, false);
      Access::panel_page(app).place(measure, false);
      editor::RowFlow place(0, 0, slot_min, true);
      place.set_bottom(measure.y());
      Access::panel_page(app).place(place, false);
      fl_font(line->labelfont(), line->labelsize());
      int measured_w = line->w(), measured_h = 0;
      fl_measure(faint.c_str(), measured_w, measured_h, 1);
      expect(group && group->w() == slot_min && place.y() == measure.y() &&
                 line->y() + line->h() <= group->y() + group->h() && line->visible() &&
                 line->label() && faint == line->label() && measured_w <= line->w() &&
                 measured_h <= line->h() && mark && mark->y() == line->y() &&
                 mark->h() == fl_height() && mark->x() + mark->w() <= line->x(),
             what);
    };
    editor::kit::set_body(12);
    fits_at_minimum_slot("the three-pair warning fits wrapped at the minimum slot, body 12");
    editor::kit::set_body(14);
    fits_at_minimum_slot("the three-pair warning fits wrapped at the minimum slot, body 14");
    editor::kit::set_body(original_body);
    editor::kit::apply_text_scale(130);
    app.relayout_main();
    Fl::check();
    fits_at_minimum_slot("the three-pair warning fits wrapped at the minimum slot, 130% text");
    editor::kit::apply_text_scale(original_scale);
    editor::kit::set_body(original_body);
    line->labelsize(original_size);
    app.relayout_main();
    Fl::check();
    expect(line->visible() && line->label() && faint == line->label() && described(faint),
           "restoring body and text scale keeps the exact warning and descriptions");
  }
  fields[0]->value("#12");
  app.field_changed(fields[0]);
  expect(line->visible() && line->label() && faint == line->label(),
         "an unparsable colour keeps the last line");
  type("#141414", "#141414", "#FFFFFF", "#FFFFFF");
  expect(!line->visible() && described(""),
         "readable colours hide the line and clear the descriptions");
  expect(app.session.document().profile().panels.front().bar.fill_color == 0x141414,
         "the colours are accepted edits; the line never blocks them");
  Access::window(app).hide();
}
