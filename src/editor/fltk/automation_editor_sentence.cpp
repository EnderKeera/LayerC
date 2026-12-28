#include "automation_editor_impl.hpp"
#include "accessible_widgets.hpp"
#include "automation_try.hpp"
#include "automation_wiring.hpp"
#include "binding_capture.hpp"
#include "editor_accessibility.hpp"
#include "editor_commands.hpp"
#include "literal_text.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace core = layerc::core;
namespace {
static_assert(std::size(simple_trigger_labels) == std::variant_size_v<SimpleTrigger> &&
              std::size(simple_action_labels) == std::variant_size_v<SimpleAction>);

// A blank and the caption that names it.
void show_blank(Fl_Widget &blank, const bool on) {
  auto *caption = accessibility::accessible_label(blank);
  for (Fl_Widget *widget : {&blank, caption}) {
    if (widget == nullptr || (widget->visible() != 0) == on) continue;
    if (on)
      widget->show();
    else
      widget->hide();
  }
}

std::string seconds_field(const std::optional<core::Milliseconds> duration) {
  return duration ? format_seconds(*duration) : "0";
}

// Empties a status line, or fills it; returns whether it changed.
bool set_line(Fl_Box &line, EditorStatusMark &mark, const std::string &text) {
  // The spoken name is the literal text; the label escapes FLTK's symbols.
  if (accessibility::accessible_name(line).value_or("") == text &&
      (line.visible() != 0) == !text.empty())
    return false;
  literal_label(line, text);
  for (Fl_Widget *widget : std::initializer_list<Fl_Widget *>{&line, &mark}) {
    if (text.empty())
      widget->hide();
    else
      widget->show();
    widget->redraw();
  }
  return true;
}

StatusKind outcome_kind(const TryOutcome outcome) {
  switch (outcome) {
  case TryOutcome::changed:
    return StatusKind::success;
  case TryOutcome::unchanged:
    return StatusKind::information;
  case TryOutcome::rejected:
    break;
  }
  return StatusKind::failure;
}
} // namespace

void LinuxAutomationEditor::Impl::show_sentence(const bool on) {
  as_sentence = on;
  // Hiding a group takes the focus out of it, so change only what differs.
  Fl_Widget *const shown = on ? sentence : properties;
  Fl_Widget *const hidden = on ? properties : sentence;
  if (!shown->visible()) shown->show();
  if (hidden->visible()) hidden->hide();
}

void LinuxAutomationEditor::Impl::load_sentence(const SimpleForm &loaded) {
  if (form != loaded) clear_try();
  form = loaded;
  if (const auto *increment = std::get_if<AddToVariableAction>(&form.action))
    fill(*amount, core::automation_value_json(increment->amount));
  if (const auto *set = std::get_if<SetVariableAction>(&form.action)) {
    if (const auto *time = std::get_if<core::DurationValue>(&set->value.storage))
      fill(*set_time, format_seconds(time->value));
    else if (!std::holds_alternative<bool>(set->value.storage))
      fill(*set_number, core::automation_value_json(set->value));
  }
  if (const auto *show = std::get_if<ShowPanelAction>(&form.action))
    fill(*panel_time, seconds_field(show->duration));
  if (const auto *start = std::get_if<StartTimerAction>(&form.action))
    fill(*timer_time, format_seconds(start->interval));
  render_sentence();
}

void LinuxAutomationEditor::Impl::fill_blank(Fl_Choice &choice, SentenceOptions options,
                                             const std::string &id, const char *placeholder) {
  auto &shown = blanks[&choice];
  // A placeholder stays until show_rule() reads the rule again: this can run
  // from the choice's own callback, which must not lose its menu.
  if (id.empty() || (!shown.empty() && shown.front().id.empty()))
    options.insert(options.begin(), {placeholder, {}});
  else if (std::ranges::find(options, id, &SentenceOption::id) == options.end())
    options.push_back({id, id}); // gone from the profile; the validator says so
  const auto same = [](const SentenceOption &a, const SentenceOption &b) {
    return a.id == b.id && a.label == b.label;
  };
  if (!std::ranges::equal(shown, options, same)) {
    shown = std::move(options);
    choice.clear();
    for (const auto &option : shown) {
      // FLTK menu paths interpret '/', '&' and '\'. Authored names are text.
      const auto index = choice.add(("__blank_" + std::to_string(choice.size())).c_str());
      choice.replace(index, option.label.c_str());
    }
  }
  const auto found = std::ranges::find(shown, id, &SentenceOption::id);
  choice.value(static_cast<int>(found - shown.begin()));
}

void LinuxAutomationEditor::Impl::render_sentence() {
  const auto &document = app.session.document();
  const auto &profile = document.profile();
  const auto &graph = document.automation();
  when->value(static_cast<int>(form.trigger.index()));
  then->value(static_cast<int>(form.action.index()));

  const auto *input = std::get_if<InputPressedTrigger>(&form.trigger);
  const auto *ready = std::get_if<CooldownReadyTrigger>(&form.trigger);
  const auto *fired = std::get_if<TimerFiredTrigger>(&form.trigger);
  show_blank(*when_input, input != nullptr);
  show_blank(*capture_input, input != nullptr);
  show_blank(*when_cooldown, ready != nullptr);
  show_blank(*when_timer, fired != nullptr);
  if (input != nullptr)
    fill_blank(*when_input, input_options(profile, input->input),
               input->input.code == 0U ? std::string{} : core::input_source_id(input->input),
               "Choose an input");
  if (ready != nullptr)
    fill_blank(*when_cooldown, cooldown_options(profile), ready->cooldown_id, "Choose a cooldown");
  if (fired != nullptr)
    fill_blank(*when_timer, timer_options(profile, graph, form), fired->timer_id, "Choose a timer");

  const auto *increment = std::get_if<AddToVariableAction>(&form.action);
  const auto *set = std::get_if<SetVariableAction>(&form.action);
  const auto *trigger = std::get_if<TriggerCooldownAction>(&form.action);
  const auto *reset_action = std::get_if<ResetCooldownAction>(&form.action);
  const auto *show = std::get_if<ShowPanelAction>(&form.action);
  const auto *start = std::get_if<StartTimerAction>(&form.action);
  show_blank(*then_counter, increment != nullptr);
  show_blank(*amount, increment != nullptr);
  show_blank(*then_variable, set != nullptr);
  const bool on_off = set != nullptr && std::holds_alternative<bool>(set->value.storage);
  const bool time =
      set != nullptr && std::holds_alternative<core::DurationValue>(set->value.storage);
  show_blank(*set_state, on_off);
  show_blank(*set_time, time);
  show_blank(*set_number, set != nullptr && !on_off && !time);
  show_blank(*then_cooldown, trigger != nullptr || reset_action != nullptr);
  show_blank(*then_panel, show != nullptr);
  show_blank(*panel_state, show != nullptr);
  show_blank(*panel_time, show != nullptr);
  show_blank(*panel_time_hint, show != nullptr);
  show_blank(*then_timer, start != nullptr);
  show_blank(*timer_time, start != nullptr);
  show_blank(*timer_repeats, start != nullptr);
  if (increment != nullptr)
    fill_blank(*then_counter, counter_options(profile, graph, form), increment->variable_id,
               "Choose a counter");
  if (set != nullptr) {
    fill_blank(*then_variable, variable_options(profile, graph), set->variable_id,
               "Choose a variable");
    if (on_off) set_state->value(std::get<bool>(set->value.storage) ? 0 : 1);
  }
  if (trigger != nullptr || reset_action != nullptr)
    fill_blank(*then_cooldown, cooldown_options(profile),
               trigger != nullptr ? trigger->cooldown_id : reset_action->cooldown_id,
               "Choose a cooldown");
  if (show != nullptr) {
    fill_blank(*then_panel, panel_options(profile), show->panel_id, "Choose a panel");
    panel_state->value(show->visible ? 0 : 1);
  }
  if (start != nullptr) {
    fill_blank(*then_timer, timer_options(profile, graph, form), start->timer_id, "Choose a timer");
    timer_repeats->value(start->repeating);
  }
  show_typed_form();
}

SimpleForm LinuxAutomationEditor::Impl::typed_form(std::optional<std::string> &problem) const {
  auto typed = form;
  const auto read_number = [&](const Fl_Input &field, core::AutomationValue &destination) {
    const std::string_view text(field.value());
    if (text == core::automation_value_json(destination)) return;
    for (const auto type : {core::AutomationValueType::integer, core::AutomationValueType::number})
      if (const auto parsed = core::parse_automation_value_json(text, type);
          const auto *number = std::get_if<core::AutomationValue>(&parsed)) {
        destination = *number;
        return;
      }
    problem = "Enter a number.";
  };
  const auto read_time =
      [&](const Fl_Input &field,
          const std::optional<core::Milliseconds> before) -> std::optional<core::Milliseconds> {
    const std::string_view text(field.value());
    if (text == seconds_field(before)) return before;
    const auto parsed = parse_duration_seconds(text);
    if (!parsed && text != "0") problem = "Enter a time in seconds.";
    return parsed;
  };
  constexpr core::Milliseconds none{};
  if (auto *increment = std::get_if<AddToVariableAction>(&typed.action)) {
    read_number(*amount, increment->amount);
  } else if (auto *set = std::get_if<SetVariableAction>(&typed.action)) {
    if (auto *time = std::get_if<core::DurationValue>(&set->value.storage))
      time->value = read_time(*set_time, time->value).value_or(none);
    else if (!std::holds_alternative<bool>(set->value.storage))
      read_number(*set_number, set->value);
  } else if (auto *show = std::get_if<ShowPanelAction>(&typed.action)) {
    show->duration = read_time(*panel_time, show->duration);
  } else if (auto *start = std::get_if<StartTimerAction>(&typed.action)) {
    start->interval = read_time(*timer_time, start->interval).value_or(none);
  }
  if (problem) return form;
  // Only the number's own range; an empty blank is named on Apply.
  auto probe = typed;
  probe.trigger = SessionStartedTrigger{};
  std::visit(
      [](auto &action) {
        if constexpr (requires { action.variable_id; }) action.variable_id = "x";
        if constexpr (requires { action.cooldown_id; }) action.cooldown_id = "x";
        if constexpr (requires { action.panel_id; }) action.panel_id = "x";
        if constexpr (requires { action.timer_id; }) action.timer_id = "x";
      },
      probe.action);
  problem = simple_form_problem(probe);
  return typed;
}

// The words and the error line that follow the typed number.
void LinuxAutomationEditor::Impl::show_typed_form() {
  std::optional<std::string> problem;
  const auto typed = typed_form(problem);
  const auto &document = app.session.document();
  const auto words =
      sentence_text(document.profile(), document.automation(), typed, !problem.has_value());
  literal_label(*sentence_words, words);
  sentence_words->redraw();
  const auto say = [&](Fl_Input &field, kit::FieldError &line) {
    (void)line.error(problem && field.visible() ? std::string_view(*problem) : std::string_view{});
  };
  say(*amount, *amount);
  say(*set_number, *set_number);
  say(*set_time, *set_time);
  say(*panel_time, *panel_time);
  say(*timer_time, *timer_time);
}

void LinuxAutomationEditor::Impl::start_sentence(const SimpleForm &started,
                                                 std::string sentence_name, const int home) {
  selection = {home, -1, -1};
  pending_base = {app.session.document().automation(), selection, std::move(sentence_name)};
  load_sentence(started);
  clear_try();
  refresh();
  // The first blank that is still open, in reading order.
  const auto empty = [this](const Fl_Choice *blank) {
    const auto found = blanks.find(blank);
    return blank->visible() && found != blanks.end() && blank->value() == 0 &&
           found->second.front().id.empty();
  };
  Fl_Choice *const order[]{when_input,    when_cooldown, when_timer, then_counter,
                           then_variable, then_cooldown, then_panel, then_timer};
  const auto open = std::ranges::find_if(order, empty);
  (open == std::end(order) ? when : *open)->take_focus();
}

void LinuxAutomationEditor::Impl::automate(const ItemSentence &item) {
  const auto &document = app.session.document();
  if (document.automation_state() == platform::ModuleSidecarState::invalid) {
    message(StatusKind::failure,
            "The unreadable automation module is preserved; editing is blocked.");
    return;
  }
  if (!settle_pending()) return;
  if (current_view != 0) {
    view->value(0);
    switch_view();
  }
  start_sentence(item.form, item.name, sentence_home(document.automation(), item.form));
}

LinuxAutomationEditor::Impl::Draft LinuxAutomationEditor::Impl::draft() const {
  const auto &document = app.session.document();
  Draft result{document.automation(), selection, std::nullopt};
  if (pending == Pending::basic || adding())
    result.refusal = merge_typed(document.profile(), result.graph, &result.rule);
  return result;
}

void LinuxAutomationEditor::Impl::clear_try() {
  (void)set_line(*try_text, *try_mark, {});
  accessibility::describe_with_tooltip(*try_it, try_note->label());
}

void LinuxAutomationEditor::Impl::try_sentence() {
  const auto tried = draft();
  TryResult result;
  if (tried.refusal)
    result.text = *tried.refusal;
  else
    result = try_simple_rule(app.session.document().profile(), tried.graph, tried.rule);
  try_mark->kind(outcome_kind(result.outcome));
  (void)set_line(*try_text, *try_mark, result.text);
  accessibility::describe_with_tooltip(*try_it, result.text + " " + try_note->label());
  if (auto *a11y = app.accessibility_ptr()) a11y->announce(try_it, result.text);
  if (relayout) relayout();
}

bool LinuxAutomationEditor::Impl::show_wiring() {
  auto shown = draft();
  if (shown.refusal) shown.graph = app.session.document().automation();
  const auto warnings = automation_wiring(app.session.document().profile(), shown.graph);
  const auto place = [](const WiringWarning &warning) {
    return AutomationSelection{static_cast<int>(warning.automation), static_cast<int>(warning.rule),
                               -1};
  };
  // A refused draft has no place in the graph, so no warning is its own.
  const AutomationSelection here{shown.refusal ? -1 : shown.rule.automation, shown.rule.rule, -1};
  std::string text;
  wiring_target.reset();
  for (const auto &warning : warnings) {
    if (place(warning) != here) continue;
    if (!text.empty()) text += '\n';
    text += warning.text;
    if (warning.binding && !wiring_target) wiring_target = {warning.binding, here};
  }
  if (text.empty()) {
    std::vector<AutomationSelection> others;
    for (const auto &warning : warnings)
      if (std::ranges::find(others, place(warning)) == others.end())
        others.push_back(place(warning));
    if (!others.empty()) {
      text = others.size() == 1U ? "Another rule needs a look."
                                 : std::to_string(others.size()) + " other rules need a look.";
      wiring_target = {std::nullopt, others.front()};
    }
  }
  bool changed = set_line(*wiring_text, *wiring_mark, text);
  const char *label =
      wiring_target && wiring_target->binding ? "&Jump to binding" : "&Jump to rule";
  if (std::string_view(label) != wiring_go->label()) wiring_go->copy_label(label);
  accessibility::describe_with_tooltip(*wiring_go, wiring_target ? text : std::string{});
  if ((wiring_go->visible() != 0) != wiring_target.has_value()) {
    show_blank(*wiring_go, wiring_target.has_value());
    changed = true;
  }
  return changed;
}

void LinuxAutomationEditor::Impl::go_to_wiring() {
  if (!wiring_target) return;
  const auto destination = *wiring_target;
  if (!destination.binding) {
    if (!settle_pending()) return;
    selection = destination.rule;
    refresh();
    nodes->take_focus();
    return;
  }
  // As a choice in the cooldown list: text typed for the cooldown shown now is
  // applied or keeps it selected, and the selected panel item must not bring
  // its own cooldown back.
  if (!app.apply_fields()) {
    if (auto *main = app.main_window()) main->show();
    return;
  }
  app.session.end_text_edit();
  const auto &bindings = app.session.document().profile().bindings;
  if (*destination.binding >= bindings.size()) return;
  app.cooldown_id_ = bindings[*destination.binding].cooldown_id;
  app.binding_index_ = static_cast<int>(*destination.binding);
  app.cooldown_selection_explicit();
  app.refresh();
  if (auto *main = app.main_window()) main->show();
  run_command(app, EditorCommand::binding_page);
}

void LinuxAutomationEditor::Impl::capture_rule_input() {
  const auto captured = capture_focused_binding(page->window(), app.accessibility_ptr(),
                                                BindingCapturePurpose::rule_input);
  if (captured) {
    form.trigger = InputPressedTrigger{captured->tokens.front()};
    clear_try();
    render_sentence();
    set_pending(Pending::basic);
    if (relayout) relayout();
  }
  capture_input->take_focus();
}

bool LinuxAutomationEditor::Impl::handle_sentence(Fl_Widget *widget) {
  if (widget == try_it) {
    try_sentence();
    return true;
  }
  if (widget == wiring_go) {
    go_to_wiring();
    return true;
  }
  if (widget == as_fields) {
    if (settle_pending())
      refresh();
    else
      as_fields->value(!as_fields->value());
    return true;
  }
  if (widget == capture_input) {
    capture_rule_input();
    return true;
  }
  const auto &document = app.session.document();
  const auto &profile = document.profile();
  const auto &graph = document.automation();
  const auto chosen = [&](const Fl_Choice *choice) {
    const auto &options = blanks[choice];
    const auto index = static_cast<std::size_t>(std::max(0, choice->value()));
    return index < options.size() ? options[index].id : std::string{};
  };
  bool reload{}; // another kind of rule has its own numbers
  if (widget == when) {
    if (static_cast<std::size_t>(when->value()) != form.trigger.index())
      form.trigger = new_trigger(profile, graph, static_cast<std::size_t>(when->value()));
  } else if (widget == when_input) {
    form.trigger =
        InputPressedTrigger{input_source_token(chosen(when_input)).value_or(core::InputToken{})};
  } else if (widget == when_cooldown) {
    form.trigger = CooldownReadyTrigger{chosen(when_cooldown)};
  } else if (widget == when_timer) {
    form.trigger = TimerFiredTrigger{chosen(when_timer)};
  } else if (widget == then) {
    if (static_cast<std::size_t>(then->value()) != form.action.index()) {
      form.action = new_action(profile, graph, form, static_cast<std::size_t>(then->value()));
      reload = true;
    }
  } else if (widget == then_counter) {
    std::get<AddToVariableAction>(form.action).variable_id = chosen(then_counter);
  } else if (widget == then_variable) {
    const auto old = std::get<SetVariableAction>(form.action).value;
    form.action = set_action(graph, chosen(then_variable), old);
    reload = std::get<SetVariableAction>(form.action).value != old;
  } else if (widget == set_state) {
    std::get<SetVariableAction>(form.action).value = core::AutomationValue(set_state->value() == 0);
  } else if (widget == then_cooldown) {
    if (auto *trigger = std::get_if<TriggerCooldownAction>(&form.action))
      trigger->cooldown_id = chosen(then_cooldown);
    else
      std::get<ResetCooldownAction>(form.action).cooldown_id = chosen(then_cooldown);
  } else if (widget == then_panel) {
    std::get<ShowPanelAction>(form.action).panel_id = chosen(then_panel);
  } else if (widget == panel_state) {
    std::get<ShowPanelAction>(form.action).visible = panel_state->value() == 0;
  } else if (widget == then_timer) {
    std::get<StartTimerAction>(form.action).timer_id = chosen(then_timer);
  } else if (widget == timer_repeats) {
    std::get<StartTimerAction>(form.action).repeating = timer_repeats->value() != 0;
  } else if (widget != amount && widget != set_number && widget != set_time &&
             widget != panel_time && widget != timer_time) {
    return false;
  }
  clear_try();
  if (reload) {
    accepted = {}; // the field with this name now holds another value
    load_sentence(form);
  } else {
    render_sentence();
  }
  set_pending(Pending::basic);
  if (relayout) relayout();
  return true;
}
} // namespace layerc::editor
