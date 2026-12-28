#include "automation_editor_impl.hpp"
#include "prompt_dialog.hpp"

#include <FL/Fl.H>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace core = layerc::core;

void LinuxAutomationEditor::Impl::set_pending(const Pending next) {
  stop();
  if (pending == Pending::none)
    pending_base = {app.session.document().automation(), selection,
                    next == Pending::basic ? std::move(pending_base.added) : std::nullopt};
  pending = next;
  app.module_fields_changed(true);
  show_pending_validation();
  if (update_availability() && relayout) relayout();
}

void LinuxAutomationEditor::Impl::drop_pending() {
  pending = Pending::none;
  pending_base = {};
  accepted = {};
}

std::optional<std::string>
LinuxAutomationEditor::Impl::compose_pending(const core::GameProfile &profile,
                                             std::optional<core::AutomationProfile> &graph,
                                             JsonErrorLocation &json_error) const {
  if (pending == Pending::none) return std::nullopt;
  if (pending == Pending::json)
    return replace_with_pending_json(graph, pending_base, profile, json->value(), json_error);
  if (auto refusal = merge_typed(profile, graph)) return refusal;
  if (auto error = validate_automation_graph(*graph, profile); !error.empty()) return error;
  return std::nullopt;
}

std::optional<std::string>
LinuxAutomationEditor::Impl::merge_typed(const core::GameProfile &profile,
                                         std::optional<core::AutomationProfile> &graph,
                                         AutomationSelection *where) const {
  if (adding()) {
    auto added = add_pending_rule(graph, pending_base, profile, typed_fields());
    if (auto *refusal = std::get_if<std::string>(&added)) return std::move(*refusal);
    if (where != nullptr) *where = std::get<AutomationSelection>(added);
    return std::nullopt;
  }
  // Before the merge, which can give the rule another id but not another place.
  if (where != nullptr) *where = locate_pending(pending_base, graph);
  return merge_pending_fields(graph, pending_base, typed_fields());
}

AutomationPendingFields LinuxAutomationEditor::Impl::typed_fields() const {
  AutomationPendingFields typed{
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
               .advanced_value = std::string_view(value->value()) == advanced_expression_text},
      .sentence = std::nullopt,
      .sentence_problem = std::nullopt};
  if (as_sentence) typed.sentence = typed_form(typed.sentence_problem);
  return typed;
}

void LinuxAutomationEditor::Impl::commit_automation_fields() {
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
    selection = now;
    if (node_fields_pending({graph, now, std::nullopt}, typed)) show_rule(graph);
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

void LinuxAutomationEditor::Impl::show_pending_validation() {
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

void LinuxAutomationEditor::Impl::show_json_error(JsonErrorLocation location) {
  last_json_error = std::move(location);
  validation->value(((pending != Pending::none ? "Pending JSON is invalid and not applied: "
                                               : "Invalid automation JSON: ") +
                     last_json_error.message)
                        .c_str());
}

bool LinuxAutomationEditor::Impl::select_json_error() {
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

bool LinuxAutomationEditor::Impl::apply_requested() { return app.apply_fields(false, true); }

void LinuxAutomationEditor::Impl::discard() {
  drop_pending();
  refresh();
  app.module_fields_changed(false);
}

bool LinuxAutomationEditor::Impl::settle_pending() {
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

void LinuxAutomationEditor::Impl::accept_pending() {
  if (adding()) { // the new rule is its automation's last one
    const auto &graph = app.session.document().automation();
    selection = locate_pending(pending_base, graph);
    if (selection.automation < 0)
      selection.automation = static_cast<int>(graph->automations.size()) - 1;
    const auto &home = graph->automations[static_cast<std::size_t>(selection.automation)];
    selection.rule = static_cast<int>(home.rules.size()) - 1;
  }
  drop_pending();
  for (auto *field :
       std::initializer_list<Fl_Input *>{name, rule_id, source, priority, target, value, json,
                                         amount, set_number, set_time, panel_time, timer_time})
    if (Fl::focus() == field) accepted = {field, field->value(), std::nullopt};
}

void LinuxAutomationEditor::Impl::validate_json() {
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

std::string LinuxAutomationEditor::Impl::display_lines(std::string text) {
  std::erase(text, '\r');
  return text;
}

std::string LinuxAutomationEditor::Impl::current_graph_json() const {
  const auto &document = app.session.document();
  const auto &graph = document.automation();
  if (graph) return automation_graph_json(graph);
  // Assigned after construction: the aggregate has members without default
  // member initializers, so a brace form warns under -Wmissing-field-initializers.
  core::AutomationProfile empty;
  empty.profile_id = document.profile().id;
  return automation_graph_json(std::optional<core::AutomationProfile>(std::move(empty)));
}

void LinuxAutomationEditor::Impl::profile_changed() {
  if (pending == Pending::none) return;
  show_pending_validation();
  if (update_availability() && relayout) relayout();
  if (current_view == 1) sync_simulator();
}

std::optional<std::string>
LinuxAutomationEditor::Impl::read_pending(const core::GameProfile &profile,
                                          std::optional<core::AutomationProfile> &graph) {
  last_json_error = {};
  JsonErrorLocation where;
  auto refusal = compose_pending(profile, graph, where);
  if (!where.message.empty()) show_json_error(std::move(where));
  return refusal;
}
} // namespace layerc::editor
