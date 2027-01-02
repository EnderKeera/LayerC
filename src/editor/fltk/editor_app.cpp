#include "editor_app.hpp"
#include "diagnostics_window.hpp"
#include "tasks_window.hpp"
#include "panel_items.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"
#include "binding_capture.hpp"
#include "platform/editor_options.hpp"
#include "platform/product_text.hpp"
#include "prompt_dialog.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Multiline_Output.H>

#include <algorithm>
#include <limits>
#include <utility>

namespace layerc::editor {
namespace core = layerc::core;
namespace {

constexpr auto timer_warning =
    "System timers unavailable — autosave and refreshes retry when LayerE next handles events.";

} // namespace

void EditorApp::apply_advanced_view() {
  if (profile_page_) profile_page_->show_advanced(advanced_shown_);
  if (cooldown_page_) cooldown_page_->show_advanced(advanced_shown_);
  if (panel_page_) panel_page_->show_advanced(advanced_shown_);
  if (visual) visual->show_advanced(advanced_shown_);
  apply_cooldown_group_visibility();
}

void EditorApp::apply_cooldown_group_visibility() {
  const bool shown = cooldown_groups_shown_;
  if (cooldown_page_ && cooldown_page_->fields_group()) {
    if (shown)
      cooldown_page_->fields_group()->show();
    else
      cooldown_page_->fields_group()->hide();
  }
  if (binding_tab) {
    if (shown && advanced_shown_)
      binding_tab->show();
    else
      binding_tab->hide();
  }
  if (visual && visual->group()) {
    if (shown)
      visual->group()->show();
    else
      visual->group()->hide();
  }
  update_menus();
}

void EditorApp::panel_item_cooldown_selected(const std::string &cooldown_id) {
  const bool was_shown = cooldown_groups_shown_;
  const bool id_changed = cooldown_id_ != cooldown_id;
  cooldown_groups_shown_ = true;
  cooldown_groups_driven_ = true;
  if (id_changed) {
    cooldown_id_ = cooldown_id;
    if (session.has_document() && cooldown_page_) {
      const auto &profile = session.document().profile();
      cooldown_page_->fill_list(profile, cooldown_index());
      cooldown_page_->show(profile, cooldown_index());
      if (visual) visual->refresh();
    }
  }
  apply_cooldown_group_visibility();
  // Preview drags re-sync through refresh_forms per motion event; relayout
  // only when the groups or the selected cooldown actually changed.
  if (!was_shown || id_changed) relayout_main();
}

void EditorApp::panel_item_noncooldown_selected() {
  const bool was_shown = cooldown_groups_shown_;
  cooldown_groups_shown_ = false;
  cooldown_groups_driven_ = true;
  apply_cooldown_group_visibility();
  if (was_shown) relayout_main();
}

void EditorApp::cooldown_selection_explicit() {
  const bool was_shown = cooldown_groups_shown_;
  cooldown_groups_shown_ = true;
  cooldown_groups_driven_ = false;
  apply_cooldown_group_visibility();
  if (!was_shown) relayout_main();
}

void EditorApp::sync_panel_item_cooldown_view() {
  if (!cooldown_groups_driven_) return;
  // A document change with no selected panel item (empty panel, closed
  // document) restores the groups instead of leaving them hidden.
  if (!session.has_document() || !panel_page_ || !panel_page_->items().sync_cooldown_view()) {
    cooldown_groups_shown_ = true;
    cooldown_groups_driven_ = false;
    apply_cooldown_group_visibility();
    relayout_main();
  }
}

bool EditorApp::can_set_advanced_shown(const bool shown) {
  // The refused field could be one that is about to hide.
  if (!shown && main_pending_) {
    if (const auto error = apply_field_buffers(false); error && !error->no_application) {
      report(StatusKind::failure,
             "Advanced settings stay open. " +
                 (error->inline_error ? std::string(invalid_field_status) : error->message));
      update_menus();
      return false;
    }
  }
  return true;
}

void EditorApp::set_advanced_shown(const bool shown) {
  if (!can_set_advanced_shown(shown)) return;
  if (!save_editor_advanced_view(shown))
    report(StatusKind::warning, "Could not save the advanced-settings view preference.");
  apply_advanced_shown(shown);
}

void EditorApp::apply_advanced_shown(const bool shown) {
  advanced_shown_ = shown;
  const Fl_Widget *const focus = Fl::focus();
  apply_advanced_view();
  // FLTK would move it on to the window's first control, the profile list.
  if (focus && !focus->visible_r()) profile_page_->focus_advanced();
  refit_main();
}

std::optional<std::size_t> EditorApp::cooldown_index() const {
  if (!session.has_document()) return std::nullopt;
  const auto &items = session.document().profile().cooldowns;
  for (std::size_t i = 0; i < items.size(); ++i)
    if (items[i].id == cooldown_id_) return i;
  return std::nullopt;
}
std::string EditorApp::item_action_reason(const EditorCommand command) const {
  return panel_page_ ? panel_page_->items().action_reason(command) : std::string{};
}

std::optional<std::size_t> EditorApp::panel_index() const {
  if (!session.has_document()) return std::nullopt;
  const auto &items = session.document().profile().panels;
  for (std::size_t i = 0; i < items.size(); ++i)
    if (items[i].id == panel_id_) return i;
  return std::nullopt;
}
std::string editor_window_title(const std::optional<std::string_view> profile_name,
                                const bool dirty, const bool draft) {
  std::string title = "LayerE — ";
  title += editor_product_line();
  if (!profile_name) return title;
  if constexpr (windows_editor_keys) {
    // The name first: a taskbar button cuts the end off.
    std::string named = dirty ? "* " : "";
    named += profile_name->empty() ? std::string_view("Untitled profile") : *profile_name;
    if (draft) named += " (unsaved)";
    return named + " — " + title;
  } else {
    title += " — ";
    title += *profile_name;
    if (draft) title += " (unsaved)";
    if (dirty) title += " *";
    return title;
  }
}

void EditorApp::report(const StatusKind kind, std::string text, const StatusVoice voice) {
  status_text_ = std::move(text);
  status_kind_ = kind;
  render_status();
  const auto title = session.has_document()
                         ? editor_window_title(session.document().profile().name,
                                               unsaved_fields() || session.has_unsaved_changes(),
                                               session.is_draft())
                         : editor_window_title();
  window.copy_label(title.c_str());
  if (menus) menus->update();
  if (tasks_window) tasks_window->profile_changed();
  // The outcome of an explicit action and every failure are spoken; an edit's
  // own status line is not (DesignSystem.md, Screen readers).
  if (accessibility && status_announcer_.announces(kind, status_text_, voice)) {
    ++status_announcements_;
    accessibility->announce(nullptr, status_text_);
  }
}
void EditorApp::set_capture_exclusion_warning(const std::string_view warning) {
  if (capture_exclusion_warning_ == warning) return;
  capture_exclusion_warning_ = warning;
  render_status();
  if (accessibility && !warning.empty())
    accessibility->announce(nullptr, capture_exclusion_warning_);
}

void EditorApp::on_steady_timer_fault(void *data) {
  auto &app = *static_cast<EditorApp *>(data);
  const bool failing = steady_timers_failing();
  if (app.timer_fault_reported_ == failing) return;
  app.timer_fault_reported_ = failing;
  app.render_status();
  if (failing)
    Fl::add_timeout(0.0, announce_steady_timer_fault, &app);
  else
    Fl::remove_timeout(announce_steady_timer_fault, &app);
}

void EditorApp::announce_steady_timer_fault(void *data) {
  auto &app = *static_cast<EditorApp *>(data);
  if (!steady_timers_failing()) return;
  ++app.timer_fault_announcements_;
  app.accessibility->announce(&app.window, timer_warning);
}

void EditorApp::render_status() {
  std::string warnings;
  if (!capture_exclusion_warning_.empty()) warnings = capture_exclusion_warning_;
  if (steady_timers_failing()) {
    if (!warnings.empty()) warnings += '\n';
    warnings += timer_warning;
  }
  status_pane_->set_status(status_kind_, status_text_, warnings);
}

bool EditorApp::query_status() { return show_daemon_state(query_daemon_()); }

bool EditorApp::show_daemon_state(DaemonStatus state) {
  daemon_text_ = state.summary();
  daemon_kind_ = state.kind();
  daemon_state_ = state.short_state();
  if (!state.unanswered) visual_text_ = std::move(state.visual_recognition);
  capability_text_.clear();
  for (const auto &capability : state.capabilities) {
    capability_text_ += "\n" + capability.name + ": " +
                        std::string(layerc::runtime::availability_name(capability.availability));
    if (!capability.reasons.empty()) capability_text_ += " (" + capability.reasons + ")";
  }
  update_daemon_status();
  // Without LayerD nothing is attached that Detach could end. A busy LayerD
  // keeps its attachments, and is asked less often because asking waits for it.
  if (!state.running && !state.unanswered) state.attachments.emplace();
  attach_interval_ = state.unanswered ? std::chrono::seconds{30} : std::chrono::seconds{2};
  set_attachments(state.running, std::move(state.attachments));
  return state.running;
}

void EditorApp::set_visual_status(std::string text) {
  if (visual_text_ == text) return;
  if (visual_text_.empty()) {
    // LayerD connected without a status request, so its summary is out of date.
    query_status();
    return;
  }
  visual_text_ = std::move(text);
  const bool closed = visual_text_.empty();
  if (closed) {
    daemon_text_ = "The connection to LayerD closed. LayerE connects again once LayerD runs.";
    daemon_state_ = "LayerD: disconnected";
    daemon_kind_ = StatusKind::warning;
    capability_text_.clear();
  }
  update_daemon_status();
  // Should LayerD still run, its next connection brings its status again.
  if (closed) set_attachments(false, std::vector<runtime::AttachmentDiagnostics>{});
}

bool EditorApp::pending_fields() const { return main_pending_; }

bool EditorApp::unsaved_fields() const {
  return main_pending_ || (automation && automation->has_pending());
}

void EditorApp::discard_fields() {
  main_pending_ = false;
  refresh();
}

void EditorApp::refresh() {
  if (!pending_fields()) last_field_ = nullptr;
  fill_lists();
  refresh_forms();
  update_position_button();
  publish_panel_selection();
  preview->redraw();
  update_menus();
}

bool EditorApp::apply_fields(const bool text_change, const bool automation_request) {
  if (const auto error = apply_field_buffers(text_change, {}, false, automation_request)) {
    // Repeated on every keystroke while the field stays invalid.
    fields_refused_ = true;
    report(StatusKind::failure, error->inline_error ? invalid_field_status : error->message,
           StatusVoice::changed);
    if (automation_request && error->automation) automation->select_json_error();
    return false;
  }
  if (std::exchange(fields_refused_, false)) status_announcer_.recovered();
  return true;
}

bool EditorApp::automation_text_accepted() {
  if (!automation || !automation->has_pending()) return true;
  const auto &document = session.document();
  auto graph = document.automation();
  auto refusal = automation->read_pending(document.profile(), graph);
  if (!refusal)
    refusal = item_variable_removal_error(document.profile(), document.automation(), graph);
  if (!refusal) return true;
  automation->report_refusal(*refusal);
  report(StatusKind::failure, *refusal);
  automation->select_json_error();
  return false;
}

std::optional<std::string> EditorApp::edit_fields(const ProfileChange &change,
                                                  const bool replace_application) {
  if (auto error = apply_field_buffers(false, change, replace_application))
    return std::move(error->message);
  return std::nullopt;
}

std::optional<FieldBufferError> EditorApp::apply_field_buffers(const bool text_change,
                                                               const ProfileChange &change,
                                                               const bool replace_application,
                                                               const bool with_automation) {
  if (!session.has_document()) return std::nullopt;
  auto candidate = session.document().profile();
  auto error = profile_page_->read(candidate, replace_application);
  if (!error)
    if (const auto index = cooldown_index())
      error = cooldown_page_->read(candidate.cooldowns[*index]);
  if (!error)
    if (const auto index = panel_index()) error = panel_page_->read(candidate.panels[*index]);
  if (error) {
    main_pending_ = true;
  } else {
    // A command may supply a missing field (notably the first application).
    // Validate only the final candidate, never publish one buffer at a time.
    if (change) change(candidate);
    // An empty ID or name is refused before the application is looked at.
    const bool no_application = !candidate.game.global && candidate.game.executable_name.empty() &&
                                candidate.game.executable_path.empty() && !candidate.id.empty() &&
                                !candidate.name.empty();
    const bool joint = with_automation && automation && automation->has_pending();
    auto failure =
        joint ? session.edit_items([&](auto &profile, auto &graph) {
          profile = std::move(candidate);
          return automation->read_pending(profile, graph);
        })
              : session.edit([&](auto &profile) { profile = std::move(candidate); }, text_change);
    if (!failure) {
      main_pending_ = false;
      profile_page_->accepted(session.document().profile().game);
      // An accepted Profile ID edit changes the placement's identity: end the
      // edit now so LayerD restores click-through, not on a later refresh.
      if (placement_ && !placement_active())
        end_placement(StatusKind::information, "Positioning ended because the profile ID changed.");
      if (joint) {
        automation->accept_pending();
        automation->refresh();
      } else if (automation) {
        automation->profile_changed();
      }
      return std::nullopt;
    }
    if (joint)
      automation->report_refusal(*failure);
    else if (!change)
      main_pending_ = true;
    error = FieldBufferError{
        .message = std::move(*failure), .automation = joint, .no_application = no_application};
  }
  if (error) error->message.insert(0, "Invalid input: ");
  return error;
}

void EditorApp::module_fields_changed(const bool pending) {
  // The Automation editor owns its pending state independently of the form.
  last_field_ = nullptr;
  report(StatusKind::information,
         pending ? "Automation changes pending — Apply or Save keeps them." : edit_status(),
         StatusVoice::silent);
}
void EditorApp::field_changed(Fl_Widget *widget) {
  main_pending_ = true;
  if (widget != last_field_) session.end_text_edit();
  last_field_ = widget;
  if (apply_fields(dynamic_cast<Fl_Input *>(widget) != nullptr)) {
    fill_lists();
    report(StatusKind::information, edit_status(), StatusVoice::silent);
    preview->redraw();
  }
  // Follows the typed colours even while another field is still invalid.
  panel_page_->update_contrast();
}
// Width, colors and the arrow keys act on the selected panel, so it has to be
// one that shows the selected cooldown whenever there is one.
void EditorApp::follow_cooldown() {
  if (!session.has_document()) return;
  const auto &panels = session.document().profile().panels;
  const auto shows = [&](const layerc::core::Panel &panel) {
    return panel_has_cooldown(panel, cooldown_id_);
  };
  if (const auto index = panel_index(); index && shows(panels[*index])) return;
  if (const auto found = std::ranges::find_if(panels, shows); found != panels.end())
    panel_id_ = found->id;
}

void EditorApp::follow_panel() {
  const auto index = panel_index();
  if (!index) return;
  const auto &profile = session.document().profile();
  const auto &panel = profile.panels[*index];
  if (panel_has_cooldown(panel, cooldown_id_)) return;
  for (const auto &id : panel_cooldown_members(panel)) {
    if (std::ranges::find(profile.cooldowns, id, &layerc::core::CooldownDefinition::id) ==
        profile.cooldowns.end())
      continue;
    cooldown_id_ = id;
    return;
  }
}

void EditorApp::selection_changed(Fl_Widget *widget) {
  const auto target = static_cast<Fl_Hold_Browser *>(widget)->value();
  if (target <= 0) return;
  if (widget == profiles) {
    const auto index = static_cast<std::size_t>(target - 1);
    if (index >= session.profiles().profiles.size()) return;
    const auto path = session.profiles().profiles[index].path;
    if (session.has_document() && path == session.document().path()) return;
    if (!may_leave()) {
      fill_lists();
      return;
    }
    if (const auto error = session.open_path(path)) {
      report(StatusKind::failure, *error);
      fill_lists();
      return;
    }
    cooldown_id_.clear();
    panel_id_.clear();
    binding_index_ = -1;
    cooldown_groups_shown_ = true;
    cooldown_groups_driven_ = false;
    refresh();
    report(StatusKind::success, profile_loaded_status);
    return;
  }
  if (!apply_fields()) {
    fill_lists();
    return;
  }
  session.end_text_edit();
  last_field_ = nullptr;
  const auto index = static_cast<std::size_t>(target - 1);
  const auto &profile = session.document().profile();
  bool cooldown_list = false;
  if (cooldown_page_->owns_list(widget) && index < profile.cooldowns.size()) {
    cooldown_id_ = profile.cooldowns[index].id;
    cooldown_groups_shown_ = true;
    cooldown_groups_driven_ = false;
    cooldown_list = true;
    follow_cooldown();
  }
  if (panel_page_->owns_list(widget) && index < profile.panels.size()) {
    panel_id_ = profile.panels[index].id;
    follow_panel();
  }
  if (binding_page_->owns_list(widget) && index < profile.bindings.size())
    binding_index_ = target - 1;
  refresh_forms();
  if (cooldown_list) {
    apply_cooldown_group_visibility();
    relayout_main();
  }
  publish_panel_selection();
  preview->redraw();
  menus->update();
}
bool EditorApp::save(const bool with_automation) {
  if (!session.has_document()) {
    report(StatusKind::failure, "No profile is open.");
    return false;
  }
  if (saving_) return false;
  autosave_timer_.cancel();
  saving_ = true;
  if (const auto error = apply_field_buffers(false, {}, false, with_automation)) {
    saving_ = false;
    observed_generation_ = session.edit_generation();
    // Only the automation text is refused, so the main window's own edits still
    // get the autosave that was cancelled above.
    if (error->automation && session.has_unsaved_changes()) (void)flush_autosave();
    report(StatusKind::failure, "Not saved. " + error->message);
    if (error->automation) automation->select_json_error();
    return false;
  }
  session.end_text_edit();
  const auto outcome = session.save([&] {
    return session.document().bundle().items_upgrade_needed ? confirm_items_profile_upgrade()
                                                            : confirm_profile_upgrade();
  });
  saving_ = false;
  observed_generation_ = session.edit_generation();
  if (outcome.saved()) {
    stop_edit_services();
    refresh();
  }
  report(outcome.kind, outcome.text);
  query_status();
  return outcome.saved();
}
void EditorApp::open_first_profile() {
  const auto &store = session.profiles();
  if (!session.has_document() && (!store.profiles.empty() || store.error.empty())) {
    cooldown_id_.clear();
    panel_id_.clear();
    binding_index_ = -1;
    cooldown_groups_shown_ = true;
    cooldown_groups_driven_ = false;
    if (store.profiles.empty()) session.new_profile();
    // An unreadable profile stays closed; choosing its row says why.
    else
      (void)session.open(0);
  }
  refresh();
}

void EditorApp::toggle_profile(const std::size_t row) {
  const auto &rows = session.profiles().profiles;
  if (row >= rows.size()) return;
  // Filling the list again scrolls it to the open profile, which would put
  // another row's check box under the pointer.
  const auto keep_scroll = [this, scrolled = profiles->vposition()] {
    profiles->bottomline(profiles->size()); // the list may have become shorter
    profiles->vposition(std::min(scrolled, profiles->vposition()));
  };
  if (session.current_row() == row) {
    command(EditorCommand::toggle_enabled);
    keep_scroll();
    return;
  }
  const auto outcome =
      session.set_enabled(row, !rows[row].profile.enabled, confirm_profile_upgrade);
  // The open profile may hold typed text that is not in the document yet.
  if (pending_fields())
    fill_lists();
  else
    refresh();
  keep_scroll();
  report(outcome.kind, outcome.text);
  query_status();
}

void EditorApp::close_window() {
  if (!may_leave()) return;
  end_on_window(true);
  if (closing_handler_) closing_handler_();
  if (diagnostics) diagnostics->hide();
  if (tasks_window) tasks_window->hide();
  if (automation) automation->hide();
  // Before the services end: a second start must not raise a window that is
  // about to go.
  window.hide();
  stop_edit_services();
}

bool EditorApp::may_leave(const bool keeps_automation) {
  apply_held_anchors(); // they belong to the profile that is being left
  // Autosave never writes pending automation text, so only the user can decide.
  const bool ask_automation = !keeps_automation && automation && automation->has_pending();
  if (!pending_fields() && !ask_automation && !session.has_unsaved_changes()) return true;
  if (!session.is_draft() && flush_autosave() && !ask_automation) return true;
  autosave_timer_.cancel();
  PromptRequest request;
  request.owner = &window;
  request.title = "Unsaved changes";
  request.text = "This profile has unsaved changes.";
  request.buttons = {"Save", "Discard", "Cancel"};
  const auto decision = run_prompt(request).button;
  if (decision == 0) return save();
  if (decision != 1) return false;
  if (session.is_draft()) {
    session.close_document();
  } else if (pending_fields() || session.has_unsaved_changes()) {
    if (const auto error = session.open_path(session.document().path())) {
      report(StatusKind::failure, "Could not discard safely: " + *error);
      return false;
    }
  }
  if (automation) automation->discard_pending();
  discard_fields();
  return true;
}
void EditorApp::changed(const std::optional<std::string> &error) {
  if (error) {
    report(StatusKind::failure, "Not changed: " + *error);
    return;
  }
  refresh();
  report(StatusKind::information, edit_status(), StatusVoice::silent);
}

bool EditorApp::command_enabled(const EditorCommand action) const {
  return layerc::editor::command_enabled(*this, action);
}

void EditorApp::command(const EditorCommand action) {
  // A queued button callback can outlive its selection or visible fields.
  // Recheck the same preconditions as the menu before using those inputs.
  if (action == EditorCommand::delete_cooldown || action == EditorCommand::add_keyboard ||
      action == EditorCommand::add_mouse || action == EditorCommand::delete_binding) {
    run_command(*this, action);
    return;
  }
  // Other buttons provide their own rejection messages.
  command_spec(action).run(*this);
}

bool confirm_items_profile_upgrade() {
  return confirm_prompt(nullptr, "Upgrade profile",
                        "Saving adds overlay items or active durations (profile schema 5).\n"
                        "LayerC versions before 2.7 cannot open the saved profile.",
                        "Upgrade");
}
bool confirm_profile_upgrade() {
  return confirm_prompt(nullptr, "Upgrade profile",
                        "Upgrade this legacy profile to the current format?\n"
                        "Older LayerC versions may no longer read it.",
                        "Upgrade");
}
} // namespace layerc::editor
