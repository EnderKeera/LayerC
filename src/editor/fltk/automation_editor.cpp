#include "automation_editor.hpp"
#include "accessible_widgets.hpp"
#include "automation_controls.hpp"
#include "automation_pending.hpp"
#include "automation_trace_client.hpp"
#include <exception>
#include "editor_app.hpp"
#include "editor_file_chooser.hpp"
#include "automation_graph.hpp"
#include "automation_simulator.hpp"

#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "appearance_window.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Multiline_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include "editor_scroll.hpp"
#include <FL/fl_draw.H>
#include <FL/Fl_Output.H>
#include "prompt_dialog.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace core = layerc::core;
namespace {
// The shared JSON writer emits CRLF for Windows edit controls; FLTK would
// render each CR as a visible ^M, and the parser accepts plain LF.
std::string display_lines(std::string text) {
  std::erase(text, '\r');
  return text;
}
void append_choice(Fl_Choice &choice, const std::string_view label) {
  const auto index = choice.add(("__item_" + std::to_string(choice.size())).c_str());
  choice.replace(index, std::string(label).c_str());
}
constexpr const char *window_caption = "Automation — LayerE";
// Every view shows the caption, so a recording is never out of sight.
constexpr const char *recording_caption = "Automation — LayerE — live trace on";

void enable(Fl_Widget &widget, const bool on) {
  if (on)
    widget.activate();
  else
    widget.deactivate();
}
// Disables the button for the reason, shown under it and spoken with it.
// Returns whether the line changed, so the caller lays the window out again.
bool explain(Fl_Button &button, Fl_Box &line, const std::string &reason) {
  enable(button, reason.empty());
  accessibility::describe_with_tooltip(button, reason);
  if (reason == (line.label() ? line.label() : "")) return false;
  line.copy_label(reason.c_str());
  if (reason.empty())
    line.hide();
  else
    line.show();
  return true;
}
} // namespace

std::pair<StatusKind, std::string> automation_retry_report(const DaemonCommandResult &result) {
  if (result.state == DaemonCommandState::acknowledged)
    return {StatusKind::success, "Automation retry requested."};
  return {StatusKind::failure, "Automation retry failed: " + result.text};
}

struct LinuxAutomationEditor::Impl : AutomationControls {
  enum class Pending { none, basic, json };
  // What the simulator compiles, or why the pending text gives it nothing.
  struct SimulatorSource {
    std::string graph, refusal;
    bool operator==(const SimulatorSource &) const = default;
  };
  EditorApp &app;
  JsonErrorLocation last_json_error;
  AutomationSelection selection;
  std::vector<AutomationNodeRow> rows;
  AutomationSimulator simulator;
  LiveTraceLog trace;
  std::unique_ptr<AutomationTraceClient> trace_client;
  bool trace_gap{};
  std::string profile_id;
  std::optional<SimulatorSource> simulated_source; // of the last simulator reset
  std::optional<core::GameProfile> simulated_profile;
  std::string simulator_fault; // why nothing is compiled, if so
  // At most one view holds unapplied text; the other is read-only meanwhile.
  Pending pending{Pending::none};
  AutomationPendingBase pending_base;
  // The focused field as typed when its edit was accepted, and the text the
  // document gives for it. While that text stays the same, a refresh leaves the
  // field alone: refilling it would move the cursor and change what the next
  // key does ("1.0" is stored as 1).
  struct AcceptedText {
    Fl_Input *field{};
    std::string typed;
    std::optional<std::string> stored;
  } accepted;
  bool asking{}; // about the pending text, which must stay as it is meanwhile
  bool playing{};
  SteadyTimeout playback_timer;
  SteadyTimeout trace_timer{[this] { trace_tick(this); }};

  Impl(EditorApp &owner, Fl_Group &group)
      : app(owner), playback_timer([this] { tick(); }, app.timer_now_, app.timer_scheduler_) {
    page = &group;
    page->begin();
    // Access keys are unique among the controls each view shows.
    view = choice(0, 0, 170, "Automation view");
    key_label(*view, "Automation &view");
    for (const auto label : automation_view_labels) append_choice(*view, label);
    append_choice(*view, "Live trace");
    view->value(0);
    preset = choice(0, 0, 260, "Starter preset");
    key_label(*preset, "Starter &preset");
    for (const auto label : automation_preset_labels) append_choice(*preset, label);
    preset->value(0);
    create = button(0, 0, 120, "Ne&w automation");
    remove = button(0, 0, 150, "Re&move automation");
    create_reason = make_disabled_reason(0, 0, 0, 0);

    basic = new EditorScroll(0, 0, 0, 0);
    basic->begin();
    automations = browser(0, 0, 215, 200, "Automations");
    key_label(*automations, "&Automations");
    if (daemon_retry_supported()) {
      retry = button(0, 0, 110, "Retry");
      accessibility::describe_with_tooltip(
          *retry, "Ask LayerD to retry this automation after a runtime fault.");
    }
    name = input(0, 0, 325, "Automation name");
    key_label(*name, "Automation &name");
    enabled = check(0, 0, 170, "Automation ena&bled");
    palette = choice(0, 0, 325, "Node palette");
    key_label(*palette, "Node pa&lette");
    for (const auto &entry : automation_palette) append_choice(*palette, entry.label);
    palette->value(0);
    add = button(0, 0, 75, "A&dd node");
    erase = button(0, 0, 85, "Dele&te node");
    add_reason = make_disabled_reason(0, 0, 0, 0);
    nodes = browser(0, 0, 510, 110, "Rules and actions");
    key_label(*nodes, "&Rules and actions");
    properties = new Fl_Group(0, 0, 0, 0);
    properties->begin();
    rule_id = input(0, 0, 245, "Rule id");
    key_label(*rule_id, "Rule &id");
    event = choice(0, 0, 245, "Event");
    key_label(*event, "&Event");
    for (const auto kind : core::automation_event_kinds) append_choice(*event, event_label(kind));
    source = input(0, 0, 245, "Source filter");
    key_label(*source, "&Source filter");
    priority = input(0, 0, 245, "Priority");
    key_label(*priority, "Pri&ority");
    action_fields = new Fl_Group(0, 0, 0, 0);
    action_fields->begin();
    action = choice(0, 0, 245, "Action kind");
    key_label(*action, "Action &kind");
    for (const auto &spec : core::automation_action_specs)
      append_choice(*action, spec.display_name);
    target = input(0, 0, 245, "Action target");
    key_label(*target, "A&ction target");
    value = input(0, 0, 325, "Typed JSON value (expressions kept)");
    // Short, so that it does not set the label column; the spoken name says more.
    key_label(*value, "JSON val&ue");
    repeating = check(0, 0, 170, "Repeatin&g timer");
    action_fields->end();
    properties->end();
    apply = button(0, 0, 245, "Appl&y properties");
    basic->end();

    advanced = new Fl_Group(0, 0, 0, 0);
    advanced->begin();
    json = new EditorField<Fl_Multiline_Input>(0, 0, 745, 185, "Advanced automation JSON");
    json->align(FL_ALIGN_TOP_LEFT);
    key_label(*json, "Advanced automation &JSON");
    json->textfont(FL_COURIER);
    json->textsize(FL_NORMAL_SIZE);
    json->when(FL_WHEN_CHANGED);
    bind(*json);
    json_apply = button(0, 0, 220, "Validate / Appl&y JSON");
    json_validate = button(0, 0, 150, "Vali&date JSON");
    json_reason = make_disabled_reason(0, 0, 0, 0);
    advanced->end();

    simulation = new Fl_Group(0, 0, 0, 0);
    simulation->begin();
    sim_event = choice(0, 0, 225, "Synthetic event");
    key_label(*sim_event, "Synthetic &event");
    for (const auto kind : core::automation_event_kinds)
      append_choice(*sim_event, event_label(kind));
    sim_event->value(0);
    sim_source = input(0, 0, 190, "Event source", false);
    key_label(*sim_source, "Event &source");
    sim_fields = input(0, 0, 290, "Fields: name=JSON; ...", false);
    key_label(*sim_fields, "&Fields: name=JSON; ...");
    event_add = button(0, 0, 135, "A&dd event");
    reset = button(0, 0, 100, "&Reset");
    step = button(0, 0, 100, "S&tep");
    play = button(0, 0, 100, play_label);
    speed = choice(0, 0, 110, "Playback speed");
    key_label(*speed, "Playbac&k speed");
    for (const auto label : simulator_speed_labels) append_choice(*speed, label);
    speed->value(1);
    breakpoint = input(0, 0, 225, "Breakpoint rule id", false);
    key_label(*breakpoint, "Breakpoint r&ule id");
    assertions = input(0, 0, 500, "Assertions: variable=JSON; ...", false);
    key_label(*assertions, "Assert&ions: variable=JSON; ...");
    state_scroll = new EditorScroll(0, 0, 0, 0);
    state_scroll->type(Fl_Scroll::VERTICAL);
    state_scroll->begin();
    state = new EditorField<Fl_Multiline_Output>(0, 0, 725, 65, "Simulator state");
    state->wrap(1);
    state->align(FL_ALIGN_TOP_LEFT);
    state->textfont(FL_COURIER);
    state->textsize(FL_NORMAL_SIZE);
    state_scroll->end();
    simulation->end();
    live_view = new Fl_Group(0, 0, 0, 0);
    live_view->begin();
    trace_enabled = check(0, 0, 650, "Record authenticated LayerD tra&ce (saved profile only)");
    trace_replay = button(0, 0, 350, "&Replay collected trace in simulator");
    trace_state = new EditorField<Fl_Multiline_Output>(0, 0, 745, 100, "Live trace status");
    trace_state->wrap(1);
    trace_state->align(FL_ALIGN_TOP_LEFT);
    trace_state->value("Stopped. No LayerD subscription.");
    live_view->end();
    page->end();
    // Trace files work in every view and never access a running daemon.
    page->begin();
    load_trace = button(0, 0, 160, "Load trace...");
    save_trace = button(0, 0, 160, "Save trace...");
    validation = new ValidationOutput(0, 0, 385, kit::metric(kit::Metric::control_height),
                                      "Automation validation");
    validation->align(FL_ALIGN_TOP_LEFT);
    validation->jump = [this] { return select_json_error(); };
    page->end();
    for (const auto &[field, hint] : std::initializer_list<std::pair<Fl_Input *, const char *>>{
             {rule_id, "Unique name, e.g. dash-start"},
             {source, "Any source, or a device or cooldown id"},
             {target, "Cooldown or bar id the action changes"},
             {value, "Number, text, true or false"},
             {priority, "Whole number, e.g. 0"},
             {sim_source, "Any source"},
             {sim_fields, "name=JSON; name:type=JSON; ..."},
             {breakpoint, "Rule id to pause at"},
             {assertions, "id=JSON; ..."}}) {
      static_cast<HintedInput *>(field)->hint(hint); // input() made each of them
      accessibility::describe_with_tooltip(*field, hint);
    }
    static_cast<HintedInput *>(name)->on_leave = [this] { commit_automation_fields(); };
    show_view();
  }
  ~Impl() {
    static_cast<HintedInput *>(name)->on_leave = {}; // the window outlives this
    suspend();
  }
  void bind(Fl_Widget &widget) {
    widget.callback([](Fl_Widget *w, void *data) { static_cast<Impl *>(data)->handle(w); }, this);
  }
  // The field keeps its plain label as its spoken name; the RowLabel shows the
  // same words with the access key.
  void key_label(Fl_Widget &field, const char *text) {
    auto *label = new kit::RowLabel(text, field);
    field.parent()->insert(*label, &field);
    field.labeltype(FL_NO_LABEL);
    keyed_labels.push_back({label, &field});
  }
  Fl_Button *button(int x, int y, int width, const char *label) {
    auto *widget = new Fl_Button(x, y, width, kit::metric(kit::Metric::control_height), label);
    bind(*widget);
    return widget;
  }
  Fl_Input *input(int x, int y, int width, const char *label, bool edit = true) {
    auto *widget = new HintedInput(x, y, width, kit::metric(kit::Metric::control_height), label);
    widget->align(FL_ALIGN_TOP_LEFT);
    if (edit) {
      widget->when(FL_WHEN_CHANGED);
      bind(*widget);
    }
    return widget;
  }
  Fl_Choice *choice(int x, int y, int width, const char *label) {
    auto *widget = new EditorChoice(x, y, width, kit::metric(kit::Metric::combo_height), label);
    widget->align(FL_ALIGN_TOP_LEFT);
    bind(*widget);
    return widget;
  }
  Fl_Check_Button *check(int x, int y, int width, const char *label) {
    auto *widget = new kit::CheckBox(x, y, width, kit::metric(kit::Metric::control_height), label);
    bind(*widget);
    return widget;
  }
  AutomationList *browser(int x, int y, int width, int height, const char *label) {
    auto *widget = new AutomationList(x, y, width, height, label);
    widget->align(FL_ALIGN_TOP_LEFT);
    bind(*widget);
    return widget;
  }
  void show_view() {
    Fl_Widget *const views[] = {basic, simulation, advanced, live_view};
    for (int index = 0; index < 4; ++index) {
      // Hiding a visible view throws keyboard focus out of it (Fl_Widget::hide
      // calls fl_throw_focus), so only change views that need it: a refresh
      // after selecting a row must keep focus inside the page.
      if (index == current_view) {
        if (!views[index]->visible()) views[index]->show();
      } else if (views[index]->visible()) {
        views[index]->hide();
      }
    }
    // Priority owns Alt+O in Basic, and no other letter of this label is free.
    load_trace->copy_label(current_view == 0 ? "Load trace..." : "L&oad trace...");
    if (relayout) relayout();
    page->redraw();
  }
  std::function<void()> relayout;
  void stop() {
    playing = false;
    playback_timer.cancel();
    play->copy_label(play_label);
  }
  static constexpr const char *play_label = "Pla&y";
  // Not the u: Breakpoint rule id shows at the same time.
  static constexpr const char *pause_label = "P&ause";
  void stop_live(const std::string &status = "Stopped. No LayerD subscription.") {
    Fl::remove_timeout(trace_tick, this);
    trace_timer.cancel();
    trace_enabled->value(0);
    trace_client.reset(); // owned, joined worker; unsubscribes or lease expires
    show_recording();
    trace_state->value(status.c_str());
    trace_state->redraw();
  }
  void show_recording() {
    if (auto *window = page->window())
      window->copy_label(trace_client ? recording_caption : window_caption);
  }
  // A recording's log holds LayerD's events only, never simulator roots.
  void record_root(const core::AutomationEvent &root) {
    if (!trace_client) trace.record(root);
  }
  void suspend() {
    stop();
    stop_live();
  }
  static void trace_tick(void *data) {
    auto &self = *static_cast<Impl *>(data);
    if (!self.page->visible_r()) {
      self.stop_live();
      return;
    }
    if (!self.trace_client) return;
    if (auto update = self.trace_client->take_update()) {
      if (!update->reply) {
        self.stop_live("Unavailable: " + update->error);
        self.message(StatusKind::failure, "Automation trace unavailable: " + update->error);
        return;
      }
      const auto &reply = *update->reply;
      if (!reply.packet.empty() &&
          std::holds_alternative<core::AutomationError>(core::parse_layerc_trace(reply.packet))) {
        self.stop_live("Unavailable: LayerD returned an invalid trace packet.");
        self.message(StatusKind::failure, "Automation trace packet was refused.");
        return;
      }
      if (reply.reset) {
        self.trace.clear();
        self.trace_gap = false;
      }
      self.trace_gap = self.trace_gap || reply.gap;
      if (!reply.packet.empty()) (void)self.trace.append_packet(reply.packet);
      const auto status =
          "Recording saved LayerD profile. Roots: " + std::to_string(self.trace.events().size()) +
          (self.trace_gap ? "\nOlder trace events were lost from the bounded LayerD buffer." : "") +
          "\nTrace files may contain user-authored strings or maps.";
      self.trace_state->value(status.c_str());
      self.trace_state->redraw();
    }
    self.trace_client->request_poll();
    self.trace_timer.start(std::chrono::milliseconds{200});
  }
  void set_pending(const Pending next) {
    stop();
    if (pending == Pending::none) pending_base = {app.session.document().automation(), selection};
    pending = next;
    app.module_fields_changed(true);
    show_pending_validation();
    if (update_availability() && relayout) relayout();
  }
  void drop_pending() {
    pending = Pending::none;
    pending_base = {};
    accepted = {};
  }
  // Brings the pending text into a copy of the accepted graph and checks it.
  // Changes neither the document nor a control.
  [[nodiscard]] std::optional<std::string>
  compose_pending(const core::GameProfile &profile, std::optional<core::AutomationProfile> &graph,
                  JsonErrorLocation &json_error) const {
    if (pending == Pending::none) return std::nullopt;
    if (pending == Pending::json)
      return replace_with_pending_json(graph, pending_base, profile, json->value(), json_error);
    if (auto refusal = merge_pending_fields(graph, pending_base, typed_fields())) return refusal;
    if (auto error = validate_automation_graph(*graph, profile); !error.empty()) return error;
    return std::nullopt;
  }
  [[nodiscard]] AutomationPendingFields typed_fields() const {
    return {
        .name = name->value(),
        .enabled = enabled->value() != 0,
        .node = {.rule_id = rule_id->value(),
                 .event_index = event->value(),
                 .source_filter = source->value(),
                 .priority = priority->value(),
                 .action_kind_index = action->value(),
                 .target = target->value(),
                 .value = value->value(),
                 .repeating = repeating->value() != 0,
                 .advanced_value = std::string_view(value->value()) == advanced_expression_text}};
  }
  // The name and Automation enabled need no Apply: the check box counts at once,
  // the name when its field loses the focus. The rows stay in place, because the
  // click that took the focus may be on one of them.
  void commit_automation_fields() {
    if (pending != Pending::basic || asking || !app.session.has_document()) return;
    const auto typed = typed_fields();
    const bool node_pending = node_fields_pending(pending_base, typed);
    if (automation_fields_pending(pending_base, typed)) {
      if (const auto error = app.session.edit_automation(
              [&](auto &graph) { return merge_automation_fields(graph, pending_base, typed); })) {
        message(StatusKind::failure, "Not changed: " + *error);
        return;
      }
      accept_automation_fields(pending_base, typed);
    } else if (node_pending) {
      return;
    }
    const auto &document = app.session.document();
    const auto &graph = document.automation();
    const auto now = locate_pending(pending_base, graph);
    if (now.automation >= 0)
      automations->text(
          now.automation + 1,
          automation_label(graph->automations[static_cast<std::size_t>(now.automation)]).c_str());
    if (!node_pending) {
      drop_pending();
      // An Undo meanwhile may have changed what these fields show.
      if (node_fields_pending({graph, now}, typed)) fill_node(automation_node_fields(*graph, now));
    }
    fill(*json, display_lines(current_graph_json()));
    app.module_fields_changed(node_pending);
    if (node_pending) {
      show_pending_validation();
    } else {
      validation->value(automation_validation_summary(graph, document.profile()).c_str());
      sync_simulator();
    }
    if (update_availability() && relayout) relayout();
  }
  // The validation box describes the pending buffer while one exists; refresh()
  // restores the committed summary when the buffer is applied or discarded.
  void show_pending_validation() {
    last_json_error = {};
    const auto &document = app.session.document();
    auto graph = document.automation();
    JsonErrorLocation where;
    const auto refusal = compose_pending(document.profile(), graph, where);
    if (!where.message.empty()) {
      show_json_error(std::move(where));
      return;
    }
    const std::string text =
        refusal ? "Pending changes are not applied: " + *refusal
        : pending == Pending::json
            ? "Pending JSON: " + automation_validation_summary(graph, document.profile())
            : "Pending changes are not applied yet.";
    validation->value(text.c_str());
  }
  // One pending buffer at a time: typing in both views would leave two texts
  // that each replace the other, so the view without it is read-only.
  // Returns whether a reason line changed and the window needs a new layout.
  bool update_availability() {
    const auto &document = app.session.document();
    const std::string blocked =
        document.automation_state() == platform::ModuleSidecarState::invalid
            ? "The unreadable automation module is preserved; editing is blocked."
            : "";
    const std::string basic_lock =
        pending == Pending::json
            ? "The JSON has unapplied changes; apply them, or close and discard them, to edit here."
            : blocked;
    const std::string json_lock = pending == Pending::basic
                                      ? "The Basic view has unapplied changes; apply them, or "
                                        "close and discard them, to edit here."
                                      : blocked;
    const bool edit = basic_lock.empty();
    // Pending fields stay readable when their automation or rule has gone.
    const auto edited = pending == Pending::basic ? pending_base.selection : selection;
    for (Fl_Widget *widget : std::initializer_list<Fl_Widget *>{automations, nodes, palette})
      enable(*widget, edit);
    enable(*apply, edit && edited.automation >= 0);
    enable(*name, edit && edited.automation >= 0);
    enable(*enabled, edit && edited.automation >= 0);
    enable(*properties, edit && edited.rule >= 0);
    enable(*action_fields, edited.action >= 0);
    enable(*remove, edit && selection.automation >= 0);
    enable(*erase, edit && selection.rule >= 0);
    if (retry) enable(*retry, selection.automation >= 0 && !document.path().empty());
    enable(*json, json_lock.empty());
    enable(*json_validate, json_lock.empty());
    for (auto *locked : {remove, erase}) accessibility::describe_with_tooltip(*locked, basic_lock);
    accessibility::describe_with_tooltip(
        *apply, edit && edited.automation < 0 ? "Create an automation first." : basic_lock);
    accessibility::describe_with_tooltip(*json_validate, json_lock);
    for (const auto &[label, field] : keyed_labels) enable(*label, field->active() != 0);

    auto create_refusal = blocked;
    if (create_refusal.empty())
      create_refusal =
          preset_unavailable(document.profile(),
                             static_cast<AutomationPreset>(std::max(0, preset->value())))
              .value_or("");
    auto add_refusal = basic_lock;
    if (add_refusal.empty() && selection.automation < 0)
      add_refusal = "Create an automation before adding to it.";
    if (const auto *entry = automation_palette_entry(palette->value());
        entry && add_refusal.empty())
      add_refusal =
          palette_unavailable(document.profile(), document.automation(), selection, *entry)
              .value_or("");
    bool changed = explain(*create, *create_reason, create_refusal);
    changed = explain(*add, *add_reason, add_refusal) || changed;
    return explain(*json_apply, *json_reason, json_lock) || changed;
  }
  void show_json_error(JsonErrorLocation location) {
    last_json_error = std::move(location);
    validation->value(((pending != Pending::none ? "Pending JSON is invalid and not applied: "
                                                 : "Invalid automation JSON: ") +
                       last_json_error.message)
                          .c_str());
  }
  bool select_json_error() {
    if (!last_json_error.begin || !last_json_error.end) return false;
    // Save can refuse the JSON while another view shows.
    if (current_view != 2) {
      view->value(2);
      switch_view();
    }
    const auto bound = static_cast<std::size_t>(json->size());
    json->take_focus();
    json->insert_position(static_cast<int>(std::min(*last_json_error.end, bound)),
                          static_cast<int>(std::min(*last_json_error.begin, bound)));
    return true;
  }
  // For something the user asked for. Autosave and typing elsewhere only report
  // the error; taking the focus then would redirect the next key.
  [[nodiscard]] bool apply_requested() { return app.apply_fields(false, true); }
  void discard() {
    drop_pending();
    refresh();
    app.module_fields_changed(false);
  }
  // Asked before anything here that would lose the pending text: closing,
  // another row, or a command that changes the graph. False keeps editing.
  [[nodiscard]] bool settle_pending() {
    if (pending == Pending::none) return true;
    PromptRequest request;
    request.owner = page->window();
    request.title = "Unapplied changes";
    request.text = "These automation changes are not applied yet.";
    request.buttons = {"Apply changes", "Discard", "Cancel"};
    asking = true;
    const auto decision = run_prompt(request).button;
    asking = false;
    if (decision == 0) {
      if (!apply_requested()) return false;
      app.module_fields_changed(false); // the text may equal the stored one
      return true;
    }
    if (decision != 1) return false;
    discard();
    return true;
  }
  void accept_pending() {
    drop_pending();
    for (auto *field :
         {name, rule_id, source, priority, target, value, static_cast<Fl_Input *>(json)})
      if (Fl::focus() == field) accepted = {field, field->value(), std::nullopt};
  }
  void fill(Fl_Input &field, const std::string &text) {
    if (accepted.field == &field && Fl::focus() == &field && accepted.typed == field.value() &&
        accepted.stored.value_or(text) == text) {
      accepted.stored = text;
      return;
    }
    field.value(text.c_str());
    // FLTK puts the caret at the end, which scrolls a long text there.
    if (&field == json) field.insert_position(0);
  }
  void fill_node(const AutomationNodeFields &fields) {
    fill(*rule_id, fields.rule_id);
    event->value(fields.event_index);
    fill(*source, fields.source_filter);
    fill(*priority, fields.priority);
    action->value(fields.action_kind_index);
    fill(*target, fields.target);
    fill(*value, fields.value);
    repeating->value(fields.repeating);
  }
  void validate_json() {
    const std::string_view text(json->value());
    const auto parsed = core::parse_automation_profile_json(text, app.session.document().profile());
    if (const auto *failure = std::get_if<core::AutomationError>(&parsed)) {
      show_json_error(locate_json_error(text, *failure));
      (void)select_json_error();
    } else {
      last_json_error = {};
      validation->value("Valid - ready to apply");
    }
  }
  void message(const StatusKind kind, const std::string &text,
               const StatusVoice voice = StatusVoice::announced) {
    app.report(kind, text, voice);
  }
  void describe() {
    app.redraw_preview();
    const auto text =
        simulator_fault.empty() ? simulator.describe(assertions->value()) : simulator_fault;
    state->value(text.c_str());
    place_state();
  }
  // An absent module edits and simulates as an empty graph for this profile,
  // so the template carries the base profile ID the parser requires.
  [[nodiscard]] std::string current_graph_json() const {
    const auto &document = app.session.document();
    const auto &graph = document.automation();
    if (graph) return automation_graph_json(graph);
    // Assigned after construction: the aggregate has members without default
    // member initializers, so a brace form warns under -Wmissing-field-initializers.
    core::AutomationProfile empty;
    empty.profile_id = document.profile().id;
    return automation_graph_json(std::optional<core::AutomationProfile>(std::move(empty)));
  }
  // The simulator runs the pending text, so a graph can be tried before Apply.
  [[nodiscard]] SimulatorSource simulator_source() const {
    if (pending == Pending::none) return {current_graph_json(), {}};
    const auto &document = app.session.document();
    if (pending == Pending::json) {
      const std::string_view text(json->value());
      auto parsed = core::parse_automation_profile_json(text, document.profile());
      if (std::holds_alternative<core::AutomationError>(parsed)) return {std::string(text), {}};
      // As the document would write it: applying the same graph keeps the progress.
      return {automation_graph_json(std::optional<core::AutomationProfile>(
                  std::get<core::AutomationProfile>(std::move(parsed)))),
              {}};
    }
    auto graph = document.automation();
    JsonErrorLocation unused;
    if (auto refusal = compose_pending(document.profile(), graph, unused))
      return {{}, std::move(*refusal)};
    return {automation_graph_json(graph), {}};
  }
  void rewind(const StatusVoice voice = StatusVoice::announced) {
    stop();
    simulated_source = simulator_source();
    simulated_profile = app.session.document().profile();
    // Without a graph the reset fails, which clears the last run and keeps the events.
    const auto result = simulator.reset(simulated_source->graph, *simulated_profile);
    simulator_fault =
        !simulated_source->refusal.empty() ? simulated_source->refusal : result.error.value_or("");
    if (!simulator_fault.empty()) {
      if (pending != Pending::none)
        simulator_fault = "The pending changes are invalid, so nothing runs. " + simulator_fault;
      message(StatusKind::failure, "Simulator unavailable: " + simulator_fault, voice);
    } else if (result.seeded) {
      record_root(*result.seeded);
    }
    describe();
  }
  // Unchanged data keeps the progress; another graph or base profile rewinds.
  void sync_simulator() {
    if (simulated_source != simulator_source() || !simulated_profile ||
        *simulated_profile != app.session.document().profile())
      rewind(StatusVoice::changed); // follows typing in the main window too
  }
  // Pending text stays in its own view's controls, and a recording goes on.
  void switch_view() {
    stop();
    current_view = view->value();
    if (current_view == 1) sync_simulator();
    app.redraw_preview();
    show_view();
  }
  void clear_simulator() {
    trace.clear();
    simulator.clear();
    simulator_fault.clear();
    simulated_source.reset();
    simulated_profile.reset();
  }
  // Another base profile can make pending text valid or invalid.
  void profile_changed() {
    if (pending == Pending::none) return;
    show_pending_validation();
    if (update_availability() && relayout) relayout();
    if (current_view == 1) sync_simulator();
  }
  // Empty copy plus its accessible description apply only while the list
  // is empty; any other state clears both so nothing stale survives.
  void apply_empty_state(AutomationList &list, const EditorEmptyState *copy) {
    list.set_empty_state(copy != nullptr && list.size() == 0 ? copy : nullptr);
  }
  void refresh() {
    stop();
    last_json_error = {};
    if (!app.session.has_document()) {
      stop_live();
      profile_id.clear();
      drop_pending();
      clear_simulator();
      json->value("");
      state->value("");
      validation->value("");
      automations->clear();
      nodes->clear();
      rows.clear();
      apply_empty_state(*automations, nullptr);
      apply_empty_state(*nodes, nullptr);
      page->deactivate();
      return;
    }
    page->activate();
    const auto &document = app.session.document();
    if (profile_id != document.profile().id) {
      stop_live();
      profile_id = document.profile().id;
      selection = {};
      clear_simulator();
    }
    const auto &graph = document.automation();
    // Pending fields belong to one rule, wherever a newer change moved it.
    selection = pending == Pending::basic ? locate_pending(pending_base, graph)
                                          : clamp_selection(graph, selection);
    if (pending != Pending::basic && selection.automation < 0 && graph &&
        !graph->automations.empty())
      selection = {0, -1, -1};
    automations->clear();
    nodes->clear();
    rows.clear();
    std::string name_text;
    bool enabled_value = false;
    if (graph) {
      for (const auto &item : graph->automations)
        automations->add_row(automation_label(item), profile_id + '\0' + item.id);
      if (selection.automation >= 0) {
        const auto &item = graph->automations[static_cast<std::size_t>(selection.automation)];
        name_text = item.name;
        enabled_value = item.enabled;
        if (!item.rules.empty()) rows = automation_node_rows(item);
        // Actions have no stable ID. Retire their positional keys on an
        // accepted edit, not when this projection is merely repainted.
        const auto prefix = profile_id + '\0' + item.id + '\0';
        for (const auto &row : rows) {
          auto key = prefix;
          if (row.rule >= 0) key += item.rules[static_cast<std::size_t>(row.rule)].id;
          if (row.action >= 0)
            key += '\0' + std::to_string(app.session.edit_generation()) + ':' +
                   std::to_string(row.action);
          nodes->add_row(row.label, std::move(key));
        }
      }
    }
    automations->value(selection.automation + 1);
    nodes->value(0);
    for (std::size_t i = 0; i < rows.size(); ++i)
      if (rows[i].rule == selection.rule && rows[i].action == selection.action)
        nodes->value(static_cast<int>(i + 1));
    const bool blocked = document.automation_state() == platform::ModuleSidecarState::invalid;
    if (pending != Pending::basic) {
      fill(*name, name_text);
      enabled->value(enabled_value);
      fill_node(graph ? automation_node_fields(*graph, selection) : AutomationNodeFields{});
    } else {
      // These two need no Apply, so they must show what counts now.
      auto typed = typed_fields();
      follow_automation_fields(pending_base, typed, graph);
      if (typed.name != name->value()) fill(*name, typed.name);
      enabled->value(typed.enabled);
    }
    if (pending != Pending::json) fill(*json, display_lines(current_graph_json()));
    if (pending != Pending::none)
      show_pending_validation();
    else if (blocked)
      validation->value("Unreadable automation module preserved; editing blocked.");
    else
      validation->value(automation_validation_summary(graph, document.profile()).c_str());
    (void)update_availability(); // show_view() below lays the window out
    static constexpr EditorEmptyState unavailable{
        "Automation unavailable", "Editing is blocked; the unreadable module is preserved."};
    static constexpr EditorEmptyState no_automations{"No automations",
                                                     "Choose a preset and press New automation."};
    static constexpr EditorEmptyState no_selection{"No rules or actions",
                                                   "Create an automation first."};
    static constexpr EditorEmptyState no_rules{"No rules or actions",
                                               "Choose a node and press Add node."};
    apply_empty_state(*automations, blocked ? &unavailable : &no_automations);
    apply_empty_state(*nodes, blocked                    ? &unavailable
                              : selection.automation < 0 ? &no_selection
                                                         : &no_rules);
    // Unfinished text is no simulator failure until the simulator is shown.
    if (pending == Pending::none || current_view == 1) sync_simulator();
    show_view();
  }
  std::optional<std::string> read_pending(const core::GameProfile &profile,
                                          std::optional<core::AutomationProfile> &graph) {
    last_json_error = {};
    JsonErrorLocation where;
    auto refusal = compose_pending(profile, graph, where);
    if (!where.message.empty()) show_json_error(std::move(where));
    return refusal;
  }
  bool edit_graph(
      const std::function<AutomationEditResult(std::optional<core::AutomationProfile> &)> &edit,
      const bool repair = false) {
    if (!settle_pending() || !app.apply_fields()) return false;
    auto next = selection;
    const auto error = app.session.edit_automation(
        [&](auto &graph) -> std::optional<std::string> {
          const auto result = edit(graph);
          if (const auto *failure = std::get_if<std::string>(&result)) return *failure;
          next = std::get<AutomationSelection>(result);
          return std::nullopt;
        },
        false, repair);
    if (error) {
      message(StatusKind::failure, "Not changed: " + *error);
      return false;
    }
    selection = next;
    refresh();
    message(StatusKind::information, "Automation changed. " + app.edit_status(),
            StatusVoice::silent);
    return true;
  }
  void tick() {
    if (!playing || !app.shown() || !page->visible_r()) {
      stop();
      return;
    }
    const bool more = simulator.step(breakpoint->value());
    describe();
    if (!more) {
      stop();
      return;
    }
    playback_timer.start(simulator_interval(speed->value()));
  }
  void trace_file(bool save) {
    stop();
    if (save && trace.empty()) {
      message(StatusKind::failure, "No trace to save.");
      return;
    }
    if (save &&
        !confirm_prompt(nullptr, "Save simulator trace",
                        "Trace files may contain user-authored strings or maps. Save?", "Save"))
      return;
    const auto destination =
        choose_editor_file({app,
                            save ? EditorFileRequest::Mode::save : EditorFileRequest::Mode::open,
                            save ? "Save automation trace" : "Load automation trace",
                            save ? "Save" : "Load",
                            "LayerC trace",
                            {"layerctrace"},
                            EditorFileRequest::DirectoryMemory::traces});
    if (!destination) return;
    if (save) {
      const bool saved = write_trace_file(*destination, trace.export_text());
      message(saved ? StatusKind::success : StatusKind::failure,
              saved ? "Trace saved." : "Trace write failed.");
      return;
    }
    auto loaded = read_trace_file(*destination);
    if (const auto *error = std::get_if<TraceLoadError>(&loaded)) {
      message(StatusKind::failure, error->message);
      return;
    }
    auto &record = std::get<LoadedTrace>(loaded);
    simulator.load(record.events);
    if (!trace_client) trace.assign(std::move(record.events), std::move(record.text));
    rewind();
    if (simulator.compiled()) message(StatusKind::success, "Trace loaded as simulator roots.");
  }
  void handle(Fl_Widget *widget) {
    if (!app.session.has_document()) return;
    if (widget == view) {
      switch_view();
      return;
    }
    if (widget == trace_enabled) {
      if (!trace_enabled->value()) {
        stop_live();
        return;
      }
      try {
        // Like Windows: a recording starts a fresh log, never mixed with
        // seeded or synthetic simulator roots.
        trace.clear();
        trace_client = std::make_unique<AutomationTraceClient>(profile_id);
        trace_gap = false;
        show_recording();
        trace_state->value("Connecting to authenticated local LayerD...");
        Fl::add_timeout(0.0, trace_tick, this);
      } catch (const std::exception &error) {
        stop_live(std::string("Unavailable: ") + error.what());
      }
      return;
    }
    if (widget == trace_replay) {
      if (trace.empty()) {
        message(StatusKind::failure, "No LayerD trace roots to replay.");
        return;
      }
      simulator.load(trace.events());
      current_view = 1;
      view->value(1);
      show_view();
      rewind();
      if (simulator.compiled())
        message(StatusKind::success,
                "LayerD trace copied to simulator. Local replay does not modify LayerD.");
      return;
    }
    if (widget == preset || widget == palette) {
      if (update_availability() && relayout) relayout();
      return;
    }
    if (widget == sim_event) return;
    if (widget == speed) {
      if (playing) {
        stop();
        play->do_callback();
      }
      return;
    }
    if (widget == create) {
      (void)edit_graph([&](auto &graph) {
        return add_automation_preset(app.session.document().profile(), graph,
                                     static_cast<AutomationPreset>(preset->value()));
      });
      return;
    }
    if (widget == remove || widget == erase) {
      if (!settle_pending()) return;
      if (!confirm_prompt(nullptr, "Remove automation",
                          widget == remove ? "Remove this automation?"
                                           : "Remove this rule or action?",
                          "Remove"))
        return;
      (void)edit_graph(
          [&](auto &graph) -> AutomationEditResult {
            return widget == remove ? remove_automation(graph, selection)
                                    : delete_automation_node(graph, selection);
          },
          true);
      return;
    }
    if (widget == add) {
      const auto *entry = automation_palette_entry(palette->value());
      if (entry)
        (void)edit_graph([&](auto &graph) {
          return add_palette_node(app.session.document().profile(), graph, selection, *entry);
        });
      return;
    }
    if (widget == automations || widget == nodes) {
      const int chosen = static_cast<Fl_Hold_Browser *>(widget)->value() - 1;
      const auto previous = selection;
      const bool same =
          chosen < 0 ||
          (widget == automations
               ? chosen == previous.automation
               : static_cast<std::size_t>(chosen) < rows.size() &&
                     rows[static_cast<std::size_t>(chosen)].rule == previous.rule &&
                     rows[static_cast<std::size_t>(chosen)].action == previous.action);
      // The row that holds the pending fields needs no question.
      if (pending != Pending::none && (same || !settle_pending())) {
        automations->value(previous.automation + 1);
        nodes->value(0);
        for (std::size_t i = 0; i < rows.size(); ++i)
          if (rows[i].rule == previous.rule && rows[i].action == previous.action)
            nodes->value(static_cast<int>(i + 1));
        return;
      }
      if (widget == automations)
        selection = {chosen, -1, -1};
      else if (chosen >= 0 && static_cast<std::size_t>(chosen) < rows.size()) {
        selection.rule = rows[static_cast<std::size_t>(chosen)].rule;
        selection.action = rows[static_cast<std::size_t>(chosen)].action;
      }
      refresh();
      return;
    }
    if (widget == json_validate) {
      validate_json();
      return;
    }
    if (widget == retry) {
      const auto &document = app.session.document();
      const auto &graph = document.automation();
      if (!graph || document.path().empty() || selection.automation < 0 ||
          static_cast<std::size_t>(selection.automation) >= graph->automations.size())
        return;
      const auto &id = graph->automations[static_cast<std::size_t>(selection.automation)].id;
      const auto [kind, text] =
          automation_retry_report(request_automation_retry(document.path(), id));
      message(kind, text);
      return;
    }
    if (widget == apply || widget == json_apply) {
      if (apply_requested())
        message(StatusKind::success, "Automation applied. " + app.edit_status());
      return;
    }
    if (widget == load_trace || widget == save_trace) {
      trace_file(widget == save_trace);
      return;
    }
    if (widget == reset) {
      rewind();
      return;
    }
    if (widget == step) {
      stop();
      if (!simulator.compiled()) rewind();
      if (!simulator.compiled()) return; // rewind() said why
      (void)simulator.step(breakpoint->value());
      describe();
      return;
    }
    if (widget == event_add) {
      const int index = sim_event->value();
      if (index < 0 || static_cast<std::size_t>(index) >= core::automation_event_kinds.size())
        return;
      const auto result =
          simulator.add_event(core::automation_event_kinds[static_cast<std::size_t>(index)],
                              sim_source->value(), sim_fields->value());
      if (const auto *error = std::get_if<std::string>(&result))
        message(StatusKind::failure, *error);
      else {
        record_root(std::get<core::AutomationEvent>(result));
        message(StatusKind::success, "Synthetic event added.");
      }
      describe();
      return;
    }
    if (widget == play) {
      if (playing) {
        stop();
        return;
      }
      if (!simulator.compiled()) rewind();
      if (!simulator.compiled()) return;
      if (simulator.position() >= simulator.events().size()) {
        message(StatusKind::information, "Reset the simulator or add an event before playback.");
        return;
      }
      playing = true;
      play->copy_label(pause_label);
      playback_timer.start(simulator_interval(speed->value()));
      return;
    }
    set_pending(widget == json ? Pending::json : Pending::basic);
    if (widget == enabled) commit_automation_fields();
  }
};

namespace {
class AutomationContent final : public Fl_Group, public kit::DialogContent {
public:
  AutomationContent() : Fl_Group(0, 0, 0, 0) {
    end();
    resizable(nullptr); // place() positions the controls; never stretch them
  }
  void bind(std::function<int(int, int, int, bool)> place, std::function<int()> minimum) {
    place_ = std::move(place);
    minimum_ = std::move(minimum);
  }
  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override {
    return std::max(minimum_ ? minimum_() : kit::scaled(480),
                    kit::metric(kit::Metric::slot_min) * 2);
  }
  [[nodiscard]] int natural_width() const override {
    const int two_columns =
        kit::metric(kit::Metric::slot_min) * 2 + kit::metric(kit::Metric::gap_main);
    return std::max(minimum_width(), two_columns + kit::scaled(40));
  }
  [[nodiscard]] int height_for(const int width) const override {
    return place_ ? place_(0, 0, width, false) : kit::scaled(400);
  }
  [[nodiscard]] bool grows_vertically() const override { return true; }
  void resize(const int x, const int y, const int w, const int h) override {
    Fl_Group::resize(x, y, w, h);
    if (place_) place_(x, y, w, true);
  }

private:
  std::function<int(int, int, int, bool)> place_;
  std::function<int()> minimum_;
};
} // namespace

// Tools > Automation...: a modeless tool window with a primary Close.
class AutomationWindow final : public kit::DialogWindow {
public:
  explicit AutomationWindow(LinuxAutomationEditor &editor) : DialogWindow(1, 1, window_caption) {
    content_ = new AutomationContent;
    end();
    callback(close, &editor);
    set_non_modal();
  }
  [[nodiscard]] AutomationContent &content() { return *content_; }
  // Adds the action row after the editor has built its controls.
  void finish(LinuxAutomationEditor &editor) {
    begin();
    auto &buttons = *new kit::ButtonRow;
    close_ = new Fl_Button(0, 0, 0, kit::metric(kit::Metric::control_height), "Close");
    buttons.action(*close_);
    buttons.end();
    end();
    close_->callback(close, &editor);
    primary_button(*close_);
    dialog_actions(*close_, *close_);
    frame_.emplace(*this, *content_, buttons, 0, 0, kit::DialogSizing::resizable);
  }
  void present(Fl_Window *owner) {
    if (owner) {
      screen_num(owner->screen_num());
      position(owner->x() + (owner->w() - w()) / 2, owner->y() + (owner->h() - h()) / 2);
    }
    frame_->place();
  }
  void refit() { frame_->refit(); }
  [[nodiscard]] Fl_Button &close_button() { return *close_; }

private:
  static void close(Fl_Widget *, void *data) {
    static_cast<LinuxAutomationEditor *>(data)->close();
  }
  AutomationContent *content_{};
  Fl_Button *close_{};
  std::optional<kit::DialogFrame> frame_;
};

LinuxAutomationEditor::LinuxAutomationEditor(EditorApp &app) : app_(app) {}
LinuxAutomationEditor::~LinuxAutomationEditor() = default;
Fl_Group *LinuxAutomationEditor::group() const { return page_; }
void LinuxAutomationEditor::show() {
  if (!app_.session.has_document()) {
    app_.report(StatusKind::failure, "Create or select a profile first.");
    return;
  }
  if (!window_) {
    // No controls or graph copies exist until the window is first requested.
    auto *previous = Fl_Group::current();
    Fl_Group::current(nullptr);
    window_ = std::make_unique<AutomationWindow>(*this);
    page_ = &window_->content();
    impl_ = std::make_unique<Impl>(app_, *page_);
    auto *impl = impl_.get();
    window_->content().bind(
        [impl](const int x, const int y, const int w, const bool commit) {
          return impl->place(x, y, w, commit).height;
        },
        [impl] {
          const int floor = kit::metric(kit::Metric::slot_min) * 2;
          return impl->place(0, 0, floor, false).width;
        });
    impl_->relayout = [this] {
      if (window_) window_->refit();
    };
    window_->finish(*this);
    Fl_Group::current(previous);
  }
  impl_->refresh();
  apply_editor_window_appearance(*window_);
  if (!placed_) {
    window_->present(app_.main_window());
    placed_ = true;
  }
  window_->show();
  window_->refit(); // decorations can become measurable only after show
  if (!Fl::focus() || Fl::focus()->window() != window_.get()) window_->close_button().take_focus();
}
void LinuxAutomationEditor::close() {
  if (impl_ && !impl_->settle_pending()) return;
  hide();
}
void LinuxAutomationEditor::hide() {
  if (impl_) impl_->suspend();
  if (window_) window_->hide();
  app_.redraw_preview(); // it shows the simulator only while this window does
}
bool LinuxAutomationEditor::shown() const { return window_ && window_->shown() != 0; }
Fl_Window *LinuxAutomationEditor::window() const { return window_.get(); }
void LinuxAutomationEditor::refresh() {
  if (!impl_) return;
  if (!app_.session.has_document()) {
    hide();
    return;
  }
  impl_->refresh();
}
void LinuxAutomationEditor::profile_changed() {
  if (impl_) impl_->profile_changed();
}
bool LinuxAutomationEditor::has_pending() const {
  return impl_ && impl_->pending != Impl::Pending::none;
}
void LinuxAutomationEditor::discard_pending() {
  if (impl_) impl_->drop_pending();
}
void LinuxAutomationEditor::accept_pending() {
  if (impl_) impl_->accept_pending();
}
void LinuxAutomationEditor::select_json_error() {
  if (impl_) (void)impl_->select_json_error();
}
void LinuxAutomationEditor::report_refusal(const std::string &reason) {
  // A JSON parse failure already shows the precise location and jump target.
  if (has_pending() && impl_->last_json_error.message.empty())
    impl_->validation->value(("Pending changes are not applied: " + reason).c_str());
}
std::optional<std::string>
LinuxAutomationEditor::read_pending(const core::GameProfile &profile,
                                    std::optional<core::AutomationProfile> &graph) {
  return impl_ ? impl_->read_pending(profile, graph) : std::nullopt;
}
void LinuxAutomationEditor::stop() {
  if (impl_) impl_->suspend();
}
std::optional<SimulatorPanelPreview>
LinuxAutomationEditor::panel_preview(const std::string_view panel_id) const {
  if (!shown() || !impl_ || impl_->current_view != 1 || !app_.session.has_document() ||
      !impl_->simulated_profile || *impl_->simulated_profile != app_.session.document().profile())
    return std::nullopt;
  return impl_->simulator.panel_preview(panel_id);
}
} // namespace layerc::editor
