// The Runtime Diagnostics text, the same on both platforms.
#include "runtime_diagnostics_view.hpp"
#include "test_support.hpp"

#include "layerc/runtime/diagnostics.hpp"

#include <algorithm>
#include <string>
#include <string_view>

namespace {
using layerc::test::expect;
namespace runtime = layerc::runtime;

bool has_line(const layerc::editor::RuntimeDiagnosticsView &view, const std::string &text) {
  return std::ranges::any_of(
      view.lines, [&](const std::string &line) { return line.find(text) != std::string::npos; });
}

void summary_states() {
  using layerc::editor::runtime_diagnostics_view;
  using enum layerc::editor::StatusKind;
  const auto offline = runtime_diagnostics_view("", false, false);
  expect(offline.lines.size() == 4 && offline.lines[0] == "Connection: LayerD disconnected" &&
             offline.lines[3] == "Last error: LayerD is unavailable",
         "no snapshot keeps the four-line summary and names the unavailable daemon");
  expect(offline.summary[0].kind == failure &&
             std::string_view(offline.summary[0].status) == "Not connected." &&
             offline.summary[1].unavailable && offline.summary[2].unavailable &&
             offline.summary[3].text == "LayerD is unavailable",
         "offline rows carry a failure kind, a status word and explicit unavailable values");
  const auto pending = runtime_diagnostics_view("", true, false);
  expect(pending.lines[0] == "Connection: LayerD connected; authentication pending" &&
             pending.lines[1] == "Active profile: Unavailable" &&
             pending.summary[0].kind == information,
         "an unauthenticated connection reports pending authentication");
  const auto waiting = runtime_diagnostics_view("", true, true);
  expect(waiting.lines[1] == "Active profile: Waiting for snapshot" &&
             waiting.lines[3] == "Last error: No diagnostics snapshot received" &&
             waiting.summary[0].kind == success && waiting.summary[1].unavailable,
         "an authenticated connection without a snapshot waits for one");
  const auto invalid = runtime_diagnostics_view("{}", true, true);
  expect(invalid.lines.size() == 4 &&
             invalid.lines[3].starts_with("Last error: Invalid diagnostics snapshot (") &&
             invalid.summary[3].text.starts_with("Invalid diagnostics snapshot ("),
         "an invalid snapshot is reported, never detailed");
}

void windows_summary_and_linux_details() {
  runtime::RuntimeDiagnostics diagnostics;
  diagnostics.process.pid = 42;
  diagnostics.process.working_set_bytes = 12U * 1024U * 1024U;
  diagnostics.sessions.push_back(
      {.profile_id = "background", .source_key = {}, .window = 0x10, .last_input_match = {}});
  diagnostics.sessions.push_back({.profile_id = "fixture",
                                  .source_key = {},
                                  .window = 0x2a,
                                  .foreground = true,
                                  .overlay_windows = 1,
                                  .last_input_match = "dash"});
  auto &overlay = diagnostics.services.emplace_back();
  overlay.capability = runtime::Capability::overlay;
  overlay.state = runtime::ServiceState::active;
  overlay.consumers = 1;
  overlay.last_error = "overlay lost";
  diagnostics.automation_faults.push_back("checkpoint failed");
  diagnostics.overlay_faults.push_back(
      "profile typed, panel main, item future: unsupported item kind (preserved; not rendered)");
  runtime::LinuxStatusSnapshot linux_status;
  linux_status.x11.connected = true;
  linux_status.x11.xi2 = {.available = true, .major = 2, .minor = 4};
  linux_status.capabilities.push_back({.capability = runtime::Capability::visual,
                                       .availability = runtime::CapabilityAvailability::degraded,
                                       .reasons = {"profile_invalid"},
                                       .diagnostics = {"bad region"}});
  linux_status.sessions = diagnostics.sessions;
  const auto json = runtime::serialize_linux_status_json(diagnostics, linux_status);

  const auto summary = layerc::editor::runtime_diagnostics_view(json, true, true);
  expect(summary.lines.size() > 4 && summary.lines[1] == "Active profile: fixture" &&
             summary.lines[2] == "Isolated visual worker: Not active" &&
             summary.lines[3] == "Last error: overlay lost" && !summary.retry_visual &&
             summary.summary[1].text == "fixture" && summary.summary[3].text == "overlay lost",
         "the summary picks the foreground session and the first reported error");
  expect(has_line(summary, "process 42") && has_line(summary, "resident 12.0 MiB") &&
             has_line(summary, "X11: connected") && has_line(summary, "XI2 2.4") &&
             has_line(summary, "visual: degraded (profile_invalid; bad region)") &&
             has_line(summary, "overlay: active, 1 consumer, 0 faults; last error: overlay lost") &&
             has_line(summary,
                      "fixture on window 0x2a, foreground, 1 overlay window; last input: dash") &&
             has_line(summary, "checkpoint failed") &&
             has_line(summary, "Overlay item diagnostics:") &&
             has_line(summary, "  profile typed, panel main, item future: unsupported item kind"),
         "details list process, X11, capability, service, session and automation state");
  expect(!has_line(summary, "Attached for this session:"), "no attachment adds no section");
  auto attached = diagnostics;
  attached.attachments.push_back(
      {.profile_id = "fixture", .source_key = {}, .window = 0x2a, .pid = 7});
  const auto attached_view = layerc::editor::runtime_diagnostics_view(
      runtime::serialize_runtime_diagnostics_json(attached), true, true);
  expect(has_line(attached_view, "Attached for this session:") &&
             has_line(attached_view, "  fixture on window 0x2a, process 7"),
         "details name each attached profile, window and process");
  expect(!has_line(summary, "Display:"), "a V2.6 snapshot without display rows adds none");

  runtime::DisplayStatusSnapshot display;
  display.session = runtime::DisplaySession::wayland;
  display.compositor = runtime::DisplayCompositor::wlroots;
  display.desktop = "sway";
  display.providers.windows = {
      "x11_ewmh", runtime::DisplayProviderState::degraded, {"xwayland_windows_only"}};
  display.providers.monitors = {"wayland_output", runtime::DisplayProviderState::active, {}};
  display.providers.capture = {
      "portal_screencast", runtime::DisplayProviderState::not_built, {"pipewire_not_built"}};
  linux_status.display = display;
  const auto wayland = layerc::editor::runtime_diagnostics_view(
      runtime::serialize_linux_status_json(diagnostics, linux_status), true, true);
  expect(has_line(wayland, "Display: wayland session, compositor wlroots, desktop sway") &&
             has_line(wayland, "  windows: x11_ewmh: degraded (xwayland_windows_only)") &&
             has_line(wayland, "  monitors: wayland_output: active") &&
             has_line(wayland, "  capture: portal_screencast: not_built (pipewire_not_built)"),
         "details name the display session and every provider with its state and reasons");
}
void worker_states_and_error_precedence() {
  using layerc::editor::runtime_diagnostics_view;
  using layerc::editor::StatusKind;
  using enum StatusKind;
  const auto view = [](const runtime::RuntimeDiagnostics &value) {
    return runtime_diagnostics_view(runtime::serialize_runtime_diagnostics_json(value), true, true);
  };
  runtime::RuntimeDiagnostics diagnostics;
  diagnostics.settings.last_error = "settings";
  expect(view(diagnostics).lines[3] == "Last error: settings",
         "settings errors are the last fallback");
  diagnostics.gamebar.last_error = "gamebar";
  expect(view(diagnostics).lines[3] == "Last error: gamebar", "Game Bar errors precede settings");
  auto &service = diagnostics.services.emplace_back();
  service.capability = runtime::Capability::visual;
  service.last_error = "service";
  expect(view(diagnostics).lines[3] == "Last error: service", "service errors precede Game Bar");
  diagnostics.overlay_faults = {"profile typed, panel main, item gone: missing source"};
  expect(view(diagnostics).lines[3] == "Last error: service",
         "an overlay item warning never overrides a service error");
  diagnostics.services.clear();
  diagnostics.gamebar.last_error.clear();
  diagnostics.settings.last_error.clear();
  expect(view(diagnostics).lines[3] ==
             "Last error: profile typed, panel main, item gone: missing source",
         "an overlay item warning is the compact last error when nothing else reports");
  diagnostics.helpers = {{.window = 1, .running = true, .last_error = {}},
                         {.window = 2, .running = true, .last_error = {}}};
  const auto worker = [&](std::string_view legacy, StatusKind kind) {
    const auto result = view(diagnostics);
    return result.lines[2] == legacy && result.summary[2].kind == kind;
  };
  expect(worker("Isolated visual worker: Running (2)", success), "all helpers running");
  diagnostics.helpers[1].running = false;
  expect(worker("Isolated visual worker: Degraded (1 of 2 running)", warning), "partially running");
  diagnostics.helpers[0].running = false;
  expect(worker("Isolated visual worker: Stopped (2)", failure), "no helper running");
  diagnostics.helpers[1].quarantined = true;
  diagnostics.helpers[1].last_error = "helper";
  const auto quarantined = view(diagnostics);
  expect(quarantined.lines[2] == "Isolated visual worker: Quarantined (1 of 2)" &&
             quarantined.lines[3] == "Last error: helper" && quarantined.retry_visual &&
             quarantined.summary[2].kind == warning && quarantined.summary[3].text == "helper",
         "a quarantined helper offers retry and its error takes precedence");
  diagnostics.helpers.clear();
  expect(!view(diagnostics).retry_visual, "nothing to retry without a fault");
  diagnostics.captures.emplace_back().health.availability =
      layerc::core::CaptureAvailability::unavailable;
  expect(view(diagnostics).retry_visual, "an unavailable capture offers retry");
  diagnostics.captures.back().health.availability = layerc::core::CaptureAvailability::available;
  expect(!view(diagnostics).retry_visual, "a working capture has nothing to retry");
}
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(summary_states),
                 LAYERC_TEST_CASE(windows_summary_and_linux_details),
                 LAYERC_TEST_CASE(worker_states_and_error_precedence))
