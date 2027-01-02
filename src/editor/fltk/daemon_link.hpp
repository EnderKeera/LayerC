#pragma once

#include "document_commit.hpp"
#include "status_kind.hpp"

#include "layerc/runtime/display_diagnostics.hpp"
#include "layerc/runtime/diagnostics.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The editor's authenticated link to LayerD: daemon status for the
// connection/fault display and the reload request that follows a committed
// save. Linux speaks LayerC.Control v1 over the control socket; Windows uses
// the authenticated LayerD live-edit named pipe. Toolkit-free; every call is
// a bounded blocking roundtrip.
namespace layerc::editor {

struct CapabilityLine {
  std::string name;
  layerc::runtime::CapabilityAvailability availability{
      layerc::runtime::CapabilityAvailability::inactive};
  // Stable reason tokens and current fault text, joined for display.
  std::string reasons;
};

struct DaemonStatus {
  bool running{};
  // A successful inspection proved the control socket absent, not merely
  // inaccessible. Otherwise a failed query is unavailable, not "not running".
  bool socket_missing{};
  // LayerD was there but did not answer in time: it is busy, and what it had
  // reported before still stands.
  bool unanswered{};
  // Why the status is unavailable, or a payload problem while running.
  std::string error;
  std::string version;
  bool x11_connected{};
  std::string x11_reason;
  std::size_t sessions{};
  std::vector<CapabilityLine> capabilities;
  // The profiles LayerD runs on one chosen window; absent when it did not say.
  std::optional<std::vector<layerc::runtime::AttachmentDiagnostics>> attachments;
  // LayerD's "Visual recognition: ..." line; Windows only.
  std::string visual_recognition;
  // V2.7 display session and provider rows; absent from V2.6 daemons.
  std::optional<layerc::runtime::DisplayStatusSnapshot> display;
  // The raw RuntimeDiagnostics payload, for the Runtime Diagnostics view.
  std::string payload_json;

  // One status-bar line: "LayerD 2.6.0 — X11 connected, 1 session", or
  // "LayerD 2.7.0 — Wayland (wlroots), XWayland connected, 1 session".
  [[nodiscard]] std::string summary() const;
  [[nodiscard]] StatusKind kind() const noexcept;
  // The status strip's short form. A connected LayerD with a fault says so.
  [[nodiscard]] std::string_view short_state() const noexcept {
    if (running)
      return kind() == StatusKind::success ? "LayerD: connected" : "LayerD: connected, limited";
    return socket_missing ? "LayerD: not running" : "LayerD: status unavailable";
  }
  [[nodiscard]] bool wayland_session() const noexcept;
};

// Whether the editor runs inside a Wayland session, as a native or an XWayland
// client.
[[nodiscard]] bool wayland_environment();

// Detected Tasks and placement scan X11 windows: in a Wayland session they
// list XWayland clients only. The note says so and names LayerD's window
// provider; empty on X11.
[[nodiscard]] std::string wayland_scope_note(const DaemonStatus &status, bool wayland_environment);

[[nodiscard]] DaemonStatus query_daemon_status();

enum class ReloadState {
  acknowledged,
  // Windows only: LayerD was signalled to reload from disk; no reply exists.
  signalled,
  // LayerD is confirmed absent; it reads the store when it starts.
  daemon_unavailable,
  // Windows only: LayerD was absent and is starting now.
  starting,
  // Windows only: LayerD was absent and could not be started.
  start_failed,
  // LayerD may be running with the old profiles; `error` says what went wrong.
  failed,
};

struct ReloadResult {
  ReloadState state{ReloadState::daemon_unavailable};
  std::string error;
};

// The profile a save committed. Windows hands it to LayerD under the editor's
// revision so the daemon applies exactly what was written; Linux reloads from
// disk and ignores it.
struct CommittedProfile {
  std::filesystem::path path;
  std::string json;
};

// Asks the running daemon to reload profiles after a committed change.
[[nodiscard]] ReloadResult
request_daemon_reload(const std::optional<CommittedProfile> &committed = std::nullopt);

enum class DaemonCommandState { acknowledged, refused, daemon_unavailable, unsupported };
struct DaemonCommandResult {
  DaemonCommandState state{DaemonCommandState::daemon_unavailable};
  std::string text;
};

[[nodiscard]] bool daemon_retry_supported() noexcept;
[[nodiscard]] DaemonCommandResult request_visual_retry();
[[nodiscard]] DaemonCommandResult request_automation_retry(const std::filesystem::path &profile,
                                                           std::string_view automation_id);

struct AttachTarget {
  std::uint64_t window{};
  std::uint32_t pid{};
};
// Runs a saved profile on one window until that window closes, LayerD exits
// or this is called without a target. Never changes the profile. A LayerD that
// predates the command yields `unsupported`.
[[nodiscard]] DaemonCommandResult request_attach(const std::filesystem::path &profile,
                                                 std::optional<AttachTarget> target);

[[nodiscard]] std::pair<StatusKind, std::string>
automation_retry_report(const DaemonCommandResult &result);

// Ends the daemon link before exit: fails any pending request and joins the
// link's worker. Idempotent; Linux holds nothing to release.
void shutdown_daemon_link() noexcept;

// Manual Save and background autosave phrase the same durable outcome
// differently; the wording is derived from the mode, never rewritten.
enum class SaveMode { manual, autosave };

// Whether the running LayerD has, or will have, the change on disk.
[[nodiscard]] StatusKind reload_kind(const ReloadResult &reload) noexcept;

// What a change other than a save reports: `done` followed by the reload.
[[nodiscard]] std::pair<StatusKind, std::string> change_report(std::string done,
                                                               const ReloadResult &reload);

// The StatusKind of the outcome save_report_text words, assigned here where
// the commit and reload results are known.
[[nodiscard]] StatusKind save_report_kind(const CommitOutcome &commit,
                                          const std::optional<ReloadResult> &reload, SaveMode mode);

// A disk save and a runtime reload are distinct outcomes: the text reports
// both, and a failed commit never claims a reload.
[[nodiscard]] std::string save_report_text(const CommitOutcome &commit,
                                           const std::optional<ReloadResult> &reload,
                                           SaveMode mode = SaveMode::manual);

} // namespace layerc::editor
