#include "linux_editor_widget_fixture.hpp"
#include "a11y/fltk_tree.hpp"
#include "accessible_widgets.hpp"
#include "automation_graph.hpp"
#include "automation_simple.hpp"
#include "binding_capture.hpp"
#include "kit/layout.hpp"
#include "kit/metrics.hpp"

#include <FL/Fl_Scrollbar.H>

#include <algorithm>
#include <cctype>
#include <functional>
#include <initializer_list>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The Automation window's sentence: "When [input] is pressed, add [1] to [counter]."

namespace {
using Access = editor::EditorAppTestAccess;
using Command = editor::EditorCommand;
using core::AutomationValue;
using core::AutomationValueType;

constexpr core::InputToken key_e{core::InputDevice::keyboard, 0x12, 0};
constexpr core::InputToken key_q{core::InputDevice::keyboard, 0x10, 0};

// Dash can be spent twice; Ability is the default cooldown. Every item kind that
// Automate... handles, and one variable of each type the sentence can set.
void store_items(const Fixture &fixture, const bool with_counter_variable = true) {
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  profile.cooldowns.push_back({.id = "dash",
                               .name = "Dash",
                               .duration = std::chrono::seconds(5),
                               .max_charges = 2,
                               .recovery = core::RecoveryMode::sequential});
  profile.bindings.push_back({.cooldown_id = "dash", .chord = {{key_q}}});
  profile.panels.front().items = std::vector<core::OverlayItem>{
      {.id = "row-ability", .content = core::CooldownItem{"ability"}},
      {.id = "row-counter", .label = "Attempts", .content = core::CounterItem{"attempts", {}}},
      {.id = "row-timer", .label = "Buff", .content = core::AutomationTimerItem{"buff"}},
      {.id = "row-flag", .label = "Armed", .content = core::IndicatorItem{"armed"}}};
  expect(platform::write_profile_file(fixture.path, core::serialize_profile_json(profile)).ok(),
         "store a profile with every item kind");
  editor::EditorApp app;
  show(app);
  const auto refused = app.session.edit_automation([&](auto &graph) -> std::optional<std::string> {
    graph.emplace();
    graph->profile_id = profile.id;
    if (with_counter_variable)
      graph->variables.push_back({.id = "attempts",
                                  .type = AutomationValueType::integer,
                                  .default_value = AutomationValue(std::int64_t{2})});
    graph->variables.push_back({.id = "armed"});
    graph->variables.push_back(
        {.id = "window",
         .type = AutomationValueType::duration,
         .default_value = AutomationValue(core::DurationValue{std::chrono::seconds(1)})});
    return std::nullopt;
  });
  expect(!refused && app.save(), "store its variables: " + refused.value_or(""));
  Access::window(app).hide();
}

const std::optional<core::AutomationProfile> &graph_of(editor::EditorApp &app) {
  return app.session.document().automation();
}
std::string graph_json(editor::EditorApp &app) {
  return editor::automation_graph_json(graph_of(app));
}
std::size_t rule_count(editor::EditorApp &app) {
  std::size_t count{};
  if (const auto &graph = graph_of(app))
    for (const auto &automation : graph->automations) count += automation.rules.size();
  return count;
}
bool pending(editor::EditorApp &app) { return Access::automation(app)->has_pending(); }
void press(editor::EditorApp &app, const char *button) {
  automation_control<Fl_Button>(app, button).do_callback();
}
Fl_Choice &blank(editor::EditorApp &app, const char *name) {
  return automation_control<Fl_Choice>(app, name);
}
// Picks an entry by the words in the list.
void choose(editor::EditorApp &app, const char *name, const std::string_view entry) {
  auto &choice = blank(app, name);
  for (int i = 0; i < choice.size(); ++i)
    if (const char *text = choice.text(i); text != nullptr && entry == text) {
      choice.value(i);
      choice.do_callback();
      return;
    }
  expect(false, std::string(name) + " offers " + std::string(entry));
}
bool offers(editor::EditorApp &app, const char *name, const std::string_view entry) {
  const auto &choice = blank(app, name);
  for (int i = 0; i < choice.size(); ++i)
    if (const char *text = choice.text(i); text != nullptr && entry == text) return true;
  return false;
}
void type(Fl_Input &field, const char *text) {
  field.value(text);
  field.do_callback();
}
void automate_row(editor::EditorApp &app, const int row) {
  auto *items = Access::items(app);
  items->value(row);
  items->do_callback();
  app.command(Command::automate_item);
}
// Whether a visible box of the Automation window says exactly this.
bool says(editor::EditorApp &app, const std::string_view text) {
  const std::function<bool(const Fl_Group &)> find = [&](const Fl_Group &group) {
    for (int i = 0; i < group.children(); ++i) {
      const auto *child = group.child(i);
      if (!child->visible_r()) continue;
      if (child->label() && text == child->label()) return true;
      if (const auto *nested = child->as_group(); nested && find(*nested)) return true;
    }
    return false;
  };
  return find(*Access::automation(app)->group());
}

// Counter -> choose input -> Try it -> save, without the Advanced view.
void counter_to_saved_rule() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  automate_row(app, 2);
  expect(Access::automation(app)->shown() && blank(app, "Automation view").value() == 0 &&
             says(app, "When \u2026 is pressed, add 1 to Attempts.") &&
             Fl::focus() == &blank(app, "Input"),
         "Automate... opens a sentence with the counter filled in, on the open blank");
  expect(!pending(app) && rule_count(app) == 0 && offers(app, "Input", "Choose an input"),
         "nothing is stored or waiting yet");
  press(app, "Try it");
  expect(says(app, "Choose an input."), "Try it names the blank that is still empty");
  choose(app, "Input", "E");
  expect(pending(app) && rule_count(app) == 0 && !Access::autosave_pending(app) &&
             says(app, "When E is pressed, add 1 to Attempts."),
         "a chosen input waits for Apply, as typed text does");
  press(app, "Try it");
  expect(
      says(app, "Attempts: 2 \u2192 3") &&
          says(app, "A simulation with default values. It reads no input and needs no LayerD.") &&
          editor::accessibility::accessible_description(
              automation_control<Fl_Button>(app, "Try it"))
              .starts_with("Attempts: 2 \u2192 3"),
      "Try it runs the sentence that is not applied yet and says it is a simulation");
  auto &amount = automation_control<Fl_Input>(app, "Amount");
  type(amount, "5");
  expect(!says(app, "Attempts: 2 \u2192 3") && says(app, "When E is pressed, add 5 to Attempts."),
         "another number clears the old result");
  press(app, "Try it");
  expect(says(app, "Attempts: 2 \u2192 7"), "and Try it runs the new one");
  expect(app.save() && !pending(app) && rule_count(app) == 1 && !app.session.has_unsaved_changes(),
         "Save stores the rule");
  const auto &automation = graph_of(app)->automations.front();
  const auto stored = editor::recognize_simple_rule(automation.rules.front());
  const auto *form = std::get_if<editor::SimpleForm>(&stored);
  expect(automation.name == "Attempts" && form &&
             form->trigger == editor::SimpleTrigger(editor::InputPressedTrigger{key_e}) &&
             form->action == editor::SimpleAction(editor::AddToVariableAction{
                                 "attempts", AutomationValue(std::int64_t{5})}) &&
             blank(app, "Automation view").value() == 0,
         "it is an ordinary rule in an automation named after the counter");
  auto &nodes = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
  expect(nodes.value() == 1 && blank(app, "Input").visible_r() &&
             !offers(app, "Input", "Choose an input"),
         "the saved rule stays selected as its sentence");
  automate_row(app, 2);
  choose(app, "Input", "Q");
  press(app, "Apply properties");
  expect(graph_of(app)->automations.size() == 1 && rule_count(app) == 2,
         "another rule for the counter joins its automation");
  Access::window(app).hide();
}

void unchanged_sentence_keeps_every_byte() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  // Written by hand: a decimal for a whole number and a time in milliseconds
  // read as sentences but would be written differently.
  const auto seeded = app.session.edit_automation([](auto &graph) -> std::optional<std::string> {
    graph->variables.push_back({.id = "level",
                                .type = AutomationValueType::number,
                                .default_value = AutomationValue(0.5)});
    auto count = editor::build_simple_rule(
        "count",
        {editor::InputPressedTrigger{key_e},
         editor::AddToVariableAction{"level", AutomationValue(std::int64_t{1})}},
        graph);
    count.priority = 7;
    auto start =
        editor::build_simple_rule("start",
                                  {editor::SessionStartedTrigger{},
                                   editor::StartTimerAction{"buff", std::chrono::seconds(1), true}},
                                  graph);
    start.actions[0].value = core::expr::literal(AutomationValue(std::int64_t{1000}));
    graph->automations.push_back(
        {.id = "hand", .name = "By hand", .rules = {std::move(count), std::move(start)}});
    return std::nullopt;
  });
  expect(!seeded && app.save(), "store two hand-written rules: " + seeded.value_or(""));
  const auto sidecar = platform::automation_sidecar_path(fixture.path);
  const auto bytes = layerc::test::read_file(sidecar);
  const auto before = graph_json(app);
  app.command(Command::automation);
  auto &nodes = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
  const auto select = [&](const int row) {
    nodes.value(row);
    nodes.do_callback();
  };
  select(1);
  expect(says(app, "When E is pressed, add 1 to level."), "the first rule reads as a sentence");
  auto &amount = automation_control<Fl_Input>(app, "Amount");
  type(amount, "1");
  choose(app, "Input", "E");
  expect(pending(app), "a blank set to what it already was still waits, as other fields do");
  press(app, "Apply properties");
  expect(!pending(app) && graph_json(app) == before, "applying the same words changes nothing");
  choose(app, "Input", "Q");
  press(app, "Apply properties");
  const auto &rule = graph_of(app)->automations.front().rules.front();
  expect(rule.source_filter == core::input_source_id(key_q) && rule.priority == 7 &&
             rule.id == "count" &&
             rule.actions.front().value == core::expr::literal(AutomationValue(std::int64_t{1})),
         "another input leaves the id, the priority and the stored number alone");
  app.command(Command::undo);
  expect(graph_json(app) == before && says(app, "When E is pressed, add 1 to level."),
         "Undo takes one step and shows in the sentence");
  app.command(Command::redo);
  expect(says(app, "When Q is pressed, add 1 to level."), "so does Redo");
  app.command(Command::undo);
  select(3);
  expect(says(app, "When the session starts, start timer Buff, every 1 s."),
         "the second rule reads as a sentence");
  type(automation_control<Fl_Input>(app, "Lasts (s)"), "1");
  expect(app.save() && graph_json(app) == before && layerc::test::read_file(sidecar) == bytes,
         "the saved file is the same byte for byte");
  Access::window(app).hide();
}

void other_rules_keep_their_fields() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  const auto seeded = app.session.edit_automation([](auto &graph) -> std::optional<std::string> {
    auto rule = editor::build_simple_rule(
        "guarded", {editor::InputPressedTrigger{key_e}, editor::TriggerCooldownAction{"ability"}},
        graph);
    rule.condition = core::expr::variable("armed");
    graph->automations.push_back({.id = "hand", .name = "By hand", .rules = {std::move(rule)}});
    return std::nullopt;
  });
  expect(!seeded, "add a rule with a condition");
  const auto before = graph_json(app);
  app.command(Command::automation);
  auto &nodes = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
  nodes.value(1);
  nodes.do_callback();
  auto &priority = automation_control<Fl_Input>(app, "Priority");
  expect(priority.visible_r() && priority.active_r() && !blank(app, "When").visible_r() &&
             says(app, "This rule has a condition.") &&
             !automation_control<Fl_Check_Button>(app, "Edit as text fields").visible_r(),
         "a rule with a condition keeps its fields and says why");
  expect(app.save() && graph_json(app) == before, "looking at it converts nothing");
  type(priority, "3");
  press(app, "Apply properties");
  const auto &rule = graph_of(app)->automations.front().rules.front();
  expect(rule.priority == 3 && rule.condition == core::expr::variable("armed"),
         "its fields still edit it, and the condition stays");
  Access::window(app).hide();
}

void preset_asks_for_its_key() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  app.command(Command::automation);
  const auto before = graph_json(app);
  blank(app, "Starter preset").value(1);
  press(app, "New automation");
  expect(rule_count(app) == 0 && graph_json(app) == before &&
             says(app, "When \u2026 is pressed, trigger Ability."),
         "the Input cooldown preset asks for its key first");
  press(app, "Apply properties");
  expect(rule_count(app) == 0 && pending(app) &&
             std::string_view(automation_control<Fl_Output>(app, "Automation validation").value())
                     .find("Choose an input.") != std::string_view::npos,
         "it cannot be applied without one");
  expect(!app.save() && rule_count(app) == 0 && graph_json(app) == before, "nor saved");
  {
    Answer cancel("Cancel");
    Access::automation(app)->close();
    expect(cancel.delivered() && Access::automation(app)->shown() && pending(app),
           "closing asks about it, and Cancel keeps it");
  }
  {
    Answer discard("Discard");
    Access::automation(app)->close();
    expect(discard.delivered() && !Access::automation(app)->shown() && !pending(app) &&
               graph_json(app) == before,
           "Discard leaves nothing behind");
  }
  app.command(Command::automation);
  expect(!blank(app, "When").visible_r(), "and the window opens without it");
  add_input_rule(app);
  expect(rule_count(app) == 1 && graph_of(app)->automations.front().name == "Input cooldown",
         "with a key it becomes the preset's rule");
  app.command(Command::undo);
  expect(rule_count(app) == 0, "in one undo step");
  // An untouched sentence is nobody's work, so it goes without a question.
  blank(app, "Starter preset").value(1);
  press(app, "New automation");
  Answer unasked("Cancel");
  Access::automation(app)->close();
  expect(!unasked.delivered() && !Access::automation(app)->shown(),
         "an untouched sentence closes at once");
  Access::window(app).hide();
}

// Stores one more automation, already saved, and opens the editor on it.
void seed(editor::EditorApp &app, core::AutomationDefinition automation) {
  const auto refused = app.session.edit_automation([&](auto &graph) -> std::optional<std::string> {
    graph->automations.push_back(std::move(automation));
    return std::nullopt;
  });
  app.refresh();
  expect(!refused && app.save(), "store an automation first: " + refused.value_or(""));
}
core::AutomationDefinition counting(const bool on) {
  auto rule = editor::build_simple_rule(
      "count", {editor::InputPressedTrigger{key_e}, editor::AddToVariableAction{"attempts"}},
      std::nullopt);
  return {.id = "mine", .name = "Mine", .enabled = on, .rules = {std::move(rule)}};
}

void new_sentences_leave_other_automations_alone() {
  for (const bool on : {true, false}) {
    const std::string state = on ? " (on)" : " (off)";
    Fixture fixture;
    store_items(fixture);
    editor::EditorApp app;
    show(app);
    seed(app, counting(on));
    const auto before = graph_json(app);
    const auto mine = graph_of(app)->automations.front();
    const auto stands_alone = [&](const std::string_view name) {
      const auto &all = graph_of(app)->automations;
      return all.size() == 2 && all[0] == mine && all[1].name == name && all[1].enabled &&
             all[1].rules.size() == 1;
    };

    app.command(Command::automation);
    blank(app, "Starter preset").value(1);
    press(app, "New automation");
    const auto &nodes = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
    expect(automation_control<Fl_Hold_Browser>(app, "Automations").value() == 0 &&
               editor::accessibility::accessible_description(nodes).find("Fill in the sentence") !=
                   std::string::npos,
           "a new automation selects no stored one" + state);
    choose(app, "Input", "Q");
    auto &name = automation_control<Fl_Input>(app, "Automation name");
    expect(!name.active_r() && std::string_view(name.value()).empty(),
           "it has no name to edit yet" + state);
    press(app, "Apply properties");
    expect(stands_alone("Input cooldown"),
           "the preset's rule gets its own automation; the stored one keeps its name" + state);
    app.command(Command::undo);
    expect(graph_json(app) == before, "in one undo step" + state);

    // Row 3 is a timer that nothing acts on yet. The counter's own automation
    // takes another rule only while it is on.
    automate_row(app, 3);
    choose(app, "Input", "Q");
    press(app, "Apply properties");
    expect(stands_alone("Buff"), "Automate... makes one too" + state);
    app.command(Command::undo);
    expect(graph_json(app) == before, "also in one undo step" + state);
    automate_row(app, 2);
    choose(app, "Input", "Q");
    press(app, "Apply properties");
    expect(on ? graph_of(app)->automations.size() == 1 &&
                    graph_of(app)->automations[0].rules.size() == 2
              : stands_alone("Attempts"),
           "a counter's rule joins its automation unless that is off" + state);
    Access::window(app).hide();
  }
}

// A command that stops half-way leaves the untouched sentence as it was.
void stopped_commands_keep_the_sentence() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  seed(app, counting(true));
  constexpr std::string_view words = "When \u2026 is pressed, add 1 to Attempts.";
  const auto before = graph_json(app);
  automate_row(app, 2);
  {
    Answer cancel("Cancel");
    press(app, "Remove automation");
    expect(cancel.delivered() && cancel.title() == "Remove automation" &&
               graph_json(app) == before && says(app, words) && !pending(app),
           "a cancelled Remove automation keeps the open sentence");
  }
  choose(app, "Input", "Q");
  press(app, "Apply properties");
  expect(rule_count(app) == 2 && !pending(app) &&
             says(app, "When Q is pressed, add 1 to Attempts."),
         "and the sentence still becomes a rule");
  app.command(Command::undo);
  expect(graph_json(app) == before, "in one undo step");

  automate_row(app, 2);
  auto *duration = Access::duration(app);
  const std::string stored = duration->value();
  duration->value("nan");
  app.field_changed(duration);
  press(app, "New automation"); // the blank preset
  expect(graph_json(app) == before && says(app, words),
         "a main field that cannot be applied stops the command, not the sentence");
  duration->value(stored.c_str());
  app.field_changed(duration);
  choose(app, "Input", "Q");
  press(app, "Apply properties");
  expect(rule_count(app) == 2, "which can still be applied");
  Access::window(app).hide();
}

void refused_command_keeps_the_sentence() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  auto full = counting(true);
  while (full.rules.size() < core::max_automation_rules) {
    full.rules.push_back(full.rules.front());
    full.rules.back().id = "count-" + std::to_string(full.rules.size());
  }
  seed(app, std::move(full));
  automate_row(app, 2);
  press(app, "Add node");
  expect(rule_count(app) == core::max_automation_rules &&
             says(app, "When \u2026 is pressed, add 1 to Attempts."),
         "a refused edit keeps the open sentence");
  choose(app, "Input", "Q");
  press(app, "Apply properties");
  expect(rule_count(app) == core::max_automation_rules && pending(app),
         "a sentence that does not fit is refused and stays, never reported as applied");
  Access::automation(app)->discard_pending();
  Access::window(app).hide();
}

void warnings_name_the_right_rule() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  seed(app,
       {.id = "waits",
        .name = "Waits",
        .rules = {editor::build_simple_rule(
            "fired", {editor::TimerFiredTrigger{"buff"}, editor::TriggerCooldownAction{"dash"}},
            std::nullopt)}});
  seed(app, {.id = "starts",
             .name = "Buffs",
             .enabled = false,
             .rules = {editor::build_simple_rule(
                 "start",
                 {editor::SessionStartedTrigger{},
                  editor::StartTimerAction{"buff", std::chrono::seconds(5)}},
                 std::nullopt)}});
  app.command(Command::automation);
  auto &nodes = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
  nodes.value(1);
  nodes.do_callback();
  constexpr std::string_view off = "The automation \"Buffs\" starts this timer but is off \u2014 "
                                   "this rule never runs. Turn that automation on, or choose "
                                   "another timer.";
  expect(says(app, off), "a timer whose starter is off says so");
  // Three variables to choose from, so the sentence cannot be applied yet.
  choose(app, "Then", "Set a variable");
  expect(!says(app, off) && !says(app, "Another rule needs a look."),
         "an unfinished sentence is not another rule");
  Access::automation(app)->discard_pending();
  app.refresh();
  show_text_fields(app);
  type(automation_control<Fl_Input>(app, "Rule id"), "renamed");
  expect(says(app, off) && !says(app, "Another rule needs a look."),
         "nor is a rule whose id is being typed");
  Access::automation(app)->discard_pending();
  Access::window(app).hide();
}

void automate_asks_about_waiting_text() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  app.command(Command::automation);
  auto &view = blank(app, "Automation view");
  view.value(2);
  view.do_callback();
  auto &json = automation_control<Fl_Multiline_Input>(app, "Advanced automation JSON");
  type(json, "{");
  {
    Answer cancel("Cancel");
    automate_row(app, 2);
    expect(cancel.delivered() && std::string_view(json.value()) == "{" && pending(app) &&
               view.value() == 2,
           "Automate... asks first, and Cancel keeps the text");
  }
  {
    Answer discard("Discard");
    automate_row(app, 2);
    expect(discard.delivered() && view.value() == 0 &&
               says(app, "When \u2026 is pressed, add 1 to Attempts."),
           "Discard goes on to the sentence");
  }
  Access::window(app).hide();
}

void items_fill_in_their_part() {
  Fixture fixture;
  store_items(fixture, false);
  editor::EditorApp app;
  show(app);
  automate_row(app, 1);
  expect(says(app, "When Ability is ready, show Main panel for 2 s."),
         "a cooldown shows its panel when it is ready");
  press(app, "Try it");
  expect(says(app, "Main panel: shown for 2 s"), "Try it says what the panel does");
  type(automation_control<Fl_Input>(app, "For (s)"), "0");
  expect(says(app, "When Ability is ready, show Main panel until changed."),
         "no time means until changed");
  press(app, "Apply properties");
  const auto &shown = graph_of(app)->automations.back().rules.front().actions.front();
  expect(rule_count(app) == 1 && !shown.secondary, "and stores no time");

  automate_row(app, 3);
  expect(says(app, "When \u2026 is pressed, start timer Buff for 5 s."), "a timer is started");
  automate_row(app, 4);
  expect(says(app, "When \u2026 is pressed, set Armed to on."), "an indicator is switched on");
  choose(app, "Input", "E");
  choose(app, "Set on or off", "Off");
  press(app, "Try it");
  expect(says(app, "Nothing changed \u2014 Armed is still off."),
         "Try it says when a rule would change nothing");
  Access::automation(app)->discard_pending();
  app.refresh();

  // The counter's variable is gone; the rule brings it back.
  automate_row(app, 2);
  choose(app, "Input", "E");
  press(app, "Apply properties");
  const auto &graph = *graph_of(app);
  const auto variable =
      std::ranges::find(graph.variables, "attempts", &core::AutomationVariable::id);
  expect(variable != graph.variables.end() && variable->type == AutomationValueType::integer &&
             editor::validate_automation_graph(graph, app.session.document().profile()).empty(),
         "the counter's missing variable is created in the same edit");
  Access::window(app).hide();
}

void new_timers_and_counters_need_no_id() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  automate_row(app, 2);
  choose(app, "Input", "E");
  choose(app, "Then", "Start a timer");
  expect(offers(app, "Target timer", "Buff") && offers(app, "Target timer", "New timer"),
         "the timer comes from a list");
  choose(app, "Target timer", "New timer");
  expect(says(app, "When E is pressed, start a new timer for 5 s."), "a new timer has no name yet");
  auto &time = automation_control<Fl_Input>(app, "Lasts (s)");
  type(time, "soon");
  expect(says(app, "Enter a time in seconds.") && std::string_view(time.value()) == "soon" &&
             says(app, "When E is pressed, start a new timer for \u2026."),
         "an invalid time keeps its text and says why under the field");
  type(time, "0.01");
  expect(says(app, "Enter a time from 0.05 to 86400 s."), "so does one out of range");
  type(time, "1.5");
  press(app, "Apply properties");
  const auto profile = app.session.document().profile();
  expect(rule_count(app) == 1 &&
             editor::validate_automation_graph(*graph_of(app), profile).empty() &&
             graph_of(app)->automations.front().rules.front().actions.front().target == "timer",
         "the timer gets a valid id by itself");
  choose(app, "When", "A timer fires");
  choose(app, "Fired timer", "timer");
  choose(app, "Then", "Add to a counter");
  choose(app, "Target counter", "New counter");
  press(app, "Apply properties");
  expect(editor::validate_automation_graph(*graph_of(app), profile).empty() &&
             std::ranges::find(graph_of(app)->variables, "counter",
                               &core::AutomationVariable::id) != graph_of(app)->variables.end(),
         "so does a new counter");
  Access::window(app).hide();
}

void warnings_lead_to_their_cause() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  automate_row(app, 2);
  choose(app, "Input", "Q");
  choose(app, "Then", "Trigger a cooldown");
  auto &jump = automation_control<Fl_Button>(app, "Jump to rule");
  expect(!jump.visible_r(), "an open blank has no warning");
  choose(app, "Target cooldown", "Dash");
  constexpr std::string_view twice = "This key already triggers Dash \u2014 one press may trigger "
                                     "it twice. Remove the binding or this rule.";
  expect(says(app, twice) && visible_text(jump) == "Jump to binding" && jump.visible_r() &&
             editor::accessibility::accessible_description(jump) == twice,
         "the sentence warns before it is applied");
  press(app, "Apply properties");
  expect(rule_count(app) == 1 && says(app, twice), "and never blocks it");
  auto *items = Access::items(app); // a row with a cooldown of its own
  items->value(1);
  items->do_callback();
  expect(Access::selected_cooldown(app) == "ability", "the selected row drives the cooldown");
  auto *duration = Access::duration(app);
  const std::string stored = duration->value();
  duration->value("nan");
  app.field_changed(duration);
  jump.do_callback();
  expect(Access::selected_cooldown(app) == "ability" &&
             std::string_view(duration->value()) == "nan",
         "the button does not drop text that cannot be applied");
  duration->value(stored.c_str());
  app.field_changed(duration);
  jump.do_callback();
  expect(Access::binding_index(app) == 1 && Access::selected_cooldown(app) == "dash",
         "the button goes to the binding");
  choose(app, "When", "A timer fires");
  choose(app, "Fired timer", "Buff");
  expect(says(app, "No rule starts this timer \u2014 this rule never runs. Add a rule that starts "
                   "it, or choose another timer.") &&
             !jump.visible_r(),
         "a timer nothing starts has no binding to go to");
  press(app, "Apply properties");
  automate_row(app, 1);
  expect(says(app, "Another rule needs a look.") && visible_text(jump) == "Jump to rule",
         "another rule's warning shows too");
  jump.do_callback();
  expect(automation_control<Fl_Hold_Browser>(app, "Rules and actions").value() == 1 &&
             says(app, "When timer Buff fires, trigger Dash."),
         "and its button goes there");
  Access::window(app).hide();
}

std::string access_keys(const Fl_Group &group) {
  std::string keys;
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (!child->visible_r() || !child->active_r()) continue;
    if (const auto key = child->shortcut_label() ? Fl_Widget::label_shortcut(child->label()) : 0U;
        key != 0 && key < 0x80)
      keys += static_cast<char>(std::tolower(static_cast<int>(key)));
    if (const auto *nested = child->as_group()) keys += access_keys(*nested);
  }
  std::ranges::sort(keys);
  return keys;
}

// Every blank of the sentence on screen is named, described, reachable and
// inside the window, and no two overlap.
void check_sentence(editor::EditorApp &app, const std::string &where) {
  auto &window = *Access::automation_window(app);
  auto &page = *Access::automation(app)->group();
  auto &sentence = *blank(app, "When").parent();
  // What the UIA and AT-SPI adaptors publish.
  editor::a11y::FltkTree tree;
  const auto exported = tree.snapshot();
  std::set<std::string> names;
  std::vector<const Fl_Widget *> shown;
  for (int i = 0; i < sentence.children(); ++i) {
    auto &child = *sentence.child(i);
    if (!child.visible_r() || child.w() <= 0) continue;
    const std::string name =
        editor::accessibility::accessible_name(child).value_or(child.label() ? child.label() : "?");
    expect(child.x() >= page.x() && child.x() + child.w() <= page.x() + page.w() &&
               child.y() >= sentence.y() && child.y() + child.h() <= sentence.y() + sentence.h(),
           where + ": " + name + " stays inside the sentence");
    for (const auto *other : shown)
      expect(child.x() >= other->x() + other->w() || other->x() >= child.x() + child.w() ||
                 child.y() >= other->y() + other->h() || other->y() >= child.y() + child.h(),
             where + ": " + name + " overlaps nothing");
    shown.push_back(&child);
    if (!dynamic_cast<Fl_Choice *>(&child) && !dynamic_cast<Fl_Input *>(&child) &&
        !dynamic_cast<Fl_Button *>(&child))
      continue;
    std::string spoken =
        editor::accessibility::accessible_name(child).value_or(visible_text(child));
    std::erase(spoken, '&');
    expect(!spoken.empty() && names.insert(spoken).second,
           where + ": the blank has a name of its own: " + spoken);
    expect(!editor::accessibility::accessible_description(child).empty(),
           where + ": " + spoken + " has a description");
    const auto node = exported.nodes.find(tree.id_for(child));
    expect(node != exported.nodes.end() && node->second.name == spoken &&
               !node->second.description.empty(),
           where + ": " + spoken + " reaches a screen reader with its name and description");
    child.take_focus();
    expect(Fl::focus() == &child, where + ": " + spoken + " takes the keyboard focus");
  }
  const auto keys = access_keys(window);
  expect(std::ranges::adjacent_find(keys) == keys.end(),
         where + ": no two active controls share an access key: " + keys);
}

void every_blank_is_named_and_fits() {
  Fixture fixture;
  store_items(fixture);
  const int base = FL_NORMAL_SIZE;
  for (const int size : {base, base * 2}) {
    FL_NORMAL_SIZE = size;
    editor::EditorApp app;
    show(app);
    automate_row(app, 2);
    auto &window = *Access::automation_window(app);
    int minimum = 0, height = 0;
    for (const char *trigger :
         {"An input is pressed", "A cooldown is ready", "The session starts", "A timer fires"})
      for (const char *action : {"Add to a counter", "Set a variable", "Trigger a cooldown",
                                 "Reset a cooldown", "Show or hide a panel", "Start a timer"}) {
        choose(app, "When", trigger);
        choose(app, "Then", action);
        press(app, "Try it");
        expect(window.get_size_range(&minimum, &height) != 0, "the window reports its minimum");
        window.size(minimum, std::max(window.h(), height));
        Fl::check();
        check_sentence(app, std::string(trigger) + ", " + action + " at " + std::to_string(size));
      }
    choose(app, "Then", "Set a variable");
    for (const char *variable : {"Attempts", "Armed", "window"}) {
      choose(app, "Target variable", variable);
      check_sentence(app, std::string("set ") + variable);
    }
    Access::automation(app)->discard_pending();
    Access::window(app).hide();
    Access::automation(app)->hide();
  }
  FL_NORMAL_SIZE = base;
}

Fl_Widget *labelled(Fl_Group &group, const std::string_view label) {
  return find_control(group, label);
}
bool window_says(Fl_Group &group, const std::string_view part) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (child->visible_r() && child->label() &&
        std::string_view(child->label()).find(part) != std::string_view::npos)
      return true;
    if (auto *nested = child->as_group(); nested && window_says(*nested, part)) return true;
  }
  return false;
}

// Drives the real capture dialog through its own seam: no system input.
std::optional<core::InputChord> captured(const editor::BindingCapturePurpose purpose,
                                         const std::function<void(Fl_Window &)> &steps) {
  struct Drive {
    const std::function<void(Fl_Window &)> &steps;
    bool ran{};
    static void run(void *data) {
      auto &self = *static_cast<Drive *>(data);
      auto *window = Fl::modal();
      if (window == nullptr) return;
      self.steps(*window);
      self.ran = true;
      if (window->shown()) window->hide();
    }
  } drive{steps};
  Fl::add_timeout(0.01, Drive::run, &drive);
  auto chord = purpose == editor::BindingCapturePurpose::cooldown_binding
                   ? editor::capture_focused_binding()
                   : editor::capture_focused_binding(nullptr, nullptr, purpose);
  Fl::remove_timeout(Drive::run, &drive);
  expect(drive.ran, "the capture dialog opened");
  return chord;
}

void cooldown_capture_is_unchanged() {
  const auto chord =
      captured(editor::BindingCapturePurpose::cooldown_binding, [](Fl_Window &window) {
        auto *use = labelled(window, "Use chord");
        if (!expect(use != nullptr, "a cooldown's capture offers Use chord")) return;
        expect(std::string_view(window.label()) == "Capture focused binding" && use &&
                   !use->active() && !labelled(window, "Use input") &&
                   window_says(
                       window,
                       "Focus this dialog and press the chord, click in the area below, or press "
                       "gamepad buttons. Escape cancels. Use chord replaces this cooldown's "
                       "bindings from the same kind of device (keyboard and mouse, or gamepad) "
                       "and keeps the others."),
               "a cooldown's capture keeps its title, button and text");
        editor::binding_capture_record_gallery_key(window, key_e);
        editor::binding_capture_record_gallery_key(window, key_q);
        expect(use->active() && window_says(window, "Captured: E + Q"), "it shows the whole chord");
        dynamic_cast<Fl_Button &>(*use).do_callback();
      });
  expect(chord && chord->tokens == std::vector<core::InputToken>{key_e, key_q},
         "and returns it in the order pressed");
  for (const char *way : {"Cancel", ""}) {
    const auto none =
        captured(editor::BindingCapturePurpose::cooldown_binding, [&](Fl_Window &window) {
          editor::binding_capture_record_gallery_key(window, key_e);
          if (auto *cancel = dynamic_cast<Fl_Button *>(labelled(window, way)))
            cancel->do_callback();
          else
            window.do_callback(); // the title bar's close
        });
    expect(!none, "cancelling or closing returns nothing");
  }
}

void rule_capture_keeps_one_input() {
  using enum editor::BindingCapturePurpose;
  const core::InputToken control{core::InputDevice::keyboard, 0x1D, 0};
  const auto chord = captured(rule_input, [&](Fl_Window &window) {
    auto *use = labelled(window, "Use input");
    if (!expect(use != nullptr && !labelled(window, "Use chord") && !use->active(),
                "a rule's capture offers Use input, off until something is pressed"))
      return;
    const auto spoken = [&] { return editor::accessibility::accessible_description(*use); };
    expect(std::string_view(window.label()) == "Capture rule input" &&
               window_says(window, "replaces the input this rule waits for") &&
               window_says(window, "only the last one you press is kept") &&
               spoken().find("only the last one") != std::string::npos,
           "it says what is replaced and that one input is kept");
    editor::binding_capture_record_gallery_key(window, control);
    expect(use->active() && window_says(window, "Keeps ") && !window_says(window, "Not kept"),
           "one input is kept as it is");
    editor::binding_capture_record_gallery_key(window, key_e);
    expect(window_says(window, "Keeps E. Not kept, because a rule takes one input: ") &&
               spoken().starts_with("Keeps E."),
           "a chord shows which input stays before it is confirmed");
    editor::binding_capture_record_gallery_key(window, key_e);
    expect(window_says(window, "Keeps E. Not kept"), "a held key's repeats change nothing");
    editor::binding_capture_record_gallery_key(window, {core::InputDevice::keyboard, 0, 0});
    expect(!use->active() && window_says(window, "A rule cannot wait for ") &&
               spoken().starts_with("A rule cannot wait for "),
           "an input no rule can name turns the button off and says why");
    editor::binding_capture_record_gallery_key(window, key_q);
    expect(use->active() && spoken() == "Keeps Q.", "the next input works again");
    dynamic_cast<Fl_Button &>(*labelled(window, "Clear")).do_callback();
    expect(!use->active() && window_says(window, "Cleared. Press the input again."),
           "Clear drops the kept input");
    editor::binding_capture_record_gallery_key(window, {core::InputDevice::mouse, 4, 0});
    expect(window_says(window, "Keeps Mouse button 4."), "a mouse button is an input too");
    dynamic_cast<Fl_Button &>(*use).do_callback();
  });
  expect(chord && chord->tokens == std::vector<core::InputToken>{{core::InputDevice::mouse, 4, 0}},
         "Use input returns only the kept one");
  expect(!captured(rule_input,
                   [&](Fl_Window &window) {
                     editor::binding_capture_record_gallery_key(window, key_e);
                     dynamic_cast<Fl_Button &>(*labelled(window, "Cancel")).do_callback();
                   }),
         "Cancel returns nothing");
}

void captured_input_joins_the_list() {
  Fixture fixture;
  store_items(fixture);
  editor::EditorApp app;
  show(app);
  automate_row(app, 2);
  const auto capture = [&](const bool accept) {
    struct Drive {
      bool accept;
      static void run(void *data) {
        auto *window = Fl::modal();
        if (window == nullptr) return;
        editor::binding_capture_record_gallery_key(*window, {core::InputDevice::mouse, 5, 0});
        auto *button =
            labelled(*window, static_cast<Drive *>(data)->accept ? "Use input" : "Cancel");
        dynamic_cast<Fl_Button &>(*button).do_callback();
      }
    } drive{accept};
    Fl::add_timeout(0.01, Drive::run, &drive);
    press(app, "Capture input...");
    Fl::remove_timeout(Drive::run, &drive);
  };
  capture(false);
  expect(!pending(app) && blank(app, "Input").value() == 0, "a cancelled capture changes nothing");
  capture(true);
  expect(pending(app) && says(app, "When Mouse button 5 is pressed, add 1 to Attempts.") &&
             std::string_view(blank(app, "Input").text()) == "Mouse button 5",
         "a captured input fills the blank by name");
  Access::automation(app)->discard_pending();
  Access::window(app).hide();
}
} // namespace

void editor_automation_sentence_tests() {
  counter_to_saved_rule();
  unchanged_sentence_keeps_every_byte();
  other_rules_keep_their_fields();
  preset_asks_for_its_key();
  new_sentences_leave_other_automations_alone();
  stopped_commands_keep_the_sentence();
  refused_command_keeps_the_sentence();
  warnings_name_the_right_rule();
  automate_asks_about_waiting_text();
  items_fill_in_their_part();
  new_timers_and_counters_need_no_id();
  warnings_lead_to_their_cause();
  every_blank_is_named_and_fits();
  cooldown_capture_is_unchanged();
  rule_capture_keeps_one_input();
  captured_input_joins_the_list();
}
