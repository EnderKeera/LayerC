#pragma once

#include "status_kind.hpp"
#include "editor_accessibility.hpp"
#include "editor_session.hpp"
#include "editor_menus.hpp"
#include "editor_pages.hpp"
#include "automation_editor.hpp"
#include "visual_editor.hpp"
#include "task_list.hpp"
#include "tasks_window.hpp"
#include "diagnostics_window.hpp"
#include "editor_appearance.hpp"
#include "platform/on_window_edit.hpp"
#include "platform/services.hpp"
#include "status_voice.hpp"
#include "steady_timeout.hpp"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Widget.H>
#include <optional>
#include <string>
#include <string_view>

class Fl_Box;
class Fl_Button;
class Fl_Check_Button;
class Fl_Choice;
class Fl_Group;
class Fl_Input;
class Fl_Multiline_Output;
class Fl_Scroll;
class Fl_Tabs;

namespace layerc::editor {

// The one schema-upgrade confirmation every save path and command shares.
[[nodiscard]] bool confirm_profile_upgrade();
[[nodiscard]] bool confirm_items_profile_upgrade();

class EditorApp;
struct EditorFileRequest;
struct SimulatorPanelPreview;
class PanelPreview final : public Fl_Widget {
public:
  PanelPreview(int x, int y, int width, int height, EditorApp &app);
  ~PanelPreview() override;
  void draw() override;
  int handle(int event) override;
  // Keeps the accessible description and tooltip in step with placement:
  // drag instructions always, plus the full active target while positioning.
  void sync_position_description();
  [[nodiscard]] bool dragging() const noexcept { return !dragging_.empty(); }

private:
  friend struct EditorAppTestAccess;
  // Where a drag took hold, in window pixels, and the anchor it started from.
  struct Grab {
    int start_x{}, start_y{}, last_x{}, last_y{}, offset_x{}, offset_y{};
    double anchor_x{}, anchor_y{};
    bool moved{};
  };
  [[nodiscard]] SimulatorPanelPreview present(const core::Panel &panel,
                                              bool *simulated = nullptr) const;
  // The preview corner for the current target and selected panel: the target
  // framed at its own shape, with the Actual size strip under it when it fits.
  [[nodiscard]] PreviewCorner corner() const;
  EditorApp &app_;
  SteadyTimeout wake_timer_{[this] { redraw(); }};
  void move_anchor(std::string_view panel_id, const std::function<void(core::Panel &)> &move);
  void finish_move(std::string_view panel_id);
  bool nudge(int key);
  // The panel drawn under a window point, or null.
  [[nodiscard]] const core::Panel *panel_at(int x, int y) const;
  void begin_drag(std::string panel_id);
  void drag_to(int x, int y);
  void end_drag();

  std::string dragging_;
  Grab grab_;
  core::TimePoint epoch_{core::MonotonicClock::now()};
};

// The toolkit frontend owns only controls and the local, possibly invalid
// field buffer. EditorSession owns accepted edits, history and store effects.
class EditorApp final {
public:
  EditorApp();
  ~EditorApp();
  // Lays the main window out again. A window that showed all its content grows
  // to keep doing so; one the user made smaller scrolls.
  void relayout_main();
  // The same, and grows the window to show all its content either way.
  void fit_main();
  // The same, but gives back height that only the content before needed.
  void refit_main();
  EditorSession session;
  // The root owns its shell widgets; each page/dialog owns its private controls.
  // Test-only access is confined to EditorAppTestAccess.
private:
  EditorWindow window{*this, 1080, 790, nullptr};
  Fl_Scroll *content{};
  ContextBrowser *profiles{};
  // 1x1 FL_NO_BOX first child of `content`, placed at the scroll origin on
  // every layout so Fl_Scroll never derives a negative position.
  Fl_Box *scroll_origin_{};
  Fl_Box *profiles_heading_{}, *preview_heading_{};
  Fl_Button *new_profile_button_{};
  Fl_Button *delete_profile_button_{};
  Fl_Button *more_profile_button_{};
  Fl_Group *profile_tab{}, *cooldown_tab{}, *binding_tab{}, *panel_tab{};

  PanelPreview *preview{};
  std::unique_ptr<StatusPane> status_pane_;
  std::unique_ptr<ProfilePage> profile_page_;
  std::unique_ptr<CooldownPage> cooldown_page_;
  std::unique_ptr<BindingPage> binding_page_;
  std::unique_ptr<PanelPage> panel_page_;
  std::unique_ptr<EditorMenus> menus;
  std::unique_ptr<LinuxAutomationEditor> automation;
  std::unique_ptr<LinuxVisualEditor> visual;
  std::unique_ptr<DiagnosticsWindow> diagnostics; // demand-created
  std::unique_ptr<TasksWindow> tasks_window;      // demand-created
  // Declared last: it releases its widget trackers before the widgets go.
  std::unique_ptr<EditorAccessibility> accessibility;
  friend std::optional<std::filesystem::path> choose_editor_file(const EditorFileRequest &request);

public:
  void build(std::optional<AppearanceLoad> startup_appearance = std::nullopt);
  void show();
  [[nodiscard]] bool shown() const;
  [[nodiscard]] Fl_Window *main_window() noexcept { return &window; }
  [[nodiscard]] EditorAccessibility *accessibility_ptr() noexcept { return accessibility.get(); }
  void refresh_desktop_appearance();
#ifdef _WIN32
  [[nodiscard]] bool sync_accessibility();
#endif
  [[nodiscard]] bool handle_shortcut(int key, int modifiers);
  // Turns Direct drag off (Esc in the editor, or Pick window starting);
  // false when it was not on.
  bool cancel_direct_drag();
  // Whether the pointer is moving a bar in the local preview.
  [[nodiscard]] bool preview_dragging() const noexcept { return preview && preview->dragging(); }
  // No bar can still take clicks for Direct drag: it is off, LayerD confirmed
  // the last off request, and the hub has proof that any session stopped
  // without that confirmation released it. Pick window starts only then.
  [[nodiscard]] bool direct_drag_settled() const;
  void show_context_menu(EditorMenuContext context, bool has_target,
                         std::optional<EditorBounds> anchor = std::nullopt,
                         kit::ListBrowser *source = nullptr);
  void refresh();
  // Re-syncs the menu bar's enabled states after selection-only changes;
  // refresh() calls this once at its end.
  void update_menus();
  // The selected panel item drives slots 1-2 (N10): a cooldown item selects
  // its cooldown and shows the cooldown/binding/visual groups; any other
  // kind hides them without touching their values. An explicit cooldown
  // list selection or cooldown command returns to cooldown mode.
  void panel_item_cooldown_selected(const std::string &cooldown_id);
  void panel_item_noncooldown_selected();
  void cooldown_selection_explicit();
  // Moves the panel selection to one showing the selected cooldown, and back.
  void follow_cooldown();
  void follow_panel();
  // Tells LayerD which bar to outline while it edits on the game window.
  void publish_panel_selection();
  void sync_panel_item_cooldown_view();
  void redraw_preview();
  void fill_lists();
  void refresh_forms();
  // Options and Ctrl+Shift+A share the same live preference.
  [[nodiscard]] bool advanced_shown() const noexcept { return advanced_shown_; }
  void set_advanced_shown(bool shown);
  void report(StatusKind kind, std::string text, StatusVoice voice = StatusVoice::announced);
  // Whether the open profile's changes autosave or still need Save.
  [[nodiscard]] std::string edit_status() const;
  void set_capture_exclusion_warning(std::string_view warning);
  // Shows LayerD's current state; false while it does not answer.
  bool query_status();
  // The same from an answer another window already asked for.
  bool show_daemon_state(DaemonStatus state);
  // LayerD's visual recognition line; empty once its connection closes.
  void set_visual_status(std::string text);
  // The window was put back where the user left it, so fitting it to the screen
  // must not move it.
  void keep_window_place() noexcept { window.keep_place(); }
  // Runs once the user has agreed to close, while the window still exists.
  void set_closing_handler(std::function<void()> handler) { closing_handler_ = std::move(handler); }
  // Pending automation text only marks the profile unsaved; it never autosaves.
  void module_fields_changed(bool pending);
  void field_changed(Fl_Widget *widget);
  void selection_changed(Fl_Widget *widget);
  // automation_request: the user asked for this in the Automation editor, so it
  // includes the pending automation text, and a refusal caused by its JSON may
  // move the cursor to the error.
  [[nodiscard]] bool apply_fields(bool text_change = false, bool automation_request = false);
  // Whether Save would take the pending automation text; reports why not.
  [[nodiscard]] bool automation_text_accepted();
  // Save includes the pending automation text, except where the user asked for
  // something else to be kept.
  [[nodiscard]] bool save(bool with_automation = true);
  [[nodiscard]] bool flush_autosave();
  // Calibration works on a copy, and its result is refused once the document
  // has changed. Autosave and finished Direct drags wait until it ends. False,
  // with the reason reported, while another calibration is open.
  [[nodiscard]] bool begin_calibration();
  void end_calibration();
  // keeps_automation: the operation leaves this profile open, so pending
  // automation text survives it and needs no question.
  [[nodiscard]] bool may_leave(bool keeps_automation = false);
  void close_window();
  [[nodiscard]] bool command_enabled(EditorCommand action) const;
  void command(EditorCommand action);
  // Turns a listed profile on or off on disk; one that is not open stays closed.
  void toggle_profile(std::size_t row);
  void import_profiles();
  // Restores the saved editor appearance at startup.
  void load_appearance(std::optional<AppearanceLoad> startup_appearance);
  [[nodiscard]] const EditorAppearance &appearance() const noexcept { return appearance_; }
  void export_profile(bool pack);
  [[nodiscard]] std::optional<std::size_t> cooldown_index() const;
  [[nodiscard]] std::optional<std::size_t> panel_index() const;
  [[nodiscard]] const std::string &selected_panel() const { return panel_id_; }
  // Why a panel item command is disabled, as its button says it, or nothing.
  [[nodiscard]] std::string item_action_reason(EditorCommand command) const;
  // The game window the preview stands for while positioning on it.
  [[nodiscard]] bool placement_active() const;
  [[nodiscard]] const std::optional<TaskCandidate> &placement() const noexcept {
    return placement_;
  }
  // The window whose shape the preview takes: the one being positioned on, else
  // the last one found that matches this profile. Null without either.
  [[nodiscard]] const TaskCandidate *preview_target() const;
  [[nodiscard]] std::optional<TaskCandidate> window_target(TaskRequest request);
  // One mismatch failure for the main status and, while shown, the
  // Detected Tasks window's transient selection error.
  void report_task_mismatch();
  // Whether Detected tasks was shown.
  bool hide_tasks();
  // Shows Detected tasks again after what it was hidden for did not happen.
  void restore_tasks();

private:
  static constexpr auto invalid_field_status = "Not autosaved — finish the invalid field.";
  using ProfileChange = std::function<void(core::GameProfile &)>;
  [[nodiscard]] std::optional<FieldBufferError>
  apply_field_buffers(bool text_change = false, const ProfileChange &change = {},
                      bool replace_application = false, bool with_automation = false);
  [[nodiscard]] std::optional<std::string> edit_fields(const ProfileChange &change,
                                                       bool replace_application = false);
  void accept_capture(const std::string &id, const core::InputChord &chord);
  // The main window's own unaccepted text. Pending automation text is separate:
  // it blocks no edit, undo or command here.
  [[nodiscard]] bool pending_fields() const;
  // Any typed text that is not in the document yet, automation included.
  [[nodiscard]] bool unsaved_fields() const;
  void discard_fields();
  EditorApp(SteadyTimeout::Now now, SteadyTimeout::Scheduler scheduler);
  const SteadyTimeout::Now timer_now_;
  const SteadyTimeout::Scheduler timer_scheduler_;
  SteadyTimeout autosave_timer_;
  std::string cooldown_id_, panel_id_, status_text_, daemon_text_,
      daemon_state_{"LayerD: connecting"}, visual_text_, capability_text_,
      capture_exclusion_warning_;
  std::function<void()> closing_handler_;
  StatusKind status_kind_{StatusKind::none}, daemon_kind_{StatusKind::none};
  void render_status();
  [[nodiscard]] bool can_set_advanced_shown(bool shown);
  void apply_advanced_shown(bool shown);
  void apply_advanced_view();
  void apply_cooldown_group_visibility();
  static void on_steady_timer_fault(void *data);
  static void announce_steady_timer_fault(void *data);
  bool timer_fault_reported_{};
  unsigned timer_fault_announcements_{}; // spoken timer faults, for tests
  StatusAnnouncer status_announcer_;
  unsigned status_announcements_{}; // spoken status messages, for tests
  bool fields_refused_{};           // the last field check failed
  int binding_index_{-1};
  Fl_Widget *last_field_{};
  bool main_pending_{};
  bool saving_{};
  bool advanced_shown_{};
  bool content_fits_{true}; // the last layout needed no vertical scrolling
  void relayout(bool grow);
  bool cooldown_groups_shown_{true};
  bool cooldown_groups_driven_{};
  std::uint64_t observed_generation_{};
  std::unique_ptr<StandaloneLiveDrafts> live_draft_;
  std::string live_draft_text_;
  StatusKind live_draft_kind_{StatusKind::none};
  std::uint64_t live_draft_sequence_{}; // latest publish; 0 when none is current
  void sync_edit_services();
  void schedule_autosave(bool text_change);
  void stop_edit_services();
  [[nodiscard]] std::string daemon_report() const;
  void update_daemon_status();
  void autosave_tick();
  void live_draft_ready();
  void end_live_draft();
  void open_profiles_folder();
  // After a delete or a discarded draft: opens the first saved profile, or a
  // new one when none is left.
  void open_first_profile();
  void opener_tick();
  void stop_opener();
  EditorAppearance appearance_;
  std::string appearance_error_;
  FolderOpener opener_;
  SteadyTimeout opener_timer_{[this] { opener_tick(); }};
  friend struct EditorFolderTestAccess;
  std::function<bool(const std::filesystem::path &)> start_folder_for_test_;
  std::string opener_path_;
  // Detected Tasks and live placement (editor_placement.cpp).
  void show_tasks(const std::string &reason = {}, TaskRequest request = TaskRequest::none);
  void use_task(const TaskCandidate &task, bool match_folder);
  // Why the open profile cannot be attached to a window, or nothing.
  [[nodiscard]] std::string attach_reason() const;
  // Attaches the open profile to the task's window for this session; without a
  // task, detaches it.
  void attach_session(const TaskCandidate *task);
  // Why the open profile has nothing to detach, or nothing.
  [[nodiscard]] std::string detach_reason() const;
  // Whether LayerD's last status lists the profile; false while unknown.
  [[nodiscard]] bool attachment_listed(const std::string &profile_key) const;
  // Takes what LayerD now says about attachments. Once the attachment that this
  // editor reported is over, no window goes on claiming it.
  void set_attachments(bool running,
                       std::optional<std::vector<runtime::AttachmentDiagnostics>> attachments);
  // LayerD does not say when an attachment ends, so the editor asks again, but
  // only while something on screen depends on the answer.
  void attach_tick();
  SteadyTimeout attach_timer_{[this] { attach_tick(); }};
  std::chrono::seconds attach_interval_{2};
  std::optional<std::vector<runtime::AttachmentDiagnostics>> attachments_; // empty when unknown
  std::string attach_key_, attach_text_; // the reported attachment; empty without one
  // Test seams: replace query_daemon_status() and request_attach().
  std::function<DaemonStatus()> query_daemon_{query_daemon_status};
  std::function<DaemonCommandResult(const std::filesystem::path &, std::optional<AttachTarget>)>
      request_attach_{request_attach};
  void position_command();
  void position_on(const TaskCandidate &task);
  void end_placement(StatusKind kind, const std::string &status);
  void update_position_button();
  std::optional<TaskCandidate> placement_;
  std::string placement_profile_;
  // From the last scan or the window last chosen, for preview_target().
  std::vector<TaskCandidate> known_tasks_;
  void remember_tasks(std::vector<TaskCandidate> tasks);
  void remember_scan(std::vector<TaskCandidate> tasks);
  // The on-window edit session where LayerD draws the bars on the game
  // window (on_window_edit_sessions()); demand-created, one at a time.
  struct RemoteAnchor {
    std::string panel_id;
    double x{}, y{};
  };
  std::unique_ptr<OnWindowEdit> on_window_;
  bool on_window_live_{};       // begun, not yet ended
  bool on_window_started_{};    // LayerD has the session: Direct Drag is offered
  std::string on_window_panel_; // the bar LayerD outlines
  bool direct_drag_notice_shown_{};
  // An off request awaits LayerD's confirmation; it may not be turned on again
  // until then, so the next confirmation always answers this request.
  bool direct_drag_disarming_{};
  // The pending off echoes LayerD's own capture loss.
  bool direct_drag_lost_{};
  std::function<int()> confirm_direct_drag_for_test_;
  // A Direct Drag LayerD reports before its release, shown in the preview only.
  std::optional<RemoteAnchor> remote_anchor_;
  bool calibrating_{};
  // The last finished Direct drag of each panel while calibration is open.
  struct HeldAnchor {
    std::filesystem::path profile;
    OnWindowEditEvent event;
  };
  std::vector<HeldAnchor> held_anchors_;
  void apply_held_anchors();
  void remote_anchor_moved(const OnWindowEditEvent &event);
  [[nodiscard]] bool begin_on_window(const TaskCandidate &task);
  void on_window_ready();
  void on_window_event(const OnWindowEditEvent &event);
  void end_on_window(bool notify);
  void publish_on_window();
  void send_on_window_anchor(std::string_view panel_id, bool final);
  void direct_drag_changed(bool enabled);
  // Clears the editor's own Direct drag state when its session ends.
  void forget_direct_drag();
  [[nodiscard]] const RemoteAnchor *remote_anchor(std::string_view panel_id) const;
  void changed(const std::optional<std::string> &error);
  friend class ProfilePage;
  friend class PanelPreview;
  friend class PanelPage;
  friend int layout_main_window(EditorApp &);
  friend struct MainMeasure;
  friend class LinuxAutomationEditor;
  friend class OptionsWindow;
  friend struct EditorCommandRegistry;
  friend struct EditorAppTestAccess;
};

} // namespace layerc::editor
