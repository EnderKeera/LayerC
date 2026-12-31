#pragma once

#include "task_list.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Fl_Check_Button;
class Fl_Double_Window;
class Fl_Widget;
class Fl_Window;
class Fl_Widget_Tracker;

namespace layerc::editor {
class EditorAccessibility;
namespace kit {
class DialogFrame;
}

// A bounded scan of mapped top-level windows through a short-lived X11
// connection of its own; `error` names why nothing could be scanned.
[[nodiscard]] std::vector<TaskCandidate> scan_tasks(std::string &error);
// The one window LayerD would attach the profile to (active window first),
// under the shared matcher; nullopt when none matches.
[[nodiscard]] std::optional<TaskCandidate> matching_task(const std::vector<TaskCandidate> &tasks,
                                                         const layerc::core::GameMatch &match);
[[nodiscard]] bool task_matches(const TaskCandidate &task, const layerc::core::GameMatch &match);

class PickCaptureWatch;

enum class TaskRequest { none, position, calibrate };
enum class PickOutcome { ineligible, mismatch, use, position, calibrate };
[[nodiscard]] PickOutcome decide_pick(const std::optional<TaskCandidate> &task,
                                      std::uint32_t own_pid, TaskRequest request, bool global,
                                      bool matches) noexcept;

// Modeless Detected Tasks: scanned on open and on Refresh only (no timers or
// threads), and its X11 connection closes as soon as each scan ends.
class TasksWindow final {
public:
  struct Actions {
    std::function<void(const TaskCandidate &, bool match_folder)> use;
    std::function<void(const TaskCandidate &)> position;
    std::function<void(const TaskCandidate &)> calibrate;
    // Runs the open profile on one window for this session, and ends that.
    std::function<void(const TaskCandidate &)> attach;
    std::function<void()> detach;
    // Why the open profile cannot be attached at all, or nothing.
    std::function<std::string()> attach_reason;
    // Why there is nothing to detach, or nothing. Asked once a profile can be
    // attached at all.
    std::function<std::string()> detach_reason;
    Fl_Window *pick_owner{};
    EditorAccessibility *a11y{};
    std::function<void(StatusKind, const std::string &)> report;
    std::function<std::optional<core::GameMatch>()> game_match;
    std::function<std::vector<TaskCandidate>(std::string &)> scan;
    // Every window a scan found, before the list leaves any out.
    std::function<void(const std::vector<TaskCandidate> &)> scanned;
    // Runs once the capture watch exists, before any grab (it ends Direct
    // drag). A reason means Pick does not start: the watch is dropped and no
    // grab is taken.
    std::function<std::optional<std::string>()> pick_starting;
    // Test seam for the owner's capture watch; empty uses the platform's.
    std::function<std::unique_ptr<PickCaptureWatch>(std::uintptr_t owner,
                                                    std::function<void()> lost)>
        watch_capture;
  };
  explicit TasksWindow(Actions actions);
  ~TasksWindow();
  TasksWindow(const TasksWindow &) = delete;
  TasksWindow &operator=(const TasksWindow &) = delete;
  // `reason` explains a request (e.g. several matching windows); empty
  // for a plain open.
  void show(const std::string &reason = {}, TaskRequest request = TaskRequest::none);
  void refresh();
  void hide();
  [[nodiscard]] bool shown() const;
  [[nodiscard]] const TaskCandidate *selected() const;
  void set_message(const std::string &text);
  // The same, but only while the window still shows `old`.
  void replace_message(const std::string &old, const std::string &text);
  // Transient failure tied to the current row (e.g. a saved-profile task
  // mismatch): marked and announced like a scan failure, but replaced by
  // the cached scan status when a different valid row is selected.
  void selection_error(const std::string &text);
  // Ends an armed Pick window as Esc does; the edit it served has ended.
  void cancel_active_pick();
  // The open profile, or whether it is saved, may have changed.
  void profile_changed();

private:
  friend struct TasksWindowTestAccess;
  static void on_refresh(Fl_Widget *, void *);
  static void on_select(Fl_Widget *, void *);
  static void on_use(Fl_Widget *, void *);
  static void on_position(Fl_Widget *, void *);
  static void on_calibrate(Fl_Widget *, void *);
  static void on_attach(Fl_Widget *, void *);
  static void on_detach(Fl_Widget *, void *);
  static void on_pick(Fl_Widget *, void *);
  static void on_close(Fl_Widget *, void *);
  void activate_selected(TaskRequest action);
  void run_action(TaskRequest action, const TaskCandidate &task);
  // Sets Match its folder from the open profile when the chooser opens, and
  // when that profile's own setting changed since; otherwise the user's choice
  // in the box stays. A stored exact path counts: it narrows the match too.
  void follow_folder(bool opening);
  // Enables Attach and Detach, or says under them what holds them.
  void update_attach();
  void update_detail();
  void refit_frame();
  // Window-own status: failures raise the mark and announce; the public
  // set_message stays plain for callers that carry no failure kind.
  void set_status(const std::string &text, bool failed);
  void clear_selection_error();
  void begin_pick();
  void finish_pick();
  void cancel_pick();
  void end_pick(bool reshow);
  static int dispatch_pick(int event, Fl_Window *window);
  static TasksWindow *picker_;
  class Browser;
  struct Content;
  Actions actions_;
  EditorAccessibility *a11y_{};
  std::unique_ptr<Fl_Double_Window> window_;
  Browser *list_{};
  Content *content_{};
  std::unique_ptr<kit::DialogFrame> frame_;
  std::unique_ptr<Fl_Widget_Tracker> opener_focus_;
  TaskRequest request_{TaskRequest::none};
  TaskRequest pick_request_{TaskRequest::none};
  int (*previous_dispatch_)(int, Fl_Window *){};
  std::uintptr_t pick_owner_native_{};
  Fl_Window *previous_grab_{};
  std::unique_ptr<PickCaptureWatch> capture_watch_;
  bool pick_was_shown_{};
  bool profile_folder_{};
  std::optional<int> selection_error_row_;
  std::string scan_message_;
  bool scan_failed_{};
  std::vector<TaskCandidate> tasks_;
};

} // namespace layerc::editor
