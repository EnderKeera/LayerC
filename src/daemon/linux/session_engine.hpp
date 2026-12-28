#pragma once

#include "../cue_service.hpp"
#include "capture_route.hpp"
#include "daemon_host.hpp"
#include "display_providers.hpp"
#include "display_dispatch.hpp"
#include "display_selection.hpp"
#include "event_loop.hpp"

#include "layerc/platform/profile_store.hpp"
#include "layerc/runtime/daemon_kernel.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace layerc::daemon {

// Selected provider pointers bound from the resolved route plan.
struct DisplayRoute {
  DisplaySource *windows{};
  DisplaySource *monitors{};
  OverlayBackend *overlay{};
  CaptureRoute capture;
  bool native_overlay{};
  std::vector<PassiveInputSource *> inputs; // ordered; fallback last
  bool native_input{};
};

// Backend-neutral owner of sessions and demand-driven runtime services.
class SessionEngine {
public:
  // Tests supply an audio device of their own.
  explicit SessionEngine(CueService::OutputFactory sound = audio::make_audio_output);
  ~SessionEngine();
  SessionEngine(const SessionEngine &) = delete;
  SessionEngine &operator=(const SessionEngine &) = delete;

  [[nodiscard]] layerc::runtime::RuntimeServiceRegistry runtime_services() noexcept;
  // Closes every borrowed passive source; used before the owner reconfigures one.
  void release_input() noexcept;
  [[nodiscard]] InputDeviceNeeds input_needs() const;
  // Drains the attached passive source that owns descriptors (none for XI2).
  [[nodiscard]] DisplayDispatch poll_input(std::span<const int> ready);
  void refresh(std::span<const layerc::platform::StoredProfile> profiles,
               bool configuration_changed, const DisplayRoute &route,
               layerc::runtime::DaemonKernel &kernel, LinuxStatusSnapshot &status,
               std::vector<std::string> &diagnostics);
  void refresh_status(const layerc::runtime::DaemonKernel &kernel,
                      LinuxStatusSnapshot &status) const;
  void feed_input(std::span<const layerc::core::InputEvent> events, DisplayDispatch &result);
  // See SessionRegistry. The input display's interruptions come from whoever
  // knows about devices and the login session.
  void interrupt_input(bool suspended);
  void clear_shown_input();
  // Changes only whether rows may light, for a refresh that interrupted nothing.
  void suspend_shown_input(bool suspended);
  [[nodiscard]] bool shows_input() const noexcept;
  // True when a completed retired checkpoint changes automation demand.
  [[nodiscard]] bool render(layerc::core::TimePoint now);
  // The part of render() that is due without a display too: a stopping cue
  // player is polled until its thread ended.
  void poll_sound(layerc::core::TimePoint now);
  void stop_sessions(layerc::core::TimePoint now);
  [[nodiscard]] std::optional<layerc::core::TimePoint>
  next_deadline(layerc::core::TimePoint now) const;
  [[nodiscard]] std::size_t session_count() const noexcept;
  [[nodiscard]] std::vector<layerc::runtime::SessionDiagnostics> session_diagnostics() const;
  [[nodiscard]] std::vector<layerc::runtime::AttachmentDiagnostics> attachment_diagnostics() const;
  [[nodiscard]] TraceControlResult trace_request(const layerc::core::TraceControlRequest &request);
  // Session-only attach against a fresh scan; a null source has no windows.
  // The next refresh applies it.
  [[nodiscard]] std::optional<layerc::core::AttachError>
  attach_request(const layerc::core::AttachRequest &request,
                 std::span<const layerc::platform::StoredProfile> stored,
                 const DisplaySource *windows);
  void retain_attachments(const layerc::platform::ProfileDirectoryScan &store);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace layerc::daemon
