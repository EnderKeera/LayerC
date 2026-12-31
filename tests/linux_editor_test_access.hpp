#pragma once

// Tests-only access to the editor's widgets: the pages own them, so tests reach
// them through this friend struct instead of public Fl_* members.
#include "editor_app.hpp"
#include "editor_style.hpp"
#include "kit/keyed_list_browser.hpp"
#include "kit/layout.hpp"
#include "kit/number_field.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Tabs.H>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace layerc::editor {

#ifdef _WIN32
void set_on_window_release_for_test(std::function<bool()> released);
#endif

struct EditorAppTestAccess {
  static Fl_Timeout_Handler steady_timeout_handler() { return &SteadyTimeout::handle; }
  // The FLTK check that re-arms timeouts whose OS wake was refused.
  static Fl_Timeout_Handler steady_retry_handler() { return &SteadyTimeout::retry; }
  static Fl_Timeout_Handler timer_fault_announcer() {
    return &EditorApp::announce_steady_timer_fault;
  }
  static unsigned timer_fault_announcements(const EditorApp &app) {
    return app.timer_fault_announcements_;
  }

  static unsigned status_announcements(const EditorApp &app) { return app.status_announcements_; }

  // Autosave timing seam.
  static EditorApp with_timer_scheduler(SteadyTimeout::Now now,
                                        SteadyTimeout::Scheduler scheduler) {
    return EditorApp(now, scheduler);
  }
  static bool autosave_pending(const EditorApp &app) { return app.autosave_timer_.pending(); }
  static bool autosave_owed(const EditorApp &app) { return app.autosave_timer_.owed(); }
  static std::uint64_t live_sequence(const EditorApp &app) { return app.live_draft_sequence_; }
  // The status strip and the notices above it.
  static StatusPane &status_pane(EditorApp &app) { return *app.status_pane_; }
  static Fl_Multiline_Output *status(EditorApp &app) {
    return app.status_pane_ ? app.status_pane_->status() : nullptr;
  }
  static Fl_Box *standing_warning(EditorApp &app) { return app.status_pane_->warning_status_; }
  static Fl_Multiline_Output *daemon_status(EditorApp &app) {
    return app.status_pane_ ? app.status_pane_->daemon() : nullptr;
  }
  static void show_daemon(EditorApp &app, const StatusKind kind, std::string text,
                          std::string visual) {
    app.daemon_kind_ = kind;
    app.daemon_text_ = std::move(text);
    app.visual_text_ = std::move(visual);
    app.update_daemon_status();
  }
  static StatusKind daemon_kind(EditorApp &app) {
    return app.status_pane_ ? app.status_pane_->daemon()->kind() : StatusKind::none;
  }
  static Fl_Multiline_Output *module_status(EditorApp &app) {
    return app.status_pane_ ? app.status_pane_->modules() : nullptr;
  }
  static StatusKind status_kind(EditorApp &app) {
    return app.status_pane_ ? app.status_pane_->status()->kind() : StatusKind::none;
  }
  // The Profile tab.
  static Fl_Group *profile_tab(EditorApp &app) {
    return app.profile_page_ ? app.profile_page_->group() : nullptr;
  }
  static Fl_Widget *title(EditorApp &app) { return app.profile_page_->title_; }
  static Fl_Button *advanced_button(EditorApp &app) { return app.profile_page_->advanced_; }
  static Fl_Input *name(EditorApp &app) {
    return app.profile_page_ ? app.profile_page_->name() : nullptr;
  }
  static Fl_Input *application(EditorApp &app) {
    return app.profile_page_ ? app.profile_page_->application() : nullptr;
  }
  static Fl_Check_Button *exact_path(EditorApp &app) {
    return app.profile_page_ ? app.profile_page_->exact_path() : nullptr;
  }
  static Fl_Output *exact_value(EditorApp &app) { return app.profile_page_->exact_value_; }
  static Fl_Input *folder(EditorApp &app) { return app.profile_page_->folder(); }
  static Fl_Box *folder_note(EditorApp &app) { return app.profile_page_->folder_note_; }
  static std::string application_error(EditorApp &app) {
    return std::string(app.profile_page_->application_->error_text());
  }
  static std::string folder_error(EditorApp &app) {
    return std::string(app.profile_page_->folder_->error_text());
  }
  static void set_request_attach(
      EditorApp &app,
      std::function<DaemonCommandResult(const std::filesystem::path &, std::optional<AttachTarget>)>
          request) {
    app.request_attach_ = std::move(request);
  }
  static void set_query_daemon(EditorApp &app, std::function<DaemonStatus()> query) {
    app.query_daemon_ = std::move(query);
  }
  // Asks LayerD again as the timer does; whether the timer then stays armed.
  static bool attach_tick(EditorApp &app) {
    app.attach_timer_.cancel();
    app.attach_tick();
    return app.attach_timer_.owed();
  }
  static Fl_Input *window_class(EditorApp &app) {
    return app.profile_page_ ? app.profile_page_->window_class() : nullptr;
  }
  static Fl_Input *window_title(EditorApp &app) {
    return app.profile_page_ ? app.profile_page_->window_title() : nullptr;
  }
  static Fl_Input *profile_id(EditorApp &app) {
    return app.profile_page_ ? app.profile_page_->profile_id() : nullptr;
  }
  static Fl_Button *browse_application(EditorApp &app) { return app.profile_page_->browse_; }
  static void set_application_chooser(EditorApp &app,
                                      std::function<std::optional<std::string>()> choose) {
    app.profile_page_->choose_application_ = std::move(choose);
  }

  // The Cooldowns tab.
  static Fl_Button *remove_cooldown(EditorApp &app) { return app.cooldown_page_->remove_; }
  static Fl_Box *remove_cooldown_reason(EditorApp &app) {
    return app.cooldown_page_->remove_reason_;
  }
  static ContextBrowser *cooldowns(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->list() : nullptr;
  }
  static Fl_Input *cooldown_name(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->name() : nullptr;
  }
  static Fl_Input *duration(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->duration() : nullptr;
  }
  static Fl_Input *active_duration(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->active_duration() : nullptr;
  }
  static Fl_Input *charges(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->charges() : nullptr;
  }
  static Fl_Choice *recovery(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->recovery() : nullptr;
  }
  static Fl_Choice *retrigger(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->retrigger() : nullptr;
  }
  static Fl_Output *binding_output(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->binding_output() : nullptr;
  }
  static Fl_Button *capture_key_button(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->capture_key_button() : nullptr;
  }
  static Fl_Button *capture_hid_button(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->capture_hid_button() : nullptr;
  }
  static Fl_Output *cooldown_id_output(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->cooldown_id_output() : nullptr;
  }
  static Fl_Output *groups_output(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->groups_output() : nullptr;
  }
  // The Bindings tab.
  static ContextBrowser *bindings(EditorApp &app) {
    return app.binding_page_ ? app.binding_page_->list() : nullptr;
  }
  static Fl_Input *key_code(EditorApp &app) {
    return app.binding_page_ ? app.binding_page_->key_code_field() : nullptr;
  }
  static Fl_Choice *mouse_button(EditorApp &app) {
    return app.binding_page_ ? app.binding_page_->mouse_choice() : nullptr;
  }

  // The Panels tab.
  static ContextBrowser *panels(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->panels_ : nullptr;
  }
  static PanelPage &panel_page(EditorApp &app) { return *app.panel_page_; }
  static Fl_Button *remove_panel(EditorApp &app) { return app.panel_page_->remove_button_; }
  static Fl_Group *panel_fields(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->panel_fields_ : nullptr;
  }
  static Fl_Input *panel_name(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->panel_name_ : nullptr;
  }
  static Fl_Input *anchor_x(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->anchor_x_ : nullptr;
  }
  static Fl_Input *anchor_y(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->anchor_y_ : nullptr;
  }
  static Fl_Input *bar_width(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->bar_width_ : nullptr;
  }
  static Fl_Input *bar_height(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->bar_height_ : nullptr;
  }
  static Fl_Input *fill(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->fill_ : nullptr;
  }
  static Fl_Input *background(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->background_ : nullptr;
  }
  static Fl_Input *border(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->border_ : nullptr;
  }
  static Fl_Input *text_color(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->text_color_ : nullptr;
  }
  static Fl_Choice *layout(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->layout_ : nullptr;
  }
  static Fl_Choice *style(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->style_ : nullptr;
  }
  static Fl_Hold_Browser *items(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->items_.items_ : nullptr;
  }
  static Fl_Button *add_item(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->items_.add_ : nullptr;
  }
  static int binding_index(const EditorApp &app) { return app.binding_index_; }
  static const std::string &selected_cooldown(const EditorApp &app) { return app.cooldown_id_; }
  static Fl_Button *edit_item(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->items_.edit_ : nullptr;
  }
  static Fl_Button *remove_item(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->items_.remove_ : nullptr;
  }
  static Fl_Box *item_reason(EditorApp &app) { return app.panel_page_->items_.reason_; }
  static Fl_Button *item_up(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->items_.up_ : nullptr;
  }
  static Fl_Button *item_down(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->items_.down_ : nullptr;
  }
  static Fl_Check_Button *show_text(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->show_text_ : nullptr;
  }
  static Fl_Check_Button *hide_ready(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->hide_ready_ : nullptr;
  }
  static Fl_Button *position_button(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->position_button_ : nullptr;
  }
  static void set_on_window_edit(EditorApp &app, std::unique_ptr<OnWindowEdit> on_window) {
    app.on_window_ = std::move(on_window);
  }
  static void use_task(EditorApp &app, const TaskCandidate &task) { app.use_task(task, true); }
  static void capture(EditorApp &app, const core::InputChord &chord) {
    app.accept_capture(app.session.document().profile().cooldowns.front().id, chord);
  }
  static bool pending(const EditorApp &app) { return app.pending_fields(); }
  static void position_on(EditorApp &app, const TaskCandidate &task) { app.position_on(task); }
  static void end_placement(EditorApp &app) { app.end_placement(StatusKind::information, ""); }
  static void on_window_ready(EditorApp &app) { app.on_window_ready(); }
  static void acknowledge_direct_drag_notice(EditorApp &app) {
    app.direct_drag_notice_shown_ = true;
  }
  static void set_direct_drag_confirmation(EditorApp &app, std::function<int()> confirm) {
    app.confirm_direct_drag_for_test_ = std::move(confirm);
  }
  static Fl_Check_Button *direct_drag(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->direct_drag_ : nullptr;
  }
  static Fl_Box *contrast_line(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->contrast_line_ : nullptr;
  }
  static Fl_Box *drag_hint(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->drag_hint_ : nullptr;
  }
  static Fl_Widget *contrast_mark(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->contrast_mark_ : nullptr;
  }
  static Fl_Group *cooldown_fields_group(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->fields_group() : nullptr;
  }
  static Fl_Group *visual_group(EditorApp &app) {
    return app.visual ? app.visual->group() : nullptr;
  }
  // N10 slot-group state: whether slots 1-2 are shown, and whether the
  // selected panel item (rather than an explicit cooldown choice) drives it.
  static bool cooldown_groups_shown(const EditorApp &app) { return app.cooldown_groups_shown_; }
  static bool cooldown_groups_driven(const EditorApp &app) { return app.cooldown_groups_driven_; }
  static std::string selected_cooldown_id(const EditorApp &app) { return app.cooldown_id_; }
  static std::optional<std::size_t> selected_item(const EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->items_.selected() : std::nullopt;
  }
  // Selects a panel item row through the real browser callback path.
  static void select_item(EditorApp &app, const int row) {
    app.panel_page_->items_.items_->value(row);
    app.panel_page_->items_.select();
  }

  static EditorWindow &window(EditorApp &app) { return app.window; }
  static Fl_Scroll *content(EditorApp &app) { return app.content; }
  static Fl_Hold_Browser *profiles(EditorApp &app) { return app.profiles; }
  static Fl_Group *cooldown_tab(EditorApp &app) {
    return app.cooldown_page_ ? app.cooldown_page_->group() : nullptr;
  }
  static Fl_Group *binding_tab(EditorApp &app) {
    return app.binding_page_ ? app.binding_page_->group() : nullptr;
  }
  static Fl_Group *panel_tab(EditorApp &app) {
    return app.panel_page_ ? app.panel_page_->group() : nullptr;
  }
  // Exercise the same advanced-view command as the keyboard. Never force
  // hidden groups visible: a missing navigation path must fail the test.
  static void show_page(EditorApp &app, Fl_Group *group) {
    if (app.binding_page_ && group == app.binding_page_->group() && !app.advanced_shown())
      app.command(EditorCommand::advanced_view);
  }
  static PanelPreview *preview(EditorApp &app) { return app.preview; }
  static int preview_strip_height(EditorApp &app) {
    return app.preview ? app.preview->corner().strip_height : 0;
  }
  static SimulatorPanelPreview preview_panel(EditorApp &app, const core::Panel &panel) {
    return app.preview->present(panel);
  }
  static EditorMenus *menus(EditorApp &app) { return app.menus.get(); }
  static LinuxAutomationEditor *automation(EditorApp &app) { return app.automation.get(); }
  static Fl_Window *automation_window(EditorApp &app) { return app.automation->window(); }
  static LinuxVisualEditor *visual(EditorApp &app) { return app.visual.get(); }
  static DiagnosticsWindow *diagnostics(EditorApp &app) { return app.diagnostics.get(); }
  static TasksWindow *tasks_window(EditorApp &app) { return app.tasks_window.get(); }
  static EditorAccessibility *accessibility(EditorApp &app) { return app.accessibility.get(); }
  // Drops the app's bridge so a test can own the single AT-SPI adaptor itself;
  // the app only consults its accessibility object during build().
  static void release_accessibility(EditorApp &app) { app.accessibility.reset(); }
};

} // namespace layerc::editor
