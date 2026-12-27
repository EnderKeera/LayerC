#include "automation_editor_impl.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace core = layerc::core;

void LinuxAutomationEditor::Impl::stop() {
  playing = false;
  playback_timer.cancel();
  play->copy_label(play_label);
}

void LinuxAutomationEditor::Impl::describe() {
  app.redraw_preview();
  const auto text =
      simulator_fault.empty() ? simulator.describe(assertions->value()) : simulator_fault;
  state->value(text.c_str());
  place_state();
}

LinuxAutomationEditor::Impl::SimulatorSource LinuxAutomationEditor::Impl::simulator_source() const {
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

void LinuxAutomationEditor::Impl::rewind(const StatusVoice voice) {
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

void LinuxAutomationEditor::Impl::sync_simulator() {
  if (simulated_source != simulator_source() || !simulated_profile ||
      *simulated_profile != app.session.document().profile())
    rewind(StatusVoice::changed); // follows typing in the main window too
}

void LinuxAutomationEditor::Impl::clear_simulator() {
  trace.clear();
  simulator.clear();
  simulator_fault.clear();
  simulated_source.reset();
  simulated_profile.reset();
}

void LinuxAutomationEditor::Impl::tick() {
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
} // namespace layerc::editor
