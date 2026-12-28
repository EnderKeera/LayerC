#include "automation_editor_impl.hpp"
#include "prompt_dialog.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Hold_Browser.H>

#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <variant>

namespace layerc::editor {
namespace core = layerc::core;

bool LinuxAutomationEditor::Impl::edit_graph(
    const std::function<AutomationEditResult(std::optional<core::AutomationProfile> &)> &edit,
    const bool repair) {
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
  if (adding()) drop_pending(); // only now: a refusal above leaves the sentence open
  selection = next;
  refresh();
  message(StatusKind::information, "Automation changed. " + app.edit_status(), StatusVoice::silent);
  return true;
}

void LinuxAutomationEditor::Impl::handle(Fl_Widget *widget) {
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
  if (handle_sentence(widget)) return;
  if (widget == create &&
      static_cast<AutomationPreset>(preset->value()) == AutomationPreset::input_cooldown) {
    // The key is the user's to choose, so this preset is a sentence to finish.
    if (!settle_pending()) return;
    const auto &cooldowns = app.session.document().profile().cooldowns;
    start_sentence(
        {InputPressedTrigger{},
         TriggerCooldownAction{cooldowns.empty() ? std::string{} : cooldowns.front().id}},
        "Input cooldown", -1);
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
    if (!confirm_prompt(
            nullptr, "Remove automation",
            widget == remove ? "Remove this automation?" : "Remove this rule or action?", "Remove"))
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
        chosen < 0 || (widget == automations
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
    if (adding()) drop_pending(); // a new sentence that nobody touched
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
    if (widget == apply && adding() && pending == Pending::none) set_pending(Pending::basic);
    if (apply_requested()) message(StatusKind::success, "Automation applied. " + app.edit_status());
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
    if (index < 0 || static_cast<std::size_t>(index) >= core::automation_event_kinds.size()) return;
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
} // namespace layerc::editor
