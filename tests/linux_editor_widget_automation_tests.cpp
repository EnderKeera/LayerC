#include "linux_editor_widget_fixture.hpp"
#include "accessible_widgets.hpp"
#include "automation_graph.hpp"
#include "kit/access_keys.hpp"
#include "kit/layout.hpp"

#include <FL/Fl_Scrollbar.H>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <vector>

namespace layerc::test {
void press_dialog_key(Fl_Window &, int);
}

namespace {
void select_automation_view(editor::EditorApp &app, const int index) {
  auto &view = automation_control<Fl_Choice>(app, "Automation view");
  view.value(index);
  view.do_callback();
  Fl::check();
}

// Enter and Esc in a field both run Close, which asks before it drops text that
// was never applied.
void automation_closes_from_the_keyboard(editor::EditorApp &app) {
  auto &automation = *editor::EditorAppTestAccess::automation(app);
  automation_control<Fl_Button>(app, "New automation").do_callback();
  for (const int key : {FL_Enter, FL_KP_Enter, FL_Escape}) {
    app.command(editor::EditorCommand::automation);
    auto &window = *editor::EditorAppTestAccess::automation_window(app);
    if (!expect(automation.shown(), "the Automation window reopens")) return;
    auto &name = automation_control<Fl_Input>(app, "Automation name");
    if (!expect(name.active_r() && name.visible_r(), "the automation name can take focus")) return;
    Fl::focus(&name);
    layerc::test::press_dialog_key(window, key);
    expect(!automation.shown(), "Enter and Esc in a field close the Automation window");
  }
  app.command(editor::EditorCommand::automation);
  automation_control<Fl_Choice>(app, "Node palette").value(0);
  automation_control<Fl_Button>(app, "Add node").do_callback();
  const auto accepted = editor::automation_graph_json(app.session.document().automation());
  const auto asks = [&](Fl_Input &field, const char *text) {
    auto &window = *editor::EditorAppTestAccess::automation_window(app);
    field.value(text);
    field.do_callback();
    for (const int key : {FL_Enter, FL_Escape}) {
      // Enter in the multiline JSON box is a line break, not Close.
      if (key == FL_Enter && dynamic_cast<Fl_Multiline_Input *>(&field)) continue;
      Fl::focus(&field);
      Answer cancel("Cancel");
      layerc::test::press_dialog_key(window, key);
      expect(cancel.delivered() && automation.shown() && std::string_view(field.value()) == text &&
                 editor::automation_graph_json(app.session.document().automation()) == accepted,
             "Enter and Esc ask first, and Cancel keeps the window and its unapplied text");
    }
    Fl::focus(&field);
    {
      Answer discard("Discard");
      layerc::test::press_dialog_key(window, FL_Escape);
      expect(discard.delivered() && !automation.shown() &&
                 editor::automation_graph_json(app.session.document().automation()) == accepted,
             "Discard closes the window, and the invalid text never becomes an edit");
    }
    app.command(editor::EditorCommand::automation);
  };
  asks(automation_control<Fl_Input>(app, "Priority"), "bad");
  select_automation_view(app, 2);
  asks(automation_control<Fl_Multiline_Input>(app, "Advanced automation JSON"), "{invalid");
  select_automation_view(app, 0);
}

// At the narrowest size the window reports, each view's controls stay inside
// it without a sideways scroll and without overlapping.
void automation_views_fit_the_minimum_width(editor::EditorApp &app) {
  app.command(editor::EditorCommand::automation);
  auto &window = *editor::EditorAppTestAccess::automation_window(app);
  auto *content = editor::EditorAppTestAccess::automation(app)->group();
  auto *viewport = content->parent();
  auto *close = find_control(window, "Close");
  auto &speed = automation_control<Fl_Choice>(app, "Playback speed");
  if (!expect(viewport && viewport != &window && close, "the content scrolls above the action row"))
    return;
  constexpr const char *names[]{"Basic", "Simulator", "Advanced JSON", "Live trace"};
  for (int index = 0; index < 4; ++index) {
    const std::string name = names[index];
    select_automation_view(app, index);
    expect((speed.visible_r() != 0) == (index == 1),
           name + ": Playback speed shows only in the Simulator view");
    int minimum_width = 0, minimum_height = 0;
    expect(window.get_size_range(&minimum_width, &minimum_height) && minimum_width > 0 &&
               minimum_width <= window.w(),
           name + ": the window reports its minimum width");
    window.size(minimum_width, std::max(window.h(), minimum_height));
    Fl::check();
    expect(window.w() == minimum_width, name + ": the window takes its minimum width");
    expect(viewport->x() >= 0 && viewport->x() + viewport->w() <= window.w() && close->x() >= 0 &&
               close->x() + close->w() <= window.w(),
           name + ": the content area and Close stay inside the minimum width");
    const std::function<void(const Fl_Group &)> fits = [&](const Fl_Group &group) {
      std::vector<const Fl_Widget *> shown;
      for (int i = 0; i < group.children(); ++i) {
        const auto *child = group.child(i);
        if (!child || !child->visible_r() || child->w() <= 0 || child->h() <= 0 ||
            dynamic_cast<const Fl_Scrollbar *>(child))
          continue;
        const std::string control = name + ": " + (child->label() ? child->label() : "a control");
        expect(child->x() >= viewport->x() &&
                   child->x() + child->w() <= viewport->x() + viewport->w() &&
                   child->x() + child->w() <= window.w(),
               control + " fits the minimum width");
        for (const auto *other : shown)
          expect(child->x() >= other->x() + other->w() || other->x() >= child->x() + child->w() ||
                     child->y() >= other->y() + other->h() || other->y() >= child->y() + child->h(),
                 control + " overlaps no other control at the minimum width");
        shown.push_back(child);
        if (const auto *nested = dynamic_cast<const Fl_Group *>(child)) fits(*nested);
      }
    };
    fits(*content);
  }
  select_automation_view(app, 1);
  const int wide = window.w() + editor::kit::scaled(80),
            tall = window.h() + editor::kit::scaled(20);
  window.size(wide, tall);
  Fl::check();
  select_automation_view(app, 2);
  select_automation_view(app, 1);
  expect(window.w() == wide && window.h() == tall && viewport->x() + viewport->w() <= wide &&
             close->x() + close->w() == wide - editor::kit::metric(editor::kit::Metric::margin) &&
             close->y() + close->h() == tall - editor::kit::metric(editor::kit::Metric::margin),
         "a grown Automation window keeps its size between views, with Close at its bottom right");
  select_automation_view(app, 0);
}

// A field's caption is a box with the same name, so it must not stand in for it.
Fl_Widget *automation_field(Fl_Group &group, const std::string_view name) {
  for (int i = 0; i < group.children(); ++i) {
    auto &child = *group.child(i);
    if (!dynamic_cast<editor::kit::RowLabel *>(&child) &&
        (visible_text(child) == name ||
         editor::accessibility::accessible_name(child) == std::string(name)))
      return &child;
    if (auto *nested = child.as_group())
      if (auto *found = automation_field(*nested, name)) return found;
  }
  return nullptr;
}

// The Basic view's fields start in one column, and so do the right fields of its
// pairs, whether the lists stand beside the properties or above them.
void automation_fields_line_up(editor::EditorApp &app) {
  auto &window = *editor::EditorAppTestAccess::automation_window(app);
  const int minimum = window.w(), height = window.h();
  const auto left_of = [&](const char *label) {
    const auto *field = automation_field(window, label);
    return expect(field && field->visible_r(), label + std::string(" is on the Basic view"))
               ? field->x()
               : -1;
  };
  for (const int width : {minimum, std::max(minimum, editor::kit::scaled(1200))}) {
    window.size(width, height);
    Fl::check();
    const std::string here = " at " + std::to_string(window.w());
    const int left = left_of("Rule id"), right = left_of("Event");
    for (const char *label : {"Automation name", "Node palette", "Source filter", "Action kind",
                              "Typed JSON value (expressions kept)"})
      expect(left_of(label) == left, label + (" starts in the left field column" + here) + ": " +
                                         std::to_string(left_of(label)) + ", " +
                                         std::to_string(left));
    for (const char *label : {"Priority", "Action target"})
      expect(left_of(label) == right, label + (" starts in the right field column" + here) + ": " +
                                          std::to_string(left_of(label)) + ", " +
                                          std::to_string(right));
  }
  window.size(minimum, height);
  Fl::check();
}

// The access keys of the visible, active controls in alphabetical order, one
// letter per control, so a shared key shows twice.
std::string active_access_keys(const Fl_Group &group) {
  std::string keys;
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (!child->visible_r() || !child->active_r()) continue;
    if (const auto key = child->shortcut_label() ? Fl_Widget::label_shortcut(child->label()) : 0U;
        key != 0 && key < 0x80)
      keys += static_cast<char>(std::tolower(static_cast<int>(key)));
    if (const auto *nested = child->as_group()) keys += active_access_keys(*nested);
  }
  std::sort(keys.begin(), keys.end());
  return keys;
}

void automation_access_keys_are_unique(editor::EditorApp &app) {
  auto &window = *editor::EditorAppTestAccess::automation_window(app);
  // Select an action: only then is every Basic control active.
  automation_control<Fl_Choice>(app, "Starter preset").value(1);
  automation_control<Fl_Button>(app, "New automation").do_callback();
  auto &nodes = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
  const auto &target = automation_control<Fl_Input>(app, "Action target");
  for (int row = 1; row <= nodes.size() && !target.active_r(); ++row) {
    nodes.value(row);
    nodes.do_callback();
  }
  expect(target.active_r() != 0, "the preset has an action to select");

  constexpr std::pair<const char *, const char *> views[]{{"Basic", "abcdegiklmnoprstuvwy"},
                                                          {"Simulator", "defikmoprstuvwy"},
                                                          {"Advanced JSON", "djmopvwy"},
                                                          {"Live trace", "cmoprvw"}};
  for (int index = 0; index < 4; ++index) {
    select_automation_view(app, index);
    const auto &[name, expected] = views[index];
    const auto keys = active_access_keys(window);
    expect(std::adjacent_find(keys.begin(), keys.end()) == keys.end(),
           std::string(name) + ": no two active controls share an access key: " + keys);
    expect(keys == expected, std::string(name) + ": the access keys are " + expected + ": " + keys);
  }

  select_automation_view(app, 1);
  auto &play = automation_control<Fl_Button>(app, "Play");
  play.do_callback();
  const auto playing = active_access_keys(window);
  expect(visible_text(play) == "Pause" && playing == "adefikmoprstuvw",
         "Pause has its own access key while the simulator plays: " + playing);
  select_automation_view(app, 0);
  select_automation_view(app, 1);

  auto &speed = automation_control<Fl_Choice>(app, "Playback speed");
  find_control(window, "Close")->take_focus();
  const auto before_key = Fl::e_keysym;
  const auto before_state = Fl::e_state;
  auto *const before_text = Fl::e_text;
  const auto before_length = Fl::e_length;
  char text[]{'k', '\0'};
  Fl::e_keysym = 'k';
  Fl::e_state = FL_ALT;
  Fl::e_text = text;
  Fl::e_length = 1;
  const int handled = window.handle(FL_SHORTCUT);
  Fl::e_keysym = before_key;
  Fl::e_state = before_state;
  Fl::e_text = before_text;
  Fl::e_length = before_length;
  expect(handled != 0 && Fl::focus() == &speed, "Alt+K focuses the Playback speed choice");
#ifndef _WIN32
  expect(editor::kit::access_key_cues(&window) == editor::kit::AccessKeyCues::shown,
         "Linux always underlines the access keys");
#endif
  select_automation_view(app, 0);
}
} // namespace

void automation_empty_lists_transition() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(editor::EditorCommand::automation);
  auto &automations = automation_control<editor::kit::KeyedListBrowser>(app, "Automations");
  auto &nodes = automation_control<editor::kit::KeyedListBrowser>(app, "Rules and actions");
  Fl::check();
  expect(automations.size() == 0 &&
             editor::accessibility::accessible_description(automations).find("New automation") !=
                 std::string::npos,
         "the empty Automations list owns no fake rows and describes creating one");
  expect(nodes.size() == 0 && editor::accessibility::accessible_description(nodes).find(
                                  "Create an automation first") != std::string::npos,
         "the empty rules list describes creating an automation first");
  auto *painted = dynamic_cast<editor::PaintedTextSource *>(&automations);
  expect(painted && painted->painted_text().data() == editor::editor_empty_list_text().data() &&
             painted->painted_text().size() == editor::editor_empty_list_text().size(),
         "the Automations list shares the empty-state painted text");
  auto &apply = automation_control<Fl_Button>(app, "Apply properties");
  const auto apply_says = [&](const std::string_view reason) {
    return editor::accessibility::accessible_description(apply) == reason;
  };
  expect(!apply.active() && apply_says("Create an automation first."),
         "without an automation, Apply properties is off and says why");
  automation_control<Fl_Button>(app, "New automation").do_callback();
  Fl::check();
  expect(apply.active() && apply_says(""), "an automation turns Apply properties on");
  expect(automations.size() == 1 &&
             editor::accessibility::accessible_description(automations).empty(),
         "creating an automation clears the Automations empty state");
  expect(nodes.size() == 0 && nodes.value() == 0 &&
             editor::accessibility::accessible_description(nodes).find("Add node") !=
                 std::string::npos,
         "the selected automation's empty rules list asks for a node");
  automation_control<Fl_Choice>(app, "Node palette").value(0);
  automation_control<Fl_Button>(app, "Add node").do_callback();
  Fl::check();
  expect(nodes.size() == 2 && editor::accessibility::accessible_description(nodes).empty(),
         "Add node populates the rules list and clears its hint");
  app.command(editor::EditorCommand::undo);
  Fl::check();
  expect(nodes.size() == 0 && nodes.value() == 0 &&
             editor::accessibility::accessible_description(nodes).find("Add node") !=
                 std::string::npos,
         "Undo of Add node brings the rules hint back");
  app.command(editor::EditorCommand::undo);
  Fl::check();
  expect(automations.size() == 0 &&
             editor::accessibility::accessible_description(automations).find("New automation") !=
                 std::string::npos &&
             editor::accessibility::accessible_description(nodes).find(
                 "Create an automation first") != std::string::npos,
         "Undo of New automation brings both empty states back with no fake rows");
  automation_control<Fl_Button>(app, "New automation").do_callback();
  bool confirmed{};
  {
    Answer answer("Remove");
    automation_control<Fl_Button>(app, "Remove automation").do_callback();
    confirmed = answer.delivered();
  }
  Fl::check();
  expect(confirmed && automations.size() == 0 &&
             editor::accessibility::accessible_description(automations).find("New automation") !=
                 std::string::npos &&
             editor::accessibility::accessible_description(nodes).find(
                 "Create an automation first") != std::string::npos,
         "confirmed Remove empties both lists again with truthful descriptions");
  expect(!apply.active() && apply_says("Create an automation first."),
         "removing the last automation turns Apply properties off again");
  editor::EditorAppTestAccess::automation(app)->hide();
  editor::EditorAppTestAccess::window(app).hide();
}

void automation_invalid_module_empty_copy() {
  Fixture fixture;
  fixture.store();
  const auto sidecar_path = platform::automation_sidecar_path(fixture.path);
  std::error_code sidecar_error;
  std::filesystem::create_directories(sidecar_path.parent_path(), sidecar_error);
  expect(!sidecar_error, "create the automation sidecar directory");
  // The transactional writer rejects out-of-scope destinations; a corrupt
  // on-disk sidecar is simulated with a direct write instead.
  std::ofstream sidecar_stream(sidecar_path, std::ios::binary | std::ios::trunc);
  sidecar_stream << "{not json";
  sidecar_stream.close();
  expect(sidecar_stream.good(), "store a corrupt automation sidecar");
  editor::EditorApp app;
  show(app);
  if (!expect(app.session.has_document() && app.session.document().automation_state() ==
                                                platform::ModuleSidecarState::invalid,
              "the corrupt automation module loads as invalid"))
    return;
  app.command(editor::EditorCommand::automation);
  auto &automations = automation_control<editor::kit::KeyedListBrowser>(app, "Automations");
  auto &nodes = automation_control<editor::kit::KeyedListBrowser>(app, "Rules and actions");
  Fl::check();
  const std::string automations_description =
      editor::accessibility::accessible_description(automations);
  const std::string nodes_description = editor::accessibility::accessible_description(nodes);
  expect(automations.size() == 0 && nodes.size() == 0 &&
             automations_description.find("Editing is blocked") != std::string::npos &&
             automations_description.find("New automation") == std::string::npos &&
             nodes_description.find("Editing is blocked") != std::string::npos &&
             nodes_description.find("Add node") == std::string::npos,
         "the invalid module's empty lists block editing without suggesting creation");
  auto &validation = automation_control<Fl_Output>(app, "Automation validation");
  expect(std::string_view(validation.value())
                 .find("Unreadable automation module preserved; editing blocked.") !=
             std::string_view::npos,
         "the existing invalid-module validation message is preserved");
  editor::EditorAppTestAccess::automation(app)->hide();
  editor::EditorAppTestAccess::window(app).hide();
}

void automation_history_and_invalid_properties() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(editor::EditorCommand::automation);
  expect(editor::EditorAppTestAccess::automation(app)->shown(),
         "Tools Automation opens the tool window");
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
  priority.value("bad");
  priority.do_callback();
  automation_control<Fl_Button>(app, "Apply properties").do_callback();
  auto &validation = automation_control<Fl_Output>(app, "Automation validation");
  expect(std::string_view(validation.value()).find("Priority must be a whole number.") !=
             std::string_view::npos,
         "a refused property keeps the reason visible in the Automation window");
  expect(editor::automation_graph_json(app.session.document().automation()) == graph_before &&
             std::string(priority.value()) == "bad" && !app.save(),
         "invalid properties stay local and Save cannot publish them");
  {
    Answer cancel("Cancel");
    editor::EditorAppTestAccess::automation(app)->close();
    expect(cancel.delivered() && cancel.title() == "Unapplied changes" &&
               editor::EditorAppTestAccess::automation(app)->shown() &&
               std::string(priority.value()) == "bad",
           "Cancel keeps the Automation window open with its invalid text");
  }
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().automation()->automations.front().rules.empty() &&
             std::string(priority.value()) == "bad",
         "Undo reverses the accepted palette edit and keeps the invalid property text");
  app.command(editor::EditorCommand::redo);
  expect(editor::automation_graph_json(app.session.document().automation()) == graph_before &&
             std::string(priority.value()) == "bad",
         "Redo restores the accepted graph under the same text");
  {
    Answer discard("Discard");
    editor::EditorAppTestAccess::automation(app)->close();
    expect(discard.delivered() && !editor::EditorAppTestAccess::automation(app)->shown() &&
               std::string(priority.value()) != "bad" &&
               editor::automation_graph_json(app.session.document().automation()) == graph_before,
           "Discard closes with invalid text and changes nothing");
  }
  app.command(editor::EditorCommand::automation);
  auto &name = automation_control<Fl_Input>(app, "Automation name");
  name.value("A/B & Unicode Δ");
  name.do_callback();
  automation_control<Fl_Button>(app, "Apply properties").do_callback();
  expect(app.session.document().automation()->automations.front().name == "A/B & Unicode Δ",
         "Apply properties accepts UTF-8 names without menu-label parsing");
  expect(app.save() && !app.session.has_unsaved_changes(),
         "Save durably publishes the automation sidecar");
  const auto saved = editor::automation_graph_json(app.session.document().automation());
  expect(!app.session.open_path(fixture.path) &&
             editor::automation_graph_json(app.session.document().automation()) == saved,
         "the saved graph reopens byte-stably through the durable store");
  editor::EditorAppTestAccess::window(app).hide();
}
void automation_tool_window_lifecycle() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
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
  automation_closes_from_the_keyboard(app);
  automation_views_fit_the_minimum_width(app);
  automation_fields_line_up(app);
  automation_access_keys_are_unique(app);
  editor::EditorAppTestAccess::window(app).hide();
  automation.hide();
}
// The report is written before the window has its first size.
void automation_long_report_opens_at_its_caption() {
  Fixture fixture;
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  std::vector<core::OverlayItem> rows;
  for (int i = 0; i < 12; ++i) {
    core::OverlayItem row;
    row.id = "row-" + std::to_string(i);
    row.content = core::CooldownItem{profile.cooldowns.front().id};
    rows.push_back(std::move(row));
  }
  profile.panels.front().items = std::move(rows);
  if (!expect(
          platform::write_profile_file(fixture.path, core::serialize_profile_json(profile)).ok(),
          "store a profile with many overlay items"))
    return;
  {
    editor::EditorApp app;
    show(app);
    app.command(editor::EditorCommand::automation);
    automation_control<Fl_Button>(app, "New automation").do_callback();
    expect(app.save(), "its automation is saved");
    editor::EditorAppTestAccess::automation(app)->hide();
    editor::EditorAppTestAccess::window(app).hide();
  }
  editor::EditorApp app;
  show(app);
  app.command(editor::EditorCommand::automation);
  select_automation_view(app, 1);
  auto &state = automation_control<Fl_Multiline_Output>(app, "Simulator state");
  auto &around = dynamic_cast<Fl_Scroll &>(*state.parent());
  state.top_window()->wait_for_expose();
  Fl::check();
  expect(state.h() > around.h(), "the first report is taller than the area it scrolls in");
  expect(state.y() - around.y() >= editor::kit::body(),
         "a long first report opens with its caption in view");
  editor::EditorAppTestAccess::automation(app)->hide();
  editor::EditorAppTestAccess::window(app).hide();
}
void automation_json_and_simulator_lifetime() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(editor::EditorCommand::automation);
  automation_control<Fl_Button>(app, "New automation").do_callback();
  // A refused Save still writes accepted edits, so none may be waiting here.
  expect(app.save(), "the new automation is saved before the refusal");
  const auto accepted = editor::automation_graph_json(app.session.document().automation());
  const auto sidecar = platform::automation_sidecar_path(fixture.path);
  const auto disk_before = layerc::test::read_file(fixture.path);
  const auto sidecar_before = layerc::test::read_file(sidecar);
  expect(disk_before && sidecar_before, "the profile and its automation are on disk");
  auto &view = automation_control<Fl_Choice>(app, "Automation view");
  view.value(2);
  view.do_callback();
  auto &json = automation_control<Fl_Multiline_Input>(app, "Advanced automation JSON");
  expect(std::string_view(json.value()).find('\r') == std::string_view::npos &&
             std::string_view(json.value()).find('\n') != std::string_view::npos,
         "Advanced JSON shows plain lines, never CR glyphs");
  expect(json.insert_position() == 0, "Advanced JSON opens at its first line");
  json.value("{invalid");
  json.do_callback();
  automation_control<Fl_Button>(app, "Validate / Apply JSON").do_callback();
  expect(editor::automation_graph_json(app.session.document().automation()) == accepted &&
             !app.save() && layerc::test::read_file(fixture.path) == disk_before &&
             layerc::test::read_file(sidecar) == sidecar_before &&
             std::string(editor::EditorAppTestAccess::status(app)->value())
                     .find("Invalid automation JSON") != std::string::npos,
         "JSON parser refusal preserves the accepted graph and every durable byte");
  view.value(1);
  view.do_callback();
  expect(view.value() == 1 && std::string(json.value()) == "{invalid",
         "a view change keeps invalid JSON pending");
  view.value(2);
  view.do_callback();
  {
    Answer discard("Discard");
    editor::EditorAppTestAccess::automation(app)->close();
    expect(discard.delivered(), "Close asks about the invalid JSON");
  }
  app.command(editor::EditorCommand::automation);
  auto replacement = app.session.document().automation();
  if (!replacement || replacement->automations.empty()) {
    expect(false, "Discard leaves the accepted automation available for JSON editing");
    return;
  }
  replacement->automations.front().name = "Applied JSON";
  const auto text = editor::automation_graph_json(replacement);
  json.value(text.c_str());
  json.do_callback();
  automation_control<Fl_Button>(app, "Validate / Apply JSON").do_callback();
  expect(editor::automation_graph_json(app.session.document().automation()) == text,
         "validated advanced JSON uses the same document transaction as Basic");
  view.value(1);
  view.do_callback();
  auto &state = automation_control<Fl_Multiline_Output>(app, "Simulator state");
  expect(std::string(state.value()).find("Events: 0/1") == 0,
         "the simulator seeds sessionStarted and does not run the real daemon");
  const std::function<void(const Fl_Group &)> captions_inside = [&](const Fl_Group &group) {
    for (int i = 0; i < group.children(); ++i) {
      const auto *child = group.child(i);
      if (const auto *nested = dynamic_cast<const Fl_Group *>(child)) captions_inside(*nested);
      if (!dynamic_cast<const Fl_Button *>(child) || !child->label()) continue;
      expect((child->align() & FL_ALIGN_POSITION_MASK) == 0 || (child->align() & FL_ALIGN_INSIDE),
             std::string(child->label()) + " is drawn on its button, not beside it");
    }
  };
  captions_inside(*view.top_window());
  automation_control<Fl_Button>(app, "Step").do_callback();
  expect(std::string(state.value()).find("Events: 1/1") == 0,
         "Step consumes one deterministic root");
  auto &fields = automation_control<Fl_Input>(app, "Fields: name=JSON; ...");
  fields.value("nonsense");
  automation_control<Fl_Button>(app, "Add event").do_callback();
  expect(std::string(state.value()).find("Events: 1/1") == 0,
         "invalid synthetic fields cannot append a partial event");
  fields.value("");
  automation_control<Fl_Button>(app, "Add event").do_callback();
  expect(std::string(state.value()).find("Events: 1/2") == 0,
         "a valid event appends at virtual time");
  auto &around = dynamic_cast<Fl_Scroll &>(*state.parent());
  // The area places its scroll bar only while it draws.
  view.top_window()->wait_for_expose();
  const auto shows_its_text = [&](const std::string &when) {
    Fl::check();
    const auto &bar = around.scrollbar;
    const int right = bar.visible() ? bar.x() : around.x() + around.w();
    expect(state.h() >= editor::kit::field_text_height(state, state.value(), state.w()) &&
               state.x() > around.x() && state.x() + state.w() < right,
           "the simulator's text is whole and beside its scroll bar " + when);
  };
  shows_its_text("after an event");
  std::string report;
  for (int i = 0; i < 40; ++i)
    report += "variable level = 2.5 after event " + std::to_string(i) + "; ";
  state.value(report.c_str());
  auto &window = *view.top_window();
  const int old_width = window.w();
  window.size(old_width + 80, window.h());
  shows_its_text("in a wider window");
  expect(state.h() > around.h(), "a long report is taller than the area it scrolls in");
  // A new size moves the area itself, so its text is measured from it.
  const auto offset = [&] { return state.y() - around.y(); };
  const int top = offset();
  around.scroll_to(0, around.yposition() + 30);
  window.size(old_width, window.h());
  shows_its_text("in the window's old size");
  expect(offset() == top - 30, "a new window size keeps the reader's place in the report");
  automation_control<Fl_Button>(app, "Reset").do_callback();
  shows_its_text("after Reset");
  expect(offset() == top - std::clamp(top + state.h() - around.h(), 0, 30),
         "a new state keeps the place too, as far as its text reaches");
  automation_control<Fl_Button>(app, "Step").do_callback();
  expect(std::string(state.value()).find("Events: 1/2") == 0, "Reset keeps the added event");
  auto &play = automation_control<Fl_Button>(app, "Play");
  play.do_callback();
  expect(visible_text(play) == "Pause", "Play owns its scheduled timeout");
  view.value(0);
  view.do_callback();
  expect(visible_text(play) == "Play", "leaving the simulator cancels playback immediately");
  const auto before_wait = std::string(state.value());
  Fl::wait(.05);
  expect(std::string(state.value()) == before_wait,
         "a hidden simulator cannot keep advancing on an orphaned timeout");
  view.value(1);
  view.do_callback();
  automation_control<Fl_Choice>(app, "Playback speed").value(2);
  play.do_callback();
  // A monotonic deadline, not an iteration count: Fl::wait returns early on
  // any message, and a loaded runner can delay the 25 ms tick.
  for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
       visible_text(play) == "Pause" && std::chrono::steady_clock::now() < end;)
    Fl::wait(.02);
  expect(visible_text(play) == "Play" && std::string(state.value()).find("Events: 2/2") == 0,
         "playback consumes the remaining event and becomes idle without polling");
  automation_control<Fl_Button>(app, "Reset").do_callback();
  play.do_callback();
  editor::EditorAppTestAccess::window(app)
      .hide(); // destruction removes the owned timeout before FLTK frees its widgets
}
void automation_autosave_keeps_the_typed_text() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(editor::EditorCommand::automation);
  auto &view = automation_control<Fl_Choice>(app, "Automation view");
  auto &preset = automation_control<Fl_Choice>(app, "Starter preset");
  auto &json = automation_control<Fl_Multiline_Input>(app, "Advanced automation JSON");
  preset.value(1);
  automation_control<Fl_Button>(app, "New automation").do_callback();
  // No preset holds a plain number, and stored numbers are written differently
  // from how people type them: 1.0 becomes 1.
  const auto seeded = app.session.edit_automation([](auto &graph) -> std::optional<std::string> {
    if (!graph || graph->automations.empty()) return "no automation to extend";
    auto &definition = graph->automations.front();
    layerc::core::AutomationVariable variable;
    variable.id = "level";
    variable.type = layerc::core::AutomationValueType::number;
    variable.default_value = layerc::core::AutomationValue(2.0);
    graph->variables.push_back(std::move(variable));
    layerc::core::AutomationAction assign;
    assign.kind = layerc::core::AutomationActionKind::set_variable;
    assign.target = "level";
    assign.value = layerc::core::expr::literal(layerc::core::AutomationValue(2.0));
    definition.rules.front().actions.push_back(std::move(assign));
    return std::nullopt;
  });
  expect(!seeded, "add an action that stores a number: " + seeded.value_or(""));
  app.refresh();
  expect(app.save(), "the automation is saved before typing");
  view.value(2);
  view.do_callback();

  const auto type_json = [&](const std::string &text, const int caret) {
    json.take_focus();
    json.value(text.c_str());
    json.insert_position(caret);
    json.do_callback();
    expect(!editor::EditorAppTestAccess::autosave_pending(app), "typed JSON starts no autosave");
  };
  const std::string stored = json.value();
  const auto graph = editor::automation_graph_json(app.session.document().automation());
  // Half-typed JSON: the window reports it and leaves focus, caret and text.
  const auto half = stored + "\"note";
  type_json(half, static_cast<int>(half.size()));
  expect(Fl::focus() == &json && json.insert_position() == static_cast<int>(half.size()) &&
             json.mark() == json.insert_position() && half == json.value(),
         "checking half-typed JSON leaves the caret");
  auto &validation = automation_control<Fl_Output>(app, "Automation validation");
  expect(std::string_view(validation.value()).find("not applied") != std::string_view::npos,
         "the window reports the invalid JSON");
  auto &other = automation_control<Fl_Button>(app, "Validate / Apply JSON");
  other.take_focus();
  (void)app.apply_fields();
  expect(Fl::focus() == &other, "an edit elsewhere does not move the focus to the JSON");
  other.do_callback();
  expect(Fl::focus() == &json && json.mark() != json.insert_position(),
         "Validate / Apply selects the error it was asked about");
  // Save names the first field it refuses; the cursor must not go elsewhere.
  auto *application = editor::EditorAppTestAccess::application(app);
  const std::string executable = application->value();
  application->value("");
  other.take_focus();
  expect(!app.save() && Fl::focus() == &other,
         "Save does not jump to the JSON when another field was refused");
  application->value(executable.c_str());
  expect(!app.save() && Fl::focus() == &json, "Save selects the JSON error it refused");

  // Valid JSON with extra spaces is saved, and stays as typed.
  const auto spaced = stored + "  ";
  type_json(spaced, 1);
  expect(app.save() && !app.session.has_unsaved_changes() && spaced == json.value() &&
             json.insert_position() == 1,
         "Save keeps accepted JSON and its caret as typed");
  expect(editor::automation_graph_json(app.session.document().automation()) == graph,
         "spaces alone do not change the automation");

  view.value(0);
  view.do_callback();
  const auto saved_graph = app.session.document().automation();
  expect(saved_graph && !saved_graph->automations.front().rules.empty(),
         "the automation has a rule");
  auto &nodes = automation_control<Fl_Hold_Browser>(app, "Rules and actions");
  auto &value = automation_control<Fl_Input>(app, "Typed JSON value (expressions kept)");
  auto &source = automation_control<Fl_Input>(app, "Source filter");
  int numeric = 0;
  for (int row = 1; row <= nodes.size() && numeric == 0; ++row) {
    nodes.value(row);
    nodes.do_callback();
    char *end{};
    const std::string text = value.value();
    (void)std::strtod(text.c_str(), &end);
    if (value.active_r() && !text.empty() && *end == '\0') numeric = row;
  }
  if (!expect(numeric != 0, "the automation has an action with a numeric value")) return;
  const auto type_value = [&](const char *text) {
    value.take_focus();
    value.value(text);
    value.insert_position(value.size());
    value.do_callback();
    expect(!editor::EditorAppTestAccess::autosave_pending(app), "a typed value starts no autosave");
  };
  for (const char *text : {"0.1", "1.0"}) {
    const auto generation = app.session.edit_generation();
    type_value(text);
    expect(generation == app.session.edit_generation() && std::string(value.value()) == text &&
               value.insert_position() == value.size(),
           std::string("the document waits for Save after typing ") + text);
    expect(app.save() && std::string(value.value()) == text,
           std::string("Save keeps the typed value ") + text);
  }
  source.take_focus();
  nodes.do_callback();
  expect(std::string(value.value()) == "1", "a field without focus shows the stored value");
  type_value("0.15");
  automation_control<Fl_Button>(app, "Apply properties").do_callback();
  expect(std::string(value.value()) == "0.15", "the applied value stays as typed");
  app.command(editor::EditorCommand::undo);
  expect(std::string(value.value()) != "0.15", "Undo still updates the focused field");
  editor::EditorAppTestAccess::window(app).hide();
}

void automation_trace_disconnect() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(editor::EditorCommand::automation);
  auto &view = automation_control<Fl_Choice>(app, "Automation view");
  view.value(3);
  view.do_callback();
  auto &record = automation_control<Fl_Check_Button>(
      app, "Record authenticated LayerD trace (saved profile only)");
  auto &status = automation_control<Fl_Multiline_Output>(app, "Live trace status");
  const auto before = editor::automation_graph_json(app.session.document().automation());
  const auto disk = layerc::test::read_file(fixture.path);
  record.value(1);
  record.do_callback();
  for (const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(1600);
       record.value() && std::chrono::steady_clock::now() < end;)
    Fl::wait(.02);
  expect(!record.value() && std::string(status.value()).find("Unavailable:") == 0 &&
             std::string(editor::EditorAppTestAccess::status(app)->value())
                     .find("Automation trace unavailable") == 0,
         "missing authenticated daemon is visible and stops the trace worker");
  expect(editor::automation_graph_json(app.session.document().automation()) == before &&
             layerc::test::read_file(fixture.path) == disk && !app.session.has_unsaved_changes(),
         "trace failure changes neither the document nor its durable profile");
  // No event runs between these callbacks, so the missing daemon cannot answer yet.
  const auto &window = *editor::EditorAppTestAccess::automation_window(app);
  record.value(1);
  record.do_callback();
  for (int index = 0; index < 4; ++index) {
    view.value(index);
    view.do_callback();
    expect(record.value() && std::string(status.value()).find("Connecting") == 0 &&
               std::string_view(window.label()).ends_with("live trace on"),
           "a recording goes on in every view, and the caption says so");
  }
  editor::EditorAppTestAccess::automation(app)->close();
  expect(!record.value() && std::string(status.value()).find("Stopped.") == 0 &&
             std::string(window.label()) == "Automation \u2014 LayerE",
         "closing joins the owned trace worker, cancels the UI timer and restores the caption");
  Fl::wait(.05);
  expect(std::string(status.value()).find("Stopped.") == 0,
         "no orphaned callback changes hidden status");
  editor::EditorAppTestAccess::window(app).hide();
}
