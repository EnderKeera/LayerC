// Deterministic tests of the actual FLTK frontend, not native-input evidence.
// All writes/control attempts are in private fixtures. Native ATK tree
// regressions live in this target; remote AT-SPI behaviour is covered by the
// disposable GUI walkthrough.
#include "linux_editor_widget_fixture.hpp"
#include "a11y/fltk_semantics.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>
#include "layerc/core/types.hpp"
#include "kit/metrics.hpp"
#include "platform/hid_binding_capture.hpp"
#include "profile_mutations.hpp"

void linux_editor_accessibility_tree_rows();
void scale_change_restores_minimum_window();
void drafts_ask_before_every_way_out();
void linux_editor_accessibility_descriptions();
void linux_editor_accessibility_hint_and_names();
void linux_editor_accessibility_color_names();
void linux_editor_accessibility_announcements();
void linux_editor_accessibility_popup_focus_events();
void linux_editor_number_field_value();
void linux_editor_accessibility_keeps_fltk_file_chooser();
void linux_editor_review_regressions();
void linux_editor_empty_state_contracts();
void linux_editor_inactive_rgb_matches_fltk();
void linux_editor_preview_caption_uses_preview_ink();
void linux_editor_shortcuts_columns();
void linux_editor_diagnostic_text_contracts();
void linux_editor_command_registry_contracts();
void linux_editor_page_lists_clear_without_document();
void linux_editor_semantic_row_extents();
void keyed_row_replacement();
void linux_editor_cooldown_group_dialog_transactions();
void linux_editor_export_profile_checklist();
void linux_editor_system_theme_restores_tab_class_colors();
void tasks_double_click_runs_requested_action();
void tasks_calibrate_button_uses_selected_task();
void decide_pick_rules();
void panel_contrast_line_follows_colors();
#ifdef _WIN32
void task_at_screen_point_maps_fixture_window();
void tasks_picker_restores_capture();
void tasks_pick_needs_capture_watch();
void tasks_pick_loss_and_keys();
#endif
void linux_editor_field_error_contracts();
void linux_editor_pending_automation_status_contracts();
void binding_transactions();
void application_transactions();
void match_round_trips();
void diagnostics_summary_raw_and_retry();
void visual_status_shows_with_layerd_status();
void appearance_checks_diagnostics_both_modes();
void automation_validate_json_is_a_dry_run();
void linux_editor_calibration_layout_contracts();
void linux_editor_black_accent_dialog_contracts();
void linux_editor_appearance_preview_hit_map();
void linux_editor_appearance_contrast_floor_dialog();
void linux_editor_appearance_painted_pairs_dialog();
void linux_editor_fixed_painters_in_real_tree();
void linux_editor_fixed_ink_appearance_dialog();
void linux_editor_main_window_text_and_tab_labels();
void linux_editor_text_views_fit_content();
void linux_editor_empty_automation_simulator_ready();
void linux_editor_steady_timeout();
void steady_wake_delivers_on_monotonic_deadline();
void steady_timeout_default_uses_monotonic_wake();
void linux_editor_autosave_steady_deadline();
void linux_editor_playback_steady_deadline();
void steady_wake_refuses_without_wall_clock_fallback();
void linux_fd_range_refuses_unwatchable_descriptors();
void steady_timeout_retries_refused_wakes();
void steady_timer_retry_keeps_loop_idle();
void editor_reports_refused_timers_once();
void editor_drops_queued_timer_reports_on_teardown();
void steady_timers_wait_out_native_modal_loops();
void linux_editor_empty_template_apply_is_not_an_edit();
void linux_editor_typed_item_controls();
void linux_editor_panel_item_menu_commands();
void panel_item_context_menu_contracts();
void linux_editor_item_preview_and_active_duration();
void linux_editor_design_system_paint_contracts();
void linux_editor_design_system_tab_and_glyph_contracts();

namespace {
void empty_draft_save_and_reopen() {
  Fixture fixture;
  editor::EditorApp app;
  show(app);
  app.session.close_document();
  app.refresh();
  expect(!editor::EditorAppTestAccess::name(app)->active(),
         "no open profile deactivates the name field");
  auto &window = editor::EditorAppTestAccess::window(app);
  for (const auto &[label, name, text] : {std::tuple{"+", "New profile", "New profile (Ctrl+N)"},
                                          std::tuple{"−", "Delete profile", "Delete profile"}}) {
    auto *button = find_button(window, label);
    expect(button && button->tooltip() && std::string_view(button->tooltip()) == text &&
               editor::accessibility::accessible_name(*button) == std::string(name) &&
               editor::a11y::description({button, editor::a11y::TargetKind::widget}) ==
                   (std::string_view(name) == text ? "" : text),
           "a symbol button has a spoken name, and a tooltip that says more is its description");
  }
  auto *duration = editor::EditorAppTestAccess::duration(app);
  constexpr std::string_view hint = "Up / Down or the mouse wheel step 0.1 s (Shift: 1 s)";
  if (expect(duration, "the Duration field exists before a profile is opened"))
    expect(duration->tooltip() && duration->tooltip() == hint &&
               editor::a11y::description({duration, editor::a11y::TargetKind::widget}) == hint,
           "Duration advertises its numeric stepping keys on both platforms");
  app.command(editor::EditorCommand::new_profile);
  expect(app.session.is_draft() && editor::EditorAppTestAccess::name(app)->active(),
         "New enables the draft controls");
  editor::EditorAppTestAccess::name(app)->value("Widget draft");
  app.field_changed(editor::EditorAppTestAccess::name(app));
  expect(!app.save() && !std::filesystem::exists(fixture.path),
         "an unmatched draft fails visibly without writing");
  editor::EditorAppTestAccess::application(app)->value("widget.exe");
  app.field_changed(editor::EditorAppTestAccess::application(app));
  expect(app.save() && !app.session.has_unsaved_changes(),
         "explicit Save commits the accepted draft");
  const auto path = app.session.document().path();
  expect(std::string(editor::EditorAppTestAccess::status(app)->value())
                 .find("LayerD is not running") != std::string::npos,
         "the durable Save separately reports the private daemon absent");
  expect(!app.session.open_path(path) && app.session.document().profile().name == "Widget draft",
         "the saved draft reopens with the accepted fields");
  editor::EditorAppTestAccess::window(app).hide();
}
void text_history_and_invalid_navigation() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  const auto original = app.session.document().profile().name;
  auto *id = editor::EditorAppTestAccess::profile_id(app);
  if (!expect(id != nullptr, "Profile ID field exists")) return;
  expect((id->readonly() != 0) != editor::windows_editor_keys &&
             std::string_view(id->value()) == app.session.document().profile().id,
         "profile identity identifies even same-name imports and is editable only on Windows");
  editor::EditorAppTestAccess::name(app)->value("First");
  app.field_changed(editor::EditorAppTestAccess::name(app));
  editor::EditorAppTestAccess::name(app)->value("First edited");
  app.field_changed(editor::EditorAppTestAccess::name(app));
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile().name == original, "one Undo restores coalesced typing");
  app.command(editor::EditorCommand::redo);
  expect(app.session.document().profile().name == "First edited", "Redo restores accepted typing");
  tab(app, editor::EditorAppTestAccess::cooldown_tab(app));
  const auto duration = app.session.document().profile().cooldowns.front().duration;
  editor::EditorAppTestAccess::duration(app)->value("nan");
  app.field_changed(editor::EditorAppTestAccess::duration(app));
  expect(std::string_view(editor::EditorAppTestAccess::status(app)->value())
                 .starts_with("Not autosaved — finish the invalid field.") &&
             app.session.document().profile().cooldowns.front().duration == duration,
         "invalid numeric text stays visible without modifying accepted data");
  tab(app, editor::EditorAppTestAccess::panel_tab(app));
  expect(std::string(editor::EditorAppTestAccess::duration(app)->value()) == "nan",
         "navigation cannot silently discard an invalid field buffer");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile().cooldowns.front().duration == duration &&
             std::string(editor::EditorAppTestAccess::duration(app)->value()) != "nan",
         "Undo explicitly discards the locally invalid field");
  editor::EditorAppTestAccess::window(app).hide();
}
void cooldowns_bindings_and_panels() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.set_advanced_shown(false);
  tab(app, editor::EditorAppTestAccess::cooldown_tab(app));
  const auto count = app.session.document().profile().cooldowns.size();
  app.command(editor::EditorCommand::add_cooldown);
  expect(app.session.document().profile().cooldowns.size() == count + 1,
         "Add cooldown edits the accepted document");
  editor::EditorAppTestAccess::cooldown_name(app)->value("A/B & Unicode Δ");
  app.field_changed(editor::EditorAppTestAccess::cooldown_name(app));
  editor::EditorAppTestAccess::charges(app)->value("2");
  app.field_changed(editor::EditorAppTestAccess::charges(app));
  editor::EditorAppTestAccess::recovery(app)->value(1);
  app.field_changed(editor::EditorAppTestAccess::recovery(app));
  expect(app.session.document().profile().cooldowns.back().name == "A/B & Unicode Δ" &&
             app.session.document().profile().cooldowns.back().max_charges == 2,
         "cooldown text and charge/recovery fields are applied");
  expect(std::string_view(editor::EditorAppTestAccess::cooldown_id_output(app)->value()) ==
                 app.session.document().profile().cooldowns.back().id &&
             std::string_view(editor::EditorAppTestAccess::groups_output(app)->value()) == "None",
         "the selected cooldown shows its ID and no groups");
  expect(!editor::EditorAppTestAccess::cooldown_id_output(app)->visible() &&
             !editor::EditorAppTestAccess::groups_output(app)->visible() &&
             (!editor::EditorAppTestAccess::capture_hid_button(app) ||
              !editor::EditorAppTestAccess::capture_hid_button(app)->visible()),
         "advanced cooldown outputs and HID capture stay hidden until advanced view");
  const auto &added = app.session.document().profile().bindings.back();
  expect(added.cooldown_id == app.session.document().profile().cooldowns.back().id &&
             editor::EditorAppTestAccess::binding_output(app)->value() ==
                 editor::chord_label(added.chord, app.session.document().profile()),
         "a newly added cooldown shows its own key in its Binding output");
  tab(app, editor::EditorAppTestAccess::binding_tab(app));
  const auto binding_count = app.session.document().profile().bindings.size();
  editor::EditorAppTestAccess::key_code(app)->value("18");
  app.command(editor::EditorCommand::add_keyboard);
  editor::EditorAppTestAccess::mouse_button(app)->value(5);
  app.command(editor::EditorCommand::add_mouse);
  const auto &bindings = app.session.document().profile().bindings;
  expect(bindings.size() == binding_count + 2 &&
             bindings[binding_count].cooldown_id ==
                 app.session.document().profile().cooldowns.back().id &&
             bindings.back().chord.tokens.front().code == 6,
         "keyboard and wheel choices bind the selected cooldown with their real profile tokens");
  tab(app, editor::EditorAppTestAccess::panel_tab(app));
  const auto panel_count = app.session.document().profile().panels.size();
  app.command(editor::EditorCommand::add_panel);
  editor::EditorAppTestAccess::anchor_x(app)->value("0.25");
  app.field_changed(editor::EditorAppTestAccess::anchor_x(app));
  editor::EditorAppTestAccess::fill(app)->value("#123456");
  app.field_changed(editor::EditorAppTestAccess::fill(app));
  expect(app.session.document().profile().panels.size() == panel_count + 1 &&
             app.session.document().profile().panels.back().anchor_x == .25 &&
             app.session.document().profile().panels.back().bar.fill_color == 0x123456,
         "panel creation, local placement and color controls use accepted edits");
  editor::EditorAppTestAccess::fill(app)->value("not-a-color");
  app.field_changed(editor::EditorAppTestAccess::fill(app));
  expect(!app.save() &&
             std::string(editor::EditorAppTestAccess::fill(app)->value()) == "not-a-color",
         "Save refuses an invalid panel color and retains the field buffer");
  editor::EditorAppTestAccess::window(app).hide();
}
void invalid_selection_and_close() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  using Access = editor::EditorAppTestAccess;
  app.command(editor::EditorCommand::add_cooldown);
  auto *list = Access::cooldowns(app);
  if (!expect(list && list->value() == 2, "the added cooldown is selected")) return;
  auto *duration = Access::duration(app);
  duration->value("unfinished");
  app.field_changed(duration);
  const auto generation = app.session.edit_generation();
  const auto disk = layerc::test::read_file(fixture.path);
  const auto unchanged = [&] {
    return list->value() == 2 && std::string_view(duration->value()) == "unfinished" &&
           Access::pending(app) && app.session.edit_generation() == generation &&
           app.session.can_undo() && !app.session.can_redo() &&
           layerc::test::read_file(fixture.path) == disk;
  };
  list->value(1);
  list->do_callback();
  expect(unchanged(), "failed selection restores the row without losing the edit");
  Answer cancel("Cancel");
  app.close_window();
  expect(cancel.delivered() && Access::window(app).shown() && unchanged(),
         "canceling close keeps the edit, selection, history and stored bytes");
  Access::window(app).hide();
}

void dirty_cancel_discard_and_delete() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  editor::EditorAppTestAccess::name(app)->value("Unsaved");
  app.field_changed(editor::EditorAppTestAccess::name(app));
  // A valid pending edit now autosaves on leave. Invalid field buffers still
  // require Cancel/Discard/Save and may never publish the accepted draft.
  editor::EditorAppTestAccess::name(app)->value("");
  app.field_changed(editor::EditorAppTestAccess::name(app));
  const auto before = layerc::test::read_file(fixture.path);
  {
    Answer answer("Cancel");
    expect(!app.may_leave(), "Cancel blocks leaving the dirty profile");
    expect(answer.delivered() && answer.title() == "Unsaved changes",
           "Cancel was delivered to the titled unsaved-changes dialog");
  }
  expect(app.session.document().profile().name == "Unsaved" &&
             layerc::test::read_file(fixture.path) == before,
         "cancel keeps accepted edits and the disk unchanged");
  {
    Answer answer("Discard");
    expect(app.may_leave(), "Discard reloads the saved document");
    expect(answer.delivered() && answer.title() == "Unsaved changes",
           "Discard was delivered to the titled unsaved-changes dialog");
  }
  expect(!app.session.has_unsaved_changes() && layerc::test::read_file(fixture.path) == before,
         "discarding an edit never writes the store");
  {
    Answer answer("Cancel");
    app.command(editor::EditorCommand::delete_profile);
    expect(answer.delivered() && answer.title() == "Delete profile" &&
               std::filesystem::exists(fixture.path),
           "canceled deletion leaves the profile on disk");
  }
  {
    Answer answer("Delete");
    app.command(editor::EditorCommand::delete_profile);
    expect(answer.delivered() && answer.title() == "Delete profile" &&
               !std::filesystem::exists(fixture.path) && app.session.is_draft(),
           "confirmed deletion uses the real profile transaction");
  }
  editor::EditorAppTestAccess::window(app).hide();
}
void capture_cancel_and_small_window() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  tab(app, editor::EditorAppTestAccess::cooldown_tab(app));
  if (auto *capture = editor::EditorAppTestAccess::capture_key_button(app)) {
    const auto described = editor::a11y::description({capture, editor::a11y::TargetKind::widget});
    expect(described.starts_with("Press the key or chord that starts this cooldown. ") &&
               described.find("Capture reads only events in its focused editor dialog.") !=
                   std::string::npos,
           "the capture tooltip and its note are both the accessible description");
  } else {
    expect(false, "the binding capture button exists");
  }
  const auto before = app.session.document().profile();
  {
    Answer answer("Cancel");
    app.command(editor::EditorCommand::capture_binding);
    expect(answer.delivered(), "focused capture opens its owned cancelable dialog");
  }
  expect(app.session.document().profile() == before, "canceled capture changes no binding");
  editor::EditorAppTestAccess::window(app).size(640, 480);
  Fl::check();
  expect(editor::EditorAppTestAccess::content(app)->w() > 0 &&
             editor::EditorAppTestAccess::content(app)->h() > 0 &&
             editor::EditorAppTestAccess::status(app)->w() > 0 &&
             editor::EditorAppTestAccess::panel_name(app)->w() > 0 &&
             editor::EditorAppTestAccess::panel_name(app)->x() +
                     editor::EditorAppTestAccess::panel_name(app)->w() <=
                 editor::EditorAppTestAccess::panel_tab(app)->x() +
                     editor::EditorAppTestAccess::panel_tab(app)->w(),
         "a small viewport scrolls intact forms rather than squeezing them into overlap");
  editor::EditorAppTestAccess::content(app)->scroll_to(0, 300);
  Fl::check();
  expect(editor::EditorAppTestAccess::content(app)->yposition() > 0,
         "the small viewport exposes the bottom status area by scrolling");
  for (auto *page : {editor::EditorAppTestAccess::visual(app)->group()}) {
    editor::EditorAppTestAccess::content(app)->scroll_to(100, 250);
    tab(app, page);
    Fl::check();
    auto *first = page->child(0);
    expect(first == nullptr || (first->x() >= page->x() && first->y() >= page->y() &&
                                first->x() + first->w() <= page->x() + page->w() &&
                                first->y() + first->h() <= page->y() + page->h()),
           "lazy tab controls keep their authored position within an already-scrolled page");
  }
  editor::EditorAppTestAccess::window(app).hide();
}
const Fl_Menu_Item &menu_item(Fl_Menu_ &menu, const char *path) {
  const auto *item = menu.find_item(path);
  expect(item != nullptr, "the actual menu contains the command");
  return *item;
}
void activate_menu(Fl_Menu_ &menu, const char *path) {
  const auto item = menu_item(menu, path);
  item.do_callback(&menu);
}
void hidden_binding_and_last_cooldown_commands() {
  using Access = editor::EditorAppTestAccess;
  using Command = editor::EditorCommand;
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  const bool advanced = app.advanced_shown();
  auto &menus = *Access::menus(app);
  auto &bar = menus.bar();
  const auto before = app.session.document().profile();
  const auto generation = app.session.edit_generation();
  const auto disk = layerc::test::read_file(fixture.path);
  const auto blocked = [&](Command command) {
    const auto path = editor::command_spec(command).menu_path;
    const int index = bar.find_index(path);
    expect(
        index >= 0 && !menu_item(bar, path).active() && !app.command_enabled(command) &&
            !editor::a11y::description({&bar, editor::a11y::TargetKind::menu_item, index}).empty(),
        std::string(path) + " is disabled with an accessible reason");
    activate_menu(bar, path);
    app.command(command);
  };
  app.set_advanced_shown(false);
  {
    Answer cancel("Cancel");
    blocked(Command::delete_cooldown);
    expect(!cancel.delivered() && !Access::remove_cooldown(app)->active(),
           "no confirmation is offered for the last cooldown");
  }
  blocked(Command::add_keyboard);
  blocked(Command::add_mouse);
  expect(menus.shortcut('3', FL_CTRL) && Fl::focus() == Access::capture_key_button(app) &&
             app.command_enabled(Command::capture_binding),
         "Ctrl+3 focuses Capture key when advanced settings are hidden");
  app.set_advanced_shown(true);
  Access::key_code(app)->value("43");
  Access::mouse_button(app)->value(5);
  auto *bindings = Access::bindings(app);
  bindings->value(1);
  app.selection_changed(bindings);
  expect(app.command_enabled(Command::delete_binding), "the visible binding can be removed");
  app.set_advanced_shown(false);
  blocked(Command::delete_binding);
  blocked(Command::add_keyboard);
  blocked(Command::add_mouse);
  app.set_advanced_shown(true);
  app.panel_item_noncooldown_selected();
  blocked(Command::delete_binding);
  blocked(Command::add_keyboard);
  blocked(Command::add_mouse);
  activate_menu(bar, "&Edit/Re&name cooldown");
  expect(Access::cooldown_name(app)->visible_r() && Fl::focus() == Access::cooldown_name(app),
         "Rename restores hidden fields and focuses the selected cooldown");
  app.panel_item_noncooldown_selected();
  Fl::focus(Access::panels(app));
  expect(menus.shortcut(FL_F + 2, 0) && Fl::focus() == Access::cooldown_name(app) &&
             Access::cooldown_name(app)->visible_r(),
         "F2 also restores and focuses the hidden cooldown name");
  expect(app.session.document().profile() == before &&
             app.session.edit_generation() == generation && !app.session.can_undo() && disk &&
             layerc::test::read_file(fixture.path) == disk,
         "hidden and last-row commands change no history, generation or stored data");
  app.set_advanced_shown(advanced);
  Access::window(app).hide();
}
void menus_follow_document_history_and_context() {
  Fixture fixture;
  editor::EditorApp app;
  show(app);
  app.session.close_document();
  app.refresh();
  auto &bar = editor::EditorAppTestAccess::menus(app)->bar();
  expect(menu_item(bar, "&File/&New profile").active() && !menu_item(bar, "&File/&Save").active() &&
             !menu_item(bar, "&File/De&lete profile...").active() &&
             !menu_item(bar, "&Edit/&Undo").active(),
         "no open profile enables New but not document/history commands");
  activate_menu(bar, "&File/&Save");
  expect(!app.session.has_document(), "even a direct disabled callback cannot create a document");
  activate_menu(bar, "&File/&New profile");
  expect(app.session.is_draft() && menu_item(bar, "&File/De&lete profile...").active(),
         "New routes through the session model and its draft can be discarded");
  editor::EditorAppTestAccess::application(app)->value("menu.exe");
  app.field_changed(editor::EditorAppTestAccess::application(app));
  activate_menu(bar, "&File/&Save");
  expect(!app.session.is_draft() && !app.session.has_unsaved_changes() &&
             menu_item(bar, "&File/De&lete profile...").active(),
         "menu Save durably publishes the draft");
  const auto original = app.session.document().profile().name;
  editor::EditorAppTestAccess::name(app)->value("Menu edit");
  app.field_changed(editor::EditorAppTestAccess::name(app));
  expect(menu_item(bar, "&Edit/&Undo").active(), "accepted text updates menu history state");
  activate_menu(bar, "&Edit/&Undo");
  expect(app.session.document().profile().name == original &&
             menu_item(bar, "&Edit/&Redo").active(),
         "menu Undo restores data and enables Redo");
  activate_menu(bar, "&Edit/&Redo");
  expect(app.session.document().profile().name == "Menu edit",
         "menu Redo restores the accepted edit");
  Fl_Menu_Button context(0, 0, 0, 0);
  const auto before = app.session.document().profile();
  editor::EditorAppTestAccess::menus(app)->configure_context(
      context, editor::EditorMenuContext::profiles, false);
  std::vector<std::string> empty_rows;
  for (int i = 0; i + 1 < context.size(); ++i)
    empty_rows.emplace_back(context.menu()[i].label() ? context.menu()[i].label() : "");
  expect(empty_rows == std::vector<std::string>{"&New profile", "&Import pack or JSON..."} &&
             menu_item(context, "&New profile").active() &&
             menu_item(context, "&Import pack or JSON...").active() &&
             context.find_item("&Duplicate") == nullptr &&
             app.session.document().profile() == before && !app.session.is_draft(),
         "empty-area context offers exactly New profile and Import, with no Duplicate");
  editor::EditorAppTestAccess::menus(app)->configure_context(
      context, editor::EditorMenuContext::profiles, true);
  const bool profile_on = app.session.document().profile().enabled;
  expect(menu_item(context, "&Duplicate").active() && menu_item(context, "R&ename").active() &&
             menu_item(context, profile_on ? "Turn &off" : "Turn &on").active() &&
             menu_item(context, "De&lete...").active() &&
             menu_item(context, "&Duplicate").shortcut() ==
                 (editor::windows_editor_keys ? 0 : (FL_CTRL | 'd')) &&
             menu_item(context, "R&ename").shortcut() == FL_F + 2 &&
             menu_item(context, "De&lete...").shortcut() ==
                 (editor::windows_editor_keys ? FL_Delete : 0),
         "selected-row context enables its own commands with F2/Delete shown");
  expect((menu_item(context, "De&lete...").flags & FL_MENU_DIVIDER) &&
             (menu_item(context, "&Save").flags & FL_MENU_DIVIDER),
         "profile context separates row actions, Save and transfers");
  // The row is the object, so its commands drop the noun, and they are the bar's
  // whole group in the bar's order.
  const auto rows_of = [&](const editor::EditorMenuContext list) {
    editor::EditorAppTestAccess::menus(app)->configure_context(context, list, true);
    std::vector<std::string> rows;
    std::string keys;
    for (int i = 0; i + 1 < context.size(); ++i) {
      const std::string label = context.menu()[i].label() ? context.menu()[i].label() : "";
      const auto key = Fl_Widget::label_shortcut(label.c_str());
      expect(key != 0 && keys.find(static_cast<char>(key)) == std::string::npos,
             "a context menu row has its own access key: " + label);
      keys += static_cast<char>(key);
      rows.push_back(label);
      std::erase(rows.back(), '&');
    }
    return rows;
  };
  expect(rows_of(editor::EditorMenuContext::panels) ==
             std::vector<std::string>{"Add", "Remove...", "Choose colors...", "Position on window"},
         "a panel offers every command of Edit > Panels, without the noun");
  std::vector<std::string> binding_rows{"Add key", "Add mouse", "Capture key...", "Remove"};
  if (editor::hid_binding_capture_available())
    binding_rows.insert(binding_rows.end() - 1, "HID binding...");
  expect(rows_of(editor::EditorMenuContext::bindings) == binding_rows,
         "a binding offers every command of Edit > Bindings, without the noun");
  editor::EditorAppTestAccess::menus(app)->configure_context(
      context, editor::EditorMenuContext::profiles, true);
  Fl::focus(editor::EditorAppTestAccess::cooldown_name(app));
  activate_menu(context, "R&ename");
  {
    auto *name = editor::EditorAppTestAccess::name(app);
    expect(Fl::focus() == name && name->size() > 0 && name->insert_position() == name->size() &&
               name->mark() == 0,
           "profile Rename targets the name field without relying on prior focus");
  }
  {
    Answer answer("Cancel");
    activate_menu(context, "De&lete...");
    expect(answer.delivered() && std::filesystem::exists(app.session.document().path()),
           "menu deletion obeys dirty-cancel and preserves the store");
  }
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('2', FL_CTRL),
         "Ctrl+2 focuses the cooldowns page through the shortcut");
  const bool advanced = app.advanced_shown();
  app.set_advanced_shown(true);
  expect(menu_item(bar, "&Edit/Bindin&gs/Add &mouse").active(), "test a visible binding chooser");
  const auto generation = app.session.edit_generation();
  const auto stored = layerc::test::read_file(app.session.document().path());
  editor::EditorAppTestAccess::duration(app)->value("nan");
  app.field_changed(editor::EditorAppTestAccess::duration(app));
  activate_menu(bar, "&Edit/Bindin&gs/Add &mouse");
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('4', FL_CTRL),
         "Ctrl+4 focuses the panels page through the shortcut");
  expect(std::string_view(editor::EditorAppTestAccess::duration(app)->value()) == "nan" &&
             editor::EditorAppTestAccess::pending(app) &&
             generation == app.session.edit_generation() &&
             layerc::test::read_file(app.session.document().path()) == stored,
         "menu binding and navigation preserve invalid input, history and stored bytes");
  activate_menu(bar, "&Edit/&Undo");
  expect(std::string(editor::EditorAppTestAccess::duration(app)->value()) != "nan",
         "menu Undo explicitly discards invalid text");
  app.set_advanced_shown(advanced);
  editor::EditorAppTestAccess::window(app).hide();
}
void context_rows_and_fixed_menu_geometry() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  auto *list = dynamic_cast<editor::ContextBrowser *>(editor::EditorAppTestAccess::profiles(app));
  if (!expect(list != nullptr, "profiles use a context browser") || !list) return;
  expect(list->row_at(list->x() + 10, list->y() + 10) == 1 &&
             list->row_at(list->x() + 10, list->y() + list->h() - 10) == 0,
         "FLTK row bounds distinguish a real row from empty list space");
  const auto row = list->row_bounds(1);
  expect(row && row->height > 0 && row->height < list->h() &&
             row->contains(list->x() + 10, list->y() + 10) && !list->row_bounds(list->size() + 1),
         "accessible row extents are one visible row, not the whole browser");
  auto *content = editor::EditorAppTestAccess::content(app);
  const auto inside = [&](Fl_Group *group) {
    return group && std::string(group->label()).empty() && group->x() >= content->x() &&
           group->y() >= content->y() && group->x() + group->w() <= content->x() + content->w();
  };
  const auto overlaps = [](Fl_Group *a, Fl_Group *b) {
    return a->x() < b->x() + b->w() && b->x() < a->x() + a->w() && a->y() < b->y() + b->h() &&
           b->y() < a->y() + a->h();
  };
  auto *profile_group = editor::EditorAppTestAccess::profile_tab(app);
  auto *cooldown_group = editor::EditorAppTestAccess::cooldown_tab(app);
  auto *panel_group = editor::EditorAppTestAccess::panel_tab(app);
  expect(inside(profile_group) && inside(cooldown_group) && inside(panel_group) &&
             !overlaps(profile_group, cooldown_group) && !overlaps(profile_group, panel_group) &&
             !overlaps(cooldown_group, panel_group),
         "page groups lie inside the content with empty labels and no overlap");
  auto &bar = editor::EditorAppTestAccess::menus(app)->bar();
  auto &window = editor::EditorAppTestAccess::window(app);
  // The basic controls fit a window this short; the advanced ones scroll.
  app.set_advanced_shown(true);
  const int width = editor::kit::scaled(1000);
  const int height = editor::kit::scaled(600);
  window.size(width, height);
  expect(window.w() == width && window.h() == height,
         "a user resize lays out the viewport without expanding it again");
  Fl::check();
  expect(content->scrollbar.visible(), "a short viewport scrolls to the remaining controls");
  app.command(editor::EditorCommand::profile_page);
  Fl::check();
  auto *field = Fl::focus();
  if (expect(field && profile_group->contains(field), "View Profile focuses a profile field")) {
    content->scroll_to(0, editor::kit::scaled(200));
    Fl::check();
    expect(Fl::focus() == field && field->y() < content->y(),
           "manual scrolling can hide the focused field");
    app.command(editor::EditorCommand::profile_page);
    expect(Fl::focus() == field && field->y() >= content->y() &&
               field->y() + field->h() <= content->y() + content->h(),
           "repeating View Profile reveals the already-focused field");
    expect(content->yposition() == 0,
           "View Profile returns to the top, with the headings and preview button above the field");
    app.command(editor::EditorCommand::panel_page);
    Fl::check();
    content->scroll_to(0, editor::kit::scaled(200));
    Fl::check();
    expect(content->yposition() > 0 && Fl::focus() != field,
           "the focus is in the panels, below the top");
    app.command(editor::EditorCommand::profile_page);
    Fl::check();
    expect(content->yposition() == 0 && Fl::focus() == field,
           "View Profile returns to the top from another group, and following the focus keeps it "
           "there");
  }
  const auto content_meets_strip = [&] {
    const auto *strip = editor::EditorAppTestAccess::status(app);
    return content->y() + content->h() <= strip->y() && strip->y() + strip->h() == window.h() &&
           strip->h() == editor::kit::metric(editor::kit::Metric::status_strip);
  };
  const int bar_y = bar.y();
  expect(bar_y == 0 && bar.y() == 0 && bar.h() == editor::EditorMenus::bar_height() &&
             bar.h() == editor::kit::metric(editor::kit::Metric::status_strip) &&
             bar.w() == editor::EditorAppTestAccess::window(app).w() &&
             editor::EditorAppTestAccess::content(app)->y() == bar.h() &&
             editor::EditorAppTestAccess::content(app)->h() > 0 && content_meets_strip(),
         "the menu and the status strip stay fixed around the small scrolling viewport");
  {
    const int original_body = editor::kit::body();
    const auto bar_at_body = [&](const int body) {
      editor::kit::set_body(body);
      app.relayout_main();
      Fl::check();
      return bar.h() == editor::kit::metric_at(editor::kit::Metric::status_strip, body) &&
             bar.h() == editor::EditorMenus::bar_height() &&
             editor::EditorAppTestAccess::content(app)->y() == bar.h() && content_meets_strip();
    };
    expect(bar_at_body(12), "menu bar height is the status strip at body 12");
    expect(bar_at_body(14), "menu bar height is the status strip at body 14");
    editor::kit::set_body(original_body);
    app.relayout_main();
    Fl::check();
  }
  expect(core::overlay_palette.edit_selection == 0xE0A15AU &&
             core::overlay_metrics.edit_selection_width == 2,
         "edit selection outline keeps the renderer colour and width");
  Fl_Menu_Button context(0, 0, 0, 0);
  editor::EditorAppTestAccess::menus(app)->configure_context(
      context, editor::EditorMenuContext::cooldowns, false);
  const auto stale_profile = app.session.document().profile();
  expect(menu_item(context, "&Add").active() && !menu_item(context, "Re&move...").active() &&
             !menu_item(context, "Dupli&cate").active(),
         "empty cooldown context permits Add but not removal or duplication of a previous row");
  activate_menu(context, "Dupli&cate");
  expect(app.session.document().profile() == stale_profile,
         "a disabled empty-area callback cannot duplicate the previous selection");
  editor::EditorAppTestAccess::menus(app)->configure_context(
      context, editor::EditorMenuContext::cooldowns, true);
  expect(menu_item(context, "&Add").active() && menu_item(context, "Dupli&cate").active() &&
             menu_item(context, "Re&name").active() && !menu_item(context, "Re&move...").active() &&
             menu_item(context, "Edit gr&oups...").active() &&
             menu_item(context, "Dupli&cate").shortcut() ==
                 (editor::windows_editor_keys ? (FL_CTRL | 'd') : 0) &&
             menu_item(context, "Re&name").shortcut() == FL_F + 2 &&
             menu_item(context, "Re&move...").shortcut() ==
                 (editor::windows_editor_keys ? FL_Delete : 0),
         "selected last cooldown shows F2/Delete but cannot be removed");
  const auto before = app.session.document().profile().cooldowns.size();
  activate_menu(context, "&Add");
  expect(app.session.document().profile().cooldowns.size() == before + 1,
         "context Add uses the same validated command as the button");
  editor::EditorAppTestAccess::menus(app)->configure_context(
      context, editor::EditorMenuContext::cooldowns, true);
  expect(menu_item(context, "Re&move...").active() &&
             menu_item(bar, "&Edit/Re&move cooldown...").active() &&
             editor::EditorAppTestAccess::remove_cooldown(app)->active(),
         "adding a second cooldown enables removal everywhere");
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('2', FL_CTRL),
         "Ctrl+2 shows the cooldowns page before Rename");
  Fl::focus(editor::EditorAppTestAccess::name(app));
  activate_menu(context, "Re&name");
  {
    auto *cooldown_name = editor::EditorAppTestAccess::cooldown_name(app);
    expect(Fl::focus() == cooldown_name && cooldown_name->size() > 0 &&
               cooldown_name->insert_position() == cooldown_name->size() &&
               cooldown_name->mark() == 0,
           "cooldown Rename targets the cooldown name without relying on prior focus");
  }
  editor::EditorAppTestAccess::window(app).hide();
}
void document_shortcuts_and_native_text_keys() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  const auto original = app.session.document().profile().name;
  Fl::focus(editor::EditorAppTestAccess::name(app));
  editor::EditorAppTestAccess::name(app)->value("Shortcut edit");
  app.field_changed(editor::EditorAppTestAccess::name(app));
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('z', FL_CTRL) &&
             app.session.document().profile().name == original,
         "document Ctrl+Z uses accepted history with a text field focused");
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('Z', FL_CTRL | FL_SHIFT) &&
             app.session.document().profile().name == "Shortcut edit",
         "Ctrl+Shift+Z restores the accepted document, not a widget-only buffer");
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('z', FL_CTRL) &&
             editor::EditorAppTestAccess::menus(app)->shortcut('y', FL_CTRL) &&
             app.session.document().profile().name == "Shortcut edit",
         "Ctrl+Y redoes like the Windows editor");
  expect(!editor::EditorAppTestAccess::menus(app)->shortcut('a', FL_CTRL) &&
             !editor::EditorAppTestAccess::menus(app)->shortcut('c', FL_CTRL) &&
             !editor::EditorAppTestAccess::menus(app)->shortcut('v', FL_CTRL) &&
             !editor::EditorAppTestAccess::menus(app)->shortcut('e', FL_CTRL) &&
             !editor::EditorAppTestAccess::menus(app)->shortcut('z', FL_CTRL | FL_ALT),
         "native select/copy/paste/end and unmatched modifier combinations are not intercepted");
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('s', FL_CTRL) &&
             !app.session.has_unsaved_changes() &&
             layerc::test::read_file(fixture.path).value_or("").find("Shortcut edit") !=
                 std::string::npos,
         "the shared shortcut dispatcher durably saves accepted edits");
  editor::EditorAppTestAccess::window(app).hide();
}
void document_f2_selects_name_fields() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  using Access = editor::EditorAppTestAccess;
  auto *menus = Access::menus(app);
  auto *cooldown_name = Access::cooldown_name(app);
  auto *name = Access::name(app);
  const auto fully_selected = [](Fl_Input *field) {
    return field && Fl::focus() == field && field->insert_position() == field->size() &&
           field->size() > 0 && field->mark() == 0;
  };
  (void)menus->shortcut('2', FL_CTRL);
  (void)menus->shortcut(FL_F + 2, 0);
  expect(fully_selected(cooldown_name),
         "Ctrl+2 then F2 focuses the cooldown name with its full text selected");
  const int selected = Access::cooldowns(app)->value();
  (void)menus->shortcut('1', FL_CTRL);
  (void)menus->shortcut(FL_F + 2, 0);
  expect(fully_selected(name) && selected > 0 && Access::cooldowns(app)->value() == selected,
         "Ctrl+1 then F2 focuses the profile name fully selected and keeps the cooldown selection");
  expect(Access::profiles(app)->take_focus() != 0, "the profile list accepts focus before F2");
  (void)menus->shortcut(FL_F + 2, 0);
  expect(fully_selected(name), "F2 with the profile list focused selects the full profile name");
  expect(!app.session.has_unsaved_changes(), "F2 name selection leaves no unsaved changes");
  Access::window(app).hide();
}

// A real key event reaches the focused input before its window; document
// undo must still win over the field's own local undo buffer.
void routed_ctrl_z_precedes_field_undo() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  const auto original = app.session.document().profile().game.executable_name;
  Fl::focus(editor::EditorAppTestAccess::application(app));
  editor::EditorAppTestAccess::application(app)->insert_position(
      editor::EditorAppTestAccess::application(app)->size());
  (void)editor::EditorAppTestAccess::application(app)->replace(
      editor::EditorAppTestAccess::application(app)->size(),
      editor::EditorAppTestAccess::application(app)->size(), "x", 1);
  app.field_changed(editor::EditorAppTestAccess::application(app));
  expect(app.apply_fields() &&
             app.session.document().profile().game.executable_name == original + "x",
         "the typed executable name is an accepted document edit");
  Fl::e_keysym = 'z';
  Fl::e_state = FL_CTRL;
  Fl::e_text = const_cast<char *>("\x1a");
  Fl::e_length = 1;
  expect(Fl::handle(FL_KEYBOARD, &editor::EditorAppTestAccess::window(app)) != 0 &&
             app.session.document().profile().game.executable_name == original,
         "a dispatched Ctrl+Z undoes the document edit, not only the field's text");
  // The field would read Ctrl+Shift+A as Select all.
  const bool advanced = app.advanced_shown();
  Fl::e_keysym = 'a';
  Fl::e_state = FL_CTRL | FL_SHIFT;
  Fl::e_text = const_cast<char *>("\x01");
  for (const bool shown : {!advanced, advanced})
    expect(Fl::handle(FL_KEYBOARD, &editor::EditorAppTestAccess::window(app)) != 0 &&
               app.advanced_shown() == shown,
           "Ctrl+Shift+A shows or hides advanced settings from a text field");
  Fl::e_state = FL_CTRL;
  expect(Fl::handle(FL_KEYBOARD, &editor::EditorAppTestAccess::window(app)) != 0 &&
             app.advanced_shown() == advanced,
         "Ctrl+A stays the field's own");
  Fl::e_state = 0;
  editor::EditorAppTestAccess::window(app).hide();
}
void application_field_and_turn_on_contracts() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  using Access = editor::EditorAppTestAccess;
  tab(app, Access::profile_tab(app));
  auto *application = Access::application(app);
  auto *exact = Access::exact_path(app);
  if (!expect(application && exact, "application controls exist")) return;
  const auto game = [&] { return app.session.document().profile().game; };
  const std::string absolute =
      editor::windows_editor_keys ? "C:\\Games\\fixture.exe" : "/games/fixture.exe";
  application->value(" \"bare.exe\" ");
  app.field_changed(application);
  expect(game().executable_name == "bare.exe" && game().executable_path.empty(),
         "a typed name is trimmed and matches any folder");
  application->value(absolute.c_str());
  app.field_changed(application);
  expect(game().executable_name == "fixture.exe" && game().executable_path.empty(),
         "a typed path without exact matching keeps only the file name");
  application->value("bare.exe");
  exact->value(1);
  exact->do_callback();
  expect(exact->value() == 0 && game().executable_path.empty() &&
             Access::status_kind(app) == editor::StatusKind::failure &&
             std::string_view(Access::status(app)->value()) ==
                 "Browse to the .exe or choose a running application to match its exact path.",
         "exact matching a bare name reverts and says why");
  application->value(absolute.c_str());
  exact->value(1);
  exact->do_callback();
  expect(exact->value() == 1 && game().executable_path == absolute &&
             game().executable_name == "fixture.exe",
         "exact matching an absolute path pins it");
  exact->value(0);
  exact->do_callback();
  expect(game().executable_path.empty() && game().executable_name == "fixture.exe" &&
             std::string_view(application->value()) == "fixture.exe",
         "turning exact matching off drops the path");
  expect(app.save(), "save the application edits");
  auto *menus = Access::menus(app);
  const auto label = [&] {
    const auto *item = menus->bar().find_item("&File/Turn &on profile");
    if (item == nullptr) item = menus->bar().find_item("&File/Turn &off profile");
    return item ? std::string(item->label()) : std::string{};
  };
  const bool enabled = app.session.document().profile().enabled;
  menus->update();
  expect(label() == (enabled ? "Turn &off profile" : "Turn &on profile"),
         "the File menu offers the opposite of the saved state");
  app.command(editor::EditorCommand::toggle_enabled);
  menus->update();
  expect(app.session.document().profile().enabled == !enabled &&
             label() == (enabled ? "Turn &on profile" : "Turn &off profile"),
         "Turn on / Turn off flips the saved state and relabels");
  Access::window(app).hide();
}

void advanced_view_toggle_contracts() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  expect(!app.advanced_shown(), "advanced settings start hidden");
  auto *profile_id = editor::EditorAppTestAccess::profile_id(app);
  auto *window_class = editor::EditorAppTestAccess::window_class(app);
  auto *window_title = editor::EditorAppTestAccess::window_title(app);
  auto *charges = editor::EditorAppTestAccess::charges(app);
  auto *recovery = editor::EditorAppTestAccess::recovery(app);
  auto *retrigger = editor::EditorAppTestAccess::retrigger(app);
  if (!expect(profile_id && window_class && window_title && charges && recovery && retrigger,
              "the advanced fields exist"))
    return;
  expect(!profile_id->visible_r() && !window_class->visible_r() && !window_title->visible_r(),
         "profile matching fields start hidden");
  // N10: the look slot's Layout, Style and X/Y follow Show advanced too.
  auto *layout = editor::EditorAppTestAccess::layout(app);
  auto *style = editor::EditorAppTestAccess::style(app);
  auto *anchor_x = editor::EditorAppTestAccess::anchor_x(app);
  auto *anchor_y = editor::EditorAppTestAccess::anchor_y(app);
  const auto panel_fields_visible = [&] {
    return layout->visible() && style->visible() && anchor_x->visible() && anchor_y->visible();
  };
  const auto panel_fields_hidden = [&] {
    return !layout->visible() && !style->visible() && !anchor_x->visible() && !anchor_y->visible();
  };
  expect(layout && style && anchor_x && anchor_y && panel_fields_hidden(),
         "panel layout, style and X/Y start hidden");
  const std::string hidden_x = anchor_x->value();
  const double hidden_anchor = app.session.document().profile().panels.front().anchor_x;
  // Hidden fields still carry the document's values; edit them on their own tab.
  tab(app, editor::EditorAppTestAccess::profile_tab(app));
  window_class->value("FixtureClass");
  app.field_changed(window_class);
  tab(app, editor::EditorAppTestAccess::cooldown_tab(app));
  expect(!charges->visible_r() && !recovery->visible_r() && !retrigger->visible_r(),
         "cooldown binding fields start hidden");
  charges->value("7");
  app.field_changed(charges);
  recovery->value(2);
  app.field_changed(recovery);
  const auto &edited = app.session.document().profile();
  expect(edited.game.window_class == "FixtureClass" && edited.cooldowns.front().max_charges == 7,
         "hidden fields keep reading into the draft");
  app.command(editor::EditorCommand::visual_page);
  auto &isolated = visual_control<Fl_Check_Button>(app, "Isolate capture");
  expect(!isolated.visible_r(), "isolate capture starts hidden");
  auto *menus = editor::EditorAppTestAccess::menus(app);
  auto *code = editor::EditorAppTestAccess::key_code(app);
  expect(!code->visible_r(), "scan code is hidden before enabling the advanced bindings");
  expect(menus->shortcut('a', FL_CTRL | FL_SHIFT) && app.advanced_shown(),
         "Ctrl+Shift+A shows advanced settings without a View menu");
  expect(isolated.visible_r(), "isolate capture appears with advanced settings");
  expect(menus->shortcut('3', FL_CTRL), "Ctrl+3 focuses the bindings page through the shortcut");
  const auto *bindings = editor::EditorAppTestAccess::binding_tab(app);
  expect(code->visible_r() && code->active_r() && Fl::focus() && bindings->contains(Fl::focus()),
         "the Ctrl+3 shortcut moves focus into the group with the scan code available");
  expect(!menus->bar().find_item("&View"), "Options is the only settings menu entry");
  tab(app, editor::EditorAppTestAccess::profile_tab(app));
  expect(profile_id->visible_r() && window_class->visible_r() && window_title->visible_r(),
         "profile matching fields return when shown");
  expect(std::string_view(window_class->value()) == "FixtureClass",
         "the window class value survives hiding");
  tab(app, editor::EditorAppTestAccess::cooldown_tab(app));
  expect(charges->visible_r() && recovery->visible_r() && retrigger->visible_r(),
         "cooldown binding fields return when shown");
  expect(std::string_view(charges->value()) == "7" && recovery->value() == 2,
         "cooldown binding values survive hiding");
  expect(panel_fields_visible() && hidden_x == anchor_x->value(),
         "panel layout, style and X/Y return with their values");
  app.command(editor::EditorCommand::advanced_view);
  expect(!app.advanced_shown(), "the command hides advanced settings again");
  expect(!charges->visible_r() && std::string_view(charges->value()) == "7",
         "hiding again keeps the charges value");
  expect(panel_fields_hidden() &&
             app.session.document().profile().panels.front().anchor_x == hidden_anchor,
         "hiding panel fields keeps the panel's anchor");
  editor::EditorAppTestAccess::window(app).hide();
}

// Sends one key event to a widget the way FLTK would after focus: the
// preview's handle() reads Fl::event_key()/Fl::event_shift() directly.
int send_key(Fl_Widget &widget, const int key, const int modifiers = 0) {
  const int prior_key = Fl::e_keysym, prior_state = Fl::e_state;
  Fl::e_keysym = key;
  Fl::e_state = modifiers;
  const int handled = widget.handle(FL_KEYDOWN);
  Fl::e_keysym = prior_key;
  Fl::e_state = prior_state;
  return handled;
}

void store_typed_slot_profile(Fixture &fixture) {
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  core::CooldownDefinition second;
  second.id = "second";
  second.name = "Second";
  second.duration = std::chrono::seconds(3);
  second.active_duration = std::chrono::seconds(2);
  second.max_charges = 1;
  second.retrigger = core::RetriggerPolicy::ignore;
  profile.cooldowns.push_back(second);
  core::InputBinding second_binding;
  second_binding.cooldown_id = "second";
  second_binding.chord = core::InputChord{{{core::InputDevice::keyboard, 0x13, 0}}};
  profile.bindings.push_back(second_binding);
  auto panel = profile.panels.front();
  const auto item = [](const char *id, core::OverlayItemContent content) {
    core::OverlayItem value;
    value.id = id;
    value.content = std::move(content);
    return value;
  };
  panel.items = std::vector<core::OverlayItem>{
      item("i-cd", core::CooldownItem{"second"}),
      item("i-timer", core::AutomationTimerItem{"cast"}),
      item("i-active", core::CooldownActiveTimerItem{"second"}),
      item("i-counter", core::CounterItem{"count", std::nullopt}),
      item("i-ind", core::IndicatorItem{"count", 1.0}),
      item("", core::OpaqueOverlayItem{std::get<core::json::Value>(
                   core::json::parse(R"({"kind":"future-kind","future":true})"))}),
  };
  panel.cooldown_ids = {"second"};
  profile.panels = {panel};
  const auto validation = core::validate_profile(profile);
  expect(!validation, validation
                          ? "typed slot fixture is a valid profile: " + validation->describe()
                          : "typed slot fixture is a valid profile");
  expect(layerc::platform::write_profile_file(fixture.path, core::serialize_profile_json(profile))
             .ok(),
         "store typed slot fixture");
}

// N10: selecting a panel item drives slots 1-2 by kind. A cooldown item
// selects its cooldown; Timer/Counter/Indicator/opaque hide the cooldown
// fields, binding list and visual group without touching their values;
// the cooldown list and panel slot stay visible throughout.
void panel_item_slot_groups_contracts() {
  using Access = editor::EditorAppTestAccess;
  Fixture fixture;
  store_typed_slot_profile(fixture);
  editor::EditorApp app;
  show(app);
  if (!expect(app.session.has_document(), "typed slot fixture opens")) return;
  auto *items = Access::items(app);
  auto *fields = Access::cooldown_fields_group(app);
  auto *visual_group = Access::visual_group(app);
  auto *binding_tab = Access::binding_tab(app);
  auto *panel_tab = Access::panel_tab(app);
  auto *name = Access::cooldown_name(app);
  auto *duration = Access::duration(app);
  if (!expect(items && fields && visual_group && binding_tab && panel_tab && name,
              "slot widgets exist"))
    return;
  expect(items->size() == 6, "the typed panel lists all six items");
  const auto groups_shown = [&] {
    return fields->visible() && visual_group->visible() && Access::cooldown_groups_shown(app);
  };
  const auto groups_hidden = [&] {
    return !fields->visible() && !visual_group->visible() && !Access::cooldown_groups_shown(app) &&
           Access::cooldown_groups_driven(app);
  };
  // A cooldown item selects its referenced cooldown by ID and shows slots 1-2.
  Access::select_item(app, 1);
  expect(groups_shown() && Access::selected_cooldown_id(app) == "second" &&
             std::string_view(name->value()) == "Second" && panel_tab->visible(),
         "a cooldown item selects its cooldown and shows slots 1-2");
  // Typing a new cooldown name is preserved while other kinds hide the groups.
  name->value("Renamed");
  app.field_changed(name);
  app.command(editor::EditorCommand::advanced_view); // binding visible while shown
  expect(binding_tab->visible(), "advanced settings show the binding list in cooldown mode");
  const std::string kept_duration = duration->value();
  for (const int row : {2, 3, 4, 5, 6}) {
    Access::select_item(app, row);
    expect(groups_hidden() && !binding_tab->visible() && panel_tab->visible() &&
               Access::selected_item(app) == static_cast<std::size_t>(row - 1),
           "timer, counter, indicator and opaque items hide slots 1-2 only");
  }
  expect(std::string_view(name->value()) == "Renamed" &&
             std::string_view(duration->value()) == kept_duration &&
             Access::selected_cooldown_id(app) == "second",
         "hidden cooldown fields keep their values and selection");
  // Back to the cooldown item: groups return with values intact.
  Access::select_item(app, 1);
  expect(groups_shown() && binding_tab->visible() && std::string_view(name->value()) == "Renamed",
         "reselecting the cooldown item restores the groups and values");
  // An invalid pending edit rolls the item selection back to the previous row.
  duration->value("0");
  app.field_changed(duration);
  Access::select_item(app, 4);
  expect(Access::selected_item(app) == std::size_t{0} && groups_shown() &&
             Access::selected_cooldown_id(app) == "second",
         "an invalid edit restores the previous item selection");
  duration->value(kept_duration.c_str());
  app.field_changed(duration);
  // Explicit cooldown navigation returns to cooldown mode from a hidden state.
  Access::select_item(app, 4);
  expect(groups_hidden(), "counter hides the groups again");
  app.command(editor::EditorCommand::cooldown_page);
  expect(Access::cooldown_groups_shown(app) && !Access::cooldown_groups_driven(app) &&
             fields->visible(),
         "the Cooldowns focus command restores cooldown mode");
  Access::select_item(app, 4);
  app.command(editor::EditorCommand::add_cooldown);
  expect(Access::cooldown_groups_shown(app) && !Access::cooldown_groups_driven(app) &&
             app.session.document().profile().cooldowns.size() == 3,
         "Add cooldown restores cooldown mode and adds the cooldown");
  // A document change re-derives visibility from the selected item's kind.
  Access::select_item(app, 4);
  expect(groups_hidden(), "counter hides the groups before the document edit");
  const auto error = app.session.edit([](core::GameProfile &value) {
    auto &typed = value.panels.front().items;
    typed->erase(typed->begin() + 1, typed->end());
    value.panels.front().cooldown_ids = {"second"};
  });
  expect(!error, "panel edit applies");
  app.refresh();
  expect(Access::cooldown_groups_shown(app) && fields->visible(),
         "after a panel edit the remaining cooldown item shows slots 1-2");
  // Closing the document restores the groups while the panel item drove them.
  Access::select_item(app, 1);
  expect(!app.session.edit([](core::GameProfile &value) {
    auto &typed = value.panels.front().items;
    typed->push_back(
        core::OverlayItem{"i-counter", std::nullopt, core::CounterItem{"count", std::nullopt}});
  }),
         "counter append applies");
  app.refresh();
  Access::select_item(app, 2);
  expect(groups_hidden(), "counter hides the groups before close");
  app.session.close_document();
  app.refresh();
  expect(Access::cooldown_groups_shown(app) && !Access::cooldown_groups_driven(app),
         "closing the document restores the slot groups");
  expect(fields->h() > 0, "the restored cooldown fields regain their laid-out height on close");
  expect(!app.session.open(0), "the profile reopens after close");
  app.refresh();
  Access::select_item(app, 1);
  expect(fields->visible() && fields->h() > 0 && visual_group->h() > 0,
         "reopening and reselecting the cooldown item keeps slots 1-2 laid out");
  Access::window(app).hide();
}

// N10: legacy cooldown_ids rows select their cooldown by ID like typed
// CooldownItems do.
void panel_item_legacy_rows_contract() {
  using Access = editor::EditorAppTestAccess;
  Fixture fixture;
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  core::CooldownDefinition second;
  second.id = "second";
  second.name = "Second";
  second.duration = std::chrono::seconds(3);
  second.max_charges = 1;
  second.retrigger = core::RetriggerPolicy::ignore;
  profile.cooldowns.push_back(second);
  profile.panels.front().cooldown_ids = {"ability", "second"};
  expect(!core::validate_profile(profile), "legacy slot fixture is a valid profile");
  expect(layerc::platform::write_profile_file(fixture.path, core::serialize_profile_json(profile))
             .ok(),
         "store legacy slot fixture");
  editor::EditorApp app;
  show(app);
  if (!expect(app.session.has_document() && Access::items(app)->size() == 2,
              "legacy panel lists both cooldown rows"))
    return;
  Access::select_item(app, 2);
  expect(Access::selected_cooldown_id(app) == "second" &&
             Access::cooldown_fields_group(app)->visible(),
         "a legacy row selects its cooldown by ID");
  Access::select_item(app, 1);
  expect(Access::selected_cooldown_id(app) == "ability" &&
             std::string_view(Access::cooldown_name(app)->value()) == "Ability",
         "the first legacy row selects the first cooldown");
  Access::window(app).hide();
}

// N10: real tab/tree reading order (profile, cooldown list, preview,
// cooldown fields, visual, bindings, panel), the exact drag hint and
// contrast line last in the look slot, real Tab traversal into and out
// of the preview, and preview arrow-key nudge on both platforms (this
// target builds and runs on Windows and Linux alike).
void preview_focus_nudge_and_reading_order() {
  using Access = editor::EditorAppTestAccess;
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  if (!expect(app.session.has_document(), "reading-order fixture opens")) return;
  auto &window = Access::window(app);
  const int wide_w = editor::kit::metric(editor::kit::Metric::preview_from) +
                     editor::kit::metric(editor::kit::Metric::sidebar_max) +
                     editor::kit::metric(editor::kit::Metric::slot_min) * 3 +
                     editor::kit::metric(editor::kit::Metric::margin) * 4 +
                     editor::kit::metric(editor::kit::Metric::gap_main) * 4 +
                     editor::kit::scaled(100);
  window.size(wide_w, editor::kit::scaled(800));
  Fl::check();
  auto *content = Access::content(app);
  const auto index_of = [&](const Fl_Widget *widget) {
    for (int i = 0; i < content->children(); ++i)
      if (content->child(i) == widget) return i;
    return -1;
  };
  auto *preview = Access::preview(app);
  expect(preview && preview->parent() == content && preview->visible_r() && preview->w() > 0,
         "the preview is a visible content child at wide widths");
  expect(index_of(Access::profile_tab(app)) >= 0 &&
             index_of(Access::profile_tab(app)) < index_of(Access::cooldown_tab(app)) &&
             index_of(Access::cooldown_tab(app)) < index_of(preview) &&
             index_of(preview) < index_of(Access::cooldown_fields_group(app)) &&
             index_of(Access::cooldown_fields_group(app)) < index_of(Access::visual_group(app)) &&
             index_of(Access::visual_group(app)) < index_of(Access::binding_tab(app)) &&
             index_of(Access::binding_tab(app)) < index_of(Access::panel_tab(app)),
         "content order is profile, cooldowns, preview, fields, visual, bindings, panel");
  // The depth-first (accessibility tree / Tab) order puts the preview
  // between the cooldown list and the cooldown fields.
  std::vector<Fl_Widget *> flattened;
  const std::function<void(Fl_Widget *)> walk = [&](Fl_Widget *widget) {
    flattened.push_back(widget);
    if (auto *group = widget->as_group())
      for (int i = 0; i < group->children(); ++i) walk(group->child(i));
  };
  walk(content);
  const auto order_of = [&](Fl_Widget *widget) {
    return std::find(flattened.begin(), flattened.end(), widget) - flattened.begin();
  };
  expect(order_of(Access::cooldowns(app)) < order_of(preview) &&
             order_of(preview) < order_of(Access::cooldown_name(app)) &&
             order_of(Access::cooldown_name(app)) < order_of(Access::bindings(app)),
         "flattened order is cooldown list, preview, cooldown fields, bindings");
  const auto labelled = [&](const std::string_view label) {
    return std::ranges::find_if(flattened,
                                [&](const Fl_Widget *widget) {
                                  return widget->label() && label == widget->label();
                                }) -
           flattened.begin();
  };
  expect(labelled("&Calibrate...") < labelled("Remove trigger") &&
             labelled("Remove trigger") < labelled("Isolate capture") &&
             labelled("Isolate capture") < static_cast<std::ptrdiff_t>(flattened.size()),
         "Isolate capture follows the buttons it is drawn under");
  expect(editor::a11y::description({Access::name(app), editor::a11y::TargetKind::widget})
                 .find("Game Bar companion data are preserved.") != std::string::npos,
         "Profile name says that companion data this editor cannot show are kept");
  // The drag hint and contrast line come last in the look slot, after the
  // Show text / Colours / Hide-ready row; the hint height is its measured
  // wrapped height, and creation/tree order mirrors the layout order.
  auto *hint = Access::drag_hint(app);
  auto *contrast = Access::contrast_mark(app);
  const std::string expected_hint =
      std::string("Drag the bar in the preview, or nudge it with the arrow keys.") +
      (Access::direct_drag(app) ? " Direct drag works during Position on window." : "");
  expect(hint && contrast && hint->visible() && Access::panel_tab(app)->contains(hint) &&
             hint->y() > Access::show_text(app)->y() && hint->y() > Access::hide_ready(app)->y() &&
             contrast->y() >= hint->y() + hint->h() && hint->h() > 0 &&
             std::string_view(hint->label()) == expected_hint,
         "the exact drag hint shows wrapped last-but-one, before the contrast line");
  auto *panel_fields = Access::panel_fields(app);
  const auto field_index = [&](const Fl_Widget *widget) {
    if (panel_fields == nullptr) return -1;
    for (int i = 0; i < panel_fields->children(); ++i)
      if (panel_fields->child(i) == widget) return i;
    return -1;
  };
  expect(panel_fields && field_index(Access::show_text(app)) >= 0 &&
             field_index(Access::show_text(app)) < field_index(Access::hide_ready(app)) &&
             field_index(Access::hide_ready(app)) < field_index(hint) &&
             field_index(hint) < field_index(contrast),
         "panel tree order ends with the checks row, the drag hint, then contrast");
  // Real Tab traversal from the cooldown list reaches the preview, and
  // the next focusable widget after it is the first cooldown field.
  {
    auto *list = Access::cooldowns(app);
    auto *cool_name = Access::cooldown_name(app);
    const bool focused = list && list->take_focus() && Fl::focus() == list;
    const int prior_key = Fl::e_keysym, prior_state = Fl::e_state;
    std::vector<Fl_Widget *> sequence;
    for (int i = 0; i < 24 && focused && Fl::focus() != cool_name; ++i) {
      Fl::e_keysym = FL_Tab;
      Fl::e_state = 0;
      Fl::handle(FL_KEYDOWN, &window);
      sequence.push_back(Fl::focus());
    }
    Fl::e_keysym = prior_key;
    Fl::e_state = prior_state;
    const auto at = std::find(sequence.begin(), sequence.end(), static_cast<Fl_Widget *>(preview));
    expect(focused && at != sequence.end() && Fl::focus() == cool_name,
           "Tab reaches the preview from the cooldown list, then the first cooldown field");
  }
  // Preview focus and keyboard nudge (1 px, Shift 10 px, clamped).
  expect(preview->take_focus() && Fl::focus() == preview, "the preview takes focus");
  const auto before = app.session.document().profile().panels.front();
  expect(send_key(*preview, FL_Right) &&
             std::abs(app.session.document().profile().panels.front().anchor_x - before.anchor_x -
                      1.0 / 1920) < 1e-9,
         "Right nudges the selected bar one target pixel");
  expect(send_key(*preview, FL_Up, FL_SHIFT) &&
             std::abs(app.session.document().profile().panels.front().anchor_y - before.anchor_y +
                      10.0 / 1080) < 1e-9,
         "Shift+Up nudges ten target pixels");
  app.command(editor::EditorCommand::undo);
  expect(std::abs(app.session.document().profile().panels.front().anchor_x - before.anchor_x -
                  1.0 / 1920) < 1e-9 &&
             app.session.document().profile().panels.front().anchor_y == before.anchor_y,
         "one undo reverts only the last nudge");
  auto *anchor = Access::anchor_x(app);
  anchor->value("1");
  app.field_changed(anchor);
  expect(send_key(*preview, FL_Right, FL_SHIFT) &&
             app.session.document().profile().panels.front().anchor_x == 1.0,
         "nudge clamps at the target edge");
  expect(send_key(*preview, FL_Left, 0) && anchor->size() > 6 && anchor->insert_position() == 0,
         "a long X shows its first digits");
  window.hide();
}
} // namespace

void save_as_shortcut_saves_separate_named_profile();
void open_profiles_folder_passes_private_store_to_launcher();
void choose_running_opens_detected_tasks();
void open_dialog_repaints_whole_after_text_scale();
void dialog_closed_during_text_scale_ends_the_wait();
void dialog_minimized_during_text_scale_ends_the_wait();
void detected_tasks_refreshes_and_closes();
void tasks_selection_error_lifecycle();
void task_mismatch_reports_both_surfaces();
void duplicate_cooldown_menu_context_and_shortcut();
void hide_when_ready_updates_panel_and_keeps_edit_preview_visible();
void split_grouped_bars_creates_independent_panels_in_one_edit();
void split_disabled_reason_contracts();
void panel_colors_command_pending_contracts();
void runtime_diagnostics_copies_unformatted_json_and_closes();
void about_shows_product_and_copies_build_details();

#ifdef LAYERC_TEST_XTEST
void linux_editor_focused_keyboard_capture_contracts();
#define LAYERC_FOCUSED_CAPTURE_CASE                                                                \
  , LAYERC_TEST_CASE(linux_editor_focused_keyboard_capture_contracts)
#else
#define LAYERC_FOCUSED_CAPTURE_CASE
#endif

#ifdef _WIN32
void windows_editor_platform_exclusions();
void windows_fltk_number_field_range();
void windows_fltk_nested_menu_uia();
#define LAYERC_PLATFORM_WIDGET_CASES                                                               \
  LAYERC_TEST_CASE(windows_editor_platform_exclusions),                                            \
      LAYERC_TEST_CASE(windows_fltk_number_field_range),                                           \
      LAYERC_TEST_CASE(windows_fltk_nested_menu_uia),
#define LAYERC_CALIBRATION_LAYOUT_CASE
#define LAYERC_NATIVE_CAPTURE_CASE
#define LAYERC_TASK_PICK_CASES                                                                     \
  LAYERC_TEST_CASE(task_at_screen_point_maps_fixture_window),                                      \
      LAYERC_TEST_CASE(tasks_picker_restores_capture),                                             \
      LAYERC_TEST_CASE(tasks_pick_needs_capture_watch),                                            \
      LAYERC_TEST_CASE(tasks_pick_loss_and_keys),
#else
#define LAYERC_PLATFORM_WIDGET_CASES                                                               \
  LAYERC_TEST_CASE(linux_editor_accessibility_tree_rows),                                          \
      LAYERC_TEST_CASE(linux_editor_accessibility_descriptions),                                   \
      LAYERC_TEST_CASE(linux_editor_accessibility_hint_and_names),                                 \
      LAYERC_TEST_CASE(linux_editor_accessibility_color_names),                                    \
      LAYERC_TEST_CASE(linux_editor_accessibility_announcements),                                  \
      LAYERC_TEST_CASE(linux_editor_accessibility_popup_focus_events),                             \
      LAYERC_TEST_CASE(linux_editor_number_field_value),                                           \
      LAYERC_TEST_CASE(linux_editor_accessibility_keeps_fltk_file_chooser),
#define LAYERC_CALIBRATION_LAYOUT_CASE LAYERC_TEST_CASE(linux_editor_calibration_layout_contracts),
#define LAYERC_NATIVE_CAPTURE_CASE                                                                 \
  , LAYERC_TEST_CASE(calibration_unavailable_and_owned_capture),                                   \
      LAYERC_TEST_CASE(positioning_without_x11_shows_its_reason)
#define LAYERC_TASK_PICK_CASES
#endif
void profile_identity_and_browse();
void disabled_action_reasons();
void panel_items_fit_their_fields();
void editor_dialog_parity_tests();
void editor_list_keys_tests();
void editor_automation_pending_tests();
void editor_selection_parity_tests();
void fltk_kit_main_control_geometry();
void fltk_kit_dialog_control_geometry();
void fltk_kit_dialog_keyboard();
void fltk_kit_item_geometry();
void fltk_kit_preview_motion();
void fltk_kit_preview_states();
void fltk_kit_layout_geometry();
void fltk_kit_label_accessibility();
void fltk_kit_painter_contracts();
void fltk_kit_disabled_ink_contracts();
void fltk_kit_appearance_floor_contracts();
void fltk_kit_menus_contracts();
void fltk_kit_dialog_keys_contracts();
void fltk_kit_prompt_contracts();
void fltk_kit_access_keys_contracts();
void fltk_kit_text_scale_contracts();
void fltk_kit_k3d3_contracts();
void fltk_kit_list_browser_contracts();
void fltk_kit_number_field_contracts();
void fltk_kit_scrollbar_contracts();
void wrapped_text_draws_at_measured_width();

int main() {
#ifdef _WIN32
  layerc::test::disable_ime_off_input_desktop();
#endif
  return layerc::test::run(
      {LAYERC_TEST_CASE(fltk_kit_disabled_ink_contracts),
       LAYERC_PLATFORM_WIDGET_CASES LAYERC_TEST_CASE(profile_identity_and_browse),
       LAYERC_TEST_CASE(disabled_action_reasons),
       LAYERC_TEST_CASE(panel_items_fit_their_fields),
       LAYERC_TEST_CASE(editor_dialog_parity_tests),
       LAYERC_TEST_CASE(editor_list_keys_tests),
       LAYERC_TEST_CASE(editor_automation_pending_tests),
       LAYERC_TEST_CASE(editor_selection_parity_tests),
       LAYERC_TEST_CASE(fltk_kit_main_control_geometry),
       LAYERC_TEST_CASE(fltk_kit_dialog_control_geometry),
       LAYERC_TEST_CASE(fltk_kit_dialog_keyboard),
       LAYERC_TEST_CASE(fltk_kit_item_geometry),
       LAYERC_TEST_CASE(fltk_kit_preview_motion),
       LAYERC_TEST_CASE(fltk_kit_preview_states),
       LAYERC_TEST_CASE(fltk_kit_layout_geometry),
       LAYERC_TEST_CASE(fltk_kit_label_accessibility),
       LAYERC_TEST_CASE(fltk_kit_painter_contracts),
       LAYERC_TEST_CASE(fltk_kit_appearance_floor_contracts),
       LAYERC_TEST_CASE(fltk_kit_menus_contracts),
       LAYERC_TEST_CASE(fltk_kit_dialog_keys_contracts),
       LAYERC_TEST_CASE(fltk_kit_prompt_contracts),
       LAYERC_TEST_CASE(fltk_kit_access_keys_contracts),
       LAYERC_TEST_CASE(fltk_kit_text_scale_contracts),
       LAYERC_TEST_CASE(fltk_kit_k3d3_contracts),
       LAYERC_TEST_CASE(fltk_kit_list_browser_contracts),
       LAYERC_TEST_CASE(fltk_kit_number_field_contracts),
       LAYERC_TEST_CASE(fltk_kit_scrollbar_contracts),
       LAYERC_TEST_CASE(wrapped_text_draws_at_measured_width),
       LAYERC_TEST_CASE(linux_editor_review_regressions),
       LAYERC_TEST_CASE(linux_editor_shortcuts_columns),
       LAYERC_TEST_CASE(linux_editor_diagnostic_text_contracts),
       LAYERC_TEST_CASE(linux_editor_command_registry_contracts),
       LAYERC_TEST_CASE(advanced_view_toggle_contracts),
       LAYERC_TEST_CASE(panel_item_slot_groups_contracts),
       LAYERC_TEST_CASE(panel_item_legacy_rows_contract),
       LAYERC_TEST_CASE(application_field_and_turn_on_contracts),
       LAYERC_TEST_CASE(linux_editor_page_lists_clear_without_document),
       LAYERC_TEST_CASE(linux_editor_semantic_row_extents),
       LAYERC_TEST_CASE(keyed_row_replacement),
       LAYERC_TEST_CASE(linux_editor_field_error_contracts),
       LAYERC_TEST_CASE(binding_transactions),
       LAYERC_TEST_CASE(application_transactions),
       LAYERC_TEST_CASE(match_round_trips),
       LAYERC_TEST_CASE(linux_editor_pending_automation_status_contracts),
       LAYERC_TEST_CASE(diagnostics_summary_raw_and_retry),
       LAYERC_TEST_CASE(visual_status_shows_with_layerd_status),
       LAYERC_TEST_CASE(appearance_checks_diagnostics_both_modes),
       LAYERC_TEST_CASE(save_as_shortcut_saves_separate_named_profile),
       LAYERC_TEST_CASE(open_profiles_folder_passes_private_store_to_launcher),
       LAYERC_TEST_CASE(choose_running_opens_detected_tasks),
       LAYERC_TEST_CASE(open_dialog_repaints_whole_after_text_scale),
       LAYERC_TEST_CASE(dialog_closed_during_text_scale_ends_the_wait),
       LAYERC_TEST_CASE(dialog_minimized_during_text_scale_ends_the_wait),
       LAYERC_TEST_CASE(detected_tasks_refreshes_and_closes),
       LAYERC_TEST_CASE(tasks_selection_error_lifecycle),
       LAYERC_TEST_CASE(task_mismatch_reports_both_surfaces),
       LAYERC_TEST_CASE(duplicate_cooldown_menu_context_and_shortcut),
       LAYERC_TEST_CASE(hide_when_ready_updates_panel_and_keeps_edit_preview_visible),
       LAYERC_TEST_CASE(split_grouped_bars_creates_independent_panels_in_one_edit),
       LAYERC_TEST_CASE(split_disabled_reason_contracts),
       LAYERC_TEST_CASE(panel_colors_command_pending_contracts),
       LAYERC_TEST_CASE(runtime_diagnostics_copies_unformatted_json_and_closes),
       LAYERC_TEST_CASE(about_shows_product_and_copies_build_details),
       LAYERC_TEST_CASE(automation_validate_json_is_a_dry_run),
       LAYERC_CALIBRATION_LAYOUT_CASE LAYERC_TEST_CASE(linux_editor_black_accent_dialog_contracts),
       LAYERC_TEST_CASE(linux_editor_appearance_preview_hit_map),
       LAYERC_TEST_CASE(linux_editor_appearance_contrast_floor_dialog),
       LAYERC_TEST_CASE(linux_editor_appearance_painted_pairs_dialog),
       LAYERC_TEST_CASE(linux_editor_fixed_painters_in_real_tree),
       LAYERC_TEST_CASE(linux_editor_fixed_ink_appearance_dialog),
       LAYERC_TEST_CASE(linux_editor_main_window_text_and_tab_labels),
       LAYERC_TEST_CASE(linux_editor_text_views_fit_content),
       LAYERC_TEST_CASE(linux_editor_empty_automation_simulator_ready),
       LAYERC_TEST_CASE(linux_editor_steady_timeout),
       LAYERC_TEST_CASE(steady_wake_delivers_on_monotonic_deadline),
       LAYERC_TEST_CASE(steady_timeout_default_uses_monotonic_wake),
       LAYERC_TEST_CASE(linux_editor_autosave_steady_deadline),
       LAYERC_TEST_CASE(linux_editor_playback_steady_deadline),
       LAYERC_TEST_CASE(preview_focus_nudge_and_reading_order),
       LAYERC_TEST_CASE(steady_wake_refuses_without_wall_clock_fallback),
       LAYERC_TEST_CASE(linux_fd_range_refuses_unwatchable_descriptors),
       LAYERC_TEST_CASE(steady_timeout_retries_refused_wakes),
       LAYERC_TEST_CASE(steady_timer_retry_keeps_loop_idle),
       LAYERC_TEST_CASE(editor_reports_refused_timers_once),
       LAYERC_TEST_CASE(editor_drops_queued_timer_reports_on_teardown),
       LAYERC_TEST_CASE(steady_timers_wait_out_native_modal_loops),
       LAYERC_TEST_CASE(linux_editor_empty_template_apply_is_not_an_edit),
       LAYERC_TEST_CASE(linux_editor_typed_item_controls),
       LAYERC_TEST_CASE(linux_editor_panel_item_menu_commands),
       LAYERC_TEST_CASE(panel_item_context_menu_contracts),
       LAYERC_TEST_CASE(linux_editor_item_preview_and_active_duration),
       LAYERC_TEST_CASE(linux_editor_design_system_paint_contracts),
       LAYERC_TEST_CASE(linux_editor_design_system_tab_and_glyph_contracts),
       LAYERC_TEST_CASE(linux_editor_empty_state_contracts),
       LAYERC_TEST_CASE(linux_editor_inactive_rgb_matches_fltk),
       LAYERC_TEST_CASE(linux_editor_preview_caption_uses_preview_ink),
       LAYERC_TEST_CASE(linux_editor_system_theme_restores_tab_class_colors),
       LAYERC_TEST_CASE(linux_editor_cooldown_group_dialog_transactions),
       LAYERC_TEST_CASE(linux_editor_export_profile_checklist),
       LAYERC_TEST_CASE(tasks_double_click_runs_requested_action),
       LAYERC_TEST_CASE(tasks_calibrate_button_uses_selected_task),
       LAYERC_TEST_CASE(decide_pick_rules),
       LAYERC_TEST_CASE(panel_contrast_line_follows_colors),
       LAYERC_TASK_PICK_CASES LAYERC_TEST_CASE(empty_draft_save_and_reopen),
       LAYERC_TEST_CASE(text_history_and_invalid_navigation),
       LAYERC_TEST_CASE(cooldowns_bindings_and_panels),
       LAYERC_TEST_CASE(invalid_selection_and_close),
       LAYERC_TEST_CASE(dirty_cancel_discard_and_delete),
       LAYERC_TEST_CASE(drafts_ask_before_every_way_out),
       LAYERC_TEST_CASE(capture_cancel_and_small_window),
       LAYERC_TEST_CASE(main_window_three_slots),
       LAYERC_TEST_CASE(strip_tooltip_follows_the_message),
       LAYERC_TEST_CASE(standing_warning_shows_above_the_strip),
       LAYERC_TEST_CASE(relayout_repaints_the_whole_window),
       LAYERC_TEST_CASE(field_errors_keep_a_shortened_window),
       LAYERC_TEST_CASE(field_errors_never_start_scrolling),
       LAYERC_TEST_CASE(show_advanced_grows_a_shortened_window),
       LAYERC_TEST_CASE(hiding_advanced_gives_the_height_back),
       LAYERC_TEST_CASE(hiding_advanced_keeps_what_the_user_changed),
       LAYERC_TEST_CASE(restored_window_fits_what_changed_while_maximized),
       LAYERC_TEST_CASE(stored_short_window_stays_short_after_a_minimized_start),
       LAYERC_TEST_CASE(saved_advanced_view_opens_over_the_first_height),
       LAYERC_TEST_CASE(text_size_cycles_return_the_window),
       LAYERC_TEST_CASE(text_size_cycle_returns_the_shortcuts_window),
       LAYERC_TEST_CASE(passing_messages_keep_the_minimum_width),
       LAYERC_TEST_CASE(hiding_the_bar_text_keeps_the_settings_row),
       LAYERC_TEST_CASE(plain_letters_are_not_access_keys),
       LAYERC_TEST_CASE(hidden_controls_pass_the_focus_on),
       LAYERC_TEST_CASE(refused_field_keeps_advanced_open),
       LAYERC_TEST_CASE(missing_application_lets_advanced_close),
       LAYERC_TEST_CASE(tooltips_survive_a_new_reason),
       LAYERC_TEST_CASE(saving_keeps_the_caret_in_a_position_field),
       LAYERC_TEST_CASE(sidebar_lists_stay_put_while_the_content_scrolls),
       LAYERC_TEST_CASE(main_captions_follow_the_labels_override),
       LAYERC_TEST_CASE(main_title_speaks_the_ampersand),
       LAYERC_TEST_CASE(scrolling_to_the_end_keeps_the_margin),
       LAYERC_TEST_CASE(a_stored_profile_opens_with_the_autosave_status),
       LAYERC_TEST_CASE(drag_hint_names_what_the_window_shows),
       LAYERC_TEST_CASE(parity_new_cooldown_commands),
       LAYERC_TEST_CASE(parity_charges_field_steps),
       LAYERC_TEST_CASE(parity_untouched_new_profile_is_clean),
       LAYERC_TEST_CASE(parity_edited_new_profile_asks),
       LAYERC_TEST_CASE(parity_check_box_toggles_a_closed_profile),
       LAYERC_TEST_CASE(parity_check_box_toggles_the_open_profile),
       LAYERC_TEST_CASE(parity_check_box_refuses_an_invalid_field),
       LAYERC_TEST_CASE(parity_check_box_keeps_the_list_scroll),
       LAYERC_TEST_CASE(parity_profile_name_click_opens),
       LAYERC_TEST_CASE(parity_profile_check_accessibility),
       LAYERC_TEST_CASE(parity_preview_click_only_selects),
       LAYERC_TEST_CASE(parity_preview_drag_steps),
       LAYERC_TEST_CASE(parity_preview_small_bar_grab_area),
       LAYERC_TEST_CASE(parity_preview_covered_panels),
       LAYERC_TEST_CASE(parity_main_minimum_on_window),
       LAYERC_TEST_CASE(parity_preview_drag_holds_autosave),
       LAYERC_TEST_CASE(parity_preview_focus_loss_ends_drag),
       LAYERC_TEST_CASE(parity_hidden_preview_ends_drag),
       LAYERC_TEST_CASE(parity_delete_opens_the_first_profile),
       LAYERC_TEST_CASE(parity_start_without_profiles),
       LAYERC_TEST_CASE(parity_delete_of_the_last_profile),
       LAYERC_TEST_CASE(parity_failed_bin_keeps_a_copy),
       LAYERC_TEST_CASE(parity_delete_command_on_a_draft),
       LAYERC_TEST_CASE(parity_main_minimum_width),
       LAYERC_TEST_CASE(parity_about_details),
       LAYERC_TEST_CASE(scale_change_restores_minimum_window),
       LAYERC_TEST_CASE(automation_window_measured_layout),
       LAYERC_TEST_CASE(list_reason_and_wide_strip),
       LAYERC_TEST_CASE(visual_text_fits_measured_heights),
       LAYERC_TEST_CASE(hidden_binding_and_last_cooldown_commands),
       LAYERC_TEST_CASE(menus_follow_document_history_and_context),
       LAYERC_TEST_CASE(context_rows_and_fixed_menu_geometry),
       LAYERC_TEST_CASE(document_shortcuts_and_native_text_keys),
       LAYERC_TEST_CASE(document_f2_selects_name_fields),
       LAYERC_TEST_CASE(routed_ctrl_z_precedes_field_undo),
       LAYERC_TEST_CASE(automation_history_and_invalid_properties),
       LAYERC_TEST_CASE(automation_empty_lists_transition),
       LAYERC_TEST_CASE(automation_invalid_module_empty_copy),
       LAYERC_TEST_CASE(automation_tool_window_lifecycle),
       LAYERC_TEST_CASE(automation_long_report_opens_at_its_caption),
       LAYERC_TEST_CASE(automation_json_and_simulator_lifetime),
       LAYERC_TEST_CASE(automation_autosave_keeps_the_typed_text),
       LAYERC_TEST_CASE(automation_trace_disconnect),
       LAYERC_TEST_CASE(editor_file_chooser_routing),
#ifdef _WIN32
       LAYERC_TEST_CASE(calibration_confirms_separate_window_only_when_exclusion_requested),
#endif
       LAYERC_TEST_CASE(visual_page_history_and_cancel),
       LAYERC_TEST_CASE(visual_remove_refuses_nested_selection_change),
       LAYERC_TEST_CASE(calibration_mask_coalesced_pointer_strokes)
           LAYERC_NATIVE_CAPTURE_CASE LAYERC_FOCUSED_CAPTURE_CASE});
}
