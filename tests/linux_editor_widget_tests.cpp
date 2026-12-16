// Deterministic tests of the actual FLTK frontend, not native-input evidence.
// All writes/control attempts are in private fixtures. Native ATK tree
// regressions live in this target; remote AT-SPI behaviour is covered by the
// disposable GUI walkthrough.
#include "linux_editor_widget_fixture.hpp"
#include "a11y/fltk_semantics.hpp"
#include "kit/metrics.hpp"

void linux_editor_accessibility_tree_rows();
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
void linux_editor_item_preview_and_active_duration();
void linux_editor_design_system_paint_contracts();
void linux_editor_design_system_tab_and_glyph_contracts();

namespace {
void empty_draft_save_and_reopen() {
  Fixture fixture;
  editor::EditorApp app;
  show(app);
  expect(!app.session.has_document(), "an empty store has no phantom open document");
  expect(!editor::EditorAppTestAccess::name(app)->active(),
         "an empty store deactivates the name field");
  auto &window = editor::EditorAppTestAccess::window(app);
  for (const auto &[label, text] : {std::pair{"&New", "New profile (Ctrl+N)"},
                                   std::pair{"Delete", "Delete profile"}}) {
    auto *button = find_button(window, label);
    expect(button && button->tooltip() && std::string_view(button->tooltip()) == text &&
               editor::a11y::description({button, editor::a11y::TargetKind::widget}) == text,
           "portable profile tooltip also supplies the accessible description");
  }
  auto *duration = editor::EditorAppTestAccess::duration(app);
  constexpr std::string_view hint = "Up / Down or the mouse wheel step 0.1 s (Shift: 1 s)";
  if (expect(duration, "the Duration field exists before a profile is opened"))
    expect(duration->tooltip() && duration->tooltip() == hint &&
               editor::a11y::description({duration, editor::a11y::TargetKind::widget}) == hint,
           "Duration advertises its numeric stepping keys on both platforms");
  app.command(editor::EditorCommand::new_profile);
  expect(app.session.is_draft() && editor::EditorAppTestAccess::name(app)->active(), "New enables the draft controls");
  editor::EditorAppTestAccess::name(app)->value("Widget draft"); app.field_changed(editor::EditorAppTestAccess::name(app));
  expect(!app.save() && !std::filesystem::exists(fixture.path),
         "an unmatched draft fails visibly without writing");
  editor::EditorAppTestAccess::application(app)->value("widget.exe"); app.field_changed(editor::EditorAppTestAccess::application(app));
  expect(app.save() && !app.session.has_unsaved_changes(),
         "explicit Save commits the accepted draft");
  const auto path = app.session.document().path();
  expect(std::string(editor::EditorAppTestAccess::status(app)->value()).find("LayerD is not running") != std::string::npos,
         "the durable Save separately reports the private daemon absent");
  expect(!app.session.open_path(path) && app.session.document().profile().name == "Widget draft",
         "the saved draft reopens with the accepted fields");
  editor::EditorAppTestAccess::window(app).hide();
}
void text_history_and_invalid_navigation() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  const auto original = app.session.document().profile().name;
  auto *id = editor::EditorAppTestAccess::profile_id(app);
  if (!expect(id != nullptr, "Profile ID field exists")) return;
  expect((id->readonly() != 0) != editor::windows_editor_keys &&
         std::string_view(id->value()) == app.session.document().profile().id,
         "profile identity identifies even same-name imports and is editable only on Windows");
  editor::EditorAppTestAccess::name(app)->value("First"); app.field_changed(editor::EditorAppTestAccess::name(app));
  editor::EditorAppTestAccess::name(app)->value("First edited"); app.field_changed(editor::EditorAppTestAccess::name(app));
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile().name == original, "one Undo restores coalesced typing");
  app.command(editor::EditorCommand::redo);
  expect(app.session.document().profile().name == "First edited", "Redo restores accepted typing");
  tab(app, editor::EditorAppTestAccess::cooldown_tab(app));
  const auto duration = app.session.document().profile().cooldowns.front().duration;
  editor::EditorAppTestAccess::duration(app)->value("nan"); app.field_changed(editor::EditorAppTestAccess::duration(app));
  expect(std::string_view(editor::EditorAppTestAccess::status(app)->value()).starts_with(
             "Not autosaved — finish the invalid field.") &&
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
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  app.set_advanced_shown(false);
  tab(app, editor::EditorAppTestAccess::cooldown_tab(app));
  const auto count = app.session.document().profile().cooldowns.size();
  app.command(editor::EditorCommand::add_cooldown);
  expect(app.session.document().profile().cooldowns.size() == count + 1,
         "Add cooldown edits the accepted document");
  editor::EditorAppTestAccess::cooldown_name(app)->value("A/B & Unicode Δ"); app.field_changed(editor::EditorAppTestAccess::cooldown_name(app));
  editor::EditorAppTestAccess::charges(app)->value("2"); app.field_changed(editor::EditorAppTestAccess::charges(app));
  editor::EditorAppTestAccess::recovery(app)->value(1); app.field_changed(editor::EditorAppTestAccess::recovery(app));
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
  expect(editor::EditorAppTestAccess::binding_output(app)->value() ==
             std::string_view("Unbound"),
         "a newly added cooldown shows Unbound in its Binding output");
  tab(app, editor::EditorAppTestAccess::binding_tab(app));
  const auto binding_count = app.session.document().profile().bindings.size();
  editor::EditorAppTestAccess::key_code(app)->value("18"); app.command(editor::EditorCommand::add_keyboard);
  editor::EditorAppTestAccess::mouse_button(app)->value(5); app.command(editor::EditorCommand::add_mouse);
  const auto &bindings = app.session.document().profile().bindings;
  expect(bindings.size() == binding_count + 2 &&
             bindings[binding_count].cooldown_id ==
                 app.session.document().profile().cooldowns.back().id &&
             bindings.back().chord.tokens.front().code == 6,
         "keyboard and wheel choices bind the selected cooldown with their real profile tokens");
  tab(app, editor::EditorAppTestAccess::panel_tab(app));
  const auto panel_count = app.session.document().profile().panels.size();
  app.command(editor::EditorCommand::add_panel);
  editor::EditorAppTestAccess::anchor_x(app)->value("0.25"); app.field_changed(editor::EditorAppTestAccess::anchor_x(app));
  editor::EditorAppTestAccess::fill(app)->value("#123456"); app.field_changed(editor::EditorAppTestAccess::fill(app));
  expect(app.session.document().profile().panels.size() == panel_count + 1 &&
         app.session.document().profile().panels.back().anchor_x == .25 &&
         app.session.document().profile().panels.back().bar.fill_color == 0x123456,
         "panel creation, local placement and color controls use accepted edits");
  editor::EditorAppTestAccess::fill(app)->value("not-a-color"); app.field_changed(editor::EditorAppTestAccess::fill(app));
  expect(!app.save() && std::string(editor::EditorAppTestAccess::fill(app)->value()) == "not-a-color",
         "Save refuses an invalid panel color and retains the field buffer");
  editor::EditorAppTestAccess::window(app).hide();
}
void invalid_selection_and_close() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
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
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  editor::EditorAppTestAccess::name(app)->value("Unsaved"); app.field_changed(editor::EditorAppTestAccess::name(app));
  // A valid pending edit now autosaves on leave. Invalid field buffers still
  // require Cancel/Discard/Save and may never publish the accepted draft.
  editor::EditorAppTestAccess::name(app)->value(""); app.field_changed(editor::EditorAppTestAccess::name(app));
  const auto before = layerc::test::read_file(fixture.path);
  {
    Answer answer("Cancel");
    expect(!app.may_leave(), "Cancel blocks leaving the dirty profile");
    expect(answer.delivered() && answer.title() == "Unsaved changes",
           "Cancel was delivered to the titled unsaved-changes dialog");
  }
  expect(app.session.document().profile().name == "Unsaved" &&
         layerc::test::read_file(fixture.path) == before, "cancel keeps accepted edits and the disk unchanged");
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
               !std::filesystem::exists(fixture.path) &&
           !app.session.has_document(), "confirmed deletion uses the real profile transaction");
  }
  editor::EditorAppTestAccess::window(app).hide();
}
void capture_cancel_and_small_window() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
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
  editor::EditorAppTestAccess::window(app).size(640, 480); Fl::check();
  expect(editor::EditorAppTestAccess::content(app)->w() > 0 && editor::EditorAppTestAccess::content(app)->h() > 0 &&
         editor::EditorAppTestAccess::status(app)->w() > 0 &&
         editor::EditorAppTestAccess::panel_name(app)->w() > 0 &&
         editor::EditorAppTestAccess::panel_name(app)->x() + editor::EditorAppTestAccess::panel_name(app)->w() <=
             editor::EditorAppTestAccess::panel_tab(app)->x() + editor::EditorAppTestAccess::panel_tab(app)->w(),
         "a small viewport scrolls intact forms rather than squeezing them into overlap");
  editor::EditorAppTestAccess::content(app)->scroll_to(0, 300); Fl::check();
  expect(editor::EditorAppTestAccess::content(app)->yposition() > 0, "the small viewport exposes the bottom status area by scrolling");
  for (auto *page : {editor::EditorAppTestAccess::visual(app)->group()}) {
    editor::EditorAppTestAccess::content(app)->scroll_to(100, 250);
    tab(app, page); Fl::check();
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
void menus_follow_document_history_and_context() {
  Fixture fixture;
  editor::EditorApp app; show(app);
  auto &bar = editor::EditorAppTestAccess::menus(app)->bar();
  expect(menu_item(bar, "&File/&New profile").active() &&
         !menu_item(bar, "&File/&Save").active() &&
         !menu_item(bar, "&Profile/&Delete...").active() &&
         !menu_item(bar, "&Edit/&Undo").active(),
         "an empty store enables New but not document/history commands");
  activate_menu(bar, "&File/&Save");
  expect(!app.session.has_document(), "even a direct disabled callback cannot create a document");
  activate_menu(bar, "&File/&New profile");
  expect(app.session.is_draft() && !menu_item(bar, "&Profile/&Delete...").active(),
         "New routes through the session model and draft deletion remains disabled");
  editor::EditorAppTestAccess::application(app)->value("menu.exe"); app.field_changed(editor::EditorAppTestAccess::application(app));
  activate_menu(bar, "&File/&Save");
  expect(!app.session.is_draft() && !app.session.has_unsaved_changes() &&
         menu_item(bar, "&Profile/&Delete...").active(), "menu Save durably publishes the draft");
  const auto original = app.session.document().profile().name;
  editor::EditorAppTestAccess::name(app)->value("Menu edit"); app.field_changed(editor::EditorAppTestAccess::name(app));
  expect(menu_item(bar, "&Edit/&Undo").active(), "accepted text updates menu history state");
  activate_menu(bar, "&Edit/&Undo");
  expect(app.session.document().profile().name == original &&
         menu_item(bar, "&Edit/&Redo").active(), "menu Undo restores data and enables Redo");
  activate_menu(bar, "&Edit/&Redo");
  expect(app.session.document().profile().name == "Menu edit", "menu Redo restores the accepted edit");
  Fl_Menu_Button context(0, 0, 0, 0);
  const auto before = app.session.document().profile();
  editor::EditorAppTestAccess::menus(app)->configure_context(context, editor::EditorMenuContext::profiles, false);
  expect(!menu_item(context, "&Duplicate").active() &&
         menu_item(context, "&New profile").active(), "empty-area context does not inherit selected actions");
  activate_menu(context, "&Duplicate");
  expect(app.session.document().profile() == before && !app.session.is_draft(),
         "a disabled empty-area callback cannot duplicate the previous selection");
  editor::EditorAppTestAccess::menus(app)->configure_context(context, editor::EditorMenuContext::profiles, true);
  expect(menu_item(context, "&Duplicate").active(), "selected-row context enables its own commands");
  {
    Answer answer("Cancel");
    activate_menu(context, "&Delete...");
    expect(answer.delivered() && std::filesystem::exists(app.session.document().path()),
           "menu deletion obeys dirty-cancel and preserves the store");
  }
  activate_menu(bar, "&View/&Cooldowns");
  const auto generation = app.session.edit_generation();
  const auto stored = layerc::test::read_file(app.session.document().path());
  editor::EditorAppTestAccess::duration(app)->value("nan"); app.field_changed(editor::EditorAppTestAccess::duration(app));
  activate_menu(bar, "&Bindings/Add &mouse");
  activate_menu(bar, "&View/&Panels");
  expect(std::string_view(editor::EditorAppTestAccess::duration(app)->value()) == "nan" &&
             editor::EditorAppTestAccess::pending(app) && generation == app.session.edit_generation() &&
             layerc::test::read_file(app.session.document().path()) == stored,
         "menu binding and navigation preserve invalid input, history and stored bytes");
  activate_menu(bar, "&Edit/&Undo");
  expect(std::string(editor::EditorAppTestAccess::duration(app)->value()) != "nan", "menu Undo explicitly discards invalid text");
  editor::EditorAppTestAccess::window(app).hide();
}
void context_rows_and_fixed_menu_geometry() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  auto *list = dynamic_cast<editor::ContextBrowser *>(editor::EditorAppTestAccess::profiles(app));
  if (!expect(list != nullptr, "profiles use a context browser") || !list) return;
  expect(list->row_at(list->x() + 10, list->y() + 10) == 1 &&
         list->row_at(list->x() + 10, list->y() + list->h() - 10) == 0,
         "FLTK row bounds distinguish a real row from empty list space");
  const auto row = list->row_bounds(1);
  expect(row && row->height > 0 && row->height < list->h() && row->contains(list->x() + 10, list->y() + 10) &&
         !list->row_bounds(list->size() + 1),
         "accessible row extents are one visible row, not the whole browser");
  auto *content = editor::EditorAppTestAccess::content(app);
  const auto inside = [&](Fl_Group *group) {
    return group && std::string(group->label()).empty() &&
           group->x() >= content->x() && group->y() >= content->y() &&
           group->x() + group->w() <= content->x() + content->w();
  };
  const auto overlaps = [](Fl_Group *a, Fl_Group *b) {
    return a->x() < b->x() + b->w() && b->x() < a->x() + a->w() &&
           a->y() < b->y() + b->h() && b->y() < a->y() + a->h();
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
  }
  const int bar_y = bar.y();
  expect(bar_y == 0 && bar.y() == 0 && bar.h() == editor::EditorMenus::bar_height &&
         bar.w() == editor::EditorAppTestAccess::window(app).w() &&
         editor::EditorAppTestAccess::content(app)->y() == bar.h() &&
         editor::EditorAppTestAccess::content(app)->h() > 0 &&
         editor::EditorAppTestAccess::content(app)->y() + editor::EditorAppTestAccess::content(app)->h() ==
             editor::EditorAppTestAccess::window(app).h(),
         "the top-level menu remains fixed above the small scrolling viewport");
  Fl_Menu_Button context(0, 0, 0, 0);
  editor::EditorAppTestAccess::menus(app)->configure_context(context, editor::EditorMenuContext::cooldowns, false);
  expect(menu_item(context, "&Add cooldown").active() &&
         !menu_item(context, "&Remove cooldown...").active(),
         "empty cooldown context permits Add but not removal of a previous row");
  editor::EditorAppTestAccess::menus(app)->configure_context(context, editor::EditorMenuContext::cooldowns, true);
  const auto before = app.session.document().profile().cooldowns.size();
  activate_menu(context, "&Add cooldown");
  expect(app.session.document().profile().cooldowns.size() == before + 1,
         "context Add uses the same validated command as the button");
  editor::EditorAppTestAccess::window(app).hide();
}
void document_shortcuts_and_native_text_keys() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  const auto original = app.session.document().profile().name;
  Fl::focus(editor::EditorAppTestAccess::name(app));
  editor::EditorAppTestAccess::name(app)->value("Shortcut edit"); app.field_changed(editor::EditorAppTestAccess::name(app));
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('z', FL_CTRL) &&
         app.session.document().profile().name == original,
         "document Ctrl+Z uses accepted history with a text field focused");
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('Z', FL_CTRL | FL_SHIFT) &&
         app.session.document().profile().name == "Shortcut edit",
         "Ctrl+Shift+Z restores the accepted document, not a widget-only buffer");
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('z', FL_CTRL) && editor::EditorAppTestAccess::menus(app)->shortcut('y', FL_CTRL) &&
         app.session.document().profile().name == "Shortcut edit",
         "Ctrl+Y redoes like the Windows editor");
  expect(!editor::EditorAppTestAccess::menus(app)->shortcut('a', FL_CTRL) && !editor::EditorAppTestAccess::menus(app)->shortcut('c', FL_CTRL) &&
         !editor::EditorAppTestAccess::menus(app)->shortcut('v', FL_CTRL) && !editor::EditorAppTestAccess::menus(app)->shortcut('e', FL_CTRL) &&
         !editor::EditorAppTestAccess::menus(app)->shortcut('z', FL_CTRL | FL_ALT),
         "native select/copy/paste/end and unmatched modifier combinations are not intercepted");
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('s', FL_CTRL) && !app.session.has_unsaved_changes() &&
         layerc::test::read_file(fixture.path).value_or("").find("Shortcut edit") != std::string::npos,
         "the shared shortcut dispatcher durably saves accepted edits");
  editor::EditorAppTestAccess::window(app).hide();
}
void document_f2_selects_name_fields() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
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
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  const auto original = app.session.document().profile().game.executable_name;
  Fl::focus(editor::EditorAppTestAccess::application(app));
  editor::EditorAppTestAccess::application(app)->insert_position(editor::EditorAppTestAccess::application(app)->size());
  (void)editor::EditorAppTestAccess::application(app)->replace(editor::EditorAppTestAccess::application(app)->size(), editor::EditorAppTestAccess::application(app)->size(), "x", 1);
  app.field_changed(editor::EditorAppTestAccess::application(app));
  expect(app.apply_fields() && app.session.document().profile().game.executable_name == original + "x",
         "the typed executable name is an accepted document edit");
  Fl::e_keysym = 'z';
  Fl::e_state = FL_CTRL;
  Fl::e_text = const_cast<char *>("\x1a");
  Fl::e_length = 1;
  expect(Fl::handle(FL_KEYBOARD, &editor::EditorAppTestAccess::window(app)) != 0 &&
         app.session.document().profile().game.executable_name == original,
         "a dispatched Ctrl+Z undoes the document edit, not only the field's text");
  Fl::e_state = 0;
  editor::EditorAppTestAccess::window(app).hide();
}
void application_field_and_turn_on_contracts() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  using Access = editor::EditorAppTestAccess;
  tab(app, Access::profile_tab(app));
  auto *application = Access::application(app);
  auto *exact = Access::exact_path(app);
  if (!expect(application && exact, "application controls exist")) return;
  const auto game = [&] { return app.session.document().profile().game; };
  const std::string absolute = editor::windows_editor_keys ? "C:\\Games\\fixture.exe" : "/games/fixture.exe";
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
    const auto *item = menus->bar().find_item("&Profile/Turn &on profile");
    if (item == nullptr) item = menus->bar().find_item("&Profile/Turn &off profile");
    return item ? std::string(item->label()) : std::string{};
  };
  const bool enabled = app.session.document().profile().enabled;
  menus->update();
  expect(label() == (enabled ? "Turn &off profile" : "Turn &on profile"),
         "the Profile menu offers the opposite of the saved state");
  app.command(editor::EditorCommand::toggle_enabled);
  menus->update();
  expect(app.session.document().profile().enabled == !enabled &&
             label() == (enabled ? "Turn &on profile" : "Turn &off profile"),
         "Turn on / Turn off flips the saved state and relabels");
  Access::window(app).hide();
}

void advanced_view_toggle_contracts() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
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
  activate_menu(menus->bar(), "&View/Show &advanced settings");
  expect(app.advanced_shown(), "the menu shows advanced settings");
  expect(isolated.visible_r(), "isolate capture appears with advanced settings");
  activate_menu(menus->bar(), "&View/&Bindings");
  const auto *bindings = editor::EditorAppTestAccess::binding_tab(app);
  expect(code->visible_r() && code->active_r() && Fl::focus() && bindings->contains(Fl::focus()),
         "the Bindings menu moves focus into the group with the scan code available");
  const int index = menus->bar().find_index("&View/Show &advanced settings");
  expect(index >= 0 && (menus->bar().menu()[index].flags & FL_MENU_VALUE) != 0,
         "the menu item follows the advanced view");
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
  app.command(editor::EditorCommand::advanced_view);
  expect(!app.advanced_shown(), "the command hides advanced settings again");
  expect(!charges->visible_r() && std::string_view(charges->value()) == "7",
         "hiding again keeps the charges value");
  expect((menus->bar().menu()[index].flags & FL_MENU_VALUE) == 0,
         "the menu item unchecks when advanced settings hide");
  editor::EditorAppTestAccess::window(app).hide();
}
} // namespace

void save_as_shortcut_saves_separate_named_profile();
void open_profiles_folder_passes_private_store_to_launcher();
void choose_running_opens_detected_tasks();
void detected_tasks_refreshes_and_closes();
void duplicate_cooldown_menu_context_and_shortcut();
void hide_when_ready_updates_panel_and_keeps_edit_preview_visible();
void split_grouped_bars_creates_independent_panels_in_one_edit();
void runtime_diagnostics_copies_unformatted_json_and_closes();
void about_shows_product_and_copies_build_details();

#ifdef LAYERC_TEST_XTEST
void linux_editor_focused_keyboard_capture_contracts();
#define LAYERC_FOCUSED_CAPTURE_CASE \
  , LAYERC_TEST_CASE(linux_editor_focused_keyboard_capture_contracts)
#else
#define LAYERC_FOCUSED_CAPTURE_CASE
#endif

#ifdef _WIN32
void windows_editor_platform_exclusions();
void windows_fltk_number_field_range();
void windows_fltk_nested_menu_uia();
#define LAYERC_PLATFORM_WIDGET_CASES \
  LAYERC_TEST_CASE(windows_editor_platform_exclusions), \
  LAYERC_TEST_CASE(windows_fltk_number_field_range), \
  LAYERC_TEST_CASE(windows_fltk_nested_menu_uia),
#define LAYERC_CALIBRATION_LAYOUT_CASE
#define LAYERC_NATIVE_CAPTURE_CASE
#define LAYERC_TASK_PICK_CASES \
  LAYERC_TEST_CASE(task_at_screen_point_maps_fixture_window), \
  LAYERC_TEST_CASE(tasks_picker_restores_capture), \
  LAYERC_TEST_CASE(tasks_pick_needs_capture_watch), \
  LAYERC_TEST_CASE(tasks_pick_loss_and_keys),
#else
#define LAYERC_PLATFORM_WIDGET_CASES \
  LAYERC_TEST_CASE(linux_editor_accessibility_tree_rows), \
  LAYERC_TEST_CASE(linux_editor_accessibility_descriptions), \
  LAYERC_TEST_CASE(linux_editor_accessibility_hint_and_names), \
  LAYERC_TEST_CASE(linux_editor_accessibility_color_names), \
  LAYERC_TEST_CASE(linux_editor_accessibility_announcements), \
  LAYERC_TEST_CASE(linux_editor_accessibility_popup_focus_events), \
  LAYERC_TEST_CASE(linux_editor_number_field_value), \
  LAYERC_TEST_CASE(linux_editor_accessibility_keeps_fltk_file_chooser),
#define LAYERC_CALIBRATION_LAYOUT_CASE LAYERC_TEST_CASE(linux_editor_calibration_layout_contracts),
#define LAYERC_NATIVE_CAPTURE_CASE , LAYERC_TEST_CASE(calibration_unavailable_and_owned_capture)
#define LAYERC_TASK_PICK_CASES
#endif
void profile_identity_and_browse();
void disabled_action_reasons();
void panel_items_fit_their_fields();
void fltk_kit_main_control_geometry();
void fltk_kit_dialog_control_geometry();
void fltk_kit_dialog_keyboard();
void fltk_kit_item_geometry();
void fltk_kit_preview_motion();
void fltk_kit_preview_states();
void fltk_kit_layout_geometry();
void fltk_kit_label_accessibility();
void fltk_kit_painter_contracts(); void fltk_kit_disabled_ink_contracts();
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
  return layerc::test::run({
  LAYERC_TEST_CASE(fltk_kit_disabled_ink_contracts),
  LAYERC_PLATFORM_WIDGET_CASES
  LAYERC_TEST_CASE(profile_identity_and_browse), LAYERC_TEST_CASE(disabled_action_reasons),
  LAYERC_TEST_CASE(panel_items_fit_their_fields),
  LAYERC_TEST_CASE(fltk_kit_main_control_geometry),
  LAYERC_TEST_CASE(fltk_kit_dialog_control_geometry),
  LAYERC_TEST_CASE(fltk_kit_dialog_keyboard),
  LAYERC_TEST_CASE(fltk_kit_item_geometry),
  LAYERC_TEST_CASE(fltk_kit_preview_motion),
  LAYERC_TEST_CASE(fltk_kit_preview_states),
  LAYERC_TEST_CASE(fltk_kit_layout_geometry), LAYERC_TEST_CASE(fltk_kit_label_accessibility),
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
  LAYERC_TEST_CASE(appearance_checks_diagnostics_both_modes),
  LAYERC_TEST_CASE(save_as_shortcut_saves_separate_named_profile),
  LAYERC_TEST_CASE(open_profiles_folder_passes_private_store_to_launcher),
  LAYERC_TEST_CASE(choose_running_opens_detected_tasks),
  LAYERC_TEST_CASE(detected_tasks_refreshes_and_closes),
  LAYERC_TEST_CASE(duplicate_cooldown_menu_context_and_shortcut),
  LAYERC_TEST_CASE(hide_when_ready_updates_panel_and_keeps_edit_preview_visible),
  LAYERC_TEST_CASE(split_grouped_bars_creates_independent_panels_in_one_edit),
  LAYERC_TEST_CASE(runtime_diagnostics_copies_unformatted_json_and_closes),
  LAYERC_TEST_CASE(about_shows_product_and_copies_build_details),
  LAYERC_TEST_CASE(automation_validate_json_is_a_dry_run),
  LAYERC_CALIBRATION_LAYOUT_CASE
  LAYERC_TEST_CASE(linux_editor_black_accent_dialog_contracts),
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
  LAYERC_TEST_CASE(steady_wake_refuses_without_wall_clock_fallback),
  LAYERC_TEST_CASE(linux_fd_range_refuses_unwatchable_descriptors),
  LAYERC_TEST_CASE(steady_timeout_retries_refused_wakes),
  LAYERC_TEST_CASE(steady_timer_retry_keeps_loop_idle),
  LAYERC_TEST_CASE(editor_reports_refused_timers_once),
  LAYERC_TEST_CASE(editor_drops_queued_timer_reports_on_teardown),
  LAYERC_TEST_CASE(steady_timers_wait_out_native_modal_loops),
  LAYERC_TEST_CASE(linux_editor_empty_template_apply_is_not_an_edit),
  LAYERC_TEST_CASE(linux_editor_typed_item_controls),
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
  LAYERC_TASK_PICK_CASES
  LAYERC_TEST_CASE(empty_draft_save_and_reopen),
  LAYERC_TEST_CASE(text_history_and_invalid_navigation),
  LAYERC_TEST_CASE(cooldowns_bindings_and_panels),
  LAYERC_TEST_CASE(invalid_selection_and_close),
  LAYERC_TEST_CASE(dirty_cancel_discard_and_delete),
  LAYERC_TEST_CASE(capture_cancel_and_small_window),
  LAYERC_TEST_CASE(main_window_three_slots),
  LAYERC_TEST_CASE(automation_window_measured_layout),
  LAYERC_TEST_CASE(menus_follow_document_history_and_context),
  LAYERC_TEST_CASE(context_rows_and_fixed_menu_geometry),
  LAYERC_TEST_CASE(document_shortcuts_and_native_text_keys),
  LAYERC_TEST_CASE(document_f2_selects_name_fields),
  LAYERC_TEST_CASE(routed_ctrl_z_precedes_field_undo),
  LAYERC_TEST_CASE(automation_history_and_invalid_properties),
  LAYERC_TEST_CASE(automation_tool_window_lifecycle),
  LAYERC_TEST_CASE(automation_json_and_simulator_lifetime),
  LAYERC_TEST_CASE(automation_trace_disconnect),
  LAYERC_TEST_CASE(editor_file_chooser_routing),
#ifdef _WIN32
  LAYERC_TEST_CASE(calibration_confirms_separate_window_only_when_exclusion_requested),
#endif
  LAYERC_TEST_CASE(visual_page_history_and_cancel),
  LAYERC_TEST_CASE(visual_remove_refuses_nested_selection_change),
  LAYERC_TEST_CASE(calibration_mask_coalesced_pointer_strokes)
  LAYERC_NATIVE_CAPTURE_CASE
  LAYERC_FOCUSED_CAPTURE_CASE});
}
