#include "automation_editor_impl.hpp"
#include "accessible_widgets.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/layout.hpp"

#include <FL/Fl_Group.H>

#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace layerc::editor {
namespace core = layerc::core;
namespace {
void append_choice(Fl_Choice &choice, const std::string_view label) {
  const auto index = choice.add(("__item_" + std::to_string(choice.size())).c_str());
  choice.replace(index, std::string(label).c_str());
}
} // namespace

LinuxAutomationEditor::Impl::Impl(EditorApp &owner, Fl_Group &group)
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

  build_basic();
  build_advanced();
  build_simulation();
  build_live_view();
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

void LinuxAutomationEditor::Impl::build_basic() {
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
  for (const auto &spec : core::automation_action_specs) append_choice(*action, spec.display_name);
  target = input(0, 0, 245, "Action target");
  key_label(*target, "A&ction target");
  value = input(0, 0, 325, "Typed JSON value (expressions kept)");
  // Short, so that it does not set the label column; the spoken name says more.
  key_label(*value, "JSON val&ue");
  repeating = check(0, 0, 170, "Repeatin&g timer");
  action_fields->end();
  properties->end();
  build_sentence();
  apply = button(0, 0, 245, "Appl&y properties");
  basic->end();
}

void LinuxAutomationEditor::Impl::build_sentence() {
  const auto wrapped = [](Fl_Box *box) {
    box->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
    return box;
  };
  const auto labelled = [this](Fl_Choice *&blank, const char *field_name, const char *text,
                               const char *description) {
    blank = choice(0, 0, 245, field_name);
    key_label(*blank, text);
    accessibility::describe_with_tooltip(*blank, description);
  };
  const auto fixed = [](Fl_Choice &blank, const std::span<const std::string_view> labels) {
    for (const auto label : labels) append_choice(blank, label);
  };
  const auto number = [this](kit::TextField *&blank, const char *field_name, const char *text,
                             const char *description) {
    blank = new kit::TextField(0, 0, 245, field_name);
    blank->when(FL_WHEN_CHANGED);
    bind(*blank);
    blank->add_error_line();
    key_label(*blank, text);
    accessibility::describe_with_tooltip(*blank, description);
  };
  const auto seconds = [this](kit::NumberField *&blank, const char *field_name, const char *text,
                              const std::int64_t minimum, const char *description) {
    blank = new kit::NumberField(0, 0, 245, field_name,
                                 {minimum, max_simple_duration.count(), 100, minimum, true},
                                 description);
    blank->when(FL_WHEN_CHANGED);
    bind(*blank);
    blank->add_error_line();
    key_label(*blank, text);
  };

  fields_reason = make_disabled_reason(0, 0, 0, 0);
  sentence = new Fl_Group(0, 0, 0, 0);
  sentence->begin();
  sentence_words = wrapped(new kit::WrappedText(0, 0, 0, 0));
  labelled(when, "When", "W&hen", "What starts this rule");
  fixed(*when, simple_trigger_labels);
  labelled(when_input, "Input", "Inp&ut", "The key or button that starts this rule");
  capture_input = button(0, 0, 0, "&Capture input...");
  accessibility::describe_with_tooltip(*capture_input,
                                       "Press the input instead of choosing it from the list");
  labelled(when_cooldown, "Cooldown", "&Cooldown",
           "The cooldown that starts this rule when it is ready");
  labelled(when_timer, "Fired timer", "&Fired timer", "The timer that starts this rule");
  labelled(then, "Then", "Th&en", "What this rule does");
  fixed(*then, simple_action_labels);
  labelled(then_counter, "Target counter", "Tar&get counter", "The counter this rule adds to");
  labelled(then_variable, "Target variable", "Tar&get variable", "The variable this rule sets");
  labelled(then_cooldown, "Target cooldown", "Tar&get cooldown",
           "The cooldown this rule triggers or resets");
  labelled(then_panel, "Target panel", "Tar&get panel", "The panel this rule shows or hides");
  labelled(then_timer, "Target timer", "Tar&get timer",
           "The timer this rule starts, or starts again");
  number(amount, "Amount", "Am&ount", "The number to add, e.g. 1 or -1");
  number(set_number, "Set number to", "Set number t&o", "The number the variable gets");
  labelled(set_state, "Set on or off", "Set on &or off", "What the variable becomes");
  constexpr std::string_view states[]{"On", "Off"};
  fixed(*set_state, states);
  seconds(set_time, "Set time to (s)", "Set time t&o (s)", 0,
          "Up / Down or the mouse wheel step 0.1 s (Shift: 1 s)");
  labelled(panel_state, "Show or hide", "Show &or hide", "What happens to the panel");
  constexpr std::string_view panel_states[]{"Show panel", "Hide panel"};
  fixed(*panel_state, panel_states);
  seconds(panel_time, "For (s)", "For (&s)", 0,
          "Up / Down or the mouse wheel step 0.1 s (Shift: 1 s). 0 = until changed");
  panel_time_hint = make_disabled_reason(0, 0, 0, 0);
  panel_time_hint->copy_label("0 = until changed");
  seconds(timer_time, "Lasts (s)", "La&sts (s)", min_simple_timer.count(),
          "Up / Down or the mouse wheel step 0.1 s (Shift: 1 s)");
  timer_repeats = check(0, 0, 0, "Repeat until st&opped");
  accessibility::describe_with_tooltip(*timer_repeats, "The timer starts again each time it fires");
  try_it = button(0, 0, 0, "Try &it");
  try_mark = new EditorStatusMark(0, 0, 0, 0);
  try_text = wrapped(new kit::WrappedText(0, 0, 0, 0));
  try_note = make_disabled_reason(0, 0, 0, 0);
  try_note->copy_label("A simulation with default values. It reads no input and needs no LayerD.");
  try_note->show();
  accessibility::describe_with_tooltip(*try_it, try_note->label());
  sentence->end();
  wiring_mark = new EditorStatusMark(0, 0, 0, 0);
  wiring_mark->kind(StatusKind::warning);
  wiring_text = wrapped(new kit::WrappedText(0, 0, 0, 0));
  wiring_go = button(0, 0, 0, "&Jump to rule");
  as_fields = check(0, 0, 0, "Edit as te&xt fields");
  accessibility::describe_with_tooltip(
      *as_fields, "Shows the rule's id, priority and other fields instead of the sentence");
  for (Fl_Widget *hidden : std::initializer_list<Fl_Widget *>{
           sentence, try_mark, try_text, wiring_mark, wiring_text, wiring_go, as_fields})
    hidden->hide();
}

void LinuxAutomationEditor::Impl::build_advanced() {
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
}

void LinuxAutomationEditor::Impl::build_simulation() {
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
}

void LinuxAutomationEditor::Impl::build_live_view() {
  live_view = new Fl_Group(0, 0, 0, 0);
  live_view->begin();
  trace_enabled = check(0, 0, 650, "Record authenticated LayerD tra&ce (saved profile only)");
  trace_replay = button(0, 0, 350, "&Replay collected trace in simulator");
  trace_state = new EditorField<Fl_Multiline_Output>(0, 0, 745, 100, "Live trace status");
  trace_state->wrap(1);
  trace_state->align(FL_ALIGN_TOP_LEFT);
  trace_state->value("Stopped. No LayerD subscription.");
  live_view->end();
}

LinuxAutomationEditor::Impl::~Impl() {
  static_cast<HintedInput *>(name)->on_leave = {}; // the window outlives this
  suspend();
}

void LinuxAutomationEditor::Impl::bind(Fl_Widget &widget) {
  widget.callback([](Fl_Widget *w, void *data) { static_cast<Impl *>(data)->handle(w); }, this);
}

void LinuxAutomationEditor::Impl::key_label(Fl_Widget &field, const char *text) {
  auto *label = new kit::RowLabel(text, field);
  field.parent()->insert(*label, &field);
  field.labeltype(FL_NO_LABEL);
  keyed_labels.push_back({label, &field});
}

Fl_Button *LinuxAutomationEditor::Impl::button(int x, int y, int width, const char *label) {
  auto *widget = new Fl_Button(x, y, width, kit::metric(kit::Metric::control_height), label);
  bind(*widget);
  return widget;
}

Fl_Input *LinuxAutomationEditor::Impl::input(int x, int y, int width, const char *label,
                                             bool edit) {
  auto *widget = new HintedInput(x, y, width, kit::metric(kit::Metric::control_height), label);
  widget->align(FL_ALIGN_TOP_LEFT);
  if (edit) {
    widget->when(FL_WHEN_CHANGED);
    bind(*widget);
  }
  return widget;
}

Fl_Choice *LinuxAutomationEditor::Impl::choice(int x, int y, int width, const char *label) {
  auto *widget = new EditorChoice(x, y, width, kit::metric(kit::Metric::combo_height), label);
  widget->align(FL_ALIGN_TOP_LEFT);
  bind(*widget);
  return widget;
}

Fl_Check_Button *LinuxAutomationEditor::Impl::check(int x, int y, int width, const char *label) {
  auto *widget = new kit::CheckBox(x, y, width, kit::metric(kit::Metric::control_height), label);
  bind(*widget);
  return widget;
}

AutomationList *LinuxAutomationEditor::Impl::browser(int x, int y, int width, int height,
                                                     const char *label) {
  auto *widget = new AutomationList(x, y, width, height, label);
  widget->align(FL_ALIGN_TOP_LEFT);
  bind(*widget);
  return widget;
}
} // namespace layerc::editor
