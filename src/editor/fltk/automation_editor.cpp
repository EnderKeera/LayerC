#include "automation_editor.hpp"
#include "accessible_widgets.hpp"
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
#include "kit/keyed_list_browser.hpp"
#include "appearance_window.hpp"
#include "main_layout.hpp"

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
class ValidationOutput final : public EditorField<Fl_Output> {
public:
  using EditorField<Fl_Output>::EditorField;
  std::function<bool()> jump;

  int handle(const int event) override {
    const bool click = event == FL_RELEASE && Fl::event_button() == FL_LEFT_MOUSE &&
                       Fl::event_inside(this);
    const bool enter = event == FL_KEYDOWN && Fl::focus() == this &&
                       (Fl::event_key() == FL_Enter || Fl::event_key() == FL_KP_Enter);
    if ((click || enter) && jump && jump()) return 1;
    return EditorField<Fl_Output>::handle(event);
  }
};

// An automation list with the shared empty-state painting: rows stay real
// (no fake rows), and the empty copy only shows while the list is empty.
// The copy pointers name static literals owned by the refresh code.
class AutomationList final : public kit::KeyedListBrowser, public PaintedTextSource {
public:
  using kit::KeyedListBrowser::KeyedListBrowser;
  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    return editor_empty_list_text();
  }
  // Sets (or clears, with nullptr) the empty copy and its accessible
  // description together, and repaints even between two empty copies.
  void set_empty_state(const EditorEmptyState *copy) {
    empty_copy_ = copy;
    accessibility::set_accessible_description(
        *this, copy != nullptr && copy->hint ? copy->hint : "");
    redraw();
  }

protected:
  void draw() override {
    kit::ListBrowser::draw();
    if (empty_copy_ != nullptr && size() == 0)
      draw_editor_empty_state(viewport(), *empty_copy_, textfont(), textsize());
  }

private:
  const EditorEmptyState *empty_copy_{};
};
} // namespace

std::pair<StatusKind, std::string>
automation_retry_report(const DaemonCommandResult &result) {
  if (result.state == DaemonCommandState::acknowledged)
    return {StatusKind::success, "Automation retry requested."};
  return {StatusKind::failure, "Automation retry failed: " + result.text};
}

struct LinuxAutomationEditor::Impl {
  enum class Pending { none, basic, json };
  EditorApp &app;
  Fl_Group *page{}, *basic{}, *advanced{}, *simulation{}, *live_view{}, *properties{}, *action_fields{};
  AutomationList *automations{}, *nodes{};
  Fl_Choice *view{}, *preset{}, *palette{}, *event{}, *action{}, *sim_event{}, *speed{};
  Fl_Input *name{}, *rule_id{}, *source{}, *priority{}, *target{}, *value{};
  Fl_Input *sim_source{}, *sim_fields{}, *breakpoint{}, *assertions{};
  Fl_Check_Button *enabled{}, *repeating{}, *trace_enabled{};
  Fl_Multiline_Input *json{};
  ValidationOutput *validation{};
  JsonErrorLocation last_json_error;
  Fl_Multiline_Output *state{}, *trace_state{};
  Fl_Scroll *state_scroll{};
  Fl_Button *create{}, *remove{}, *add{}, *erase{}, *apply{}, *json_apply{};
  Fl_Button *json_validate{}, *retry{};
  Fl_Button *reset{}, *step{}, *play{}, *event_add{}, *load_trace{}, *save_trace{}, *trace_replay{};
  AutomationSelection selection;
  std::vector<AutomationNodeRow> rows;
  AutomationSimulator simulator;
  LiveTraceLog trace;
  std::unique_ptr<AutomationTraceClient> trace_client;
  bool trace_gap{};
  std::string profile_id;
  std::string simulated_graph; // graph JSON the simulator was last reset with
  std::optional<core::GameProfile> simulated_profile;
  Pending pending{Pending::none};
  // The focused field as typed when its edit was accepted, and the text the
  // document gives for it. While that text stays the same, a refresh leaves the
  // field alone: refilling it would move the cursor and change what the next
  // key does ("0.1" is stored as 0.10000000000000001).
  struct AcceptedText {
    Fl_Input *field{};
    std::string typed;
    std::optional<std::string> stored;
  } accepted;
  struct KeyedLabel {
    kit::RowLabel *label;
    Fl_Widget *field;
  };
  std::vector<KeyedLabel> keyed_labels;
  kit::RowLabel *name_label{};
  int current_view{};
  bool playing{};
  SteadyTimeout playback_timer;
  SteadyTimeout trace_timer{[this] { trace_tick(this); }};

  Impl(EditorApp &owner, Fl_Group &group)
      : app(owner), page(&group),
        playback_timer([this] { tick(); }, app.timer_now_, app.timer_scheduler_) {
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

    basic = new EditorScroll(0, 0, 0, 0);
    basic->begin();
    automations = browser(0, 0, 215, 200, "Automations");
    key_label(*automations, "&Automations");
    if (daemon_retry_supported()) {
      retry = button(0, 0, 110, "Retry");
      accessibility::describe_with_tooltip(*retry, "Ask LayerD to retry this automation after a runtime fault.");
    }
    name = input(0, 0, 325, "Automation name");
    name_label = &key_label(*name, "Automation &name");
    enabled = check(0, 0, 170, "Automation ena&bled");
    palette = choice(0, 0, 325, "Node palette");
    key_label(*palette, "Node pa&lette");
    for (const auto &entry : automation_palette) append_choice(*palette, entry.label);
    palette->value(0);
    add = button(0, 0, 75, "A&dd node");
    erase = button(0, 0, 85, "Dele&te node");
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
    for (const auto &spec : core::automation_action_specs) append_choice(*action, spec.display_name);
    target = input(0, 0, 245, "Action target");
    key_label(*target, "A&ction target");
    value = input(0, 0, 325, "Typed JSON value (expressions kept)");
    key_label(*value, "Typed JSON val&ue (expressions kept)");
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
    advanced->end();

    simulation = new Fl_Group(0, 0, 0, 0);
    simulation->begin();
    sim_event = choice(0, 0, 225, "Synthetic event");
    key_label(*sim_event, "Synthetic &event");
    for (const auto kind : core::automation_event_kinds) append_choice(*sim_event, event_label(kind));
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
    validation = new ValidationOutput(0, 0, 385, kit::metric(kit::Metric::control_height), "Automation validation");
    validation->align(FL_ALIGN_TOP_LEFT);
    validation->jump = [this] { return select_json_error(); };
    page->end();
    show_view();
  }
  ~Impl() { suspend(); }
  void bind(Fl_Widget &widget) {
    widget.callback([](Fl_Widget *w, void *data) { static_cast<Impl *>(data)->handle(w); }, this);
  }
  // The field keeps its plain label as its spoken name; the RowLabel shows the
  // same words with the access key.
  kit::RowLabel &key_label(Fl_Widget &field, const char *text) {
    auto *label = new kit::RowLabel(text, field);
    field.parent()->insert(*label, &field);
    field.labeltype(FL_NO_LABEL);
    keyed_labels.push_back({label, &field});
    return *label;
  }
  Fl_Button *button(int x, int y, int width, const char *label) {
    auto *widget = new Fl_Button(x, y, width, kit::metric(kit::Metric::control_height), label);
    bind(*widget);
    return widget;
  }
  Fl_Input *input(int x, int y, int width, const char *label, bool edit = true) {
    auto *widget = new EditorField<Fl_Input>(x, y, width, kit::metric(kit::Metric::control_height), label);
    widget->align(FL_ALIGN_TOP_LEFT);
    if (edit) { widget->when(FL_WHEN_CHANGED); bind(*widget); }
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
  struct Extent { int width, height; };

  // RowFlow reserves each field's label room, above it or in its label column.
  void place_keyed_labels() const {
    const int gap = kit::metric(kit::Metric::gap_dialog);
    for (const auto &[label, field] : keyed_labels) {
      label->labelsize(field->labelsize());
      const int label_w = label_text_width(field);
      if (field->align() & FL_ALIGN_TOP) {
        const int reserve = label_reserve(field);
        label->resize(field->x(), field->y() - reserve, std::min(label_w, field->w()), reserve);
      } else {
        label->resize(field->x() - gap - label_w, field->y(), label_w, field->h());
      }
    }
  }

  // A dry pass only measures. During placement resize the selected group
  // before placing its children (a scroll group can move them on resize).
  Extent place(int x, int y, int width, bool commit) const {
    const int gap = kit::metric(kit::Metric::gap_dialog);
    const int control_h = kit::metric(kit::Metric::control_height);
    RowFlow flow(x, y, width, commit);
    flow.label_column({view, preset});
    flow.row_with_buttons(view, {});
    flow.row_with_buttons(preset, {{create, 0}, {remove, 0}});
    flow.skip(gap);
    const int top = flow.y();
    const auto view_layout = [&](bool apply_layout) {
      switch (current_view) {
      case 1: return place_simulation(x, top, width, apply_layout);
      case 2: return place_advanced(x, top, width, apply_layout);
      case 3: return place_live(x, top, width, apply_layout);
      default: return place_basic(x, top, width, apply_layout);
      }
    };
    const auto extent = view_layout(false);
    if (commit) {
      Fl_Group *const groups[] = {basic, simulation, advanced, live_view};
      groups[current_view]->resize(x, top, width, extent.height);
      view_layout(true);
    }
    flow.skip(extent.height);
    flow.skip(gap);
    const int buttons_w = kit::scaled(160);
    flow.place(load_trace, x, flow.y(), buttons_w, control_h);
    flow.place(save_trace, x + buttons_w + gap, flow.y(), buttons_w, control_h);
    flow.skip(control_h + gap);
    flow.block(validation, control_h);
    if (commit) place_keyed_labels();
    return {std::max(extent.width, flow.required_width()), flow.y() - y};
  }
  Extent place_basic(int x, int y, int width, bool commit) const {
    const int gap_main = kit::metric(kit::Metric::gap_main);
    const int gap = kit::metric(kit::Metric::gap_dialog);
    const int left_w = kit::metric(kit::Metric::slot_min);
    // Only split when the properties column can accommodate its fixed controls.
    RowFlow probe(0, 0, left_w, false);
    place_basic_fields(probe, 0, false);
    if (width >= left_w + gap_main + std::max(left_w, probe.required_width())) {
      const int right_x = x + left_w + gap_main;
      const int right_w = width - left_w - gap_main;
      RowFlow left(x, y, left_w, commit);
      left.label_column({automations});
      left.block(automations, kit::scaled(150));
      if (retry) left.plain(retry, kit::scaled(110));
      RowFlow right(right_x, y, right_w, commit);
      place_basic_fields(right, right_x, commit);
      return {right_x - x + right.required_width(), std::max(left.y(), right.y()) - y + gap};
    }
    RowFlow flow(x, y, width, commit);
    flow.label_column({automations, name, enabled, palette, nodes});
    flow.block(automations, kit::scaled(150));
    if (retry) flow.plain(retry, kit::scaled(110));
    place_basic_fields(flow, x, commit);
    return {flow.required_width(), flow.y() - y + gap};
  }
  void place_basic_fields(RowFlow &flow, int x, bool commit) const {
    flow.label_column({name, enabled, palette, nodes});
    flow.pair(name, enabled);
    flow.row_with_buttons(palette, {{add, 0}, {erase, 0}});
    flow.block(nodes, kit::scaled(110));
    const int props_y = flow.y();
    const int props_w = flow.width();
    // Measure the nested groups first: resizing a group after its children
    // are placed moves them, so each group is sized once, before placement.
    RowFlow measure(x, props_y, props_w, false);
    measure.label_column({rule_id, event, source, priority, action, target, value});
    measure.pair(rule_id, event);
    measure.pair(source, priority);
    const int fields_y = measure.y();
    RowFlow measure_fields(x, fields_y, props_w, false);
    measure_fields.label_column({action, target, value, repeating});
    measure_fields.pair(action, target);
    measure_fields.pair(value, repeating);
    const int fields_h = measure_fields.y() - fields_y;
    measure.skip(fields_h);
    if (commit) {
      properties->resize(x, props_y, props_w, measure.y() - props_y);
      action_fields->resize(x, fields_y, props_w, fields_h);
    }
    RowFlow props(x, props_y, props_w, commit);
    props.label_column({rule_id, event, source, priority, action, target, value});
    props.pair(rule_id, event);
    props.pair(source, priority);
    RowFlow fields(x, fields_y, props_w, commit);
    fields.label_column({action, target, value, repeating});
    fields.pair(action, target);
    fields.pair(value, repeating);
    flow.skip(measure.y() - props_y);
    flow.plain(apply, kit::scaled(245));
  }
  Extent place_advanced(int x, int y, int width, bool commit) const {
    const int gap = kit::metric(kit::Metric::gap_dialog);
    const int control_h = kit::metric(kit::Metric::control_height);
    RowFlow flow(x, y, width, commit);
    flow.label_column({json});
    flow.block(json, kit::scaled(185));
    const int buttons_w = kit::scaled(220);
    flow.place(json_apply, x, flow.y(), buttons_w, control_h);
    flow.place(json_validate, x + buttons_w + gap, flow.y(), kit::scaled(150), control_h);
    flow.skip(control_h + gap);
    return {flow.required_width(), flow.y() - y};
  }
  Extent place_simulation(int x, int y, int width, bool commit) const {
    const int gap = kit::metric(kit::Metric::gap_dialog);
    RowFlow flow(x, y, width, commit);
    flow.label_column({sim_event, sim_source, sim_fields, speed, breakpoint, assertions});
    flow.row(sim_event);
    flow.pair(sim_source, sim_fields);
    flow.button_row({event_add, reset, step, play});
    flow.row(speed);
    flow.pair(breakpoint, assertions);
    flow.block(state_scroll, kit::scaled(92));
    if (commit)
      state->resize(state_scroll->x() + gap,
                    state_scroll->y() + label_reserve(state), state_scroll->w() - 2 * gap,
                    kit::scaled(65));
    return {flow.required_width(), flow.y() - y + gap};
  }
  Extent place_live(int x, int y, int width, bool commit) const {
    const int gap = kit::metric(kit::Metric::gap_dialog);
    RowFlow flow(x, y, width, commit);
    // Both controls draw their own labels, so neither needs a label column.
    flow.plain(trace_enabled, 0);
    flow.plain(trace_replay, kit::scaled(350));
    flow.block(trace_state, kit::scaled(100));
    return {flow.required_width(), flow.y() - y + gap};
  }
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
    trace_state->value(status.c_str());
    trace_state->redraw();
  }
  void suspend() { stop(); stop_live(); }
  static void trace_tick(void *data) {
    auto &self = *static_cast<Impl *>(data);
    if (!self.page->visible_r()) { self.stop_live(); return; }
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
      if (reply.reset) { self.trace.clear(); self.trace_gap = false; }
      self.trace_gap = self.trace_gap || reply.gap;
      if (!reply.packet.empty()) (void)self.trace.append_packet(reply.packet);
      const auto status = "Recording saved LayerD profile. Roots: " +
          std::to_string(self.trace.events().size()) +
          (self.trace_gap ? "\nOlder trace events were lost from the bounded LayerD buffer." : "") +
          "\nTrace files may contain user-authored strings or maps.";
      self.trace_state->value(status.c_str());
      self.trace_state->redraw();
    }
    self.trace_client->request_poll();
    self.trace_timer.start(std::chrono::milliseconds{200});
  }
  void set_pending(Pending next) {
    stop();
    pending = next;
    app.module_fields_changed(next != Pending::none);
    if (next != Pending::none) show_pending_validation();
  }
  // The validation box describes the pending buffer while one exists; refresh()
  // restores the committed summary when the buffer is applied or discarded.
  void show_pending_validation() {
    last_json_error = {};
    if (pending == Pending::json) {
      const auto text = std::string(json->value());
      auto parsed = core::parse_automation_profile_json(text, app.session.document().profile());
      if (const auto *failure = std::get_if<core::AutomationError>(&parsed)) {
        show_json_error(text, *failure);
        return;
      }
      validation
          ->value(("Pending JSON: " +
                   automation_validation_summary(
                       std::optional<core::AutomationProfile>(
                           std::get<core::AutomationProfile>(parsed)),
                       app.session.document().profile()))
                      .c_str());
      return;
    }
    validation->value("Pending changes are not applied yet.");
  }
  void show_json_error(const std::string_view text, const core::AutomationError &failure) {
    last_json_error = locate_json_error(text, failure);
    validation->value(((pending != Pending::none ? "Pending JSON is invalid and not applied: "
                                                 : "Invalid automation JSON: ") +
                       last_json_error.message).c_str());
  }
  bool select_json_error() {
    if (!last_json_error.begin || !last_json_error.end) return false;
    const auto bound = static_cast<std::size_t>(json->size());
    json->take_focus();
    json->insert_position(static_cast<int>(std::min(*last_json_error.end, bound)),
                          static_cast<int>(std::min(*last_json_error.begin, bound)));
    return true;
  }
  // For something the user asked for. Autosave and typing elsewhere only report
  // the error; taking the focus then would redirect the next key.
  [[nodiscard]] bool apply_requested() { return app.apply_fields(false, true); }
  void accept_pending() {
    pending = Pending::none;
    accepted = {};
    for (auto *field : {name, rule_id, source, priority, target, value,
                        static_cast<Fl_Input *>(json)})
      if (Fl::focus() == field) accepted = {field, field->value(), std::nullopt};
  }
  void fill(Fl_Input &field, const std::string &text) {
    if (accepted.field == &field && Fl::focus() == &field && accepted.typed == field.value() &&
        accepted.stored.value_or(text) == text) {
      accepted.stored = text;
      return;
    }
    field.value(text.c_str());
  }
  void validate_json() {
    const std::string_view text(json->value());
    const auto parsed = core::parse_automation_profile_json(text, app.session.document().profile());
    if (const auto *failure = std::get_if<core::AutomationError>(&parsed)) {
      show_json_error(text, *failure);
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
    const auto text = simulator.describe(assertions->value());
    state->value(text.c_str());
    fl_font(state->textfont(), state->textsize());
    int width = 725 - 12;  // fl_measure wraps to a non-zero preset width
    int height{};
    fl_measure(text.c_str(), width, height, 0);
    state_scroll->scroll_to(0, 0);
    state->resize(state_scroll->x() + 6, state_scroll->y() + 21, 725,
                  std::max(65, height + 12));
    state_scroll->redraw();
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
  void rewind() {
    stop();
    const auto result = simulator.reset(current_graph_json(), app.session.document().profile());
    if (result.error) message(StatusKind::failure, "Simulator unavailable: " + *result.error);
    else if (result.seeded) trace.record(*result.seeded);
    describe();
  }
  // Empty copy plus its accessible description apply only while the list
  // is empty; any other state clears both so nothing stale survives.
  void apply_empty_state(AutomationList &list, const EditorEmptyState *copy) {
    list.set_empty_state(copy != nullptr && list.size() == 0 ? copy : nullptr);
  }
  void refresh() {
    if (pending != Pending::none) return;
    stop();
    if (retry) retry->deactivate();
    last_json_error = {};
    if (!app.session.has_document()) {
      stop_live();
      profile_id.clear();
      simulated_graph.clear();
      simulated_profile.reset();
      trace.clear();
      simulator.clear();
      json->value(""); state->value(""); validation->value("");
      automations->clear(); nodes->clear(); rows.clear();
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
      trace.clear();
      simulator.clear();
      simulated_graph.clear();
      simulated_profile.reset();
    }
    const auto &graph = document.automation();
    selection = clamp_selection(graph, selection);
    if (selection.automation < 0 && graph && !graph->automations.empty())
      selection = {0, -1, -1};
    automations->clear(); nodes->clear(); rows.clear();
    std::string name_text;
    enabled->value(0);
    if (graph) {
      for (const auto &item : graph->automations)
        automations->add_row(automation_label(item), profile_id + '\0' + item.id);
      if (selection.automation >= 0) {
        const auto &item = graph->automations[static_cast<std::size_t>(selection.automation)];
        name_text = item.name; enabled->value(item.enabled);
        if (!item.rules.empty()) rows = automation_node_rows(item);
        // Actions have no stable ID. Retire their positional keys on an
        // accepted edit, not when this projection is merely repainted.
        const auto prefix = profile_id + '\0' + item.id + '\0';
        for (const auto &row : rows) {
          auto key = prefix;
          if (row.rule >= 0) key += item.rules[static_cast<std::size_t>(row.rule)].id;
          if (row.action >= 0)
            key += '\0' + std::to_string(app.session.edit_generation()) + ':' + std::to_string(row.action);
          nodes->add_row(row.label, std::move(key));
        }
      }
    }
    automations->value(selection.automation + 1);
    nodes->value(0);
    for (std::size_t i = 0; i < rows.size(); ++i)
      if (rows[i].rule == selection.rule && rows[i].action == selection.action)
        nodes->value(static_cast<int>(i + 1));
    if (selection.automation < 0) {
      name->deactivate(); name_label->deactivate();
      enabled->deactivate(); remove->deactivate(); add->deactivate();
    } else {
      name->activate(); name_label->activate();
      enabled->activate(); remove->activate(); add->activate();
    }
    if (retry && selection.automation >= 0 && !document.path().empty()) retry->activate();
    if (selection.rule < 0) { properties->deactivate(); erase->deactivate(); }
    else { properties->activate(); erase->activate(); }
    if (selection.action < 0) action_fields->deactivate();
    else action_fields->activate();
    const auto fields = graph ? automation_node_fields(*graph, selection) : AutomationNodeFields{};
    fill(*name, name_text);
    fill(*rule_id, fields.rule_id); event->value(fields.event_index);
    fill(*source, fields.source_filter); fill(*priority, fields.priority);
    action->value(fields.action_kind_index); fill(*target, fields.target);
    fill(*value, fields.value); repeating->value(fields.repeating);
    auto graph_json = current_graph_json();
    fill(*json, display_lines(graph_json));
    validation->value(automation_validation_summary(graph, document.profile()).c_str());
    if (document.automation_state() == platform::ModuleSidecarState::invalid) {
      basic->deactivate(); advanced->deactivate(); create->deactivate(); remove->deactivate();
      validation->value("Unreadable automation module preserved; editing blocked.");
    } else { basic->activate(); advanced->activate(); create->activate(); }
    const bool blocked =
        document.automation_state() == platform::ModuleSidecarState::invalid;
    static constexpr EditorEmptyState unavailable{
        "Automation unavailable", "Editing is blocked; the unreadable module is preserved."};
    static constexpr EditorEmptyState no_automations{
        "No automations", "Choose a preset and press New automation."};
    static constexpr EditorEmptyState no_selection{
        "No rules or actions", "Create an automation first."};
    static constexpr EditorEmptyState no_rules{
        "No rules or actions", "Choose a node and press Add node."};
    apply_empty_state(*automations, blocked ? &unavailable : &no_automations);
    apply_empty_state(*nodes, blocked ? &unavailable
                                      : selection.automation < 0 ? &no_selection : &no_rules);
    // Refreshing unchanged data preserves progress; graph or base edits rewind.
    if (graph_json != simulated_graph || !simulated_profile ||
        *simulated_profile != document.profile()) {
      simulated_graph = std::move(graph_json);
      simulated_profile = document.profile();
      rewind();
    }
    show_view();
  }
  std::optional<std::string> read_pending(const core::GameProfile &profile,
                                         std::optional<core::AutomationProfile> &graph) {
    if (pending == Pending::none) return std::nullopt;
    if (pending == Pending::json) {
      const auto source_text = std::string(json->value());
      auto parsed = core::parse_automation_profile_json(source_text, profile);
      if (const auto *failure = std::get_if<core::AutomationError>(&parsed)) {
        show_json_error(source_text, *failure);
        return "Invalid automation JSON: " + last_json_error.message;
      }
      last_json_error = {};
      graph = std::move(std::get<core::AutomationProfile>(parsed));
      return std::nullopt;
    }
    const AutomationNodeFields fields{
        .rule_id = rule_id->value(), .event_index = event->value(),
        .source_filter = source->value(), .priority = priority->value(),
        .action_kind_index = action->value(), .target = target->value(),
        .value = value->value(), .repeating = repeating->value() != 0,
        .advanced_value = std::string_view(value->value()) == advanced_expression_text};
    if (!graph || selection.automation < 0 ||
        static_cast<std::size_t>(selection.automation) >= graph->automations.size())
      return "Select an automation first.";
    auto &item = graph->automations[static_cast<std::size_t>(selection.automation)];
    item.name = name->value();
    item.enabled = enabled->value() != 0;
    if (selection.rule >= 0)
      return apply_automation_node_fields(*graph, selection, fields, fields.advanced_value);
    return std::nullopt;
  }
  bool edit_graph(const std::function<AutomationEditResult(std::optional<core::AutomationProfile> &)> &edit,
                  const bool repair = false) {
    if (!apply_requested()) return false;
    auto next = selection;
    const auto error = app.session.edit_automation([&](auto &graph) -> std::optional<std::string> {
      const auto result = edit(graph);
      if (const auto *failure = std::get_if<std::string>(&result)) return *failure;
      next = std::get<AutomationSelection>(result);
      return std::nullopt;
    }, false, repair);
    if (error) { message(StatusKind::failure, "Not changed: " + *error); return false; }
    selection = next;
    refresh();
    message(StatusKind::information, "Unsaved automation changes. Save applies them.", StatusVoice::silent);
    return true;
  }
  void tick() {
    if (!playing || !app.shown() || !page->visible_r()) { stop(); return; }
    const bool more = simulator.step(breakpoint->value());
    describe();
    if (!more) { stop(); return; }
    playback_timer.start(simulator_interval(speed->value()));
  }
  void trace_file(bool save) {
    suspend();
    if (save && trace.empty()) { message(StatusKind::failure, "No trace to save."); return; }
    if (save && !confirm_prompt(nullptr, "Save simulator trace",
                                "Trace files may contain user-authored strings or maps. Save?",
                                "Save")) return;
    const auto destination = choose_editor_file({app,
        save ? EditorFileRequest::Mode::save : EditorFileRequest::Mode::open,
        save ? "Save automation trace" : "Load automation trace", save ? "Save" : "Load",
        "LayerC trace", {"layerctrace"}, EditorFileRequest::DirectoryMemory::traces});
    if (!destination) return;
    if (save) {
      const bool saved = write_trace_file(*destination, trace.export_text());
      message(saved ? StatusKind::success : StatusKind::failure,
              saved ? "Trace saved." : "Trace write failed.");
      return;
    }
    auto loaded = read_trace_file(*destination);
    if (const auto *error = std::get_if<TraceLoadError>(&loaded)) {
      message(StatusKind::failure, error->message); return;
    }
    auto &record = std::get<LoadedTrace>(loaded);
    simulator.load(record.events);
    trace.assign(std::move(record.events), std::move(record.text));
    rewind();
    message(StatusKind::success, "Trace loaded as simulator roots.");
  }
  void handle(Fl_Widget *widget) {
    if (!app.session.has_document()) return;
    if (widget == view) {
      const auto next = view->value();
      if (!apply_requested()) { view->value(current_view); return; }
      stop(); if (next != 3) stop_live();
      current_view = next; show_view(); return;
    }
    if (widget == trace_enabled) {
      if (!trace_enabled->value()) { stop_live(); return; }
      try {
        // Like Windows: a recording starts a fresh log, never mixed with
        // seeded or synthetic simulator roots.
        trace.clear();
        trace_client = std::make_unique<AutomationTraceClient>(profile_id);
        trace_gap = false;
        trace_state->value("Connecting to authenticated local LayerD...");
        Fl::add_timeout(0.0, trace_tick, this);
      } catch (const std::exception &error) {
        stop_live(std::string("Unavailable: ") + error.what());
      }
      return;
    }
    if (widget == trace_replay) {
      if (trace.empty()) { message(StatusKind::failure, "No LayerD trace roots to replay."); return; }
      stop_live();
      simulator.load(trace.events());
      current_view = 1; view->value(1); show_view(); rewind();
      message(StatusKind::success, "LayerD trace copied to simulator. Local replay does not modify LayerD.");
      return;
    }
    if (widget == preset || widget == palette || widget == sim_event) return;
    if (widget == speed) { if (playing) { stop(); play->do_callback(); } return; }
    if (widget == create) {
      (void)edit_graph([&](auto &graph) {
        return add_automation_preset(app.session.document().profile(), graph,
                                     static_cast<AutomationPreset>(preset->value()));
      });
      return;
    }
    if (widget == remove || widget == erase) {
      if (!confirm_prompt(nullptr, "Remove automation",
                          widget == remove ? "Remove this automation?" : "Remove this rule or action?",
                          "Remove")) return;
      (void)edit_graph([&](auto &graph) -> AutomationEditResult {
        return widget == remove ? remove_automation(graph, selection)
                                : delete_automation_node(graph, selection);
      }, true);
      return;
    }
    if (widget == add) {
      const auto *entry = automation_palette_entry(palette->value());
      if (entry) (void)edit_graph([&](auto &graph) {
        return add_palette_node(app.session.document().profile(), graph, selection, *entry);
      });
      return;
    }
    if (widget == automations || widget == nodes) {
      const int chosen = static_cast<Fl_Hold_Browser *>(widget)->value() - 1;
      const auto previous = selection;
      if (!apply_requested()) {
        automations->value(previous.automation + 1);
        for (std::size_t i = 0; i < rows.size(); ++i)
          if (rows[i].rule == previous.rule && rows[i].action == previous.action)
            nodes->value(static_cast<int>(i + 1));
        return;
      }
      if (widget == automations) selection = {chosen, -1, -1};
      else if (chosen >= 0 && static_cast<std::size_t>(chosen) < rows.size()) {
        selection.rule = rows[static_cast<std::size_t>(chosen)].rule;
        selection.action = rows[static_cast<std::size_t>(chosen)].action;
      }
      refresh(); return;
    }
    if (widget == json_validate) { validate_json(); return; }
    if (widget == retry) {
      const auto &document = app.session.document();
      const auto &graph = document.automation();
      if (!graph || document.path().empty() || selection.automation < 0 ||
          static_cast<std::size_t>(selection.automation) >= graph->automations.size()) return;
      const auto &id = graph->automations[static_cast<std::size_t>(selection.automation)].id;
      const auto [kind, text] = automation_retry_report(request_automation_retry(document.path(), id));
      message(kind, text);
      return;
    }
    if (widget == apply || widget == json_apply) {
      if (apply_requested())
        message(StatusKind::success, "Automation applied to the document. Save publishes it.");
      return;
    }
    if (widget == load_trace || widget == save_trace) { trace_file(widget == save_trace); return; }
    if (widget == reset) { rewind(); return; }
    if (widget == step) { stop(); (void)simulator.step(breakpoint->value()); describe(); return; }
    if (widget == event_add) {
      const int index = sim_event->value();
      if (index < 0 || static_cast<std::size_t>(index) >= core::automation_event_kinds.size()) return;
      const auto result = simulator.add_event(core::automation_event_kinds[static_cast<std::size_t>(index)],
                                               sim_source->value(), sim_fields->value());
      if (const auto *error = std::get_if<std::string>(&result)) message(StatusKind::failure, *error);
      else { trace.record(std::get<core::AutomationEvent>(result)); message(StatusKind::success, "Synthetic event added."); }
      describe(); return;
    }
    if (widget == play) {
      if (playing) { stop(); return; }
      if (!simulator.compiled() || simulator.position() >= simulator.events().size()) {
        message(StatusKind::information, "Reset the simulator or add an event before playback."); return;
      }
      playing = true; play->copy_label(pause_label);
      playback_timer.start(simulator_interval(speed->value()));
      return;
    }
    set_pending(widget == json ? Pending::json : Pending::basic);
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
    const int two_columns = kit::metric(kit::Metric::slot_min) * 2 +
                            kit::metric(kit::Metric::gap_main);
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
  explicit AutomationWindow(LinuxAutomationEditor &editor)
      : DialogWindow(1, 1, "Automation — LayerE") {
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
  static void close(Fl_Widget *, void *data) { static_cast<LinuxAutomationEditor *>(data)->close(); }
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
  if (has_pending() && !impl_->apply_requested()) return;
  hide();
}
void LinuxAutomationEditor::hide() {
  if (impl_) impl_->suspend();
  if (window_) window_->hide();
}
bool LinuxAutomationEditor::shown() const { return window_ && window_->shown() != 0; }
Fl_Window *LinuxAutomationEditor::window() const { return window_.get(); }
void LinuxAutomationEditor::refresh() {
  if (!impl_) return;
  if (!app_.session.has_document()) { hide(); return; }
  impl_->refresh();
}
bool LinuxAutomationEditor::has_pending() const {
  return impl_ && impl_->pending != Impl::Pending::none;
}
void LinuxAutomationEditor::discard_pending() {
  if (impl_) impl_->pending = Impl::Pending::none;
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
std::optional<std::string> LinuxAutomationEditor::read_pending(
    const core::GameProfile &profile, std::optional<core::AutomationProfile> &graph) {
  return impl_ ? impl_->read_pending(profile, graph) : std::nullopt;
}
void LinuxAutomationEditor::stop() { if (impl_) impl_->suspend(); }
std::optional<SimulatorPanelPreview>
LinuxAutomationEditor::panel_preview(const std::string_view panel_id) const {
  if (!impl_ || impl_->current_view != 1 || !app_.session.has_document() ||
      !impl_->simulated_profile ||
      *impl_->simulated_profile != app_.session.document().profile()) return std::nullopt;
  return impl_->simulator.panel_preview(panel_id);
}
} // namespace layerc::editor
