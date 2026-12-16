#include "linux_editor_widget_fixture.hpp"
#include "automation_graph.hpp"

#include <chrono>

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
  auto &validation = automation_control<Fl_Output>(app, "Automation validation");
  expect(std::string_view(validation.value()).find("Priority must be a whole number.") !=
             std::string_view::npos,
         "a refused property keeps the reason visible in the Automation window");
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
