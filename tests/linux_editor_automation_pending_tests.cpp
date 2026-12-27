#include "linux_editor_widget_fixture.hpp"
#include "accessible_widgets.hpp"
#include "automation_graph.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

// Unapplied Automation text: what keeps it, what applies it, and who asks.
void editor_automation_pending_tests();

namespace {
using Access = editor::EditorAppTestAccess;
using Command = editor::EditorCommand;

void select_view(editor::EditorApp &app, const int index) {
  auto &view = automation_control<Fl_Choice>(app, "Automation view");
  view.value(index);
  view.do_callback();
}
template <typename Field>
void type(Field &field, const std::string &text) {
  field.value(text.c_str());
  field.do_callback();
}
void press(editor::EditorApp &app, const char *button) {
  automation_control<Fl_Button>(app, button).do_callback();
}
Fl_Input &priority_of(editor::EditorApp &app) {
  return automation_control<Fl_Input>(app, "Priority");
}
Fl_Multiline_Input &json_of(editor::EditorApp &app) {
  return automation_control<Fl_Multiline_Input>(app, "Advanced automation JSON");
}
std::string state_of(editor::EditorApp &app) {
  return automation_control<Fl_Multiline_Output>(app, "Simulator state").value();
}
std::string validation_of(editor::EditorApp &app) {
  return automation_control<Fl_Output>(app, "Automation validation").value();
}
bool pending(editor::EditorApp &app) { return Access::automation(app)->has_pending(); }
bool contains(const std::string_view text, const std::string_view part) {
  return text.find(part) != std::string_view::npos;
}
// One saved automation with one rule, which is selected in the Basic view.
bool open_with_rule(editor::EditorApp &app) {
  show(app);
  app.command(Command::automation);
  automation_control<Fl_Choice>(app, "Starter preset").value(1);
  press(app, "New automation");
  const auto &graph = app.session.document().automation();
  return expect(graph && graph->automations.size() == 1 &&
                    graph->automations[0].rules.size() == 1 && priority_of(app).active_r() &&
                    app.save() && !pending(app),
                "the fixture has one saved rule, selected");
}
int stored_priority(editor::EditorApp &app) {
  return app.session.document().automation()->automations.at(0).rules.at(0).priority;
}
std::string stored_name(editor::EditorApp &app) {
  return app.session.document().automation()->automations.at(0).name;
}
// The accepted graph as JSON with another automation name.
std::string renamed_json(editor::EditorApp &app, const char *name) {
  auto graph = app.session.document().automation();
  graph->automations.at(0).name = name;
  auto text = editor::automation_graph_json(graph);
  std::erase(text, '\r');
  return text;
}

void typing_waits_for_apply_or_save() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  const auto sidecar = platform::automation_sidecar_path(fixture.path);
  const auto stored = layerc::test::read_file(sidecar);
  expect(stored.has_value(), "the automation is on disk");
  auto &priority = priority_of(app);
  auto *name = Access::name(app);

  for (const char *text : {"7", "bad"}) {
    const auto generation = app.session.edit_generation();
    type(priority, text);
    expect(pending(app) && !Access::autosave_pending(app) &&
               generation == app.session.edit_generation(),
           std::string("typing starts no autosave and no edit: ") + text);
    name->value((std::string("Main ") + text).c_str());
    app.field_changed(name);
    expect(Access::autosave_pending(app), "the main window's own edit autosaves");
    drain_autosave(app);
    expect(!app.session.has_unsaved_changes() &&
               app.session.document().profile().name == std::string("Main ") + text &&
               pending(app) && std::string(priority.value()) == text && stored_priority(app) == 0 &&
               layerc::test::read_file(sidecar) == stored,
           std::string("autosave saves that edit and leaves the pending text: ") + text);
  }
  expect(!app.save() && stored_priority(app) == 0 && std::string(priority.value()) == "bad" &&
             contains(Access::status(app)->value(), "Priority must be a whole number."),
         "Save refuses invalid pending text with the reason");

  type(priority, "7");
  auto *application = Access::application(app);
  const std::string executable = application->value();
  application->value("");
  expect(!app.save() && stored_priority(app) == 0 && pending(app),
         "a refused main field keeps valid automation text out too");
  application->value(executable.c_str());
  expect(app.save() && stored_priority(app) == 7 && !pending(app) &&
             layerc::test::read_file(sidecar) != stored,
         "Save publishes the main fields and the automation together");
  app.command(Command::undo);
  expect(stored_priority(app) == 0 && app.session.document().profile().name == "Main bad",
         "the applied text is one undo step");
  Access::window(app).hide();
}

void rename_profile(editor::EditorApp &app, const char *text) {
  auto *name = Access::name(app);
  name->value(text);
  app.field_changed(name);
}
bool file_has(const std::filesystem::path &path, const std::string_view text) {
  const auto bytes = layerc::test::read_file(path);
  return bytes && contains(*bytes, text);
}

void refused_automation_text_still_saves_the_main_fields() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  const auto sidecar = platform::automation_sidecar_path(fixture.path);
  const auto stored = layerc::test::read_file(sidecar);
  expect(stored.has_value(), "the automation is on disk");
  select_view(app, 2);
  auto &json = json_of(app);
  constexpr std::string_view refused = "{refused-text";
  type(json, std::string(refused));
  rename_profile(app, "Kept by Save");
  expect(Access::autosave_pending(app) && !file_has(fixture.path, "Kept by Save"),
         "the main window's edit still waits for autosave");
  expect(!app.save() && file_has(fixture.path, "Kept by Save") &&
             !app.session.has_unsaved_changes(),
         "a Save refused by automation text still saves the main window's edit");
  const std::string_view status = Access::status(app)->value();
  expect(status.starts_with("Not saved. ") && contains(status, "Invalid automation JSON") &&
             Access::status_kind(app) == editor::StatusKind::failure,
         "the status still gives the JSON reason: " + std::string(status));
  expect(pending(app) && json.value() == refused && layerc::test::read_file(sidecar) == stored &&
             !file_has(fixture.path, refused),
         "the refused text stays as typed and reaches neither file");
  Access::window(app).hide();
}

// Calibration ends with this Save.
void save_without_automation_leaves_the_text() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  auto &priority = priority_of(app);
  for (const char *text : {"7", "bad"}) {
    type(priority, text);
    const auto name = std::string("Saved over ") + text;
    rename_profile(app, name.c_str());
    expect(app.save(false) && file_has(fixture.path, name) && stored_priority(app) == 0 &&
               pending(app) && std::string(priority.value()) == text,
           name + ": the profile is saved and the text still waits");
  }
  Access::window(app).hide();
}

void enabled_and_name_need_no_apply() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  auto &enabled = automation_control<Fl_Check_Button>(app, "Automation enabled");
  auto &name = automation_control<Fl_Input>(app, "Automation name");
  auto &list = automation_control<Fl_Hold_Browser>(app, "Automations");
  auto &rules = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
  auto &priority = priority_of(app);
  const auto stored = [&]() -> const core::AutomationDefinition & {
    return app.session.document().automation()->automations.at(0);
  };
  const auto row_is_current = [&] { return list.text(1) == editor::automation_label(stored()); };
  const auto click = [&] {
    enabled.value(enabled.value() ? 0 : 1);
    enabled.do_callback();
  };
  const bool was = stored().enabled;
  click();
  expect(stored().enabled != was && !pending(app) && row_is_current() &&
             Access::autosave_pending(app),
         "Automation enabled counts at once, in the graph and in its row");
  app.command(Command::undo);
  expect(stored().enabled == was && (enabled.value() != 0) == was, "the click is one undo step");

  type(priority, "7");
  click();
  expect(stored().enabled != was && pending(app) && stored_priority(app) == 0 &&
             std::string(priority.value()) == "7",
         "the click leaves another field's text waiting");
  const auto shows = [&](const bool on, const std::string &text) {
    return stored().enabled == on && (enabled.value() != 0) == on && row_is_current() &&
           stored_name(app) == text && name.value() == text && pending(app) &&
           stored_priority(app) == 0 && std::string(priority.value()) == "7";
  };
  const auto first_name = stored_name(app);
  app.command(Command::undo);
  expect(shows(was, first_name), "Undo shows in the check box while the other text waits");
  app.command(Command::redo);
  expect(shows(!was, first_name), "so does Redo");
  Fl::focus(&name);
  type(name, "Typed");
  const auto old_name = stored_name(app);
  expect(old_name != "Typed", "a name being typed is not stored yet");
  Fl::focus(&priority);
  expect(stored_name(app) == "Typed" && row_is_current() && rules.value() == 1 && pending(app) &&
             stored_priority(app) == 0 && std::string(priority.value()) == "7",
         "leaving the name stores it and shows it in its row, and nothing else");
  app.command(Command::undo);
  expect(shows(!was, old_name), "Undo shows in the name while the other text waits");
  app.command(Command::redo);
  expect(shows(!was, "Typed"), "and Redo brings the name back");
  press(app, "Apply properties");
  expect(stored_priority(app) == 7 && !pending(app), "Apply takes the text that waited");

  Fl::focus(&name);
  type(name, "Later");
  std::string during;
  Answer cancel("Cancel", [&] { during = stored_name(app); });
  Access::automation(app)->close();
  expect(cancel.delivered() && during == "Typed" && stored_name(app) == "Typed" && pending(app) &&
             std::string(name.value()) == "Later",
         "the question about the text does not store it, although it takes the focus");
  Access::automation(app)->discard_pending();
  Access::window(app).hide();
}

void undo_behind_a_typed_name_shows_afterwards() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  auto &name = automation_control<Fl_Input>(app, "Automation name");
  auto &priority = priority_of(app);
  type(priority, "7");
  press(app, "Apply properties");
  expect(stored_priority(app) == 7 && !pending(app), "the priority is applied");
  Fl::focus(&name);
  type(name, "Later");
  app.command(Command::undo);
  expect(stored_priority(app) == 0 && pending(app) && std::string(name.value()) == "Later",
         "Undo takes the priority back and leaves the name being typed");
  Fl::focus(&priority);
  expect(stored_name(app) == "Later" && stored_priority(app) == 0 && !pending(app) &&
             std::string(priority.value()) == "0",
         std::string("leaving the name shows the priority that counts: ") + priority.value());
  Access::window(app).hide();
}

void autosave_waits_for_calibration() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  drain_autosave(app);
  if (!expect(app.begin_calibration() && !Fl::modal(), "calibration starts without a modal window"))
    return;
  rename_profile(app, "Typed meanwhile");
  using Clock = std::chrono::steady_clock;
  for (const auto end = Clock::now() + std::chrono::milliseconds(900); Clock::now() < end;)
    Fl::wait(0.01);
  expect(Access::autosave_pending(app) && !file_has(fixture.path, "Typed meanwhile"),
         "autosave waits while calibration is open");
  app.end_calibration();
  drain_autosave(app);
  expect(file_has(fixture.path, "Typed meanwhile"), "and saves the edit afterwards");
  Access::window(app).hide();
}

void applying_equal_text_clears_the_mark() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  auto &priority = priority_of(app);
  const std::string same = priority.value();
  const auto marked = [&] { return contains(Access::window(app).label(), "*"); };
  expect(!marked(), "the saved profile has no mark");
  type(priority, same);
  expect(pending(app) && marked(),
         "typed text marks the title, even when it equals the stored one");
  Answer apply("Apply changes");
  Access::automation(app)->close();
  expect(apply.delivered() && !Access::automation(app)->shown() && !pending(app) && !marked() &&
             std::string(Access::status(app)->value()) == "No pending changes.",
         std::string("applying it clears the mark and the status: ") + Access::window(app).label() +
             " / " + Access::status(app)->value());
  Access::window(app).hide();
}

void declined_save_as_applies_nothing() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  const auto sidecar = platform::automation_sidecar_path(fixture.path);
  const auto stored = layerc::test::read_file(sidecar);
  auto &priority = priority_of(app);
  type(priority, "6");
  const auto generation = app.session.edit_generation();
  const auto untouched = [&] {
    return app.session.document().path() == fixture.path &&
           app.session.edit_generation() == generation && stored_priority(app) == 0 &&
           pending(app) && std::string(priority.value()) == "6" &&
           layerc::test::read_file(sidecar) == stored &&
           app.session.profiles().profiles.size() == 1;
  };
  {
    Answer cancel("Cancel");
    app.command(Command::save_as);
    expect(cancel.delivered() && cancel.title() == "Save profile as" && untouched(),
           "Cancel in Save as leaves the text waiting and the original unchanged");
  }
  {
    const auto clear = [](const auto &self, Fl_Group &group) -> bool {
      for (int index = 0; index < group.children(); ++index) {
        auto *child = group.child(index);
        if (auto *input = dynamic_cast<Fl_Input *>(child)) return input->value("") != 0;
        if (auto *nested = child->as_group(); nested && self(self, *nested)) return true;
      }
      return false;
    };
    bool cleared = false;
    Answer nameless("OK", [&] { cleared = clear(clear, *Fl::modal()); });
    app.command(Command::save_as);
    expect(nameless.delivered() && cleared && untouched() &&
               std::string(Access::status(app)->value()) == "Save As needs a profile name.",
           "an empty name in Save as leaves both alone too");
  }
  {
    type(priority, "bad");
    Answer unasked("Cancel");
    app.command(Command::save_as);
    expect(!unasked.delivered() && app.session.document().path() == fixture.path &&
               stored_priority(app) == 0 && pending(app) &&
               std::string(priority.value()) == "bad" &&
               contains(Access::status(app)->value(), "Priority must be a whole number."),
           std::string("text that cannot be saved is refused before the name is asked: ") +
               Access::status(app)->value());
  }
  Access::window(app).hide();
}

void save_as_checks_item_variables_before_the_name() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  const auto declared = app.session.edit_automation([](auto &graph) -> std::optional<std::string> {
    graph->variables.push_back({.id = "ready"});
    return std::nullopt;
  });
  const auto used = app.session.edit([](core::GameProfile &profile) {
    profile.panels.front().items = std::vector<core::OverlayItem>{
        {.id = "ready-item", .content = core::IndicatorItem{.variable = "ready"}}};
  });
  if (!expect(!declared && !used, "a panel item shows an automation variable")) return;
  app.refresh();
  auto graph = app.session.document().automation();
  graph->variables.clear();
  auto text = editor::automation_graph_json(graph);
  std::erase(text, '\r');
  select_view(app, 2);
  type(json_of(app), text);
  Answer unasked("Cancel");
  app.command(Command::save_as);
  expect(!unasked.delivered() && pending(app) && json_of(app).value() == text &&
             app.session.document().path() == fixture.path &&
             contains(Access::status(app)->value(), "Remove these variable dependencies first:"),
         std::string("JSON that drops a shown variable is refused before the name is asked: ") +
             Access::status(app)->value());
  Access::window(app).hide();
}

void main_window_works_over_pending_text() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  select_view(app, 2);
  auto &json = json_of(app);
  type(json, "{");
  const auto count = app.session.document().profile().cooldowns.size();
  app.command(Command::add_cooldown);
  expect(app.session.document().profile().cooldowns.size() == count + 1 &&
             std::string(json.value()) == "{",
         "invalid pending JSON does not block a command");
  app.command(Command::undo);
  expect(app.session.document().profile().cooldowns.size() == count &&
             app.command_enabled(Command::redo) && std::string(json.value()) == "{",
         "Undo reverses the command and Redo stays available");
  app.command(Command::redo);
  expect(app.session.document().profile().cooldowns.size() == count + 1 && pending(app) &&
             contains(validation_of(app), "Pending JSON is invalid"),
         "Redo works too, and the text is still reported as pending");
  Access::window(app).hide();
}

void apply_keeps_newer_changes() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  type(automation_control<Fl_Input>(app, "Automation name"), "Typed");
  const auto newer = app.session.edit_automation([](auto &graph) -> std::optional<std::string> {
    graph->automations.at(0).rules.at(0).priority = 5;
    return std::nullopt;
  });
  app.refresh();
  press(app, "Apply properties");
  expect(!newer && stored_name(app) == "Typed" && stored_priority(app) == 5 && !pending(app),
         "applying one field keeps a newer change to another");

  select_view(app, 2);
  auto &json = json_of(app);
  const auto text = renamed_json(app, "From JSON");
  type(json, text);
  app.command(Command::undo);
  const auto undone = app.session.document().automation();
  expect(undone && undone->automations.at(0).name != "Typed" && json.value() == text,
         "Undo changes the graph under the pending JSON");
  press(app, "Validate / Apply JSON");
  expect(app.session.document().automation() == undone && pending(app) && json.value() == text &&
             contains(validation_of(app), "changed after this JSON was typed"),
         "Apply refuses to overwrite the newer graph and says why");
  app.command(Command::redo);
  press(app, "Validate / Apply JSON");
  expect(stored_name(app) == "From JSON" && stored_priority(app) == 5 && !pending(app),
         "Apply succeeds once the graph is the one the JSON was typed for");
  Access::window(app).hide();
}

void simulator_runs_pending_text() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  auto &automation = *Access::automation(app);
  const auto panel = app.session.document().profile().panels.front().id;
  const auto accepted = app.session.document().automation();
  const auto generation = app.session.edit_generation();
  auto tried = accepted;
  core::AutomationVariable variable;
  variable.id = "tried";
  tried->variables.push_back(std::move(variable));
  auto text = editor::automation_graph_json(tried);
  std::erase(text, '\r');

  select_view(app, 2);
  auto &json = json_of(app);
  type(json, text);
  select_view(app, 1);
  expect(contains(state_of(app), "tried=false") && automation.panel_preview(panel).has_value(),
         "the simulator and its preview run the unapplied JSON");
  press(app, "Step");
  expect(state_of(app).starts_with("Events: 1/1"), "the unapplied graph steps");
  expect(app.session.document().automation() == accepted && pending(app) && json.value() == text &&
             generation == app.session.edit_generation(),
         "running it applies nothing and keeps the text");

  select_view(app, 2);
  type(json, "{");
  select_view(app, 1);
  press(app, "Step");
  expect(contains(state_of(app), "nothing runs") && !contains(state_of(app), "Events:") &&
             !automation.panel_preview(panel) && std::string(json.value()) == "{",
         "invalid text runs nothing, says so and shows no simulated panel");
  expect(!app.save() && automation_control<Fl_Choice>(app, "Automation view").value() == 2 &&
             Fl::focus() == &json,
         "a Save refused by hidden JSON shows and focuses it");
  automation.discard_pending();
  app.refresh();

  select_view(app, 0);
  auto &priority = priority_of(app);
  type(priority, "bad");
  select_view(app, 1);
  expect(contains(state_of(app), "Priority must be a whole number."),
         "invalid properties run nothing either");
  select_view(app, 0);
  expect(std::string(priority.value()) == "bad" && pending(app),
         "property text survives the view changes");
  Access::window(app).hide();
}

void close_asks_only_about_pending_text() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  auto &automation = *Access::automation(app);
  auto &priority = priority_of(app);
  {
    Answer unexpected("Cancel");
    automation.close();
    expect(!unexpected.delivered() && !automation.shown(), "nothing pending closes at once");
  }
  app.command(Command::automation);
  type(priority, "bad");
  {
    Answer apply("Apply changes");
    automation.close();
    expect(apply.delivered() && automation.shown() && std::string(priority.value()) == "bad" &&
               contains(validation_of(app), "Priority must be a whole number."),
           "Apply with invalid text stays open and says why");
  }
  {
    // The title-bar button and Esc reach the same callback as Close.
    Answer discard("Discard");
    automation.window()->do_callback();
    expect(discard.delivered() && !automation.shown() && !pending(app) && stored_priority(app) == 0,
           "Discard always closes, even with invalid text");
  }
  app.command(Command::automation);
  type(priority, "9");
  {
    Answer apply("Apply changes");
    automation.close();
    expect(apply.delivered() && !automation.shown() && stored_priority(app) == 9,
           "Apply accepts the text and closes");
  }
  app.command(Command::undo);
  expect(stored_priority(app) == 0, "the applied close is one undo step");
  Access::window(app).hide();
}

void selecting_another_row_asks_first() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  auto &nodes = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
  auto &priority = priority_of(app);
  type(priority, "3");
  {
    Answer cancel("Cancel");
    nodes.value(2);
    nodes.do_callback();
    expect(cancel.delivered() && nodes.value() == 1 && std::string(priority.value()) == "3",
           "Cancel returns to the row being edited");
  }
  {
    Answer discard("Discard");
    nodes.value(2);
    nodes.do_callback();
    expect(discard.delivered() && nodes.value() == 2 && !pending(app) && stored_priority(app) == 0,
           "Discard moves to the chosen row");
  }
  Access::window(app).hide();
}

void leaving_the_profile_asks_about_pending_text() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  auto &priority = priority_of(app);
  type(priority, "4");
  {
    Answer cancel("Cancel");
    app.command(Command::new_profile);
    expect(cancel.delivered() && cancel.title() == "Unsaved changes" && !app.session.is_draft() &&
               std::string(priority.value()) == "4" && pending(app),
           "Cancel stays in the profile with its text");
  }
  {
    Answer save("Save");
    app.command(Command::new_profile);
    expect(save.delivered() && app.session.is_draft() && !pending(app), "Save leaves the profile");
  }
  expect(!app.session.open_path(fixture.path), "reopen the saved profile");
  app.refresh();
  expect(stored_priority(app) == 4, "that Save wrote the pending text");

  auto &rule = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
  rule.value(1);
  rule.do_callback();
  type(priority, "bad");
  {
    Answer discard("Discard");
    app.close_window();
    expect(discard.delivered() && !app.shown() && !Access::automation(app)->shown() &&
               stored_priority(app) == 4,
           "Discard closes the editor over invalid text");
  }
}

void commands_that_keep_the_profile_keep_the_text() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  if (!open_with_rule(app)) return;
  type(priority_of(app), "6");
  const bool enabled = app.session.document().profile().enabled;
  {
    Answer unexpected("Cancel");
    app.command(Command::toggle_enabled);
    expect(!unexpected.delivered() && app.session.document().profile().enabled != enabled &&
               pending(app) && std::string(priority_of(app).value()) == "6",
           "turning the profile off neither asks about nor drops the text");
  }
  {
    Answer name("OK");
    app.command(Command::save_as);
    expect(name.delivered() && app.session.document().path() != fixture.path &&
               stored_priority(app) == 6 && !pending(app),
           "Save as includes the pending text");
  }
  Access::window(app).hide();
}

void unavailable_buttons_say_why() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(Command::automation);
  auto &group = *Access::automation(app)->group();
  const auto explained = [&](Fl_Widget &button, const std::string_view reason) {
    const auto *line = find_control(group, reason);
    return !button.active_r() && button.tooltip() && reason == button.tooltip() &&
           editor::accessibility::accessible_description(button) == reason && line &&
           line->visible_r();
  };
  auto &create = automation_control<Fl_Button>(app, "New automation");
  auto &add = automation_control<Fl_Button>(app, "Add node");
  auto &palette = automation_control<Fl_Choice>(app, "Node palette");
  expect(create.active_r() && explained(add, "Create an automation before adding to it."),
         "Add node needs an automation");
  create.do_callback();
  expect(add.active_r() && !add.tooltip() &&
             editor::accessibility::accessible_description(add).empty(),
         "a rule can be added to a blank automation, and the reason goes");
  constexpr std::string_view needs_rule = "Select a rule before adding an action.";
  palette.value(2);
  palette.do_callback();
  expect(explained(add, needs_rule), "an action needs a selected rule");
  palette.value(0);
  palette.do_callback();
  add.do_callback();
  palette.value(2);
  palette.do_callback();
  expect(add.active_r() && !find_control(group, needs_rule), "with a rule the action can be added");

  type(priority_of(app), "1");
  select_view(app, 2);
  auto &json_apply = automation_control<Fl_Button>(app, "Validate / Apply JSON");
  expect(!json_of(app).active_r() &&
             explained(json_apply, "The Basic view has unapplied changes; apply them, or close and "
                                   "discard them, to edit here."),
         "pending properties hold the JSON view");
  Access::automation(app)->discard_pending();
  app.refresh();
  expect(json_of(app).active_r() && json_apply.active_r(), "without them it can be edited again");
  type(json_of(app), "{");
  select_view(app, 0);
  expect(!priority_of(app).active_r() &&
             explained(add,
                       "The JSON has unapplied changes; apply them, or close and discard them, "
                       "to edit here."),
         "pending JSON holds the Basic view");
  Access::window(app).hide();
}

void unreadable_module_disables_new_automation() {
  Fixture fixture;
  fixture.store();
  const auto sidecar = platform::automation_sidecar_path(fixture.path);
  std::error_code error;
  std::filesystem::create_directories(sidecar.parent_path(), error);
  std::ofstream(sidecar, std::ios::binary | std::ios::trunc) << "{not json";
  editor::EditorApp app;
  show(app);
  app.command(Command::automation);
  auto &create = automation_control<Fl_Button>(app, "New automation");
  expect(!create.active_r() &&
             editor::accessibility::accessible_description(create) ==
                 "The unreadable automation module is preserved; editing is blocked.",
         "New automation says why it cannot succeed");
  Access::window(app).hide();
}

void fields_keep_their_hints() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(Command::automation);
  constexpr std::pair<const char *, std::string_view> hints[]{
      {"Rule id", "Unique name, e.g. dash-start"},
      {"Source filter", "Any source, or a device or cooldown id"},
      {"Action target", "Cooldown or bar id the action changes"},
      {"Typed JSON value (expressions kept)", "Number, text, true or false"},
      {"Priority", "Whole number, e.g. 0"},
      {"Event source", "Any source"},
      {"Fields: name=JSON; ...", "name=JSON; name:type=JSON; ..."},
      {"Breakpoint rule id", "Rule id to pause at"},
      {"Assertions: variable=JSON; ...", "id=JSON; ..."}};
  for (const auto &[label, hint] : hints) {
    const auto &field = automation_control<Fl_Input>(app, label);
    expect(field.tooltip() && hint == field.tooltip() &&
               editor::accessibility::accessible_description(field) == hint,
           std::string(label) + " has its hint as tooltip and description");
  }
  Access::window(app).hide();
}

void recording_ends_with_the_profile() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(Command::automation);
  auto &record = automation_control<Fl_Check_Button>(
      app, "Record authenticated LayerD trace (saved profile only)");
  record.value(1);
  record.do_callback();
  select_view(app, 0);
  expect(record.value() != 0, "recording goes on outside the Live trace view");
  app.command(Command::new_profile);
  expect(!record.value() &&
             std::string(Access::automation_window(app)->label()) == "Automation \u2014 LayerE",
         "another profile ends the recording and its caption");
  Access::window(app).hide();
}
} // namespace

void editor_automation_pending_tests() {
  typing_waits_for_apply_or_save();
  refused_automation_text_still_saves_the_main_fields();
  save_without_automation_leaves_the_text();
  enabled_and_name_need_no_apply();
  undo_behind_a_typed_name_shows_afterwards();
  autosave_waits_for_calibration();
  applying_equal_text_clears_the_mark();
  declined_save_as_applies_nothing();
  save_as_checks_item_variables_before_the_name();
  main_window_works_over_pending_text();
  apply_keeps_newer_changes();
  simulator_runs_pending_text();
  close_asks_only_about_pending_text();
  selecting_another_row_asks_first();
  leaving_the_profile_asks_about_pending_text();
  commands_that_keep_the_profile_keep_the_text();
  unavailable_buttons_say_why();
  unreadable_module_disables_new_automation();
  fields_keep_their_hints();
  recording_ends_with_the_profile();
}
