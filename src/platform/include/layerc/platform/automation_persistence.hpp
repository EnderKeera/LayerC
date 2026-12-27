#pragma once

#include "layerc/core/automation.hpp"
#include "layerc/core/types.hpp"

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace layerc::platform {

// The persistent automation state of every profile, keyed by profile path
// and owned independently of the sessions that match it (layer45 F-D1).
// Sessions attach to read the current values and publish their mutations;
// the debounced checkpoint, its retry, and checkpoint/state-load faults live
// here, so a session may end before its last write succeeds and a later
// session of the same profile continues from the unsaved values. The values
// belong to the profile id, not the path: they never pass to another profile,
// and end with the profile or its automation module.
class AutomationPersistence {
public:
  struct Entry {
    layerc::core::AutomationProfile profile;
    layerc::core::AutomationPersistentValues values;
    // Debounced checkpoint deadline; set while values are not yet durable.
    std::optional<layerc::core::TimePoint> due;
    std::optional<std::string> state_load_error;
    std::optional<std::string> checkpoint_error;
    // The last write found no owner in the store. A session that still runs
    // tries again with its next change: a replaced file is absent for a moment.
    bool retired{};
    // The store held this entry's state when it was last read or written.
    bool stored{};

    [[nodiscard]] bool pending() const noexcept { return due.has_value(); }
  };

  // The state of `path` under `profile`. First use loads the durable state.
  // A known entry keeps its values; `reload` re-reads the store when nothing
  // is pending. An edited profile keeps the unsaved values its persistent
  // variables still accept and otherwise reloads; one with another id always
  // loads its own state.
  const Entry &attach(const std::filesystem::path &path,
                      const layerc::core::AutomationProfile &profile, layerc::core::TimePoint now,
                      bool reload = false);

  // A session's runtime changed its persistent values: record them and arm
  // the shared debounce. Ignored unless `profile_id` still owns the path.
  void publish(const std::filesystem::path &path, std::string_view profile_id,
               const layerc::core::AutomationPersistentValues &values, layerc::core::TimePoint now);

  // Writes every due entry (`force`: every pending one), or only `only`.
  // Returns the paths whose values are now durable. Entries whose profile or
  // automation is gone from the store are settled: no retry and no fault.
  std::vector<std::filesystem::path> checkpoint(layerc::core::TimePoint now, bool force = false,
                                                const std::filesystem::path *only = nullptr);

  // Call at an explicit reload, before any session is kept or stopped. State
  // that was stored and is gone was deleted with its profile, so a profile now
  // at that path is a new one, even with the same id. Forgets such entries and
  // returns their paths: their sessions must end, and what those still publish
  // is ignored.
  [[nodiscard]] std::vector<std::filesystem::path> forget_replaced();

  // Forgets settled entries whose path is not live; pending ones stay until
  // their write succeeds or their profile file is gone.
  void retain(std::span<const std::filesystem::path> live);

  [[nodiscard]] const Entry *find(const std::filesystem::path &path) const;
  [[nodiscard]] std::size_t pending_count() const noexcept;
  [[nodiscard]] std::vector<std::filesystem::path> pending_paths() const;
  [[nodiscard]] std::optional<layerc::core::TimePoint> next_deadline() const;
  // Current checkpoint and state-load faults, one line each.
  [[nodiscard]] std::vector<std::string> diagnostics() const;

private:
  std::map<std::filesystem::path, Entry> entries_;
};

} // namespace layerc::platform
