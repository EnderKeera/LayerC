// F17 diagnostics: the panel-colours layout, the field-specific status text and
// the pending-automation validation box the Linux editor reports.
#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "automation_editor.hpp"
#include "automation_graph.hpp"
#include "editor_app.hpp"
#include "editor_color.hpp"
#include "editor_style.hpp"
#include "layerc/core/json.hpp"
#include "editor_menus.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/core/profile.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"
#include "linux_editor_test_access.hpp"
#include "editor_test_environment.hpp"
#include "fltk_a11y_snapshot_support.hpp"
#include "a11y/fltk_semantics.hpp"
#include "kit/keyed_list_browser.hpp"
#include "kit/metrics.hpp"
#include "kit/number_field.hpp"

#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#include <optional>
#endif

namespace editor = layerc::editor;

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Multiline_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Round_Button.H>

#include <array>
#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace {

using layerc::test::expect;

// A disposable XDG environment with one stored fixture profile, mirroring the
// widget-suite fixture.
class Fixture final {
public:
  Fixture()
      : temp_("layerc-editor-diagnostics", layerc::test::EditorTestScope::widget,
              "fixture control namespace is private") {
    path = layerc::platform::profile_directory() / "fixture.json";
  }
  void store() {
    auto profile = layerc::editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
    expect(layerc::platform::write_profile_file(path, layerc::core::serialize_profile_json(profile))
               .ok(),
           "store only a private fixture");
  }
  std::filesystem::path path;

private:
  layerc::test::EditorTestEnvironment temp_;
};

void show(layerc::editor::EditorApp &app) {
  app.build();
  editor::EditorAppTestAccess::window(app).show();
  Fl::check();
}

void tab(layerc::editor::EditorApp &app, Fl_Group *group) {
  editor::EditorAppTestAccess::show_page(app, group);
}

template <typename Widget>
Widget *find_typed(Fl_Group &group, const std::string_view label) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    const auto *buddy = editor::accessibility::accessible_label(*child);
    if (auto *typed = dynamic_cast<Widget *>(child);
        typed && ((child->label() && label == child->label()) ||
                  (buddy && buddy->label() && label == buddy->label())))
      return typed;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *found = find_typed<Widget>(*nested, label)) return found;
  }
  return nullptr;
}

template <typename Widget>
Widget &automation_control(layerc::editor::EditorApp &app, const std::string_view label) {
  auto *widget = find_typed<Widget>(*editor::EditorAppTestAccess::automation(app)->group(), label);
  expect(widget != nullptr, "the automation page owns the named control: " + std::string(label));
  return *widget;
}

} // namespace

void fltk_kit_color_button_contracts();

void linux_editor_diagnostic_text_contracts() {
#ifndef _WIN32
  setenv("FLTK_BACKEND", "x11", 1);
#endif
  fltk_kit_color_button_contracts();
}

void linux_editor_field_error_contracts() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.set_advanced_shown(true);
  tab(app, editor::EditorAppTestAccess::cooldown_tab(app));
  const auto charges = app.session.document().profile().cooldowns.front().max_charges;
  editor::EditorAppTestAccess::charges(app)->value("0");
  app.field_changed(editor::EditorAppTestAccess::charges(app));
  expect(std::string(editor::EditorAppTestAccess::status(app)->value())
                     .find("Invalid input: Max charges must be between 1 and 99.") !=
                 std::string::npos &&
             app.session.document().profile().cooldowns.front().max_charges == charges,
         "an out-of-range charge count names the field and keeps the profile");
  app.command(editor::EditorCommand::undo);
  tab(app, editor::EditorAppTestAccess::panel_tab(app));
  const auto anchor = app.session.document().profile().panels.front().anchor_x;
  editor::EditorAppTestAccess::anchor_x(app)->value("2");
  app.field_changed(editor::EditorAppTestAccess::anchor_x(app));
  expect(std::string(editor::EditorAppTestAccess::status(app)->value())
                     .find("Invalid input: Anchor X must be between 0 and 1.") !=
                 std::string::npos &&
             app.session.document().profile().panels.front().anchor_x == anchor,
         "an out-of-range anchor names the field and keeps the profile");
  app.command(editor::EditorCommand::undo);
  // N6: an invalid Bar width's error line never reaches the following row,
  // whether the pair is stacked or side by side, at body 12 and 14.
  {
    const int original_body = editor::kit::body();
    auto *width =
        dynamic_cast<editor::kit::NumberField *>(editor::EditorAppTestAccess::bar_width(app));
    const auto clear_below = [&](const int body) {
      editor::kit::set_body(body);
      app.relayout_main();
      Fl::check();
      if (width == nullptr || width->parent() == nullptr) return false;
      const int bottom = width->y() + width->h() + width->error_height();
      auto &group = *width->parent();
      for (int i = 0; i < group.children(); ++i) {
        const auto *other = group.child(i);
        if (other == nullptr) return false;
        if (other == width || !other->visible() || dynamic_cast<const Fl_Box *>(other) ||
            other->y() <= width->y() || other->x() >= width->x() + width->w() ||
            other->x() + other->w() <= width->x())
          continue;
        const bool label_above =
            (other->align() & FL_ALIGN_TOP) != 0 && (other->align() & FL_ALIGN_INSIDE) == 0 &&
            other->labeltype() != FL_NO_LABEL && other->label() && *other->label();
        if (other->y() - (label_above ? other->labelsize() : 0) < bottom) return false;
      }
      return true;
    };
    editor::EditorAppTestAccess::bar_width(app)->value("1");
    app.field_changed(editor::EditorAppTestAccess::bar_width(app));
    expect(width != nullptr && width->error_height() > 0 && clear_below(12),
           "an invalid Bar width's error line clears the next row at body 12");
    expect(clear_below(14), "an invalid Bar width's error line clears the next row at body 14");
    editor::kit::set_body(original_body);
    app.relayout_main();
    Fl::check();
  }
  app.set_advanced_shown(false);
  editor::EditorAppTestAccess::window(app).hide();
}

// Closing the document must clear the page lists, not leave stale rows behind.

void linux_editor_page_lists_clear_without_document() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  expect(app.session.has_document() && editor::EditorAppTestAccess::cooldowns(app)->size() > 0 &&
             editor::EditorAppTestAccess::bindings(app)->size() > 0 &&
             editor::EditorAppTestAccess::panels(app)->size() > 0,
         "the fixture fills the cooldown, binding and panel lists");
  using Access = editor::EditorAppTestAccess;
  const auto *cooldown_reason = Access::remove_cooldown_reason(app);
  const auto *item_reason = Access::item_reason(app);
  const auto has_tip = [](const Fl_Widget &widget) {
    return widget.tooltip() && *widget.tooltip();
  };
  expect(cooldown_reason->visible() && item_reason->visible() &&
             has_tip(*Access::remove_cooldown(app)) && has_tip(*Access::remove_item(app)),
         "the single cooldown and item expose their remove reason and tooltip");
  // N7: a valid keystroke and its autosave refresh only the lists; the item
  // reason, tooltip and description must survive that refresh.
  Access::duration(app)->value("9");
  app.field_changed(Access::duration(app));
  expect(app.flush_autosave() && item_reason->visible() && has_tip(*Access::remove_item(app)) &&
             !Access::remove_item(app)->active() &&
             !editor::accessibility::accessible_description(*Access::remove_item(app)).empty(),
         "a list-only refresh keeps the last item's remove reason and description");
  app.session.close_document();
  app.refresh();
  expect(!app.session.has_document() && editor::EditorAppTestAccess::cooldowns(app)->size() == 0 &&
             editor::EditorAppTestAccess::bindings(app)->size() == 0 &&
             editor::EditorAppTestAccess::panels(app)->size() == 0,
         "closing the document clears every page list");
  expect(!cooldown_reason->visible() && !item_reason->visible() &&
             !has_tip(*Access::remove_cooldown(app)) && !has_tip(*Access::remove_item(app)),
         "closing the document hides both reasons and clears the guarded buttons' tooltips");
  expect(Access::items(app)->size() == 0 && !Access::items(app)->active_r() &&
             !Access::remove_item(app)->active_r() &&
             editor::accessibility::accessible_description(*Access::remove_item(app)).empty(),
         "closing the document clears and deactivates the sidebar item list");
  editor::EditorAppTestAccess::window(app).hide();
}

using Access = editor::EditorAppTestAccess;

// Recapturing the only chord is not an edit: no history entry, no lost redo
// and nothing to save.
static void recapturing_the_only_chord(Fixture &fixture, const layerc::core::InputChord &key) {
  fixture.store();
  editor::EditorApp same;
  show(same);
  const auto saved = same.session.document().profile();
  if (!expect(saved.bindings.size() == 1 && saved.bindings.front().chord != key,
              "the fixture cooldown has one chord"))
    return;
  const auto only = saved.bindings.front().chord;
  auto generation = same.session.edit_generation();
  Access::capture(same, only);
  expect(same.session.document().profile() == saved && !same.session.can_undo() &&
             same.session.edit_generation() == generation && !same.session.has_unsaved_changes() &&
             !Access::autosave_pending(same),
         "recapturing the only chord adds no edit and schedules no save");
  Access::capture(same, key);
  const auto changed = same.session.document().profile();
  expect(changed != saved && same.session.can_undo(), "a different chord is one edit");
  same.command(editor::EditorCommand::undo);
  if (!expect(same.session.document().profile() == saved && same.session.can_redo(),
              "undo restores the only chord"))
    return;
  generation = same.session.edit_generation();
  Access::capture(same, only);
  expect(same.session.edit_generation() == generation && !same.session.can_undo() &&
             same.session.can_redo(),
         "recapturing the restored chord keeps the redo step");
  same.command(editor::EditorCommand::redo);
  expect(same.session.document().profile() == changed, "redo still applies the other chord");
  Access::window(same).hide();
}

void binding_transactions() {
  namespace core = layerc::core;
  Fixture fixture;
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  const auto id = profile.cooldowns.front().id;
  const core::InputChord key{{{core::InputDevice::keyboard, 31, 0}}};
  core::HidControlBinding hid;
  hid.id = "shared";
  hid.device.descriptor_hash.assign(64, 'a');
  hid.device.usage_page = hid.usage_page = 0xff00;
  hid.device.usage = hid.usage = 1;
  profile.hid_bindings.push_back(hid);
  const core::InputToken token{core::InputDevice::generic_hid, 1, 0};
  core::InputBinding binding{id, {{token}}};
  binding.token_extra_fields[token] =
      std::get<core::json::Value>(core::json::parse(R"({"future":true})")).as_object();
  profile.bindings.push_back(binding);
  expect(layerc::platform::write_profile_file(fixture.path, core::serialize_profile_json(profile))
             .ok(),
         "store mixed capture fixture");
  editor::EditorApp app;
  show(app);
  const auto before = app.session.document().profile();
  Access::capture(app, key);
  const auto after = app.session.document().profile();
  expect(!after.bindings.empty() && after.bindings.back().chord == key && after != before,
         "capture replaces keyboard binding");
#ifndef _WIN32
  expect(after.bindings.size() == 2 && after.bindings.front() == binding &&
             after.hid_bindings == profile.hid_bindings,
         "Linux retains HID association and extras");
#else
  // N4: ordinary capture keeps the generic HID binding and its token extras
  // on Windows too; keyboard_mouse replacement never compacts HID data.
  expect(after.bindings.size() == 2 && after.bindings.front() == binding &&
             after.hid_bindings == profile.hid_bindings &&
             after.bindings.front().token_extra_fields == binding.token_extra_fields,
         "Windows retains generic HID association and extras on ordinary capture");
#endif
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile() == before, "undo restores all captured associations");
  Access::capture(app, key);
  expect(app.save() && !app.session.open_path(fixture.path) &&
             app.session.document().profile().bindings == after.bindings &&
             app.session.document().profile().hid_bindings == after.hid_bindings,
         "capture associations survive reopening");
  Access::window(app).hide();

  // At capacity, remove all ordinary unreferenced descriptors, but not
  // opaque descriptors or the reference shared with a second cooldown.
  profile.cooldowns.push_back(profile.cooldowns.front());
  profile.cooldowns.back().id = "second";
  binding.cooldown_id = "second";
  profile.bindings.push_back(binding);
  profile.hid_bindings.resize(core::max_hid_bindings, hid);
  for (std::size_t i = 1; i < profile.hid_bindings.size(); ++i)
    profile.hid_bindings[i].id = "spare-" + std::to_string(i);
  profile.hid_bindings.back().extra_fields = binding.token_extra_fields.at(token);
  const auto opaque = profile.hid_bindings.back();
  if (!expect(!core::validate_profile(profile), "the full HID fixture is a valid profile")) return;
  editor::replace_binding(profile, id, key, editor::BindingScope::keyboard_mouse_hid);
  if (!expect(!core::validate_profile(profile) && profile.bindings.size() == 2,
              "replacement leaves a valid profile at the descriptor limit"))
    return;
  const auto &shared = profile.bindings.front();
  expect(profile.hid_bindings.size() == 2 && profile.hid_bindings.front() == opaque &&
             profile.hid_bindings.back() == hid && profile.bindings.back().chord == key &&
             shared.cooldown_id == "second" && shared.chord.tokens.front().code == 2 &&
             shared.token_extra_fields.at(shared.chord.tokens.front()) ==
                 binding.token_extra_fields.at(token),
         "HID replacement compacts while preserving shared and opaque data");

  // N4: Use chord replaces only the captured device kind's alternatives.
  auto devices = editor::make_new_profile();
  devices.game.executable_name = "fixture.exe";
  const auto cooldown = devices.cooldowns.front().id;
  const core::InputChord pad{{{core::InputDevice::controller, 4, 0}}};
  const core::InputChord mouse{{{core::InputDevice::mouse, 2, 0}}};
  devices.bindings = {{cooldown, key}, {cooldown, mouse}, {cooldown, pad}};
  const core::InputChord new_pad{{{core::InputDevice::controller, 5, 0}}};
  expect(editor::replace_binding(devices, cooldown, new_pad,
                                 editor::BindingScope::keyboard_mouse) == 1 &&
             devices.bindings.size() == 3 && devices.bindings[0].chord == key &&
             devices.bindings[1].chord == mouse && devices.bindings[2].chord == new_pad,
         "a gamepad chord keeps keyboard and mouse alternatives");
  const core::InputChord new_key{{{core::InputDevice::keyboard, 32, 0}}};
  expect(editor::replace_binding(devices, cooldown, new_key,
                                 editor::BindingScope::keyboard_mouse) == 2 &&
             devices.bindings.size() == 2 && devices.bindings[0].chord == new_pad &&
             devices.bindings[1].chord == new_key,
         "a keyboard chord keeps the gamepad alternative");
  {
    expect(layerc::platform::write_profile_file(fixture.path, core::serialize_profile_json(devices))
               .ok(),
           "store device-kind fixture");
    editor::EditorApp scoped;
    show(scoped);
    Access::capture(scoped, pad);
    const std::string status = Access::status(scoped)->value();
    expect(scoped.session.document().profile().bindings.size() == 2 &&
               status.find("replaced the earlier gamepad binding; other bindings kept") !=
                   std::string::npos,
           "the status names the replaced device kind and the kept bindings");
    Access::window(scoped).hide();
  }
  recapturing_the_only_chord(fixture, key);
}

void keyed_row_replacement() {
  namespace a11y = editor::a11y;
  Fixture fixture;
  Fl_Double_Window window(340, 200, "Duplicate labels");
  editor::kit::KeyedListBrowser list(10, 10, 320, 180);
  window.end();
  const auto populate = [&](const char *key) {
    list.clear();
    list.add_row("Same label", key);
    list.add_row("Same label", "second");
    list.value(2);
  };
  populate("first");
  window.show();
  Fl::check();
  a11y::FltkTree tree;
  const auto initial = tree.snapshot();
  const auto id = tree.id_for(list);
  const auto &rows = initial.nodes.at(id).children;
  if (!expect(rows.size() == 2, "both identical labels are exported")) return;
  populate("first");
  expect(tree.snapshot().nodes.at(id).children == rows, "repainting preserves model identities");
  const auto target = tree.target(rows.front());
  if (!expect(target && a11y::activate(*target), "queue a selection by model identity")) return;
  populate("replacement");
  expect(!tree.target(rows.front()), "a same-label replacement immediately retires the target");
  for (int turn = 0; turn < 3; ++turn) Fl::check();
  const auto current = tree.snapshot();
  const auto &next = current.nodes.at(id).children;
  expect(list.value() == 2 && next.size() == 2 && next.front() != rows.front() &&
             next.back() == rows.back(),
         "only the replaced row retires, without a stale selection");
  window.hide();
}

void match_round_trips() {
  Fixture fixture;
  auto profile = editor::make_new_profile();
  std::array<layerc::core::GameMatch, 6> matches{};
  matches[0].executable_path = R"(C:\Games\Foo.exe)";
  matches[1].executable_path = "/opt/game";
  matches[2].executable_path = "/opt/game";
  matches[2].executable_name = "alias";
  matches[3].global = true;
  matches[4].executable_name = "Foo.exe";
  matches[4].executable_path_contains = "steamapps/common/Foo";
  matches[5] = matches[4];
  matches[5].executable_path = R"(D:\Steam\steamapps\common\Foo\Foo.exe)";
  for (const auto &match : matches) {
    profile.game = match;
    expect(layerc::platform::write_profile_file(fixture.path,
                                                layerc::core::serialize_profile_json(profile))
               .ok(),
           "write matcher fixture");
    editor::EditorApp form;
    show(form);
    expect(form.save() && form.session.document().profile().game == match,
           "Save preserves matcher");
    Access::duration(form)->value("8");
    form.field_changed(Access::duration(form));
    expect(form.flush_autosave() && !form.session.open_path(fixture.path) &&
               form.session.document().profile().game == match,
           "autosave preserves matcher");
    if (match.global) {
      Access::application(form)->value("chosen.exe");
      form.field_changed(Access::application(form));
      expect(!form.session.document().profile().game.global, "typing replaces global matching");
      form.command(editor::EditorCommand::undo);
      expect(form.session.document().profile().game == match, "Undo restores global matching");
      editor::TaskCandidate task;
      task.executable_name = "chosen.exe";
      task.executable_path = "/opt/chosen.exe";
      Access::use_task(form, task);
      const auto &selected = form.session.document().profile().game;
      expect(!selected.global && selected.executable_path.empty() &&
                 selected.executable_path_contains == "opt" &&
                 selected.executable_name == task.executable_name,
             "task selection replaces global matching");
    } else {
      // N5: a cleared or incomplete Application is repaired by a task
      // selection, while an unrelated invalid field still rejects it.
      editor::TaskCandidate task;
      task.executable_name = "repair.exe";
      task.executable_path = "/opt/repair.exe";
      Access::application(form)->value("");
      form.field_changed(Access::application(form));
      Access::use_task(form, task);
      const auto &repaired = form.session.document().profile().game;
      expect(repaired.executable_path.empty() && repaired.executable_path_contains == "opt" &&
                 repaired.executable_name == task.executable_name &&
                 Access::status_kind(form) != editor::StatusKind::failure,
             "Use selected task repairs a cleared Application");
      const auto before = form.session.document().profile().game;
      Access::duration(form)->value("bad");
      form.field_changed(Access::duration(form));
      task.executable_name = "other.exe";
      task.executable_path = "/opt/other.exe";
      Access::use_task(form, task);
      expect(form.session.document().profile().game == before &&
                 Access::status_kind(form) == editor::StatusKind::failure &&
                 std::string_view(Access::duration(form)->value()) == "bad",
             "an invalid Duration still rejects the task and keeps its buffer");
    }
    Access::window(form).hide();
  }
}

void linux_editor_pending_automation_status_contracts() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  const auto generation = app.session.edit_generation();
  const auto disk = layerc::test::read_file(fixture.path);
  const bool advanced = app.advanced_shown();
  app.set_advanced_shown(true);
  expect(app.command_enabled(editor::EditorCommand::add_mouse), "test a visible mouse selector");
  Access::duration(app)->value("bad");
  app.field_changed(Access::duration(app));
  Access::capture(app, {{{layerc::core::InputDevice::keyboard, 31, 0}}});
  app.command(editor::EditorCommand::add_mouse);
  app.set_advanced_shown(advanced);
  expect(Access::pending(app) && app.session.edit_generation() == generation &&
             !app.session.can_undo() && std::string_view(Access::duration(app)->value()) == "bad" &&
             layerc::test::read_file(fixture.path) == disk,
         "binding refuses invalid fields");
  app.command(editor::EditorCommand::undo);
  app.command(editor::EditorCommand::automation);
  editor::EditorAppTestAccess::automation(app)->refresh();
  auto &json = automation_control<Fl_Multiline_Input>(app, "Advanced automation JSON");
  auto &validation = automation_control<Fl_Output>(app, "Automation validation");
  json.value("{");
  json.do_callback();
  expect(std::string(validation.value()).starts_with("Pending JSON is invalid and not applied: "),
         "an invalid pending buffer describes itself in the validation box");
  const auto pending_text = std::string(validation.value());
  automation_control<Fl_Button>(app, "Validate / Appl&y JSON").do_callback();
  expect(std::string(editor::EditorAppTestAccess::status(app)->value())
                     .find("Invalid automation JSON:") != std::string::npos &&
             std::string(validation.value()) == pending_text,
         "a refused apply keeps the pending-buffer text visible");
  app.refresh();
  expect(std::string_view(json.value()) == "{" &&
             !app.command_enabled(editor::EditorCommand::undo) &&
             app.session.edit_generation() == generation,
         "repaint does not discard unfinished JSON, which is no undo step");
  editor::EditorAppTestAccess::automation(app)->discard_pending();
  app.refresh();
  const auto &document = app.session.document();
  expect(std::string(validation.value()) ==
             editor::automation_validation_summary(document.automation(), document.profile()),
         "discarding the buffer restores the committed summary");
  editor::EditorAppTestAccess::window(app).hide();
}

void visual_status_shows_with_layerd_status() {
  Fixture fixture;
  editor::EditorApp app;
  app.build();
  auto *const output = editor::EditorAppTestAccess::daemon_status(app);
  if (!expect(output != nullptr, "the main window shows LayerD status")) return;
  editor::EditorAppTestAccess::show_daemon(app, editor::StatusKind::success, "LayerD test",
                                           "Visual recognition: inactive");
  expect(editor::EditorAppTestAccess::daemon_kind(app) == editor::StatusKind::success,
         "an idle visual state does not mark a healthy LayerD");
  app.set_visual_status("Visual recognition: capture unavailable - Test GPU");
  const std::string shown = output->value();
  expect(shown.starts_with("LayerD test\nVisual recognition: capture unavailable - Test GPU") &&
             editor::EditorAppTestAccess::daemon_kind(app) == editor::StatusKind::failure,
         "LayerD status shows the visual state and marks its failure");
  app.set_visual_status({});
  expect(std::string_view(output->value()) ==
                 "The connection to LayerD closed. LayerE connects again once LayerD runs." &&
             editor::EditorAppTestAccess::daemon_kind(app) == editor::StatusKind::warning,
         "a closed connection never leaves an earlier LayerD summary marked healthy");
  app.set_visual_status("Visual recognition: WGC active");
  expect(std::string_view(output->value()).find("LayerD closed") == std::string_view::npos &&
             editor::EditorAppTestAccess::daemon_kind(app) == editor::StatusKind::failure,
         "a new connection asks LayerD for its status, which here finds none running");
}

void diagnostics_summary_raw_and_retry() {
  Fixture fixture;
  namespace runtime = layerc::runtime;
  runtime::RuntimeDiagnostics diagnostics;
  diagnostics.package_version = "test-build";
  diagnostics.helpers.emplace_back().quarantined = true;
  const auto snapshot = runtime::serialize_runtime_diagnostics_json(diagnostics);
  editor::DaemonStatus status;
  int queries{}, retries{};
  editor::DaemonCommandResult result{editor::DaemonCommandState::acknowledged,
                                     "visual runtime retry requested"};
  editor::DiagnosticsWindow window(
      [&] {
        ++queries;
        return status;
      },
      [&] {
        ++retries;
        return result;
      });
  window.show();
  Fl_Window *dialog = Fl::first_window();
  const bool shown = dialog && dialog->label() &&
                     std::string_view(dialog->label()) == "Runtime diagnostics — LayerE";
  expect(shown && Fl::modal() == nullptr && queries == 1,
         "show a modeless diagnostics tool window with exactly one query");
  if (!dialog || !shown) return;
  auto *summary = find_typed<Fl_Round_Button>(*dialog, "&Summary");
  auto *raw = find_typed<Fl_Round_Button>(*dialog, "Raw &JSON");
  auto *details = find_typed<Fl_Multiline_Output>(*dialog, "Runtime diagnostics");
  auto *retry = find_typed<Fl_Button>(*dialog, "Retry &visual");
  auto *copy = find_typed<Fl_Button>(*dialog, "&Copy raw JSON");
  auto *refresh = find_typed<Fl_Button>(*dialog, "&Refresh snapshot");
  auto *close = find_typed<Fl_Button>(*dialog, "Close");
  if (!expect(summary && raw && details && retry && copy && refresh && close,
              "find the single details box and its controls"))
    return;
  auto *heading = find_typed<Fl_Box>(*dialog, "Details");
  expect(heading && (heading->align() & FL_ALIGN_LEFT) != 0 &&
             (heading->align() & FL_ALIGN_INSIDE) != 0 && (heading->align() & FL_ALIGN_TOP) == 0 &&
             (heading->align() & FL_ALIGN_BOTTOM) == 0 && heading->y() == summary->y() &&
             heading->h() == summary->h(),
         "the Details heading aligns left inside beside the mode radios");
  const auto label = [&](std::string_view name) { return find_typed<Fl_Box>(*dialog, name); };
  const auto empty = [&] {
    return std::string_view(details->value()) ==
           "No snapshot yet.\nLayerD reports one while it runs.";
  };
  expect(summary->value() && !raw->active_r() && !summary->active_r() && !retry->visible() &&
             !copy->active_r() && empty() && label("Not connected.") &&
             label("Start LayerC to run LayerD, then refresh.") && label("Unavailable"),
         "offline Summary shows the empty state and recovery text and disables snapshot actions");
  Fl::check();
  window.show();
  expect(queries == 1, "checking events or focusing an already open window does not query LayerD");
  status.payload_json = snapshot;
  window.refresh();
  expect(!retry->visible(), "a quarantined snapshot without a running daemon cannot be retried");
  status.running = true;
  diagnostics.helpers.front().quarantined = false;
  status.payload_json = runtime::serialize_runtime_diagnostics_json(diagnostics);
  window.refresh();
  expect(!retry->visible(), "a running daemon without quarantine cannot be retried");
  status.payload_json = snapshot;
  window.refresh();
  const std::string summary_text(details->value());
  expect(raw->active_r() && summary->active_r() && copy->active_r() && label("Connected") &&
             label("and authenticated.") && label("Quarantined") && details->readonly() &&
             details->textfont() == FL_COURIER &&
             summary_text.find("Services:") != std::string::npos &&
             summary_text.find("Isolated visual worker:") == std::string::npos &&
             static_cast<bool>(retry->visible()) == editor::daemon_retry_supported(),
         "typed summary rows are separate from read-only mono details and retry requires support");
  auto formatted = layerc::core::json::format(snapshot);
  std::erase(formatted, '\r');
  const int before_mode = queries;
  raw->setonly();
  raw->do_callback();
  expect(details->value() == formatted && queries == before_mode,
         "Raw JSON shows formatted text in the details box without querying LayerD");
  window.refresh();
  expect(raw->value() && details->value() == formatted, "refresh preserves the details mode");
  status.payload_json = "{invalid";
  window.refresh();
  expect(std::string_view(details->value()) == "{invalid", "invalid JSON is displayed verbatim");
  status.payload_json = snapshot;
  window.refresh();
  summary->setonly();
  summary->do_callback();
  expect(details->value() == summary_text, "Summary restores the original details");
  if (editor::daemon_retry_supported()) {
    const int before = queries;
    retry->do_callback();
    expect(retries == 1 && queries == before + 1 &&
               std::string_view(details->value())
                   .ends_with("Visual retry: visual runtime retry requested"),
           "retry refreshes and shows the acknowledgement");
    result = {editor::DaemonCommandState::refused, "test refusal"};
    retry->do_callback();
    expect(retries == 2 &&
               std::string_view(details->value()).ends_with("Visual retry failed: test refusal"),
           "retry displays the refusal in the refreshed summary");
  }

  // A transient transport failure while Raw is selected also clears the old
  // display. A later explicit refresh can populate it without reopening.
  raw->setonly();
  raw->do_callback();
  status = {};
  status.socket_missing = true;
  refresh->do_callback();
  expect(empty() && summary->value() && !raw->active_r() && !copy->active_r() &&
             window.raw_json().empty() && label("LayerD is not running"),
         "offline refresh discards the stale raw data and explains the outage");
  status.running = true;
  status.payload_json = snapshot;
  refresh->do_callback();
  expect(summary->value() && raw->active_r() && window.raw_json() == snapshot,
         "the next explicit refresh restores a usable snapshot");

  dialog->size(350, 220);
  Fl::check();
  expect(close->y() + close->h() <= dialog->h() && close->x() + close->w() <= dialog->w() &&
             refresh->x() + refresh->w() <= copy->x() && copy->x() + copy->w() <= close->x(),
         "the narrow dialog keeps the fixed action row visible and nonoverlapping");
  if (heading) {
    // Force the wrapped fallback separately: even at the dialog's minimum
    // width (buttons row), this measured heading width cannot fit beside
    // both radios.
    heading->copy_label("Details and the raw JSON snapshot mode and recovery actions");
    dialog->size(heading->w() + summary->w() + raw->w(), 220);
    Fl::check();
    expect(heading->y() + heading->h() <= summary->y() && summary->x() == heading->x() &&
               (heading->align() & FL_ALIGN_LEFT) != 0 &&
               (heading->align() & FL_ALIGN_INSIDE) != 0 &&
               (heading->align() & FL_ALIGN_TOP) == 0 && (heading->align() & FL_ALIGN_BOTTOM) == 0,
           "narrow width puts the mode radios on their own row below Details");
    heading->copy_label("Details");
    dialog->size(640, 400);
    Fl::check();
  }
  raw->setonly();
  raw->do_callback();
  dialog->do_callback(); // The window manager's close uses the window callback.
  expect(!window.shown() && window.raw_json().empty(),
         "window-manager close discards the snapshot");
  const int before_reopen = queries;
  window.show();
  auto *reopened = Fl::first_window();
  auto *selected = reopened ? find_typed<Fl_Round_Button>(*reopened, "&Summary") : nullptr;
  expect(window.shown() && queries == before_reopen + 1 && selected && selected->value(),
         "reopening fetches a fresh snapshot and starts in Summary");
  window.hide();
  Fl::check();
}

void appearance_checks_diagnostics_both_modes() {
  Fixture fixture;
#ifdef _WIN32
  const struct ContrastOverride {
    ~ContrastOverride() { layerc::platform::set_native_high_contrast_override(std::nullopt); }
  } reset;
  layerc::platform::set_native_high_contrast_override(false);
#endif
  editor::install_editor_style();
  Fl_Double_Window root(300, 200, "Appearance fixture");
  root.end();
  editor::apply_editor_appearance({}, root);
  root.show();
  if (!expect(!editor::editor_style_contrast_palette(),
              "the ordinary palette fixture is not a contrast theme"))
    return;

  editor::DaemonStatus snapshot;
  snapshot.running = true;
  snapshot.payload_json = R"({"schemaVersion":1})";
  editor::DiagnosticsWindow diagnostics([&] { return snapshot; });
  diagnostics.show();
  auto *window = Fl::first_window();
  if (!expect(window && window != &root, "diagnostics is a separate, shown window")) return;
  auto *details = find_typed<Fl_Multiline_Output>(*window, "Runtime diagnostics");
  auto *raw = find_typed<Fl_Round_Button>(*window, "Raw &JSON");
  auto *summary = find_typed<Fl_Round_Button>(*window, "&Summary");
  if (!expect(details && raw && summary, "find the details field and both modes")) return;
  const auto colors = [](const Fl_Multiline_Output &field) {
    return std::pair{Fl::get_color(field.textcolor()) >> 8U, Fl::get_color(field.color()) >> 8U};
  };
  const auto original = colors(*details);
  struct Drive {
    std::function<void(Fl_Window &)> action;
    bool delivered{};
    static void run(void *data) {
      auto &self = *static_cast<Drive *>(data);
      if (auto *modal = Fl::modal()) {
        self.delivered = true;
        self.action(*modal);
        modal->hide();
      }
    }
  };
  Drive drive{[&](Fl_Window &modal) {
    // The role band starts hidden; open it as a user would.
    if (auto *toggle = find_typed<Fl_Button>(modal, "Show &advanced colors")) toggle->do_callback();
    auto *role = find_typed<editor::kit::ListBrowser>(modal, "Control &role");
    auto *fill = find_typed<Fl_Input>(modal, "Role fill");
    auto *apply = find_typed<Fl_Button>(modal, "OK");
    if (!expect(role && fill && apply, "find the Appearance controls")) return;
    role->value(static_cast<int>(editor::EditorRole::status) + 1);
    role->do_callback();
    // This fill keeps the default disabled ink above the 3:1 floor.
    fill->value("#343434");
    fill->do_callback();
    const auto [summary_ink, ground] = colors(*details);
    expect(summary->value() && ground == 0x343434U &&
               summary_ink == editor::current_editor_tokens().verbose &&
               editor::rgb_contrast_ratio(summary_ink, ground) < 4.5,
           "live preview actually paints the failing verbose pair in Summary");
    const auto warning = editor::accessibility::accessible_description(*fill);
    expect(!warning.empty() && warning.find("contrast is ") != std::string::npos,
           "Appearance warns about the detail box while Summary is showing");
    raw->setonly();
    raw->do_callback();
    const auto [verbose_ink, raw_ground] = colors(*details);
    expect(details->textfont() == FL_COURIER && raw_ground == ground &&
               verbose_ink == editor::current_editor_tokens().verbose &&
               editor::rgb_contrast_ratio(verbose_ink, raw_ground) < 4.5,
           "Raw JSON actually paints the failing pair without a theme change");
    apply->do_callback();
    expect(modal.shown() && Fl::focus() == fill &&
               editor::accessibility::accessible_description(*fill) == warning,
           "the auxiliary pair refuses Apply and focuses its edited fill");
    summary->setonly();
    summary->do_callback();
    expect(colors(*details) == std::pair{summary_ink, ground},
           "both detail modes use the same verbose ink");
  }};
  Fl::add_timeout(0, Drive::run, &drive);
  const auto choice = editor::edit_editor_appearance({}, root, nullptr, nullptr);
  Fl::remove_timeout(Drive::run, &drive);
  expect(drive.delivered && !choice && colors(*details) == original,
         "Cancel restores the original Appearance on the auxiliary window");
}

void automation_validate_json_is_a_dry_run() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(editor::EditorCommand::automation);
  auto *group = editor::EditorAppTestAccess::automation(app)->group();
  auto *retry = find_typed<Fl_Button>(*group, "Retry");
  expect((retry != nullptr) == editor::daemon_retry_supported() && (!retry || !retry->active()),
         "Retry exists only on a supported platform and requires a selected automation");
  automation_control<Fl_Button>(app, "Ne&w automation").do_callback();
  expect(!retry || retry->active(), "selecting an automation in a stored profile enables Retry");
  auto &view = automation_control<Fl_Choice>(app, "Automation view");
  view.value(2);
  view.do_callback();
  auto &json = automation_control<Fl_Multiline_Input>(app, "Advanced automation JSON");
  auto &validation = automation_control<Fl_Output>(app, "Automation validation");
  auto &validate = automation_control<Fl_Button>(app, "Vali&date JSON");
  const auto original = app.session.document().automation();
  auto edited = original;
  expect(edited && !edited->automations.empty(), "seed one automation for the dry run");
  if (!edited || edited->automations.empty()) return;
  edited->automations.front().name = "Validated, not applied";
  auto text = editor::automation_graph_json(edited);
  std::erase(text, '\r');
  const auto generation = app.session.edit_generation();
  const bool undo = app.session.can_undo(), redo = app.session.can_redo();
  json.value(text.c_str());
  json.do_callback();
  validate.do_callback();
  expect(std::string_view(validation.value()) == "Valid - ready to apply" &&
             app.session.document().automation() == original &&
             generation == app.session.edit_generation() && undo == app.session.can_undo() &&
             redo == app.session.can_redo(),
         "a valid dry run does not change document or history");
  auto *width = editor::EditorAppTestAccess::bar_width(app);
  const auto disk = layerc::test::read_file(fixture.path);
  const std::string previous = width->value();
  width->value("bad");
  app.field_changed(width);
  automation_control<Fl_Button>(app, "Validate / Appl&y JSON").do_callback();
  expect(app.session.edit_generation() == generation &&
             app.session.document().automation() == original && Access::pending(app) &&
             undo == app.session.can_undo() && redo == app.session.can_redo() &&
             layerc::test::read_file(fixture.path) == disk && json.value() == text &&
             std::string_view(width->value()) == "bad",
         "invalid panel width cannot partially accept automation");
  width->value("333");
  automation_control<Fl_Button>(app, "Validate / Appl&y JSON").do_callback();
  expect(app.session.document().automation() == edited && !Access::pending(app),
         "Apply with the corrected width accepts both buffers");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().automation() == original && previous == width->value(),
         "one undo restores both buffers");
  app.command(editor::EditorCommand::redo);
  constexpr auto invalid = "{\n  \"schemaVersion\": x\n}";
  json.value(invalid);
  json.do_callback();
  validate.do_callback();
  const auto parsed =
      layerc::core::parse_automation_profile_json(invalid, app.session.document().profile());
  const auto *error = std::get_if<layerc::core::AutomationError>(&parsed);
  expect(error != nullptr, "the fixture has a JSON parse error");
  if (!error) return;
  const auto location = editor::locate_json_error(invalid, *error);
  expect(location.begin && location.end, "the parse error has a precise span");
  if (!location.begin || !location.end) return;
  const auto begin = static_cast<int>(*location.begin), end = static_cast<int>(*location.end);
  const auto selected = [&] { return json.mark() == begin && json.insert_position() == end; };
  expect(std::string(validation.value()) ==
                 "Pending JSON is invalid and not applied: " + location.message &&
             selected() && app.session.document().automation() == edited,
         "an invalid dry run selects the located error without applying");
  json.insert_position(0);
  const int old_key = Fl::e_keysym;
  Fl::e_keysym = FL_Enter;
  const bool focused = validation.take_focus() != 0;
  const bool handled = validation.handle(FL_KEYDOWN) != 0;
  Fl::e_keysym = old_key;
  expect(focused && handled && selected(), "Enter on validation restores the error selection");
  using enum editor::DaemonCommandState;
  expect(
      editor::automation_retry_report({acknowledged, "wire text"}) ==
              std::pair{editor::StatusKind::success, std::string("Automation retry requested.")} &&
          editor::automation_retry_report({refused, "refused"}) ==
              std::pair{editor::StatusKind::failure,
                        std::string("Automation retry failed: refused")} &&
          editor::automation_retry_report({daemon_unavailable, "offline"}) ==
              std::pair{editor::StatusKind::failure,
                        std::string("Automation retry failed: offline")},
      "the retry status mapping preserves LayerD failure details");
}

void linux_editor_semantic_row_extents() {
  namespace a11y = layerc::editor::a11y;
  namespace a11y_snapshot = layerc::test::a11y_snapshot;
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  editor::EditorAppTestAccess::release_accessibility(app);
  auto &window = editor::EditorAppTestAccess::window(app);
  auto *list = dynamic_cast<editor::ContextBrowser *>(editor::EditorAppTestAccess::profiles(app));
  if (!expect(list != nullptr, "production profile list is a ContextBrowser")) return;
  list->clear();
  for (int i = 1; i <= 80; ++i) list->add(("Semantic row " + std::to_string(i)).c_str());
  // A framed list below the menu bar: its rows start inside the box, not at y().
  list->box(FL_BORDER_BOX);
  list->topline(1);
  list->redraw();
  Fl::check();
  expect(list->y() > 0 && Fl::box_dy(list->box()) > 0,
         "the production list sits below the window top inside a border");
  const a11y::Target list_target{list, a11y::TargetKind::widget, 0};
  // Every visible row slice hit-tests back to its own row at both edges.
  const auto hits_agree = [&] {
    int seen = 0;
    bool agree = true;
    for (int row = 1; row <= list->size(); ++row) {
      const auto slice = list->row_bounds(row);
      if (!slice) continue;
      ++seen;
      const int middle = slice->x + slice->width / 2;
      agree = agree && list->row_at(middle, slice->y) == row &&
              list->row_at(middle, slice->y + slice->height - 1) == row;
    }
    return agree && seen > 0;
  };
  expect(hits_agree(), "row bounds agree with hit testing at the top");
  const auto at_top = a11y::scroll_of(list_target);
  expect(at_top && at_top->vertical == 0.0 && at_top->vertical_view > 0.0 &&
             at_top->vertical_view < 100.0,
         "an unscrolled long list reports 0 percent and a partial view");
  Fl_Menu_Bar *bar = nullptr;
  std::function<void(Fl_Group &)> locate = [&](Fl_Group &group) {
    for (int i = 0; i < group.children() && !bar; ++i) {
      if (auto *found = dynamic_cast<Fl_Menu_Bar *>(group.child(i)))
        bar = found;
      else if (auto *nested = dynamic_cast<Fl_Group *>(group.child(i)))
        locate(*nested);
    }
  };
  locate(window);
  if (!expect(bar != nullptr, "the editor window owns a menu bar")) return;
  {
    a11y::FltkTree tree;
    auto snapshot = tree.snapshot();
    const auto *browser = a11y_snapshot::find(tree, snapshot, *list);
    const auto *menu_object = a11y_snapshot::find(tree, snapshot, *bar);
    if (!expect(browser && menu_object, "browser and menu are exported")) return;
    const auto *first = a11y_snapshot::child(snapshot, *browser, 0);
    const auto *second = a11y_snapshot::child(snapshot, *browser, 1);
    const auto *last = a11y_snapshot::child(snapshot, *browser, 79);
    const auto *item = a11y_snapshot::child(snapshot, *menu_object, 0);
    if (!expect(first && second && last && item, "rows and menu item are reachable")) return;
    const auto first_id = first->id;
    const auto last_id = last->id;
    const auto owner = a11y_snapshot::bounds(browser);
    const auto one = a11y_snapshot::bounds(first);
    const auto two = a11y_snapshot::bounds(second);
    expect(one[2] > 0 && one[3] > 0 && two[2] > 0 && two[3] > 0 && one[1] + one[3] <= two[1] &&
               one != two,
           "semantic rows have positive distinct ordered nonoverlapping extents");
    for (const auto &row : {one, two})
      expect(row[0] >= owner[0] && row[1] >= owner[1] && row[0] + row[2] <= owner[0] + owner[2] &&
                 row[1] + row[3] <= owner[1] + owner[3],
             "visible row extents stay within the browser viewport");
    const auto title = a11y_snapshot::bounds(item);
    const auto bar_bounds = a11y_snapshot::bounds(menu_object);
    expect(title[2] > 0 && title[2] < bar_bounds[2] && title[3] > 0 && title[0] >= bar_bounds[0] &&
               title[0] + title[2] <= bar_bounds[0] + bar_bounds[2],
           "closed menu-bar titles retain their own header geometry, not the whole bar");
    list->topline(80);
    list->redraw();
    Fl::check();
    snapshot = tree.snapshot();
    const auto *first_now = a11y_snapshot::lookup(snapshot, first_id);
    const auto *last_now = a11y_snapshot::lookup(snapshot, last_id);
    expect(a11y_snapshot::bounds(first_now) == a11y_snapshot::Bounds{} &&
               !a11y_snapshot::showing(first_now),
           "a scrolled-out production row is zero-sized and not showing");
    const auto final = a11y_snapshot::bounds(last_now);
    expect(final[2] > 0 && final[3] > 0 && a11y_snapshot::showing(last_now),
           "scrolling reveals the final row's own geometry");
    expect(hits_agree(), "row bounds agree with hit testing at the end");
    const auto at_end = a11y::scroll_of(list_target);
    expect(at_top && at_end && at_end->vertical_view == at_top->vertical_view,
           "scrolling translates rows without changing content length or view size");
    expect(at_end && at_end->vertical == 100.0, "the final row scrolls the list to 100 percent");
    // Percentages written through the adaptor read back within one pixel.
    for (const double percent : {50.0, 0.0, 100.0, 25.0}) {
      expect(a11y::set_scroll(list_target, -1.0, percent), "a vertical scroll request applies");
      Fl::check();
      const auto read = a11y::scroll_of(list_target);
      expect(read && std::abs(read->vertical - percent) < 0.5,
             "a vertical scroll percentage round-trips");
      expect(read && at_top && read->vertical_view == at_top->vertical_view,
             "a scroll request leaves the visible share unchanged");
      expect(hits_agree(), "row bounds agree with hit testing after a scroll request");
    }
  }
  window.hide();
  Fl::check();
}
