#pragma once

#include "../cue_service.hpp"
#include "daemon_host.hpp"
#include "display_providers.hpp"

#include "layerc/core/automation.hpp"
#include "layerc/core/cooldown_engine.hpp"
#include "layerc/core/input_display.hpp"
#include "layerc/core/input_matcher.hpp"
#include "layerc/core/pixel_engine.hpp"
#include "layerc/core/automation_session.hpp"
#include "layerc/core/session_attach.hpp"
#include "layerc/platform/automation_persistence.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/runtime/daemon_kernel.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace layerc::daemon {

// References into one loaded registry revision. Visual assets can be prepared
// before a profile has a matching window.
struct VisualConfiguration {
  const std::filesystem::path &source_path;
  const std::string &profile_id;
  const layerc::core::VisualProfile &profile;
};

// One configured profile revision: the base profile plus its module
// sidecars as value copies (the platform's shared ModuleSidecar).
struct ConfiguredProfile {
  layerc::platform::StoredProfile source;
  layerc::platform::ProfileModuleSidecars modules;
  std::optional<layerc::core::AutomationRuntimeSnapshot> presentation_defaults;
  // canonical_profile_key of the source; attachments name profiles by it.
  std::string key{};

  // Sidecars whose definitions are enabled; invalid ones contribute nothing.
  [[nodiscard]] const std::optional<layerc::core::VisualProfile> &visual_profile() const noexcept {
    return modules.get<layerc::core::VisualModule>().profile;
  }
  [[nodiscard]] const std::optional<layerc::core::AutomationProfile> &
  automation_profile() const noexcept {
    return modules.get<layerc::core::AutomationModule>().profile;
  }
  [[nodiscard]] bool invalid_visual() const noexcept {
    return modules.get<layerc::core::VisualModule>().state ==
           layerc::platform::ModuleSidecarState::invalid;
  }
  [[nodiscard]] bool invalid_automation() const noexcept {
    return modules.get<layerc::core::AutomationModule>().state ==
           layerc::platform::ModuleSidecarState::invalid;
  }
};

// One matched profile owns cooldown, automation, and visual state. Direct
// bindings are optional; bindings the input source cannot produce (controller
// or HID tokens) stay in the matcher and simply never fire. Persistent
// automation values belong to the registry's AutomationPersistence, which
// outlives the session.
struct InputSession {
  layerc::core::AutomationSession automation;
  CueSource cues;
  std::filesystem::path source_path;
  std::uint64_t window{};
  std::uint64_t trace_generation{}; // registry-owned runtime identity, preserved on moves
  bool global{};
  bool active{};
  layerc::core::InputMatcher matcher;
  // What the input rows show. Its only reader is the overlay service.
  layerc::core::HeldBindings held;
  std::vector<layerc::core::InputRow> input_rows;
  // While the session is locked no press may light a row.
  bool shown_input_suspended{};
  layerc::platform::ProfileModuleSidecars modules;
  std::optional<layerc::core::AutomationRuntimeSnapshot> presentation_defaults;
  layerc::core::TimePoint presentation_epoch{layerc::core::MonotonicClock::now()};
  [[nodiscard]] std::optional<layerc::core::VisualProfile> &visual_profile() noexcept {
    return modules.get<layerc::core::VisualModule>().profile;
  }
  [[nodiscard]] const std::optional<layerc::core::VisualProfile> &visual_profile() const noexcept {
    return modules.get<layerc::core::VisualModule>().profile;
  }
  bool invalid_automation_sidecar{};
  // "<device>:<code>:press|release" of the last event a binding consumed,
  // as the Windows daemon reports it.
  std::string last_input_match;
  layerc::platform::AutomationPersistence *persistence{};

  InputSession(const ConfiguredProfile &bundle, std::uint64_t window,
               layerc::platform::AutomationPersistence &persistence);

  // Cooldown ids the event actually triggered (a chord that is not yet
  // complete, or a cooldown still running, yields nothing).
  [[nodiscard]] std::vector<std::string> feed(const layerc::core::InputEvent &event,
                                              layerc::core::TimePoint now);
  [[nodiscard]] std::vector<std::string>
  feed_measurements(std::span<const layerc::core::ObservationMeasurement> measurements,
                    layerc::core::TimePoint now);
  // Forgets every held key, shown or not, and the last match.
  void clear_input();
  // The same for the shown rows and the last match only.
  void clear_shown_input();
  void rebuild_shown_input();
  void poll_automation(layerc::core::TimePoint now);
  [[nodiscard]] std::optional<layerc::core::TimePoint>
  next_automation_deadline(layerc::core::TimePoint now);
  // Runs session_stopping and hands the final values to the persistence
  // owner, which writes them now and keeps retrying on failure.
  void stop_automation(layerc::core::TimePoint now);
};

// Owns the profile sessions for the whole daemon, mirroring the Windows
// SessionRegistry: input feeds them, automation checkpoints them, and the
// overlay and visual services paint and sample from the same list.
class SessionRegistry {
public:
  // Load one configuration revision, including optional module sidecars and
  // state for explicit clean-runtime reloads. Retained window matches reuse
  // configuration; fresh automation admissions reload transactional state.
  void configure(std::span<const layerc::platform::StoredProfile> profiles);
  // Rebuilds sessions from configured profiles that resolve in the scan. A
  // global profile follows the active window; an unmatched profile has none.
  // An attached profile runs on its attached window only.
  void refresh(const layerc::platform::WindowScan &scan,
               layerc::core::TimePoint now = layerc::core::MonotonicClock::now(),
               const DisplaySource *display = nullptr);

  // Runs one stored profile on one window of the scan from the next refresh on,
  // or says why not. In memory only. `display` is where the scan came from.
  [[nodiscard]] std::optional<layerc::core::AttachError>
  attach(std::string_view profile_key, layerc::core::AttachWindow target,
         std::span<const layerc::platform::StoredProfile> stored,
         const layerc::platform::WindowScan &scan, const DisplaySource *display = nullptr);
  // Returns the profile to its matcher; false when it was not attached.
  bool detach(std::string_view profile_key) { return attachments_.detach(profile_key); }
  // Ends attachments whose stored profile is gone, disabled or global. An
  // unsaved draft never ends one, so this takes the store as it was read. A
  // store or file that could not be read keeps its attachments, inactive.
  void retain_attachments(const layerc::platform::ProfileDirectoryScan &store);
  [[nodiscard]] std::span<const layerc::core::SessionAttachment> attachments() const noexcept {
    return attachments_.all();
  }

  // A lock, an unlock or a sleep: a release may have been missed and a press may
  // belong to something else. Nothing lights while `suspended`.
  void interrupt_input(bool suspended);
  // Changes only whether rows may light. Starting to suspend also clears them.
  void suspend_shown_input(bool suspended);
  // A device came or went, so a release may have been lost with it.
  void clear_shown_input();
  // Some session has a row that can light.
  [[nodiscard]] bool shows_input() const noexcept;
  void expire_shown_input(layerc::core::TimePoint now);
  [[nodiscard]] std::optional<layerc::core::TimePoint> next_shown_input_deadline() const noexcept;

  // Final shutdown runs session-stopping rules; capability release does not.
  void stop_sessions(layerc::core::TimePoint now);

  [[nodiscard]] std::size_t session_count() const noexcept { return sessions_.size(); }
  // Cues of a global profile are silent then, as on Windows.
  [[nodiscard]] bool layerc_in_front() const noexcept { return layerc_in_front_; }
  [[nodiscard]] std::span<InputSession> sessions() noexcept { return sessions_; }
  [[nodiscard]] std::span<const InputSession> sessions() const noexcept { return sessions_; }
  [[nodiscard]] std::span<const VisualConfiguration> visual_configurations() const noexcept {
    return visual_configurations_;
  }
  [[nodiscard]] std::vector<layerc::runtime::SessionCapabilityRequest> session_requests() const;

  [[nodiscard]] std::size_t automation_count() const noexcept;
  // Unsaved values of profiles that no longer have a session.
  [[nodiscard]] std::size_t pending_checkpoint_count() const;
  [[nodiscard]] const layerc::platform::AutomationPersistence &
  automation_persistence() const noexcept {
    return persistence_;
  }
  // True when a pending checkpoint completes and capability demand changes.
  [[nodiscard]] bool poll_automation(layerc::core::TimePoint now);
  // Capability quiesce: write every pending value without ending sessions.
  void checkpoint_automation(layerc::core::TimePoint now);
  [[nodiscard]] std::optional<layerc::core::TimePoint>
  next_automation_deadline(layerc::core::TimePoint now);
  [[nodiscard]] std::vector<std::string> automation_diagnostics() const;
  [[nodiscard]] std::span<const std::string> visual_diagnostics() const {
    return visual_diagnostics_;
  }

private:
  // Marks runtimes whose values the persistence owner just made durable.
  void acknowledge_saved(std::span<const std::filesystem::path> saved);

  std::uint64_t trace_generation_{};
  std::vector<ConfiguredProfile> configured_;
  std::vector<VisualConfiguration> visual_configurations_;
  std::vector<InputSession> sessions_;
  layerc::platform::AutomationPersistence persistence_;
  layerc::core::SessionAttachments attachments_;
  std::vector<std::string> matched_automation_diagnostics_;
  std::vector<std::string> visual_diagnostics_;
  bool configuration_changed_{};
  bool shown_input_suspended_{};
  bool layerc_in_front_{};
};

[[nodiscard]] InputDeviceNeeds needed_devices(std::span<const InputSession> sessions);

} // namespace layerc::daemon
