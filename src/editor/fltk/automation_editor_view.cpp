#include "automation_editor_impl.hpp"
#include "accessible_widgets.hpp"
#include "editor_style.hpp"

#include <FL/Fl.H>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace {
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

void LinuxAutomationEditor::Impl::show_view() {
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

void LinuxAutomationEditor::Impl::switch_view() {
  stop();
  current_view = view->value();
  if (current_view == 1) sync_simulator();
  app.redraw_preview();
  show_view();
}

bool LinuxAutomationEditor::Impl::update_availability() {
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
  const auto edited = pending == Pending::basic || adding() ? pending_base.selection : selection;
  for (Fl_Widget *widget : std::initializer_list<Fl_Widget *>{automations, nodes, palette})
    enable(*widget, edit);
  enable(*apply, edit && (adding() || edited.automation >= 0));
  enable(*sentence, edit);
  enable(*as_fields, edit);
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
  accessibility::describe_with_tooltip(*apply, edit && !adding() && edited.automation < 0
                                                   ? "Create an automation first."
                                                   : basic_lock);
  accessibility::describe_with_tooltip(*json_validate, json_lock);
  for (const auto &[label, field] : keyed_labels) enable(*label, field->active() != 0);

  auto create_refusal = blocked;
  if (create_refusal.empty())
    create_refusal = preset_unavailable(document.profile(),
                                        static_cast<AutomationPreset>(std::max(0, preset->value())))
                         .value_or("");
  auto add_refusal = basic_lock;
  if (add_refusal.empty() && selection.automation < 0)
    add_refusal = document.automation() && !document.automation()->automations.empty()
                      ? "Select an automation before adding to it."
                      : "Create an automation before adding to it.";
  if (const auto *entry = automation_palette_entry(palette->value()); entry && add_refusal.empty())
    add_refusal = palette_unavailable(document.profile(), document.automation(), selection, *entry)
                      .value_or("");
  bool changed = explain(*create, *create_reason, create_refusal);
  changed = explain(*add, *add_reason, add_refusal) || changed;
  changed = show_wiring() || changed;
  return explain(*json_apply, *json_reason, json_lock) || changed;
}

void LinuxAutomationEditor::Impl::fill(Fl_Input &field, const std::string &text) {
  if (accepted.field == &field && Fl::focus() == &field && accepted.typed == field.value() &&
      accepted.stored.value_or(text) == text) {
    accepted.stored = text;
    return;
  }
  field.value(text.c_str());
  // FLTK puts the caret at the end, which scrolls a long text there.
  if (&field == json) field.insert_position(0);
}

void LinuxAutomationEditor::Impl::fill_node(const AutomationNodeFields &fields) {
  fill(*rule_id, fields.rule_id);
  event->value(fields.event_index);
  fill(*source, fields.source_filter);
  fill(*priority, fields.priority);
  action->value(fields.action_kind_index);
  fill(*target, fields.target);
  fill(*value, fields.value);
  repeating->value(fields.repeating);
}

void LinuxAutomationEditor::Impl::apply_empty_state(AutomationList &list,
                                                    const EditorEmptyState *copy) {
  list.set_empty_state(copy != nullptr && list.size() == 0 ? copy : nullptr);
}

void LinuxAutomationEditor::Impl::show_rule(const std::optional<core::AutomationProfile> &graph) {
  if (adding()) {
    // A new sentence is not in the graph; only its lists follow the profile.
    fill_node({});
    fields_reason->hide();
    as_fields->hide();
    render_sentence();
    show_sentence(true);
    return;
  }
  fill_node(graph ? automation_node_fields(*graph, selection) : AutomationNodeFields{});
  std::optional<SimpleFormResult> recognized;
  if (selection.rule >= 0)
    recognized =
        recognize_simple_rule(graph->automations[static_cast<std::size_t>(selection.automation)]
                                  .rules[static_cast<std::size_t>(selection.rule)]);
  const auto *simple = recognized ? std::get_if<SimpleForm>(&*recognized) : nullptr;
  const auto *reason = recognized ? std::get_if<NotSimple>(&*recognized) : nullptr;
  if (reason != nullptr) {
    fields_reason->copy_label(std::string(not_simple_text(*reason)).c_str());
    fields_reason->show();
  } else {
    fields_reason->hide();
  }
  for (auto &[blank, options] : blanks)
    if (!options.empty() && options.front().id.empty()) options.clear(); // refill without it
  if (simple != nullptr) {
    as_fields->show();
    load_sentence(*simple);
  } else {
    as_fields->hide();
  }
  show_sentence(simple != nullptr && !as_fields->value());
}

void LinuxAutomationEditor::Impl::refresh() {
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
    if (pending == Pending::none) drop_pending(); // an untouched sentence for the old profile
  }
  const auto &graph = document.automation();
  // Pending fields belong to one rule, wherever a newer change moved it.
  selection = pending == Pending::basic || adding() ? locate_pending(pending_base, graph)
                                                    : clamp_selection(graph, selection);
  if (adding() && pending == Pending::none) {
    pending_base.graph = graph;
    pending_base.selection = selection;
  }
  if (pending != Pending::basic && !adding() && selection.automation < 0 && graph &&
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
    show_rule(graph);
  } else {
    // These two need no Apply, so they must show what counts now.
    auto typed = typed_fields();
    follow_automation_fields(pending_base, typed, graph);
    if (typed.name != name->value()) fill(*name, typed.name);
    enabled->value(typed.enabled);
    if (as_sentence) render_sentence(); // its lists follow the profile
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
  static constexpr EditorEmptyState new_automation{
      "No rules or actions", "Fill in the sentence and press Apply properties."};
  static constexpr EditorEmptyState no_rules{"No rules or actions",
                                             "Choose a node and press Add node."};
  apply_empty_state(*automations, blocked ? &unavailable : &no_automations);
  apply_empty_state(*nodes, blocked                    ? &unavailable
                            : adding()                 ? &new_automation
                            : selection.automation < 0 ? &no_selection
                                                       : &no_rules);
  // Unfinished text is no simulator failure until the simulator is shown.
  if (pending == Pending::none || current_view == 1) sync_simulator();
  show_view();
}

void LinuxAutomationEditor::Impl::message(const StatusKind kind, const std::string &text,
                                          const StatusVoice voice) {
  app.report(kind, text, voice);
}
} // namespace layerc::editor
