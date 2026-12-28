#pragma once

#include "cue_service.hpp"
#include "overlay_collection.hpp"

#include "layerc/core/automation.hpp"
#include "layerc/core/cooldown_engine.hpp"
#include "layerc/core/hid.hpp"
#include "layerc/core/input_display.hpp"
#include "layerc/core/input_matcher.hpp"
#include "layerc/core/live_edit.hpp"
#include "layerc/core/pixel_engine.hpp"
#include "layerc/core/automation_session.hpp"
#include "layerc/core/types.hpp"
#include "layerc/platform/profile_store.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <windows.h>

namespace layerc::daemon {

using ProfileModules = layerc::platform::ProfileModuleSidecars;

struct SessionInit {
  layerc::core::GameProfile profile;
  std::string source_key;
  ProfileModules modules;
  bool visual_enabled{};
  std::filesystem::path source_path{};
};

struct ProfileSource {
  std::string key;
  std::filesystem::path path;
  layerc::core::GameProfile profile;
  ProfileModules modules;
  layerc::core::ProfileRevision revision{};
  // Bumped whenever automation-relevant content changes (the automation
  // sidecar, its health, or the base revision that owns cooldown groups) so
  // per-reconcile deep profile compares run only after real edits. The
  // sidecar can change on disk while the base profile stays identical, so
  // the base revision alone is not enough.
  layerc::core::ProfileRevision automation_revision{};

  [[nodiscard]] SessionInit to_session_init(bool visual_enabled) const;
};

struct Session {
  layerc::core::AutomationSession automation;
  CueSource cues;
  std::filesystem::path source_path;
  struct PolledKeyState {
    layerc::core::InputToken token;
    // Resolved once at seed time; nonzero (unmappable keys are not polled).
    UINT virtual_key{};
    bool pressed{};
  };

  explicit Session(SessionInit init);

  // Also ends the input display and forgets the last match.
  void clear_input_state();
  // Only the input display and the last match: for moments when the matcher may
  // keep its keys, so that a held key does not trigger its cooldown again.
  // True when a shown row went dark.
  bool clear_shown_input();
  // Rebuilds the input display from the profile, dark and waiting for releases.
  void rebuild_shown_input();
  void rebuild_input_configuration();
  void set_capture_exclusion(bool enabled);
  void apply_profile(const layerc::core::GameProfile &updated, bool capture_exclusion,
                     layerc::core::TimePoint now);
  void apply_modules(const ProfileModules &updated, bool visual_enabled);
  template <typename Module>
  void configure_module(bool visual_enabled);
  [[nodiscard]] bool has_enabled_automations() const noexcept;
  [[nodiscard]] bool has_active_visual_rules() const noexcept;
  [[nodiscard]] bool is_global() const noexcept { return automation.profile().game.global; }
  [[nodiscard]] bool requires_input_polling() const noexcept {
    return uses_controller || !global_keyboard.empty();
  }

  std::string source_key;
  OverlayCollection overlays;
  layerc::core::InputMatcher input;
  // What the input rows show. Its only reader is the overlay renderer.
  layerc::core::HeldBindings held;
  std::vector<layerc::core::InputRow> input_rows;
  ProfileModules modules;
  // The source automation_revision the runtime was created or last
  // reconfigured against; reconcile compares this instead of deep-comparing
  // profiles on every state change.
  layerc::core::ProfileRevision automation_revision{};
  // Defaults are rebuilt only on module reconciliation, never on idle paints.
  std::optional<layerc::core::AutomationRuntimeSnapshot> presentation_defaults;
  const layerc::core::TimePoint presentation_epoch{layerc::core::MonotonicClock::now()};
  std::uint64_t last_visual_sequence{};
  std::vector<PolledKeyState> global_keyboard;
  std::vector<layerc::core::HidControlState> hid_states;
  HWND game_window{};
  bool uses_controller{};
  bool uses_raw_keyboard{};
  bool uses_raw_mouse{};
  bool uses_hid{};
  std::string last_input_match;
};

struct EditSession {
  layerc::core::EditSessionId id{};
  layerc::core::ProfileRevision revision{};
  layerc::core::ProfileRevision outbound_revision{};
  std::string source_key;
  layerc::core::GameProfile profile;
  std::string selected_panel;
  HWND target{};
  bool direct_drag{};
  layerc::core::TimePoint last_heartbeat{};
  std::vector<layerc::core::CooldownState> preview_states;
  // Labels only: an edited panel never shows what is pressed.
  std::vector<layerc::core::InputRow> input_rows;
  OverlayCollection overlays;
};

} // namespace layerc::daemon
