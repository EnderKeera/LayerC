#include "daemon_link.hpp"
#include "status_kind.hpp"

#include "control_channel.hpp"
#include "runtime_diagnostics_view.hpp"
#include "platform/linux/display_backend.hpp"

#include "layerc/core/json.hpp"
#include "layerc/core/json_reader.hpp"
#include "layerc/core/session_attach.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/runtime/diagnostics.hpp"
#include "layerc/runtime/runtime_services.hpp"

#include <sys/stat.h>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <string_view>
#include <variant>

namespace layerc::editor {
namespace {

namespace control = layerc::platform;

// Only a successful inspection proving absence permits an offline-save
// classification. Permission/path errors must retain the transport failure.
bool daemon_socket_absent() {
  std::string warning;
  const auto path = control::control_socket_path(warning);
  if (!path) return false;
  struct stat status{};
  // lstat retains ENOTDIR and treats dangling/self-referential symlinks as
  // present malformed paths. exists() can normalize such faults to absence.
  if (::lstat(path->c_str(), &status) == 0) return false;
  return errno == ENOENT;
}

// The wire status says "the LayerC daemon ..." for compatibility; a person
// reads LayerD. Only an exact leading product/component name is replaced, so
// paths and user text pass through unchanged.
std::string display_status_error(const std::string &error) {
  std::string text = error;
  const std::size_t at = text.starts_with("the LayerC ") ? 4U
                         : text.starts_with("LayerC ")   ? 0U
                                                         : std::string::npos;
  if (at != std::string::npos && text.compare(at + 7U, 6U, "daemon") == 0 &&
      (text.size() == at + 13U || text[at + 13U] == ' ' || text[at + 13U] == ':'))
    text.replace(at, 13U, "LayerD");
  return text;
}

} // namespace

std::string DaemonStatus::summary() const {
  const std::string detail = display_status_error(error);
  if (!running) {
    const std::string text = socket_missing ? "LayerD is not running" : "LayerD status unavailable";
    return text + (detail.empty() ? "" : " (" + detail + ")");
  }
  std::string text = "LayerD " + (version.empty() ? std::string("running") : version);
  if (wayland_session()) {
    // X11 here is the XWayland connection LayerD may use for degraded paths.
    text += " \u2014 Wayland (" +
            std::string(layerc::core::enum_wire_name(layerc::runtime::display_compositor_wire,
                                                     display->compositor)
                            .value_or("unknown")) +
            "), XWayland ";
    text += x11_connected ? "connected" : "unavailable";
  } else {
    text += x11_connected ? " \u2014 X11 connected" : " \u2014 X11 unavailable";
  }
  if (!x11_connected && !x11_reason.empty()) text += " (" + x11_reason + ")";
  text += ", " + std::to_string(sessions) + (sessions == 1 ? " session" : " sessions");
  if (!detail.empty()) text += " (" + detail + ")";
  return text;
}

StatusKind DaemonStatus::kind() const noexcept {
  if (!running) return StatusKind::failure;
  if (!error.empty() || (!wayland_session() && !x11_connected)) return StatusKind::warning;
  for (const auto &capability : capabilities)
    if (capability.availability == layerc::runtime::CapabilityAvailability::degraded ||
        capability.availability == layerc::runtime::CapabilityAvailability::unavailable)
      return StatusKind::warning;
  return StatusKind::success;
}

bool DaemonStatus::wayland_session() const noexcept {
  return display && display->session == layerc::runtime::DisplaySession::wayland;
}

bool wayland_environment() {
  const char *type = std::getenv("XDG_SESSION_TYPE");
  return wayland_desktop(display_environment(), type ? std::string_view{type} : std::string_view{});
}

std::string wayland_scope_note(const DaemonStatus &status, const bool wayland_environment) {
  if (!status.wayland_session() && !wayland_environment) return {};
  std::string note = "Wayland session: only XWayland windows are listed (degraded); native "
                     "Wayland windows are not shown here.";
  if (status.display)
    note += " LayerD tracks windows with " +
            display_provider_text(status.display->providers.windows) + ".";
  else
    note += status.running ? " LayerD did not report a window provider."
                           : " LayerD is not running, so its window provider is unknown.";
  return note;
}

DaemonStatus query_daemon_status() {
  namespace json = layerc::core::json;
  namespace runtime = layerc::runtime;
  DaemonStatus status;
  std::string error;
  // The editor waits for this answer, so the limit is shorter than a command's.
  constexpr std::chrono::seconds limit{2};
  const auto asked = std::chrono::steady_clock::now();
  const auto response = control::control_roundtrip(
      control::encode_control_request(control::ControlCommand::status), error, limit);
  if (!response) {
    status.socket_missing = daemon_socket_absent();
    // Every other failure comes back before the limit.
    status.unanswered = std::chrono::steady_clock::now() - asked >= limit;
    status.error = std::move(error);
    return status;
  }
  status.running = true;
  const auto envelope = json::parse_bounded(*response, control::control_frame_limit);
  const auto *root = std::get_if<json::Value>(&envelope);
  json::Reader reader;
  const auto *payload = root ? reader.object(*root, "payload", "$") : nullptr;
  if (payload == nullptr) {
    status.error = "status payload unavailable";
    return status;
  }
  auto &payload_json = status.payload_json;
  json::append_value(payload_json, *payload);
  const auto parsed = runtime::parse_runtime_diagnostics_json(payload_json);
  const auto *diagnostics = std::get_if<runtime::RuntimeDiagnostics>(&parsed);
  if (diagnostics == nullptr) {
    status.error = "status payload invalid";
    return status;
  }
  status.version = diagnostics->package_version;
  status.sessions = diagnostics->sessions.size();
  status.attachments = diagnostics->attachments;
  if (diagnostics->linux_extension) {
    const auto &x11 = diagnostics->linux_extension->x11;
    status.x11_connected = x11.connected;
    status.x11_reason = x11.reason;
    for (const auto &capability : diagnostics->linux_extension->capabilities) {
      CapabilityLine line{.name = std::string(runtime::capability_name(capability.capability)),
                          .availability = capability.availability,
                          .reasons = {}};
      for (const auto *list : {&capability.reasons, &capability.diagnostics})
        for (const auto &reason : *list)
          line.reasons += (line.reasons.empty() ? "" : ", ") + reason;
      status.capabilities.push_back(std::move(line));
    }
    status.display = diagnostics->linux_extension->display;
  }
  return status;
}

// LayerD reloads every profile from disk; the committed copy is not needed.
ReloadResult request_daemon_reload(const std::optional<CommittedProfile> &) {
  std::string error;
  const auto response = control::control_roundtrip(
      control::encode_control_request(control::ControlCommand::reload), error);
  if (response) return {ReloadState::acknowledged, {}};
  if (daemon_socket_absent()) return {ReloadState::daemon_unavailable, std::move(error)};
  return {ReloadState::failed, std::move(error)};
}

bool daemon_retry_supported() noexcept { return false; }

DaemonCommandResult request_visual_retry() {
  return {DaemonCommandState::unsupported, "LayerD on Linux has no retry command."};
}

DaemonCommandResult request_automation_retry(const std::filesystem::path &, std::string_view) {
  return request_visual_retry();
}

DaemonCommandResult request_attach(const std::filesystem::path &profile,
                                   const std::optional<AttachTarget> target) {
  namespace core = layerc::core;
  core::AttachRequest request{.profile_key = control::canonical_profile_key(profile),
                              .target = std::nullopt};
  if (target) request.target = core::AttachWindow{target->window, target->pid};
  if (!core::attach_request_valid(request))
    return {DaemonCommandState::refused,
            std::string(core::attach_error_text(core::AttachError::invalid_request))};
  const auto call =
      control::control_call(control::ControlCommand::attach,
                            core::serialize_attach_request(request), std::chrono::seconds(5));
  if (call.ok)
    return {DaemonCommandState::acknowledged,
            std::string(target ? core::attached_text : core::detached_text)};
  // Every refusal carries a code. Without one, LayerD did not know the command
  // or the request did not reach it.
  if (!call.code.empty()) return {DaemonCommandState::refused, call.error};
  if (call.error == control::control_invalid_request)
    return {DaemonCommandState::unsupported, "This LayerD cannot attach a profile to a window."};
  return {DaemonCommandState::daemon_unavailable,
          daemon_socket_absent() ? "LayerD is not running." : display_status_error(call.error)};
}

void shutdown_daemon_link() noexcept {}

} // namespace layerc::editor
