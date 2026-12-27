#include "runtime_diagnostics_view.hpp"

#include "layerc/runtime/diagnostics.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace {
namespace runtime = layerc::runtime;

// First non-empty last_error among items, or empty when none reported one.
template <typename Items>
std::string first_last_error(const Items &items) {
  const auto found =
      std::ranges::find_if(items, [](const auto &item) { return !item.last_error.empty(); });
  return found == std::ranges::end(items) ? std::string{} : found->last_error;
}

std::string mebibytes(const std::uint64_t bytes) {
  // Quotient and remainder separately: no intermediate can overflow.
  constexpr std::uint64_t mib = 1024U * 1024U;
  auto whole = bytes / mib;
  auto tenths = ((bytes % mib) * 10U + mib / 2U) / mib;
  if (tenths == 10U) {
    ++whole;
    tenths = 0U;
  }
  return std::to_string(whole) + "." + std::to_string(tenths) + " MiB";
}

std::string hex(std::uint64_t value) {
  static constexpr char digits[] = "0123456789abcdef";
  std::string text;
  do {
    text.insert(text.begin(), digits[value & 0xFU]);
    value >>= 4U;
  } while (value != 0U);
  return "0x" + text;
}

std::string extension(const std::string_view name, const runtime::X11ExtensionStatus &status) {
  std::string text(name);
  if (!status.available)
    return text + " unavailable" + (status.reason ? " (" + *status.reason + ")" : "");
  return text + " " + std::to_string(status.major) + "." + std::to_string(status.minor);
}

void append_details(std::vector<std::string> &lines,
                    const runtime::RuntimeDiagnostics &diagnostics) {
  const auto &process = diagnostics.process;
  lines.push_back("");
  lines.push_back("LayerD " + diagnostics.package_version + ", diagnostics schema " +
                  std::to_string(diagnostics.schema_version) + ", process " +
                  std::to_string(process.pid));
  lines.push_back("Memory: private " + mebibytes(process.private_bytes) + ", resident " +
                  mebibytes(process.working_set_bytes) + "; threads " +
                  std::to_string(process.threads));
  if (diagnostics.linux_extension) {
    const auto &x11 = diagnostics.linux_extension->x11;
    lines.push_back("");
    lines.push_back(x11.connected
                        ? "X11: connected"
                        : "X11: unavailable" + (x11.reason.empty() ? "" : " (" + x11.reason + ")"));
    if (x11.connected) {
      lines.push_back("  " + extension("XI2", x11.xi2) + "; " + extension("Shape", x11.shape) +
                      "; " + extension("RandR", x11.randr));
      lines.push_back("  " + extension("Composite", x11.composite) + "; " +
                      extension("Damage", x11.damage) + "; " + extension("XFixes", x11.xfixes) +
                      "; EWMH " + (x11.ewmh ? "available" : "unavailable"));
    }
    lines.push_back("Capabilities:");
    for (const auto &capability : diagnostics.linux_extension->capabilities) {
      std::string line = "  " + std::string(runtime::capability_name(capability.capability)) +
                         ": " + std::string(runtime::availability_name(capability.availability));
      std::string reasons;
      for (const auto *list : {&capability.reasons, &capability.diagnostics})
        for (const auto &reason : *list) reasons += (reasons.empty() ? "" : "; ") + reason;
      lines.push_back(reasons.empty() ? line : line + " (" + reasons + ")");
    }
    if (const auto &display = diagnostics.linux_extension->display) {
      lines.push_back("Display: " + display_session_text(*display));
      const auto &providers = display->providers;
      for (const auto &[name, provider] :
           {std::pair{"windows", &providers.windows}, std::pair{"monitors", &providers.monitors},
            std::pair{"input", &providers.input}, std::pair{"overlay", &providers.overlay},
            std::pair{"capture", &providers.capture}})
        lines.push_back(std::string("  ") + name + ": " + display_provider_text(*provider));
    }
  }
  lines.push_back("");
  lines.push_back("Services:");
  if (diagnostics.services.empty()) lines.push_back("  None registered");
  for (const auto &service : diagnostics.services) {
    std::string line = "  " + std::string(runtime::capability_name(service.capability)) + ": " +
                       std::string(runtime::service_state_name(service.state)) + ", " +
                       std::to_string(service.consumers) + " consumer" +
                       (service.consumers == 1U ? "" : "s") + ", " +
                       std::to_string(service.fault_count) + " fault" +
                       (service.fault_count == 1U ? "" : "s");
    if (!service.last_error.empty()) line += "; last error: " + service.last_error;
    lines.push_back(std::move(line));
  }
  lines.push_back("Sessions:");
  if (diagnostics.sessions.empty()) lines.push_back("  None");
  for (const auto &session : diagnostics.sessions) {
    std::string line = "  " + session.profile_id + " on window " + hex(session.window) +
                       (session.foreground ? ", foreground" : ", background") + ", " +
                       std::to_string(session.overlay_windows) + " overlay window" +
                       (session.overlay_windows == 1U ? "" : "s");
    if (!session.last_input_match.empty()) line += "; last input: " + session.last_input_match;
    lines.push_back(std::move(line));
  }
  if (!diagnostics.attachments.empty()) {
    lines.push_back("Attached for this session:");
    for (const auto &attachment : diagnostics.attachments)
      lines.push_back("  " + attachment.profile_id + " on window " + hex(attachment.window) +
                      ", process " + std::to_string(attachment.pid));
  }
  lines.push_back("Automation faults:");
  if (diagnostics.automation_faults.empty()) lines.push_back("  None");
  for (const auto &fault : diagnostics.automation_faults) lines.push_back("  " + fault);
  if (!diagnostics.overlay_faults.empty()) {
    lines.push_back("Overlay item diagnostics:");
    for (const auto &fault : diagnostics.overlay_faults) lines.push_back("  " + fault);
  }
}
} // namespace

RuntimeDiagnosticsView runtime_diagnostics_view(const std::string_view source, const bool connected,
                                                const bool authenticated) {
  RuntimeDiagnosticsView view{};
  auto &[connection, profile, visual, error] = view.summary;
  connection = !connected ? RuntimeDiagnosticsRow{"LayerD", StatusKind::failure, "Not connected.",
                                                  "Start LayerC to run LayerD, then refresh."}
               : !authenticated ? RuntimeDiagnosticsRow{"LayerD", StatusKind::information,
                                                        "Connected.", "Authentication pending."}
                                : RuntimeDiagnosticsRow{"LayerD", StatusKind::success, "Connected",
                                                        "and authenticated."};
  view.lines.push_back(!connected       ? "Connection: LayerD disconnected"
                       : !authenticated ? "Connection: LayerD connected; authentication pending"
                                        : "Connection: LayerD connected and authenticated");
  profile.label = "Active profile";
  visual.label = "Visual worker";
  error.label = "Last error";

  const auto unavailable = [&](const char *legacy_state, std::string reason) {
    profile.text = visual.text = "Unavailable";
    profile.unavailable = visual.unavailable = true;
    error.text = std::move(reason);
    view.lines.push_back(std::string("Active profile: ") + legacy_state);
    view.lines.push_back(std::string("Isolated visual worker: ") + legacy_state);
    view.lines.push_back("Last error: " + error.text);
  };
  if (source.empty()) {
    const bool waiting = connected && authenticated;
    unavailable(waiting ? "Waiting for snapshot" : "Unavailable",
                waiting ? "No diagnostics snapshot received" : "LayerD is unavailable");
    return view;
  }

  const auto parsed = runtime::parse_runtime_diagnostics_json(source);
  const auto *diagnostics = std::get_if<runtime::RuntimeDiagnostics>(&parsed);
  if (diagnostics == nullptr) {
    unavailable("Unavailable", "Invalid diagnostics snapshot (" +
                                   std::get<core::json::FieldError>(parsed).describe() + ")");
    return view;
  }

  std::string profile_id;
  for (const auto &session : diagnostics->sessions) {
    if (profile_id.empty() || session.foreground) profile_id = session.profile_id;
    if (session.foreground) break;
  }
  profile.text = profile_id.empty() ? "None" : std::move(profile_id);
  view.lines.push_back("Active profile: " + profile.text);

  const auto helper_count = diagnostics->helpers.size();
  const auto running_count = static_cast<std::size_t>(
      std::ranges::count(diagnostics->helpers, true, &runtime::HelperDiagnostics::running));
  const auto quarantined_count = static_cast<std::size_t>(
      std::ranges::count(diagnostics->helpers, true, &runtime::HelperDiagnostics::quarantined));
  // Retry also restarts a capture that lost its backend without waiting for
  // the automatic attempt.
  view.retry_visual =
      quarantined_count != 0U ||
      std::ranges::any_of(diagnostics->captures, [](const auto &capture) {
        return capture.health.availability == core::CaptureAvailability::unavailable;
      });
  if (helper_count == 0U) {
    visual.text = "Not active";
  } else if (quarantined_count != 0U) {
    visual.kind = StatusKind::warning;
    visual.status = "Quarantined";
    visual.text =
        "(" + std::to_string(quarantined_count) + " of " + std::to_string(helper_count) + ")";
  } else if (running_count == helper_count) {
    visual.kind = StatusKind::success;
    visual.status = "Running";
    visual.text = "(" + std::to_string(helper_count) + ")";
  } else if (running_count == 0U) {
    visual.kind = StatusKind::failure;
    visual.status = "Stopped";
    visual.text = "(" + std::to_string(helper_count) + ")";
  } else {
    visual.kind = StatusKind::warning;
    visual.status = "Degraded";
    visual.text =
        "(" + std::to_string(running_count) + " of " + std::to_string(helper_count) + " running)";
  }
  view.lines.push_back(visual.status ? std::string("Isolated visual worker: ") + visual.status +
                                           " " + visual.text
                                     : "Isolated visual worker: " + visual.text);

  std::string last_error = first_last_error(diagnostics->helpers);
  if (last_error.empty()) last_error = first_last_error(diagnostics->services);
  if (last_error.empty()) last_error = diagnostics->gamebar.last_error;
  if (last_error.empty()) last_error = diagnostics->settings.last_error;
  if (last_error.empty() && !diagnostics->overlay_faults.empty())
    last_error = diagnostics->overlay_faults.front();
  error.text = last_error.empty() ? "None reported" : std::move(last_error);
  view.lines.push_back("Last error: " + error.text);
  append_details(view.lines, *diagnostics);
  return view;
}

std::string display_session_text(const runtime::DisplayStatusSnapshot &display) {
  using core::enum_wire_name;
  std::string text =
      std::string(enum_wire_name(runtime::display_session_wire, display.session).value_or("none")) +
      " session, compositor " +
      std::string(
          enum_wire_name(runtime::display_compositor_wire, display.compositor).value_or("unknown"));
  if (!display.desktop.empty()) text += ", desktop " + display.desktop;
  if (display.override_backend != runtime::DisplayBackend::auto_detect)
    text += ", override " +
            std::string(enum_wire_name(runtime::display_backend_wire, display.override_backend)
                            .value_or("invalid"));
  for (const auto &reason : display.reasons) text += "; " + reason;
  return text;
}

std::string display_provider_text(const runtime::DisplayProviderStatus &provider) {
  std::string text =
      provider.name + ": " +
      std::string(core::enum_wire_name(runtime::display_provider_state_wire, provider.state)
                      .value_or("unavailable"));
  std::string reasons;
  for (const auto &reason : provider.reasons) reasons += (reasons.empty() ? "" : ", ") + reason;
  return reasons.empty() ? text : text + " (" + reasons + ")";
}

} // namespace layerc::editor
