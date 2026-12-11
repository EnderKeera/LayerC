// Deterministic tests of the actual FLTK frontend, not native-input evidence.
// All writes/control attempts are in private fixtures. Native ATK tree
// regressions live in this target; remote AT-SPI behaviour is covered by the
// disposable GUI walkthrough.
#include "editor_app.hpp"
#include "editor_file_chooser.hpp"
#include "editor_style.hpp"
#include "a11y/fltk_semantics.hpp"
#include "profile_edit.hpp"
#include "automation_graph.hpp"
#include "calibration_window.hpp"
#include "cooldown_groups_window.hpp"
#include "export_selection_window.hpp"
#include "appearance_window.hpp"
#include "linux_editor_test_access.hpp"
#include "editor_test_environment.hpp"
#include "platform/calibration_service.hpp"
#include "platform/editor_options.hpp"
#ifdef _WIN32
#include "platform/win32/window_chrome.hpp"
#include "platform/win32/window_settings.hpp"
#endif
#include "platform/services.hpp"
#include "layerc/core/profile.hpp"
#ifndef _WIN32
#include "layerc/core/calibration_readiness.hpp"
#endif
#include "layerc/platform/profile_store.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Multiline_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Window.H>
#ifdef _WIN32
#include <FL/platform.H>
#else
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>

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
void linux_editor_review_regressions();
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
void diagnostics_summary_raw_and_retry();
void appearance_checks_diagnostics_both_modes();
void automation_validate_json_is_a_dry_run();
void linux_editor_calibration_layout_contracts();
void linux_editor_black_accent_dialog_contracts();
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
namespace editor = layerc::editor;
namespace core = layerc::core;
namespace platform = layerc::platform;
using layerc::test::expect;

class Fixture final {
public:
  Fixture()
      : temp_("layerc-editor-widget", layerc::test::EditorTestScope::widget,
              "fixture control namespace is private") {
    path = platform::profile_directory() / "fixture.json";
  }
  void store() {
    auto profile = editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
    expect(platform::write_profile_file(path, core::serialize_profile_json(profile)).ok(),
           "store only a private fixture");
  }
  std::filesystem::path path;
private:
  layerc::test::EditorTestEnvironment temp_;
};

struct Reply {
  std::string label;
  int attempts{};
  bool delivered{};
  std::function<void()> before;
  std::string title;
};
Fl_Button *find_button(Fl_Group &group, const std::string &label) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *button = dynamic_cast<Fl_Button *>(child);
        button && button->visible_r() && button->label() && label == button->label())
      return button;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *button = find_button(*nested, label)) return button;
  }
  return nullptr;
}
void reply(void *data) {
  auto &choice = *static_cast<Reply *>(data);
  if (auto *modal = Fl::modal()) {
    if (auto *button = find_button(*modal, choice.label)) {
      if (choice.before) choice.before();
      if (modal->label()) choice.title = modal->label();
      choice.delivered = true; button->do_callback(); return;
    }
    if (++choice.attempts >= 100) { modal->hide(); return; }
  } else if (++choice.attempts >= 100) return;
  Fl::add_timeout(.01, reply, data);
}
class Answer final {
public:
  explicit Answer(std::string label, std::function<void()> before = {})
      : choice_{std::move(label), 0, false, std::move(before), {}} {
    Fl::add_timeout(.01, reply, &choice_);
  }
  ~Answer() { Fl::remove_timeout(reply, &choice_); }
  [[nodiscard]] bool delivered() const { return choice_.delivered; }
  // Title of the modal that received the answer; confirmations name their action.
  [[nodiscard]] const std::string &title() const { return choice_.title; }
private:
  Reply choice_;
};
void show(editor::EditorApp &app) { app.build(); editor::EditorAppTestAccess::window(app).show(); Fl::check(); }
// Lets a due autosave finish before a modal that an FLTK timer answers. The
// autosave waits on the OS clock, so the two would otherwise race: a reply that
// closes the modal first lets the save run before the confirmation's guard.
void drain_autosave(editor::EditorApp &app) {
  for (int spin = 0; spin < 500 && editor::EditorAppTestAccess::autosave_pending(app); ++spin)
    Fl::wait(0.01);
  expect(!editor::EditorAppTestAccess::autosave_pending(app), "the pending autosave completes");
}
void tab(editor::EditorApp &app, Fl_Group *group) {
  editor::EditorAppTestAccess::show_page(app, group);
}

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
void automation_window_measured_layout() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  using Access = editor::EditorAppTestAccess;
  Access::automation(app)->show();
  Fl::check();
  auto *win = Access::automation_window(app);
  if (!expect(win != nullptr && Access::automation(app)->shown() && win->visible_r(),
              "the automation window shows")) return;
  // The page group is the measured AutomationContent: the group whose direct
  // children include the view choice.
  Fl_Group *content = nullptr;
  Fl_Choice *view = nullptr;
  const std::function<void(Fl_Group *)> find = [&](Fl_Group *group) {
    if (content != nullptr || group == nullptr) return;
    for (int i = 0; i < group->children(); ++i) {
      auto *child = group->child(i);
      if (child->label() != nullptr && std::string(child->label()) == "Automation view") {
        content = group;
        view = dynamic_cast<Fl_Choice *>(child);
        return;
      }
    }
    for (int i = 0; i < group->children(); ++i) find(group->child(i)->as_group());
  };
  find(win->as_group());
  if (!expect(content != nullptr && view != nullptr, "the automation content group is found")) return;
  struct Rect { int x, y, w, h; };
  const auto rects_overlap = [](const Rect &a, const Rect &b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
  };
  const auto check = [&](const char *tag) {
    bool siblings_ok = true;
    bool inside_ok = true;
    const std::function<void(Fl_Group *)> walk = [&](Fl_Group *group) {
      if (group == nullptr || !group->visible_r()) return;
      std::vector<Fl_Widget *> visible;
      for (int i = 0; i < group->children(); ++i) {
        auto *child = group->child(i);
        if (!child->visible_r() || child->w() <= 0 || child->h() <= 0) continue;
        visible.push_back(child);
        if (child->x() < group->x() || child->y() < group->y() ||
            child->x() + child->w() > group->x() + group->w() ||
            child->y() + child->h() > group->y() + group->h()) {
          inside_ok = false;
          std::fprintf(stderr, "outside parent (%s): \"%s\" at %d,%d %dx%d in group at %d,%d %dx%d\n",
                       tag, child->label() ? child->label() : "", child->x(), child->y(),
                       child->w(), child->h(), group->x(), group->y(), group->w(), group->h());
        }
        if (child->x() < content->x() || child->y() < content->y() ||
            child->x() + child->w() > content->x() + content->w() ||
            child->y() + child->h() > content->y() + content->h()) {
          inside_ok = false;
          std::fprintf(stderr, "outside content (%s): \"%s\" at %d,%d %dx%d content %dx%d\n", tag,
                       child->label() ? child->label() : "", child->x(), child->y(), child->w(),
                       child->h(), content->w(), content->h());
        }
      }
      for (std::size_t a = 0; a < visible.size(); ++a)
        for (std::size_t b = a + 1; b < visible.size(); ++b) {
          const Rect ra{visible[a]->x(), visible[a]->y(), visible[a]->w(), visible[a]->h()};
          const Rect rb{visible[b]->x(), visible[b]->y(), visible[b]->w(), visible[b]->h()};
          if (rects_overlap(ra, rb)) {
            siblings_ok = false;
            std::fprintf(stderr, "overlap (%s): \"%s\" and \"%s\"\n", tag,
                         visible[a]->label() ? visible[a]->label() : "",
                         visible[b]->label() ? visible[b]->label() : "");
          }
        }
      for (int i = 0; i < group->children(); ++i) walk(group->child(i)->as_group());
    };
    walk(content);
    expect(siblings_ok, tag);
    expect(inside_ok, tag);
  };
  check("automation basic view: measured siblings do not overlap and stay inside");
  int area_x = 0, area_y = 0, area_w = 0, area_h = 0;
  Fl::screen_work_area(area_x, area_y, area_w, area_h, win->screen_num());
  expect(win->decorated_w() <= area_w && win->decorated_h() <= area_h,
         "the automation window fits the work area");
  for (int v = 1; v < 4; ++v) {
    view->value(v);
    view->do_callback();
    Fl::check();
    expect(Access::automation(app)->shown() && win->visible_r(), "automation window stays shown");
    check(v == 1 ? "automation simulation view: measured siblings do not overlap and stay inside"
        : v == 2 ? "automation advanced view: measured siblings do not overlap and stay inside"
                 : "automation live view: measured siblings do not overlap and stay inside");
  }
  Access::automation(app)->hide();
  Access::window(app).hide();
}
void main_window_three_slots() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  using Access = editor::EditorAppTestAccess;
  auto &window = Access::window(app);
  auto *content = Access::content(app);
  // Layout flows store content coordinates in children (the same convention
  // fltk_kit_metrics_tests edges() checks), so compare stored x/y directly.
  const auto abs_x = [](const Fl_Widget *widget) { return widget->x(); };
  const auto abs_y = [](const Fl_Widget *widget) { return widget->y(); };
  struct Rect { int x, y, w, h; };
  const auto rects_overlap = [](const Rect &a, const Rect &b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
  };
  const auto visible_widgets = [](Fl_Group *group) {
    std::vector<Fl_Widget *> result;
    const std::function<void(Fl_Widget *)> walk = [&](Fl_Widget *widget) {
      if (widget->visible_r()) result.push_back(widget);
      if (auto *sub = widget->as_group())
        for (int i = 0; i < sub->children(); ++i) walk(sub->child(i));
    };
    for (int i = 0; i < group->children(); ++i) walk(group->child(i));
    return result;
  };
  const auto no_cross_group_overlap = [&](const char *message) {
    std::vector<std::pair<Fl_Group *, std::vector<Fl_Widget *>>> pages;
    for (int i = 0; i < content->children(); ++i) {
      auto *page = content->child(i)->as_group();
      if (page != nullptr && page->visible_r()) pages.emplace_back(page, visible_widgets(page));
    }
    bool overlap = false;
    for (std::size_t a = 0; a < pages.size() && !overlap; ++a)
      for (std::size_t b = a + 1; b < pages.size() && !overlap; ++b)
        for (auto *wa : pages[a].second) {
          const Rect ra{abs_x(wa), abs_y(wa), wa->w(), wa->h()};
          for (auto *wb : pages[b].second) {
            const Rect rb{abs_x(wb), abs_y(wb), wb->w(), wb->h()};
            if (rects_overlap(ra, rb)) { overlap = true; break; }
          }
          if (overlap) break;
        }
    expect(!overlap, message);
  };
  const int wide_w = editor::kit::metric(editor::kit::Metric::preview_from) +
                     editor::kit::metric(editor::kit::Metric::sidebar_max) +
                     editor::kit::metric(editor::kit::Metric::slot_min) * 3 +
                     editor::kit::metric(editor::kit::Metric::margin) * 4 +
                     editor::kit::metric(editor::kit::Metric::gap_main) * 4 + editor::kit::scaled(100);
  window.size(wide_w, editor::kit::scaled(800));
  Fl::check();
  expect(Access::preview(app) != nullptr && Access::preview(app)->visible_r(),
         "the preview is visible at 1200 px wide");
  editor::EditorAppTestAccess::show_page(app, Access::cooldown_tab(app));
  auto *visual_group = Access::visual(app)->group();
  auto *visual_summary = visual_group->children() > 0 ? visual_group->child(0) : nullptr;
  expect(visual_summary != nullptr &&
             abs_x(Access::cooldown_name(app)) < abs_x(visual_summary) &&
             abs_x(visual_summary) < abs_x(Access::panel_name(app)),
         "the three slots run cooldown, visual, panel left to right");
  bool inside = true;
  for (int i = 0; i < content->children() && inside; ++i) {
    auto *page = content->child(i)->as_group();
    if (page == nullptr || !page->visible_r()) continue;
    for (auto *widget : visible_widgets(page)) {
      if (abs_x(widget) < abs_x(page) || abs_y(widget) < abs_y(page) ||
          abs_x(widget) + widget->w() > abs_x(page) + page->w() ||
          abs_y(widget) + widget->h() > abs_y(page) + page->h()) {
        inside = false;
        std::fprintf(stderr, "outside extent: pageIndex %d page \"%s\" widget \"%s\" at %d,%d %dx%d page at %d,%d %dx%d\n",
                     i, page->label() ? page->label() : "", widget->label() ? widget->label() : "",
                     abs_x(widget), abs_y(widget), widget->w(), widget->h(), abs_x(page), abs_y(page),
                     page->w(), page->h());
      }
    }
  }
  expect(inside, "every visible widget stays inside its page group's laid-out extent");
  no_cross_group_overlap("visible widgets of different page groups do not overlap");
  app.set_advanced_shown(false);
  Fl::check();
  no_cross_group_overlap("toggling advanced off keeps page groups overlap-free");
  app.set_advanced_shown(true);
  Fl::check();
  no_cross_group_overlap("toggling advanced on keeps page groups overlap-free");
  const auto lists_show_three_rows = [&](const char *message) {
    const auto three_rows = [](Fl_Widget *list) {
      if (list == nullptr)
        return false;
      int lw = 0, lh = 0;
      list->measure_label(lw, lh);
      return list->h() >= 3 * lh;
    };
    expect(three_rows(Access::cooldowns(app)) && three_rows(Access::items(app)), message);
  };
  lists_show_three_rows("cooldown and panel lists each show at least three rows at wide size");
  const auto label_rects_clear = [&](const char *message) {
    struct Entry {
      Fl_Widget *widget;
      Rect label;
      Rect rect;
    };
    std::vector<Entry> entries;
    const std::function<void(Fl_Widget *)> walk = [&](Fl_Widget *widget) {
      if (auto *sub = widget->as_group())
        for (int i = 0; i < sub->children(); ++i)
          walk(sub->child(i));
      if (!widget->visible_r() || widget->label() == nullptr || widget->label()[0] == '\0')
        return;
      int lw = 0, lh = 0;
      widget->measure_label(lw, lh);
      if (lw <= 0 || lh <= 0)
        return;
      Rect lr{};
      const int align = widget->align();
      if ((align & FL_ALIGN_INSIDE) != 0)
        return;
      if ((align & FL_ALIGN_TOP) != 0 && (align & FL_ALIGN_LEFT) != 0)
        lr = Rect{widget->x(), widget->y() - lh, lw, lh};
      else if ((align & FL_ALIGN_LEFT) != 0)
        lr = Rect{widget->x() - lw - Fl::box_dw(widget->box()),
                  widget->y() + std::max(0, (widget->h() - lh) / 2), lw, lh};
      else
        return;
      entries.push_back(Entry{widget, lr, Rect{widget->x(), widget->y(), widget->w(), widget->h()}});
    };
    for (int i = 0; i < content->children(); ++i)
      walk(content->child(i));
    const auto related = [](Fl_Widget *a, Fl_Widget *b) {
      for (Fl_Widget *p = b; p != nullptr; p = p->parent())
        if (p == a)
          return true;
      for (Fl_Widget *p = a; p != nullptr; p = p->parent())
        if (p == b)
          return true;
      return false;
    };
    bool clear = true;
    for (const auto &entry : entries) {
      if (!clear)
        break;
      for (const auto &other : entries) {
        if (&other == &entry || related(entry.widget, other.widget))
          continue;
        if (rects_overlap(entry.label, other.rect) || rects_overlap(entry.label, other.label)) {
          clear = false;
          std::fprintf(stderr, "label overlap: \"%s\" label rect %d,%d %dx%d vs \"%s\"\n",
                       entry.widget->label(), entry.label.x, entry.label.y, entry.label.w,
                       entry.label.h, other.widget->label() ? other.widget->label() : "");
          break;
        }
      }
    }
    expect(clear, message);
  };
  label_rects_clear("no visible label overlaps another widget or label at wide size");
  window.size(editor::kit::scaled(1200), editor::kit::scaled(800));
  Fl::check();
  editor::EditorAppTestAccess::show_page(app, Access::cooldown_tab(app));
  Fl::check();
  Fl_Widget *save_button = nullptr;
  const std::function<void(Fl_Widget *)> find_save = [&](Fl_Widget *widget) {
    if (save_button == nullptr && widget->label() != nullptr &&
        (std::string(widget->label()) == "&Save" || std::string(widget->label()) == "Save"))
      save_button = widget;
    if (auto *sub = widget->as_group())
      for (int i = 0; i < sub->children(); ++i)
        find_save(sub->child(i));
  };
  find_save(content);
  const int save_rel_bottom =
      save_button ? save_button->y() + save_button->h() -
                        (content->y() - content->yposition())
                  : -1;
  const int viewport_h = content->h();
  const int margin = editor::kit::metric(editor::kit::Metric::margin);
  int laid_bottom = 0;
  for (int index = 0; index < content->children(); ++index) {
    const Fl_Widget *child = content->child(index);
    laid_bottom = std::max(laid_bottom, child->y() + child->h() -
                                            (content->y() - content->yposition()));
  }
  expect(content->xposition() >= 0 && content->yposition() >= 0,
         "relayout leaves the scroll positions non-negative");
  {
    // The scroll origin marker is the first child, placed at the origin on
    // every layout, and never a label or accessible element.
    const Fl_Widget *marker = content->children() > 0 ? content->child(0) : nullptr;
    expect(marker != nullptr && marker->w() == 1 && marker->h() == 1 &&
               marker->box() == FL_NO_BOX && (marker->label() == nullptr || *marker->label() == '\0') &&
               marker->x() == content->x() - content->xposition() &&
               marker->y() == content->y() - content->yposition(),
           "the scroll origin marker sits at the content origin after relayout");
    for (Fl_Hold_Browser *list : {Access::profiles(app), Access::items(app)})
      expect(list != nullptr && list->has_scrollbar() == Fl_Browser_::VERTICAL,
             "sidebar lists never show a horizontal scrollbar");
  }
  if (content->yposition() == 0) {
    Fl_Widget *first_sidebar_button = nullptr;
    const std::function<void(Fl_Widget *)> find_first = [&](Fl_Widget *widget) {
      if (first_sidebar_button != nullptr) return;
      if (widget->label() != nullptr && widget->visible_r() &&
          (std::string(widget->label()) == "&New" ||
           std::string(widget->label()) == "New"))
        first_sidebar_button = widget;
      if (auto *sub = widget->as_group())
        for (int i = 0; i < sub->children(); ++i) find_first(sub->child(i));
    };
    find_first(content);
    expect(first_sidebar_button != nullptr &&
               first_sidebar_button->y() == content->y() + margin,
           "with no scroll offset the first sidebar button sits at the top margin");
  }
  if (laid_bottom <= viewport_h) {
    content->position(0, 0);
    Fl::check();
    expect(save_button != nullptr && save_rel_bottom <= viewport_h &&
               save_button->visible_r(),
           "at 1200x800 the grown window shows all content without scrolling and "
           "Save is inside the viewport");
  } else {
    const int target = std::max(0, laid_bottom + margin - viewport_h);
    content->scroll_to(content->xposition(), target);
    Fl::check();
    const int inner_bottom =
        content->y() + content->h() -
        (content->hscrollbar.visible() ? content->hscrollbar.h() : 0);
    expect(save_button != nullptr && save_button->y() >= content->y() &&
               save_button->y() + save_button->h() <= inner_bottom,
           "when the needed height exceeds the work area, scrolling to the end "
           "brings Save inside the viewport");
  }
  window.size(editor::kit::metric(editor::kit::Metric::preview_from) - editor::kit::scaled(50), editor::kit::scaled(800));
  Fl::check();
  expect(Access::preview(app) == nullptr || !Access::preview(app)->visible_r(),
         "the preview hides at 900 px wide");
  editor::EditorAppTestAccess::show_page(app, Access::panel_tab(app));
  Fl_Widget *position_button = nullptr;
  const std::function<void(Fl_Widget *)> find_button = [&](Fl_Widget *widget) {
    if (widget->label() != nullptr && std::string(widget->label()).starts_with("Position on window"))
      position_button = widget;
    if (auto *sub = widget->as_group())
      for (int i = 0; i < sub->children(); ++i) find_button(sub->child(i));
  };
  find_button(Access::panel_tab(app));
  auto *panel_group = Access::panel_tab(app);
  expect(position_button != nullptr && position_button->visible_r() &&
             abs_x(position_button) >= abs_x(panel_group) && abs_y(position_button) >= abs_y(panel_group) &&
             abs_x(position_button) + position_button->w() <= abs_x(panel_group) + panel_group->w() &&
             abs_y(position_button) + position_button->h() <= abs_y(panel_group) + panel_group->h(),
         "Position on window stays inside the panel group at 900 px wide");
  lists_show_three_rows("cooldown and panel lists each show at least three rows at 900 px wide");
  label_rects_clear("no visible label overlaps another widget or label at 900 px wide");
  window.hide();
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
  editor::EditorAppTestAccess::duration(app)->value("nan"); app.field_changed(editor::EditorAppTestAccess::duration(app));
  activate_menu(bar, "&View/&Panels");
  expect(std::string(editor::EditorAppTestAccess::duration(app)->value()) == "nan", "menu navigation retains an invalid local field buffer");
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
  editor::EditorAppTestAccess::window(app).size(640, 480); Fl::check();
  const int bar_y = bar.y();
  std::fprintf(stderr, "menu geometry: bar_y %d bar %d,%d %dx%d window %dx%d content %d,%d %dx%d barHeight %d\n",
               bar_y, bar.x(), bar.y(), bar.w(), bar.h(), editor::EditorAppTestAccess::window(app).w(),
               editor::EditorAppTestAccess::window(app).h(), editor::EditorAppTestAccess::content(app)->x(),
               editor::EditorAppTestAccess::content(app)->y(), editor::EditorAppTestAccess::content(app)->w(),
               editor::EditorAppTestAccess::content(app)->h(), editor::EditorMenus::bar_height);
  expect(bar_y == 0 && bar.y() == 0 && bar.w() == editor::EditorAppTestAccess::window(app).w() &&
         editor::EditorAppTestAccess::content(app)->y() == bar.h() &&
         editor::EditorAppTestAccess::content(app)->h() > 0 &&
         editor::EditorAppTestAccess::content(app)->y() + editor::EditorAppTestAccess::content(app)->h() <=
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
Fl_Widget *find_control(Fl_Group &group, const std::string_view label) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (child->label() && label == child->label()) return child;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *found = find_control(*nested, label)) return found;
  }
  return nullptr;
}
template <typename Widget>
Widget &automation_control(editor::EditorApp &app, const std::string_view label) {
  auto *widget = dynamic_cast<Widget *>(find_control(*editor::EditorAppTestAccess::automation(app)->group(), label));
  expect(widget != nullptr, "the automation page owns the named control");
  return *widget;
}
void automation_history_and_invalid_properties() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  app.command(editor::EditorCommand::automation);
  expect(editor::EditorAppTestAccess::automation(app)->shown(), "Tools Automation opens the tool window");
  auto &create = automation_control<Fl_Button>(app, "New automation");
  create.do_callback();
  expect(app.session.document().automation() && app.session.can_undo(),
         "a blank preset goes through document history");
  auto &palette = automation_control<Fl_Choice>(app, "Node palette");
  palette.value(0);
  automation_control<Fl_Button>(app, "Add node").do_callback();
  expect(app.session.document().automation()->automations.front().rules.size() == 1,
         "the node palette adds a validated input rule");
  const auto graph_before = editor::automation_graph_json(app.session.document().automation());
  auto &priority = automation_control<Fl_Input>(app, "Priority");
  priority.value("bad"); priority.do_callback();
  automation_control<Fl_Button>(app, "Apply properties").do_callback();
  expect(editor::automation_graph_json(app.session.document().automation()) == graph_before &&
         std::string(priority.value()) == "bad" && !app.save(),
         "invalid properties stay local and Save cannot publish them");
  editor::EditorAppTestAccess::automation(app)->close();
  expect(editor::EditorAppTestAccess::automation(app)->shown() && std::string(priority.value()) == "bad",
         "invalid automation fields keep the Automation window open on Close without discarding text");
  tab(app, editor::EditorAppTestAccess::cooldown_tab(app));
  expect(editor::EditorAppTestAccess::automation(app)->shown(),
         "invalid automation fields block main-window navigation");
  app.command(editor::EditorCommand::undo);
  expect(editor::automation_graph_json(app.session.document().automation()) == graph_before && std::string(priority.value()) != "bad",
         "Undo explicitly discards the invalid property buffer without undoing the graph");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().automation()->automations.front().rules.empty(),
         "the next Undo reverses the accepted palette edit");
  app.command(editor::EditorCommand::redo);
  expect(editor::automation_graph_json(app.session.document().automation()) == graph_before, "Redo restores the accepted graph");
  auto &name = automation_control<Fl_Input>(app, "Automation name");
  name.value("A/B & Unicode Δ"); name.do_callback();
  automation_control<Fl_Button>(app, "Apply properties").do_callback();
  expect(app.session.document().automation()->automations.front().name == "A/B & Unicode Δ",
         "Apply properties accepts UTF-8 names without menu-label parsing");
  expect(app.save() && !app.session.has_unsaved_changes(), "Save durably publishes the automation sidecar");
  const auto saved = editor::automation_graph_json(app.session.document().automation());
  expect(!app.session.open_path(fixture.path) && editor::automation_graph_json(app.session.document().automation()) == saved,
         "the saved graph reopens byte-stably through the durable store");
  editor::EditorAppTestAccess::window(app).hide();
}
void automation_tool_window_lifecycle() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  auto &automation = *editor::EditorAppTestAccess::automation(app);
  expect(automation.group() == nullptr, "the Automation window builds no controls until requested");
  app.command(editor::EditorCommand::automation);
  auto *page = automation.group();
  if (!expect(page && automation.shown(), "Tools > Automation... shows the tool window")) return;
  auto *window = page->window();
  expect(window != app.main_window() && !window->modal() &&
             std::string(window->label()) == "Automation \u2014 LayerE",
         "the tool window is a separate modeless window with the spec caption");
  auto *close = dynamic_cast<Fl_Button *>(find_control(*window, "Close"));
  if (!expect(close != nullptr, "the tool window has a Close button")) return;
  close->do_callback();
  expect(!automation.shown(), "Close hides the tool window when nothing is pending");
  app.command(editor::EditorCommand::automation);
  expect(automation.shown() && automation.group() == page, "reopening reuses the built controls");
  editor::EditorAppTestAccess::window(app).hide();
  automation.hide();
}
void automation_json_and_simulator_lifetime() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  app.command(editor::EditorCommand::automation);
  automation_control<Fl_Button>(app, "New automation").do_callback();
  const auto accepted = editor::automation_graph_json(app.session.document().automation());
  const auto disk_before = layerc::test::read_file(fixture.path);
  auto &view = automation_control<Fl_Choice>(app, "Automation view");
  view.value(2); view.do_callback();
  auto &json = automation_control<Fl_Multiline_Input>(app, "Advanced automation JSON");
  expect(std::string_view(json.value()).find('\r') == std::string_view::npos &&
             std::string_view(json.value()).find('\n') != std::string_view::npos,
         "Advanced JSON shows plain lines, never CR glyphs");
  json.value("{invalid"); json.do_callback();
  automation_control<Fl_Button>(app, "Validate / Apply JSON").do_callback();
  expect(editor::automation_graph_json(app.session.document().automation()) == accepted && !app.save() &&
         layerc::test::read_file(fixture.path) == disk_before &&
         std::string(editor::EditorAppTestAccess::status(app)->value()).find("Invalid automation JSON") != std::string::npos,
         "JSON parser refusal preserves the accepted graph and every durable byte");
  view.value(1); view.do_callback();
  expect(view.value() == 2 && std::string(json.value()) == "{invalid",
         "a failed view change preserves invalid JSON");
  app.command(editor::EditorCommand::undo);
  auto replacement = app.session.document().automation();
  if (!replacement || replacement->automations.empty()) {
    expect(false, "undo leaves the accepted automation available for JSON editing");
    return;
  }
  replacement->automations.front().name = "Applied JSON";
  const auto text = editor::automation_graph_json(replacement);
  json.value(text.c_str()); json.do_callback();
  automation_control<Fl_Button>(app, "Validate / Apply JSON").do_callback();
  expect(editor::automation_graph_json(app.session.document().automation()) == text,
         "validated advanced JSON uses the same document transaction as Basic");
  view.value(1); view.do_callback();
  auto &state = automation_control<Fl_Multiline_Output>(app, "Simulator state");
  expect(std::string(state.value()).find("Events: 0/1") == 0,
         "the simulator seeds sessionStarted and does not run the real daemon");
  automation_control<Fl_Button>(app, "Step").do_callback();
  expect(std::string(state.value()).find("Events: 1/1") == 0, "Step consumes one deterministic root");
  auto &fields = automation_control<Fl_Input>(app, "Fields: name=JSON; ...");
  fields.value("nonsense");
  automation_control<Fl_Button>(app, "Add event").do_callback();
  expect(std::string(state.value()).find("Events: 1/1") == 0,
         "invalid synthetic fields cannot append a partial event");
  fields.value("");
  automation_control<Fl_Button>(app, "Add event").do_callback();
  expect(std::string(state.value()).find("Events: 1/2") == 0, "a valid event appends at virtual time");
  auto &play = automation_control<Fl_Button>(app, "Play");
  play.do_callback();
  expect(std::string(play.label()) == "Pause", "Play owns its scheduled timeout");
  view.value(0); view.do_callback();
  expect(std::string(play.label()) == "Play", "leaving the simulator cancels playback immediately");
  const auto before_wait = std::string(state.value());
  Fl::wait(.05);
  expect(std::string(state.value()) == before_wait,
         "a hidden simulator cannot keep advancing on an orphaned timeout");
  view.value(1); view.do_callback();
  automation_control<Fl_Choice>(app, "Speed").value(2);
  play.do_callback();
  // A monotonic deadline, not an iteration count: Fl::wait returns early on
  // any message, and a loaded runner can delay the 25 ms tick.
  for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
       std::string(play.label()) == "Pause" && std::chrono::steady_clock::now() < end;)
    Fl::wait(.02);
  expect(std::string(play.label()) == "Play" && std::string(state.value()).find("Events: 2/2") == 0,
         "playback consumes the remaining event and becomes idle without polling");
  automation_control<Fl_Button>(app, "Reset").do_callback();
  play.do_callback();
  editor::EditorAppTestAccess::window(app).hide(); // destruction removes the owned timeout before FLTK frees its widgets
}
void automation_trace_disconnect() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  app.command(editor::EditorCommand::automation);
  auto &view = automation_control<Fl_Choice>(app, "Automation view");
  view.value(3); view.do_callback();
  auto &record = automation_control<Fl_Check_Button>(
      app, "Record authenticated LayerD trace (saved profile only)");
  auto &status = automation_control<Fl_Multiline_Output>(app, "Live trace status");
  const auto before = editor::automation_graph_json(app.session.document().automation());
  const auto disk = layerc::test::read_file(fixture.path);
  record.value(1); record.do_callback();
  for (const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(1600);
       record.value() && std::chrono::steady_clock::now() < end;)
    Fl::wait(.02);
  expect(!record.value() && std::string(status.value()).find("Unavailable:") == 0 &&
             std::string(editor::EditorAppTestAccess::status(app)->value()).find("Automation trace unavailable") == 0,
         "missing authenticated daemon is visible and stops the trace worker");
  expect(editor::automation_graph_json(app.session.document().automation()) == before &&
             layerc::test::read_file(fixture.path) == disk && !app.session.has_unsaved_changes(),
         "trace failure changes neither the document nor its durable profile");
  record.value(1); record.do_callback();
  view.value(0); view.do_callback();
  expect(!record.value() && std::string(status.value()).find("Stopped.") == 0,
         "leaving trace view joins its owned worker and cancels the UI timer");
  Fl::wait(.05);
  expect(std::string(status.value()).find("Stopped.") == 0, "no orphaned callback changes hidden status");
  editor::EditorAppTestAccess::window(app).hide();
}

template <typename Widget>
Widget &visual_control(editor::EditorApp &app, const std::string_view label) {
  auto *widget = dynamic_cast<Widget *>(find_control(*editor::EditorAppTestAccess::visual(app)->group(), label));
  expect(widget != nullptr, "the visual page owns the named control");
  if (widget == nullptr) {
    static Widget fallback(0, 0, 1, 1, "");
    return fallback;
  }
  return *widget;
}
void editor_file_chooser_routing() {
  Fixture fixture; fixture.store();
  editor::EditorApp app;
#ifdef _WIN32
  editor::WindowsWindowDecorator decorator;
#endif
  show(app);
  using editor::FilePromptStage;
  unsigned native{}, prompts{};
  bool prerequisite = true;
  std::string title;
  editor::set_native_file_presenter_for_test([&](const auto &request, const std::string &directory) {
    ++native;
    expect(prerequisite && request.title == title, "the native presenter receives the requested action after its prerequisite");
    if (title == "Choose the game application")
      expect(directory.empty(), "Browse application does not remember a directory");
    return std::nullopt;
  });
  editor::set_file_prompt_observer_for_test([&](const auto &view, const auto stage) {
    ++prompts;
    expect(stage == FilePromptStage::shown_and_verified && view.window.label() &&
               title == view.window.label() && prerequisite,
           "the correct privacy prompt follows the action's other dialogs");
    view.cancel.do_callback();
  });
  struct ResetSeams {
    ~ResetSeams() {
      editor::set_native_file_presenter_for_test({});
      editor::set_file_prompt_observer_for_test({});
    }
  } reset;
  const auto run = [&](std::string name, const auto &choose) {
    title = std::move(name);
    const auto previous = native, prompted = prompts;
    choose();
    if (editor::editor_capture_exclusion_requested())
      expect(native == previous && prompts == prompted + 1,
             "routing with exclusion on cannot reach the native presenter without the privacy prompt");
    else
      expect(native == previous + 1 && prompts == prompted,
             "routing with exclusion off calls the native presenter directly");
  };
  const auto routes = [&] {
    run("Import JSON or LayerC profile pack", [&] { app.import_profiles(); });
    run("Export base JSON only", [&] { app.export_profile(false); });
    run("Export complete profile pack", [&] {
      prerequisite = false;
      Answer selection("&Export", [&] { prerequisite = true; });
      app.export_profile(true);
      expect(selection.delivered(), "Export pack shows the profile checklist first");
    });
#ifdef _WIN32
    tab(app, editor::EditorAppTestAccess::profile_tab(app));
    if (auto *browse = find_button(*app.main_window(), "&Browse..."))
      run("Choose the game application", [&] { browse->do_callback(); });
    else expect(false, "the Windows Profile page has the native Browse action");
#endif
    app.command(editor::EditorCommand::automation);
    run("Load automation trace", [&] { automation_control<Fl_Button>(app, "Load trace...").do_callback(); });
    auto &view = automation_control<Fl_Choice>(app, "Automation view");
    view.value(1); view.do_callback();
    automation_control<Fl_Button>(app, "Add event").do_callback();
    run("Save automation trace", [&] {
      prerequisite = false;
      Answer consent("Save", [&] { prerequisite = true; });
      automation_control<Fl_Button>(app, "Save trace...").do_callback();
      expect(consent.delivered() && consent.title() == "Save simulator trace",
             "Save trace warns about user-authored strings before opening file choice");
    });
  };
  routes();
#ifdef _WIN32
  editor::set_editor_capture_exclusion(true);
  routes();
  editor::set_editor_capture_exclusion(false);
#endif
}

#ifdef _WIN32
void calibration_confirms_separate_window_only_when_exclusion_requested() {
  Fixture fixture; fixture.store();
  editor::EditorApp app;
  editor::WindowsWindowDecorator decorator;
  show(app);
  app.command(editor::EditorCommand::visual_page);
  auto &calibrate = visual_control<Fl_Button>(app, "Calibrate...");
  {
    editor::set_editor_capture_exclusion(true);
    Answer cancel("Cancel", [&] {
      auto *modal = Fl::modal();
      expect(modal && find_button(*modal, "Open calibration...") &&
                 find_control(*modal, "Calibration opens in a separate window that screen capture can show."),
             "calibration names the separate capturable window before proceeding");
    });
    calibrate.do_callback();
    expect(cancel.delivered() && cancel.title() == "Open calibration" &&
               editor::EditorAppTestAccess::tasks_window(app) == nullptr,
           "Cancel prevents calibration target selection and launch");
  }
  editor::set_editor_capture_exclusion(false);
  {
    Answer unexpected("Cancel");
    calibrate.do_callback();
    const auto *window = editor::EditorAppTestAccess::tasks_window(app);
    expect(!unexpected.delivered() && window && window->shown(),
           "exclusion off proceeds into the ordinary calibration target selection without asking");
  }
}
#endif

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
  app.command(editor::EditorCommand::advanced_view);
  expect(app.advanced_shown(), "the command shows advanced settings");
  expect(isolated.visible_r(), "isolate capture appears with advanced settings");
  auto *menus = editor::EditorAppTestAccess::menus(app);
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
void visual_page_history_and_cancel() {
  Fixture fixture;
  editor::EditorApp bare_app;
  bare_app.build();
  fixture.store();
  expect(editor::EditorAppTestAccess::visual(bare_app)->group()->children() == 0,
         "Visual controls are created only once a document is open");
  editor::EditorApp app; show(app);
  expect(app.session.has_document(), "show opens the only private fixture");
  expect(editor::EditorAppTestAccess::visual(app)->group()->children() > 0,
         "Visual controls exist once a document is open");
  app.command(editor::EditorCommand::visual_page);
  expect(editor::EditorAppTestAccess::visual(app)->group()->visible(), "View Visual opens the real page");
  const auto profile = app.session.document().profile();
  const auto id = profile.cooldowns.front().id;
  auto seed = editor::CalibrationModel::open(profile, id, std::nullopt);
  expect(seed.has_value(), "visual seed uses the selected cooldown");
  auto built = seed->build_result(seed->initial_controls(), {});
  expect(std::holds_alternative<core::VisualProfile>(built), "pixel calibration produces a valid module");
  auto prepared = app.session.prepare_calibration(id, std::get<core::VisualProfile>(built), {},
      [] { return editor::SharedObservationChoice::update_shared; });
  auto *accepted = std::get_if<editor::AcceptedCalibration>(&prepared);
  expect(accepted != nullptr && !app.session.apply_calibration(std::move(*accepted)),
         "apply the validated visual draft");
  app.refresh();
  auto &enabled = visual_control<Fl_Check_Button>(app, "Enabled");
  enabled.value(0); enabled.do_callback();
  expect(!editor::find_visual_trigger(*app.session.document().visual(), id)->enabled,
         "Enabled updates the complete visual draft");
  app.command(editor::EditorCommand::undo);
  expect(editor::find_visual_trigger(*app.session.document().visual(), id)->enabled,
         "document Undo restores the trigger");
  drain_autosave(app);
  {
    Answer remove("Remove trigger");
    visual_control<Fl_Button>(app, "Remove trigger").do_callback();
    expect(remove.delivered() && remove.title() == "Remove visual trigger",
           "Remove has an explicit titled confirmation");
  }
  expect(!app.session.document().visual(), "Remove erases the unreferenced observation and trigger");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().visual().has_value(), "Undo restores the removed visual module");
  const auto before = *app.session.document().visual();
#ifndef _WIN32
  {
    Answer cancel("&Cancel");
    visual_control<Fl_Button>(app, "Calibrate...").do_callback();
    expect(cancel.delivered(), "calibration Cancel belongs to the real modal");
  }
  expect(*app.session.document().visual() == before &&
         std::string(editor::EditorAppTestAccess::status(app)->value()).find("Calibration cancelled") == 0,
         "Cancel preserves the complete unsaved visual draft and explains no writes");
#else
  editor::CalibrationModel seed_for_cancel = std::move(*seed);
  const editor::CalibrationHost host{
      .report = [&](editor::StatusKind kind, const std::string &text) { app.report(kind, text); },
      .resolve_target = [] { return std::optional<editor::TaskCandidate>{}; },
      .owner_window = reinterpret_cast<std::uintptr_t>(fl_xid(app.main_window())),
      .wait = [](std::chrono::milliseconds) {
        expect(false, "declining the target does not start the calibration pump");
        return true;
      },
  };
  const auto declined = editor::run_platform_calibration(
      host, app.session.document(), id, std::move(seed_for_cancel),
      [](const editor::CalibrationDraft &) -> editor::CalibrationAcceptance {
        return std::string("Unexpected Apply");
      }, {});
  expect(std::get<editor::CalibrationEnd>(declined) == editor::CalibrationEnd::reported &&
             *app.session.document().visual() == before,
         "Windows target cancellation never opens the helper or edits the draft");
#endif
  app.set_advanced_shown(true);
  auto &isolated = visual_control<Fl_Check_Button>(app, "Isolate capture");
  isolated.value(1); isolated.do_callback();
  if constexpr (editor::windows_editor_keys) {
    expect(app.session.document().profile().visual_runtime == core::VisualRuntime::isolated &&
               std::string_view(visual_control<Fl_Multiline_Output>(app,
                   "Visual availability / preservation").value()).find("Job-bounded worker") != std::string_view::npos,
           "Windows isolated runtime is retained and explains the worker");
  } else {
    expect(app.session.document().profile().visual_runtime == core::VisualRuntime::isolated &&
            std::string(visual_control<Fl_Multiline_Output>(app,
                "Visual availability / preservation").value()).find("Unavailable:") != std::string::npos,
            "unsupported isolated runtime is retained with an explicit reason");
  }
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile().visual_runtime == core::VisualRuntime::inline_process,
         "runtime setting participates in document history");
  app.set_advanced_shown(false);
  editor::EditorAppTestAccess::window(app).hide();
}
void visual_remove_refuses_nested_selection_change() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  app.command(editor::EditorCommand::add_cooldown);
  app.command(editor::EditorCommand::visual_page);
  const auto profile = app.session.document().profile();
  for (const auto &cooldown : profile.cooldowns) {
    auto seed = editor::CalibrationModel::open(profile, cooldown.id, app.session.document().visual());
    auto built = seed->build_result(seed->initial_controls(), {});
    expect(std::holds_alternative<core::VisualProfile>(built), "seed each private visual assignment");
    auto prepared = app.session.prepare_calibration(cooldown.id,
        std::get<core::VisualProfile>(built), {},
        [] { return editor::SharedObservationChoice::update_shared; });
    auto *accepted = std::get_if<editor::AcceptedCalibration>(&prepared);
    expect(accepted != nullptr && !app.session.apply_calibration(std::move(*accepted)),
           "apply each private assignment");
  }
  app.refresh();
  // The group follows the cooldown list's selection.
  auto *cooldowns = editor::EditorAppTestAccess::cooldowns(app);
  const auto select = [&](const int row) { cooldowns->value(row); app.selection_changed(cooldowns); };
  select(1);
  const auto before = app.session.document().visual();
  {
    Answer answer("Remove trigger", [&] { select(2); });
    visual_control<Fl_Button>(app, "Remove trigger").do_callback();
    expect(answer.delivered(), "a nested event changes selection inside the real Remove confirmation");
  }
  expect(app.session.document().visual() == before &&
         std::string(editor::EditorAppTestAccess::status(app)->value()).find("Not removed:") == 0,
         "confirmation for A cannot remove B after a nested selection change");
  {
    Answer answer("Remove trigger", [&] {
      expect(!app.session.edit([](auto &candidate) { candidate.name = "Nested document edit"; }),
             "a nested document mutation succeeds independently");
    });
    visual_control<Fl_Button>(app, "Remove trigger").do_callback();
    expect(answer.delivered(), "a nested event changes the document inside Remove confirmation");
  }
  expect(app.session.document().visual() == before &&
         app.session.document().profile().name == "Nested document edit" &&
         std::string(editor::EditorAppTestAccess::status(app)->value()).find("Not removed:") == 0,
         "changed document refuses stale removal without discarding the nested edit");
  editor::EditorAppTestAccess::window(app).hide();
}
#ifndef _WIN32
struct CalibrationProbe {
  bool delivered{};
  bool capture{};
  bool refuse_once{};
  int attempts{};
};
void exercise_calibration(void *data) {
  auto &probe = *static_cast<CalibrationProbe *>(data);
  auto *modal = Fl::modal();
  if (!modal) {
    if (++probe.attempts < 100) Fl::add_timeout(.01, exercise_calibration, data);
    return;
  }
  auto *empty_target = dynamic_cast<Fl_Choice *>(find_control(*modal, "Calibration target window"));
  expect(empty_target && !empty_target->active() && !empty_target->take_focus(),
         "LNX-05 empty calibration target is disabled and cannot receive focus");
  const auto control = [&](const char *label) {
    auto *widget = find_control(*modal, label);
    expect(widget != nullptr, "real calibration owns each named control");
    return widget;
  };
  auto &live = *dynamic_cast<Fl_Check_Button *>(control("Live preview"));
  auto &status = *dynamic_cast<Fl_Multiline_Output *>(control("Capture / live match status"));
  auto *apply = control("&Apply calibration");
  expect(!apply->active(), "untouched calibration must disable Apply before any captured frame");
  apply->do_callback();
  expect(Fl::modal() == modal &&
             std::string(status.value()) == core::calibration_sampling_required,
         "programmatic Apply cannot bypass unsampled refusal or dismiss the draft");
  {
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
    auto *mark = find_mark(*modal);
    expect(mark && mark->kind() == editor::StatusKind::failure,
           "the unsampled calibration refusal shows the failure mark");
  }
  live.value(1); live.do_callback();
  expect(!live.value() && std::string(status.value()).find("Unavailable:") == 0,
         "capture without acknowledgement is refused visibly");
  if (!probe.capture) {
    control("Rescan windows")->do_callback();
    expect(!empty_target->active(), "LNX-05 a scan with no matching windows keeps the choice disabled");
    expect(std::string(status.value()).find("Unavailable:") == 0,
           "missing target has a visible unavailable reason");
    control("&Cancel")->do_callback(); probe.delivered = true; return;
  }
  control("Rescan windows")->do_callback();
  auto &target = *dynamic_cast<Fl_Choice *>(control("Calibration target window"));
  expect(target.value() >= 0 && target.active() && target.take_focus(),
         "LNX-05 rescan enables the populated private target and keyboard focus");
  auto &notice = *dynamic_cast<Fl_Check_Button *>(control(
      "I acknowledge passive capture of the selected game window"));
  notice.value(1); notice.do_callback();
  live.value(1); live.do_callback();
  auto &preview = *dynamic_cast<editor::CalibrationPreview *>(control("Calibration preview"));
  expect(live.value() && preview.frame && preview.frame->view().valid(),
         "acknowledged real X11 capture produces a valid owned frame");
  control("Capture reference")->do_callback();
  expect(std::string(dynamic_cast<Fl_Output *>(control("Template references"))->value()).find("1/") == 0,
         "capture stages one structured template reference");
  expect(apply->active(),
         "an evaluated captured frame enables Apply for the current predicate");
  notice.value(0); notice.do_callback();
  expect(!live.value() && std::string(status.value()).find("Stopped.") == 0,
         "withdrawing acknowledgement stops the capture session");
  control("&Apply calibration")->do_callback();
  if (probe.refuse_once) {
    expect(Fl::modal() == modal &&
               std::string(status.value()).find("Not applied: test refusal") == 0,
           "a refused Apply keeps the dialog and its draft open with the reason");
    control("&Apply calibration")->do_callback();
  }
  probe.delivered = true;
}
std::size_t open_fds() {
  return static_cast<std::size_t>(std::distance(
      std::filesystem::directory_iterator("/proc/self/fd"), std::filesystem::directory_iterator{}));
}
#endif
void calibration_mask_coalesced_pointer_strokes() {
  Fixture fixture;
  struct EventState {
    int x{Fl::e_x}, y{Fl::e_y}, key{Fl::e_keysym};
    ~EventState() { Fl::e_x = x; Fl::e_y = y; Fl::e_keysym = key; }
  } event_state;
  Fl_Window window(320, 320);
  editor::CalibrationPreview preview(0, 0, 320, 320);
  window.end();
  core::TemplateImage image;
  image.width = image.height = 32;
  image.pixels.resize(32 * 32);
  image.alpha.assign(32 * 32, 255);
  preview.mask = &image;
  preview.painted = [&](const double x, const double y, const bool opaque) {
    expect(editor::paint_template_mask(image, x, y, opaque), "paint valid source-image mask pixels");
  };
  const auto paint_rows = [&](const int tool) {
    preview.tool = tool;
    Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
    for (int row = 1; row < 32; row += 3) {
      Fl::e_x = 1; Fl::e_y = row * 10 + 5;
      expect(preview.handle(FL_PUSH) == 1, "begin a mask brush stroke");
      Fl::e_x = 319;
      expect(preview.handle(FL_DRAG) == 1 && preview.handle(FL_RELEASE) == 1,
             "coalesced motion joins the complete brush stroke");
    }
  };
  paint_rows(1);
  expect(std::all_of(image.alpha.begin(), image.alpha.end(), [](const auto alpha) { return alpha == 0; }),
         "sparse pointer events erase every pixel without holes between samples");
  paint_rows(2);
  expect(std::all_of(image.alpha.begin(), image.alpha.end(), [](const auto alpha) { return alpha == 255; }),
         "a fully erased draft remains repairable by the restore brush");
  // A region dragged before a resize must map to the same normalized
  // profile coordinates after it: image_bounds() letterboxes from the
  // current widget rect in both draw() and handle().
  preview.tool = 0;
  std::vector<core::NormalizedRegion> regions;
  preview.selected = [&regions](const core::NormalizedRegion region) { regions.push_back(region); };
  const auto drag_region = [&](const int x0, const int y0, const int x1, const int y1) {
    Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
    Fl::e_x = x0; Fl::e_y = y0;
    expect(preview.handle(FL_PUSH) == 1, "begin a region drag at the resized preview");
    Fl::e_x = x1; Fl::e_y = y1;
    expect(preview.handle(FL_DRAG) == 1 && preview.handle(FL_RELEASE) == 1,
           "finish a region drag at the resized preview");
  };
  drag_region(80, 80, 240, 160);
  expect(regions.size() == 1, "the initial region drag reports one region");
  preview.resize(0, 0, 160, 640);
  drag_region(40, 280, 120, 320);
  expect(regions.size() == 2 && regions[1] == regions[0],
         "the same normalized region is dragged before and after the preview resize");
  preview.resize(0, 0, 0, 0);
  expect(preview.handle(FL_PUSH) == 0, "a collapsed preview refuses degenerate pointer coordinates");
}

#ifndef _WIN32
void calibration_unavailable_and_owned_capture() {
  Fixture fixture; fixture.store();
  editor::EditorApp app; show(app);
  expect(app.session.has_document(), "show opens the only private fixture");
  auto profile = app.session.document().profile();
  const auto id = profile.cooldowns.front().id;
  const auto before = open_fds();
  {
    CalibrationProbe probe;
    Fl::add_timeout(.01, exercise_calibration, &probe);
    auto seed = editor::CalibrationModel::open(profile, id, std::nullopt);
    const auto snapshot = app.session.document().profile();
    const auto generation = app.session.edit_generation();
    const auto owned = app.session.owned_template_assets().size();
    int unsampled_accepts{};
    const editor::CalibrationAccept accept =
        [&](const editor::CalibrationDraft &) -> editor::CalibrationAcceptance {
      ++unsampled_accepts;
      return std::string("unexpected apply");
    };
    const auto result = editor::run_x11_calibration(fixture.path, std::move(*seed), accept);
    Fl::remove_timeout(exercise_calibration, &probe);
    expect(probe.delivered && !result && unsampled_accepts == 0,
           "unavailable calibration Cancel returns no data and never accepts");
    expect(app.session.document().profile() == snapshot &&
               app.session.edit_generation() == generation &&
               app.session.owned_template_assets().size() == owned,
           "an unsampled Apply changes no document, generation or owned bytes");
  }
  expect(open_fds() == before, "unavailable modal releases its discovery display");
  struct X11Fixture {
    Display *display{XOpenDisplay(nullptr)};
    Window window{};
    X11Fixture() {
      expect(display != nullptr, "open only a disposable X11 fixture display");
      window = XCreateSimpleWindow(display, DefaultRootWindow(display), 1100, 780, 120, 100, 0, 0, 0);
      XStoreName(display, window, "Private calibration target");
      XClassHint hint{const_cast<char *>("LayerCCalibrationFixture"), const_cast<char *>("LayerCCalibrationFixture")};
      XSetClassHint(display, window, &hint);
      const unsigned long pid = static_cast<unsigned long>(::getpid());
      XChangeProperty(display, window, XInternAtom(display, "_NET_WM_PID", False),
                      XA_CARDINAL, 32, PropModeReplace, reinterpret_cast<const unsigned char *>(&pid), 1);
      XMapWindow(display, window);
      auto gc = XCreateGC(display, window, 0, nullptr);
      for (int row = 0; row < 100; ++row) {
        XSetForeground(display, gc, static_cast<unsigned long>((row * 2) << 16 | (255 - row * 2) << 8 | row));
        XFillRectangle(display, window, gc, 0, row, 120, 1);
      }
      XFreeGC(display, gc); XSync(display, False);
    }
    ~X11Fixture() { if (display) { if (window) XDestroyWindow(display, window); XCloseDisplay(display); } }
  } target;
  profile.game.executable_name = std::filesystem::read_symlink("/proc/self/exe").filename().string();
  profile.game.window_class = "LayerCCalibrationFixture";
  const auto with_fixture = open_fds();
  {
    CalibrationProbe probe; probe.capture = true; probe.refuse_once = true;
    Fl::add_timeout(.01, exercise_calibration, &probe);
    auto seed = editor::CalibrationModel::open(profile, id, std::nullopt);
    int accepts{};
    const editor::CalibrationAccept accept =
        [&](const editor::CalibrationDraft &draft) -> editor::CalibrationAcceptance {
      if (++accepts == 1) return std::string("test refusal");
      expect(draft.images.size() == 1, "the retried Apply still carries the complete draft");
      if (!draft.images.empty())
        expect(core::template_image_has_structure(draft.images.front()) &&
                   !draft.images.front().asset_sha256.empty(),
               "captured reference has structure and canonical identity");
      editor::AcceptedCalibration accepted_value;
      accepted_value.visual = draft.visual;
      return accepted_value;
    };
    const auto result = editor::run_x11_calibration(fixture.path, std::move(*seed), accept);
    Fl::remove_timeout(exercise_calibration, &probe);
    expect(probe.delivered && accepts == 2 && result &&
               result->visual.observations.size() == 1 &&
               result->visual.triggers.size() == 1,
           "real X11 calibration returns the typed accepted module");
    expect(std::holds_alternative<core::TemplateState>(
               result->visual.observations.front()),
           "the accepted template calibration keeps its template observation");
  }
  expect(open_fds() == with_fixture, "completed calibration releases capture and discovery connections");
  {
    struct IdentityProbe {
      Display *display{}; Window window{}; int stage{}, attempts{}; bool delivered{};
      static void run(void *data) {
        auto &probe = *static_cast<IdentityProbe *>(data);
        auto *modal = Fl::modal();
        if (!modal) {
          if (++probe.attempts < 100) Fl::add_timeout(.01, run, data);
          return;
        }
        auto *live = dynamic_cast<Fl_Check_Button *>(find_control(*modal, "Live preview"));
        auto *notice = dynamic_cast<Fl_Check_Button *>(find_control(*modal,
            "I acknowledge passive capture of the selected game window"));
        auto *preview = dynamic_cast<editor::CalibrationPreview *>(find_control(*modal, "Calibration preview"));
        auto *status = dynamic_cast<Fl_Multiline_Output *>(find_control(*modal, "Capture / live match status"));
        expect(live && notice && preview && status, "identity probe uses the real modal controls");
        if (probe.stage++ == 0) {
          find_control(*modal, "Rescan windows")->do_callback();
          notice->value(1); notice->do_callback(); live->value(1); live->do_callback();
          expect(live->value() && preview->frame, "identity test begins with available live capture");
          const auto property = XInternAtom(probe.display, "_LAYERC_TEST_CAPTURE_CHURN", False);
          for (unsigned long value = 0; value < 3000; ++value)
            XChangeProperty(probe.display, probe.window, property, XA_CARDINAL, 32,
                            PropModeReplace, reinterpret_cast<const unsigned char *>(&value), 1);
          XStoreName(probe.display, probe.window, "Changed calibration identity");
          XSync(probe.display, False);
          Fl::add_timeout(.5, run, data); return;
        }
        expect(!live->value() && !notice->value() && !preview->frame &&
                   std::string(status->value()).find("changed identity") != std::string::npos,
               "live identity invalidation clears the frame and requires renewed capture consent");
        find_control(*modal, "&Cancel")->do_callback(); probe.delivered = true;
      }
    } probe{.display = target.display, .window = target.window};
    Fl::add_timeout(.01, IdentityProbe::run, &probe);
    auto seed = editor::CalibrationModel::open(profile, id, std::nullopt);
    const editor::CalibrationAccept accept =
        [](const editor::CalibrationDraft &) -> editor::CalibrationAcceptance {
      return std::string("unexpected apply");
    };
    const auto result = editor::run_x11_calibration(fixture.path, std::move(*seed), accept);
    Fl::remove_timeout(IdentityProbe::run, &probe);
    expect(probe.delivered && !result, "identity loss never returns an accepted calibration");
  }
  expect(open_fds() == with_fixture, "identity failure joins and releases its private connections");
  editor::EditorAppTestAccess::window(app).hide();
}
#endif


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
  LAYERC_TEST_CASE(linux_editor_review_regressions),
  LAYERC_TEST_CASE(linux_editor_field_error_contracts),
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
  LAYERC_TEST_CASE(dirty_cancel_discard_and_delete),
  LAYERC_TEST_CASE(capture_cancel_and_small_window),
  LAYERC_TEST_CASE(main_window_three_slots),
  LAYERC_TEST_CASE(automation_window_measured_layout),
  LAYERC_TEST_CASE(menus_follow_document_history_and_context),
  LAYERC_TEST_CASE(context_rows_and_fixed_menu_geometry),
  LAYERC_TEST_CASE(document_shortcuts_and_native_text_keys),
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
