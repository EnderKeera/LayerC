#include "automation_editor_impl.hpp"
#include "editor_file_chooser.hpp"
#include "prompt_dialog.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>

#include <chrono>
#include <string>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace core = layerc::core;

void LinuxAutomationEditor::Impl::stop_live(const std::string &status) {
  Fl::remove_timeout(trace_tick, this);
  trace_timer.cancel();
  trace_enabled->value(0);
  trace_client.reset(); // owned, joined worker; unsubscribes or lease expires
  show_recording();
  trace_state->value(status.c_str());
  trace_state->redraw();
}

void LinuxAutomationEditor::Impl::show_recording() {
  if (auto *window = page->window())
    window->copy_label(trace_client ? recording_caption : window_caption);
}

void LinuxAutomationEditor::Impl::record_root(const core::AutomationEvent &root) {
  if (!trace_client) trace.record(root);
}

void LinuxAutomationEditor::Impl::suspend() {
  stop();
  stop_live();
}

void LinuxAutomationEditor::Impl::trace_tick(void *data) {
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

void LinuxAutomationEditor::Impl::trace_file(bool save) {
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
} // namespace layerc::editor
