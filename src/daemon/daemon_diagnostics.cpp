#include "daemon_app.hpp"
#include "capture_diagnostics.hpp"

#include "layerc/platform/text.hpp"
#include "layerc/platform/win32_error.hpp"
#include "layerc/platform/win32_handle.hpp"
#include "layerc/core/panel_presentation.hpp"
#include "layerc/runtime/diagnostics.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>

#include <psapi.h>
#include <tlhelp32.h>

namespace layerc::daemon {
namespace {

std::uint64_t file_time_value(const FILETIME value) noexcept {
  return (static_cast<std::uint64_t>(value.dwHighDateTime) << 32U) | value.dwLowDateTime;
}

std::uint32_t process_thread_count() noexcept {
  const layerc::platform::OwnedHandle owned_snapshot(
      CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
  if (!owned_snapshot.valid()) return 0;
  const HANDLE snapshot = owned_snapshot.get();
  THREADENTRY32 entry{};
  entry.dwSize = sizeof(entry);
  std::uint32_t count{};
  if (Thread32First(snapshot, &entry) != FALSE) {
    do {
      if (entry.th32OwnerProcessID == GetCurrentProcessId()) ++count;
      entry.dwSize = sizeof(THREADENTRY32);
    } while (Thread32Next(snapshot, &entry) != FALSE);
  }
  return count;
}

} // namespace

std::string DaemonApp::runtime_diagnostics_json() const {
  PROCESS_MEMORY_COUNTERS_EX memory{};
  memory.cb = sizeof(memory);
  const bool have_memory =
      GetProcessMemoryInfo(GetCurrentProcess(),
                           reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory),
                           sizeof(memory)) != FALSE;
  DWORD handles{};
  (void)GetProcessHandleCount(GetCurrentProcess(), &handles);
  FILETIME created{}, exited{}, kernel{}, user{};
  const bool have_times =
      GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user) != FALSE;

  layerc::runtime::RuntimeDiagnostics diagnostics;
  diagnostics.process = {
      .pid = GetCurrentProcessId(),
      .private_bytes = have_memory ? memory.PrivateUsage : 0,
      .working_set_bytes = have_memory ? memory.WorkingSetSize : 0,
      .handles = handles,
      .threads = process_thread_count(),
      .kernel_time_100ns = have_times ? file_time_value(kernel) : 0,
      .user_time_100ns = have_times ? file_time_value(user) : 0,
  };
  const auto services = runtime_kernel_.services().all_stats();
  diagnostics.services.assign(services.begin(), services.end());
  if (!cues_.active())
    std::erase_if(diagnostics.services,
                  [](const auto &row) { return row.capability == runtime::Capability::sound; });
  else
    diagnostics.services[static_cast<std::size_t>(runtime::Capability::sound)].last_error =
        cues_.fault();
  // The owner knows its current state: a refused timer or registration can
  // recover between reconciles, or outlast the last consumer.
  diagnostics.services[static_cast<std::size_t>(layerc::runtime::Capability::input)].last_error =
      input_runtime_.fault();
  if (session_state_unknown_ && !session_notification_) {
    auto &error =
        diagnostics.services[static_cast<std::size_t>(runtime::Capability::input)].last_error;
    if (!error.empty()) error += "; ";
    error += "Windows refused lock notifications, so key and button rows stay unlit; retrying";
  }
  diagnostics.gamebar = {
      .connected = companion_host_.connected(),
      .last_error = layerc::platform::wide_to_utf8(companion_host_.last_error()),
  };
  diagnostics.settings = {
      .capture_exclusion = overlay_runtime_.capture_exclusion(),
      .visual_recognition = visual_capture_runtime_.recognition_enabled(),
      .last_error = session_coordinator_.settings_error(),
  };
  if (scan_timer_.error() != ERROR_SUCCESS) {
    auto &error = diagnostics.settings.last_error;
    if (!error.empty()) error += "; ";
    error +=
        "store scan timer could not start: " +
        layerc::platform::wide_to_utf8(layerc::platform::windows_error_text(scan_timer_.error()));
  }
  diagnostics.aggregate_resources = runtime_kernel_.services().aggregate_resources();

  const HWND foreground = GetAncestor(GetForegroundWindow(), GA_ROOT);
  diagnostics.sessions.reserve(session_registry_.sessions.size());
  for (const auto &entry : session_registry_.sessions) {
    const auto &session = *entry;
    diagnostics.sessions.push_back({
        .profile_id = session.automation.profile().id,
        .source_key = session.source_key,
        .window = reinterpret_cast<std::uintptr_t>(session.game_window),
        .foreground = session.game_window != nullptr && session.game_window == foreground,
        .overlay_windows = static_cast<std::uint32_t>(session.overlays.window_count()),
        .last_input_match = session.last_input_match,
    });
    std::optional<layerc::core::AutomationRuntimeSnapshot> snapshot;
    if (session.automation.runtime()) snapshot = session.automation.runtime()->snapshot();
    const auto *automation =
        snapshot ? &*snapshot
                 : (session.presentation_defaults ? &*session.presentation_defaults : nullptr);
    auto lines = layerc::core::overlay_item_diagnostics(session.automation.profile(), automation,
                                                        layerc::core::MonotonicClock::now());
    diagnostics.overlay_faults.insert(diagnostics.overlay_faults.end(),
                                      std::make_move_iterator(lines.begin()),
                                      std::make_move_iterator(lines.end()));
  }
  for (const auto &attachment : session_registry_.attachments.all())
    diagnostics.attachments.push_back({.profile_id = attachment.profile_id,
                                       .source_key = attachment.profile_key,
                                       .window = attachment.target.window,
                                       .pid = attachment.target.pid});
  diagnostics.automation_faults = automation_runtime_host_.persistence().diagnostics();
  for (const auto &entry : session_registry_.sessions) {
    const auto source =
        std::ranges::find(session_registry_.sources, entry->source_key, &ProfileSource::key);
    const auto label = source == session_registry_.sources.end()
                           ? entry->source_key
                           : layerc::platform::path_for_display(source->path);
    for (auto &line : entry->automation.health().lines(label))
      diagnostics.automation_faults.push_back(std::move(line));
  }
  diagnostics.helpers.reserve(visual_capture_runtime_.captures().size());
  diagnostics.captures.reserve(visual_capture_runtime_.captures().size());
  for (const auto &[window, worker] : visual_capture_runtime_.captures()) {
    if (worker == nullptr) continue;
    const auto status = worker->status();
    append_capture_diagnostics(diagnostics, {.window = reinterpret_cast<std::uintptr_t>(window),
                                             .runtime = worker->runtime(),
                                             .health = status.capture_health});
    if (worker->runtime() != layerc::core::VisualRuntime::isolated) continue;
    diagnostics.helpers.push_back({
        .window = reinterpret_cast<std::uintptr_t>(window),
        .pid = status.helper_process_id,
        .running = status.running,
        .quarantined = status.quarantined,
        .fault_count = status.fault_count,
        .last_error = status.last_error,
    });
  }
  return layerc::runtime::serialize_runtime_diagnostics_json(diagnostics);
}

} // namespace layerc::daemon
