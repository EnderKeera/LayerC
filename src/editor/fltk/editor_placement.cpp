// Detected Tasks and live placement against a game window. The preview takes
// the target window's shape. On Windows LayerD's on-window edit session
// mirrors it on the game (editor_on_window.cpp). LayerD has no such channel
// on Linux: every drag is published through the live draft, which moves the
// click-through overlay. Direct Drag would need an input-accepting overlay,
// which X11 overlays never are.
#include "daemon_link.hpp"
#include "editor_app.hpp"
#include "platform/product_text.hpp"
#include "tasks_window.hpp"
#include "layerc/platform/profile_store.hpp"

#include <FL/Fl_Button.H>

#include <algorithm>
#include <chrono>
#include <utility>

namespace layerc::editor {

void EditorApp::show_tasks(const std::string &reason, const TaskRequest request) {
  if (!tasks_window) {
    tasks_window = std::make_unique<TasksWindow>(TasksWindow::Actions{
        .use = [this](const TaskCandidate &task,
                      bool match_folder) { use_task(task, match_folder); },
        .position = [this](const TaskCandidate &task) { position_on(task); },
        .calibrate = [this](const TaskCandidate &task) { visual->calibrate_task(task); },
        .attach = [this](const TaskCandidate &task) { attach_session(&task); },
        .detach = [this] { attach_session(nullptr); },
        .attach_reason = [this] { return attach_reason(); },
        .detach_reason = [this] { return detach_reason(); },
        .pick_owner = main_window(),
        .a11y = accessibility.get(),
        .report = [this](StatusKind kind, const std::string &text) { report(kind, text); },
        .game_match = [this]() -> std::optional<core::GameMatch> {
          if (!session.has_document()) return std::nullopt;
          return session.document().profile().game;
        },
        .scan = {},
        .scanned =
            [this](const std::vector<TaskCandidate> &tasks) {
              remember_scan(tasks);
              query_status(); // a window that closed may have ended an attachment
            },
        .pick_starting = [this]() -> std::optional<std::string> {
          (void)cancel_direct_drag();
          if (direct_drag_settled()) return std::nullopt;
          return "Pick window unavailable — LayerD has not confirmed its panels are "
                 "click-through. Choose the window from the list, or try again.";
        },
        .watch_capture = {},
    });
  }
  tasks_window->show(reason, request);
}

bool EditorApp::hide_tasks() {
  if (!tasks_window || !tasks_window->shown()) return false;
  tasks_window->hide();
  return true;
}

void EditorApp::restore_tasks() { show_tasks(); }

void EditorApp::use_task(const TaskCandidate &task, const bool match_folder) {
  if (!session.has_document()) {
    report(StatusKind::failure, "Open or create a profile first.");
    return;
  }
  TaskApplied applied;
  if (auto refusal = task_refusal(task, match_folder); refusal.empty()) {
    // The task replaces the Application field, even a cleared or
    // incomplete one; every other buffer is still validated.
    const auto error = edit_fields(
        [&](auto &profile) {
          applied = apply_task(profile, task, match_folder, session.is_draft());
        },
        true);
    changed(error);
    if (error) return;
    remember_tasks({task});
  } else {
    applied = {StatusKind::failure, false, std::move(refusal)};
  }
  report(applied.kind, applied.status);
  if (tasks_window) tasks_window->set_message(applied.status);
}

std::string EditorApp::attach_reason() const {
  const bool open = session.has_document();
  return attach_profile_reason(open, open && session.is_draft(),
                               open && session.document().profile().game.global);
}

bool EditorApp::attachment_listed(const std::string &profile_key) const {
  return attachments_ &&
         std::ranges::find(*attachments_, profile_key,
                           &runtime::AttachmentDiagnostics::source_key) != attachments_->end();
}

std::string EditorApp::detach_reason() const {
  if (!session.has_document() || !attachments_ ||
      attachment_listed(platform::canonical_profile_key(session.document().path())))
    return {};
  return "No window is attached to this profile.";
}

void EditorApp::set_attachments(
    const bool running, std::optional<std::vector<runtime::AttachmentDiagnostics>> attachments) {
  attachments_ = std::move(attachments);
  // A running LayerD whose answer could not be read says nothing about it.
  if (!attach_text_.empty() && attachments_ && !attachment_listed(attach_key_)) {
    attach_timer_.cancel();
    const auto old = std::exchange(attach_text_, {});
    const auto [kind, text] = attach_ended_report(running);
    if (tasks_window) tasks_window->replace_message(old, text);
    if (status_text_ == old) report(kind, text);
  }
  if (tasks_window) tasks_window->profile_changed();
}

void EditorApp::attach_tick() {
  if (attach_text_.empty()) return;
  if (status_text_ != attach_text_ && !(tasks_window && tasks_window->shown())) {
    attach_text_.clear();
    return;
  }
  query_status();
  if (!attach_text_.empty()) attach_timer_.start(std::chrono::seconds{2});
}

void EditorApp::attach_session(const TaskCandidate *const task) {
  const auto finish = [this](const StatusKind kind, const std::string &text) {
    report(kind, text);
    if (!tasks_window || !tasks_window->shown()) return;
    if (kind == StatusKind::failure)
      tasks_window->selection_error(text);
    else
      tasks_window->set_message(text);
  };
  auto reason = attach_reason();
  if (reason.empty() && task) reason = attach_task_reason(*task);
  if (!reason.empty()) {
    finish(StatusKind::failure, reason);
    return;
  }
  // LayerD attaches the profile on disk, so the edits on screen go there first.
  // Detach needs nothing from the profile's contents.
  if (task && !flush_autosave()) {
    const auto why = status_text_;
    finish(StatusKind::failure, "Not attached. " + why);
    return;
  }
  std::optional<AttachTarget> target;
  if (task) target = AttachTarget{.window = task->window, .pid = *task->pid};
  const auto result = request_attach_(session.document().path(), target);
  const auto [kind, text] = task ? attach_report(result, task->title) : detach_report(result);
  const bool acknowledged = result.state == DaemonCommandState::acknowledged;
  if (acknowledged) {
    attach_text_.clear(); // this answer replaces what an earlier one said
    attach_timer_.cancel();
    query_status();
  }
  finish(kind, text);
  if (!acknowledged || !task) return;
  attach_key_ = platform::canonical_profile_key(session.document().path());
  attach_text_ = text;
  attach_timer_.start(std::chrono::seconds{2});
}

bool EditorApp::placement_active() const {
  return placement_ && session.has_document() &&
         session.document().profile().id == placement_profile_;
}

void EditorApp::remember_tasks(std::vector<TaskCandidate> tasks) {
  known_tasks_ = std::move(tasks);
  preview->redraw();
}

void EditorApp::remember_scan(std::vector<TaskCandidate> tasks) {
  // A game may also own helper windows, hidden or without a title. Only the
  // user's own choice may give the preview the shape of one of those.
  std::erase_if(tasks, [](const TaskCandidate &task) { return task.hidden || task.title.empty(); });
  remember_tasks(std::move(tasks));
}

const TaskCandidate *EditorApp::preview_target() const {
  if (placement_active()) return &*placement_;
  if (!session.has_document()) return nullptr;
  const auto &game = session.document().profile().game;
  if (game.global) return nullptr;
  const auto found = std::ranges::find_if(known_tasks_, [&](const TaskCandidate &task) {
    return task.width > 0 && task.height > 0 && task_matches(task, game);
  });
  return found == known_tasks_.end() ? nullptr : &*found;
}

void EditorApp::position_command() {
  // A live session ends even if its identity drifted; End never starts another.
  if (placement_active() || placement_ || on_window_live_) {
    end_placement(StatusKind::information, "Positioning on the window ended.");
    return;
  }
  if (!session.has_document()) return;
  if (session.is_draft()) {
    report(StatusKind::failure, "Save this new profile once before positioning it on a window.");
    return;
  }
  if (!apply_fields()) return;
  if (const auto target = window_target(TaskRequest::position)) position_on(*target);
}

std::optional<TaskCandidate> EditorApp::window_target(const TaskRequest request) {
  std::string error;
  const auto tasks = scan_tasks(error);
  if (!error.empty() && tasks.empty()) {
    report(StatusKind::failure, "Window discovery failed: " + error);
    // The outcome line can be scrolled out of view; the chooser's own scan
    // names the same fault in front of the user and offers Refresh.
    show_tasks({}, request);
    return std::nullopt;
  }
  remember_scan(tasks);
  auto game = session.document().profile().game;
  std::size_t matches = 0;
  for (const auto &task : tasks)
    if (task_matches(task, game)) ++matches;
  const auto *selected = tasks_window && tasks_window->shown() ? tasks_window->selected() : nullptr;
  if (selected && task_matches(*selected, game)) return *selected;
  if (matches == 1) {
    if (const auto target = matching_task(tasks, game)) return target;
  }
  const char *action =
      request == TaskRequest::calibrate ? "Calibrate visual" : "Position on window";
  const std::string reason =
      matches == 0
          ? "No running window matches this profile. Start the game, or check the profile's "
            "Application, then press Refresh."
          : "Several windows match — select one, then " + std::string(action) + ".";
  report(StatusKind::information,
         matches == 0 ? "No automatic match — select an eligible window in Detected tasks."
                      : "Multiple windows match — select one in Detected tasks.");
  show_tasks(reason, request);
  return std::nullopt;
}

void EditorApp::report_task_mismatch() {
  const std::string text = "That window does not match this profile. Use selected task first "
                           "to change the profile's Application.";
  report(StatusKind::failure, text);
  if (tasks_window && tasks_window->shown()) tasks_window->selection_error(text);
}

void EditorApp::position_on(const TaskCandidate &task) {
  if (!session.has_document() || session.is_draft()) {
    report(StatusKind::failure, "Save this new profile once before positioning it on a window.");
    return;
  }
  if (!task_matches(task, session.document().profile().game)) {
    report_task_mismatch();
    return;
  }
  if (task.width <= 0 || task.height <= 0) {
    report(StatusKind::failure, "That window has no visible size to position against.");
    return;
  }
  if (on_window_edit_sessions() && !begin_on_window(task)) return;
  placement_ = task;
  placement_profile_ = session.document().profile().id;
  remember_tasks({task});
  if (tasks_window) tasks_window->hide();
  update_position_button();
  preview->redraw();
  std::string text = "Positioning on " +
                     (task.title.empty() ? std::string("the window") : "\"" + task.title + "\"") +
                     " (" + std::to_string(task.width) + "x" + std::to_string(task.height) +
                     "): " + placement_drag_note();
  // On Wayland the geometry is the XWayland window's; the note names the
  // degraded path and LayerD's own window provider.
  if (const auto note = wayland_scope_note(query_daemon_status(), wayland_environment());
      !note.empty())
    text += " " + note;
  report(StatusKind::information, text);
}

void EditorApp::end_placement(const StatusKind kind, const std::string &status) {
  end_on_window(true);
  placement_.reset();
  placement_profile_.clear();
  update_position_button();
  preview->redraw();
  if (!status.empty()) report(kind, status);
}

void EditorApp::update_position_button() {
  // Another or no profile: the edit session ends with the placement.
  if ((placement_ || on_window_live_) && !placement_active()) {
    if (on_window_live_) end_on_window(true);
    placement_.reset();
    placement_profile_.clear();
  }
  if (panel_page_) panel_page_->show_position(placement_active());
  if (preview) preview->sync_position_description();
}

} // namespace layerc::editor
