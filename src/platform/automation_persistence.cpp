#include "layerc/platform/automation_persistence.hpp"

#include "layerc/core/automation_session.hpp"
#include "layerc/platform/profile_store.hpp"

#include <algorithm>
#include <filesystem>
#include <system_error>
#include <utility>
#include <variant>

namespace layerc::platform {
namespace {

// Whether the store holds state for `path`, a recoverable copy included. A
// file that cannot be examined counts as held: it does not prove a deletion.
bool state_stored(const std::filesystem::path &path) {
  const auto state = automation_state_path(path);
  const auto held = [](const std::filesystem::path &file) {
    std::error_code error;
    return std::filesystem::exists(file, error) || error;
  };
  return held(state) || held(recovery_backup_path(state));
}

void load_entry(AutomationPersistence::Entry &entry,
                const std::filesystem::path &path,
                const layerc::core::AutomationProfile &profile,
                const layerc::core::TimePoint now) {
  auto state = load_automation_state(path, profile);
  entry.profile = profile;
  entry.values = std::move(state.values);
  entry.due.reset();
  entry.checkpoint_error.reset();
  entry.state_load_error.reset();
  entry.retired = false;
  entry.stored = state_stored(path);
  if (state.error.has_value()) {
    entry.state_load_error = path.string() + ": " + state.error->message;
    // The next successful checkpoint rewrites the unreadable store.
    layerc::core::automation_checkpoint_arm(entry.due, now);
  }
}

// Unsaved values carried across a profile change: only those the new
// profile's persistent variables still accept.
layerc::core::AutomationPersistentValues
accepted_values(const layerc::core::AutomationProfile &profile,
                const layerc::core::AutomationPersistentValues &values) {
  layerc::core::AutomationPersistentValues accepted;
  for (const auto &variable : profile.variables) {
    const auto found = values.find(variable.id);
    if (found != values.end() &&
        layerc::core::automation_persistent_value_accepted(variable,
                                                           found->second))
      accepted.emplace(variable.id, found->second);
  }
  return accepted;
}

} // namespace

const AutomationPersistence::Entry &
AutomationPersistence::attach(const std::filesystem::path &path,
                              const layerc::core::AutomationProfile &profile,
                              const layerc::core::TimePoint now,
                              const bool reload) {
  const auto [found, inserted] = entries_.try_emplace(path);
  auto &entry = found->second;
  // Another profile took over the path. The former owner's unsaved values have
  // no store left, and must neither reach this profile nor be written as its.
  // A profile that was gone in between starts from the store as well.
  if (inserted || entry.retired ||
      entry.profile.profile_id != profile.profile_id) {
    load_entry(entry, path, profile, now);
  } else if (entry.profile != profile) {
    if (entry.pending()) {
      entry.values = accepted_values(profile, entry.values);
      entry.profile = profile;
    } else {
      load_entry(entry, path, profile, now);
    }
  } else if (reload && !entry.pending()) {
    load_entry(entry, path, profile, now);
  }
  return entry;
}

void AutomationPersistence::publish(
    const std::filesystem::path &path, const std::string_view profile_id,
    const layerc::core::AutomationPersistentValues &values,
    const layerc::core::TimePoint now) {
  const auto found = entries_.find(path);
  if (found == entries_.end() ||
      found->second.profile.profile_id != profile_id ||
      (found->second.values == values && !found->second.retired))
    return;
  found->second.values = values;
  // Shared debounce: the first mutation in a burst arms the deadline and
  // later ones keep it, so continuous input cannot postpone the write.
  layerc::core::automation_checkpoint_arm(found->second.due, now);
}

std::vector<std::filesystem::path>
AutomationPersistence::checkpoint(const layerc::core::TimePoint now,
                                  const bool force,
                                  const std::filesystem::path *only) {
  std::vector<std::filesystem::path> saved;
  for (auto &[path, entry] : entries_) {
    if (only != nullptr && path != *only) continue;
    // Deleting the profile or its automation deletes these values too.
    const auto retire = [&entry] {
      entry.due.reset();
      entry.checkpoint_error.reset();
      entry.state_load_error.reset();
      entry.retired = true;
    };
    // The stored state went with its profile. A write now would hand these
    // values to the profile that has taken its place.
    if (entry.stored && entry.due.has_value() && (force || now >= *entry.due) &&
        !state_stored(path)) {
      retire();
      continue;
    }
    const auto written = checkpoint_automation_state(
        path, entry.profile, entry.values, entry.due, now, force);
    if (const auto *error = std::get_if<ProfileWriteError>(&written)) {
      if (*error == ProfileWriteError::owner_retired) {
        retire();
        continue;
      }
      entry.checkpoint_error = std::string("automation checkpoint failed (") +
                               profile_write_error_text(*error) +
                               "): " + path.string();
    } else if (std::holds_alternative<CheckpointSaved>(written)) {
      entry.checkpoint_error.reset();
      entry.state_load_error.reset();
      entry.retired = false;
      entry.stored = true;
      saved.push_back(path);
    }
  }
  return saved;
}

std::vector<std::filesystem::path> AutomationPersistence::forget_replaced() {
  std::vector<std::filesystem::path> replaced;
  for (const auto &[path, entry] : entries_) {
    if ((entry.stored || entry.retired) && !state_stored(path))
      replaced.push_back(path);
  }
  for (const auto &path : replaced) entries_.erase(path);
  return replaced;
}

void AutomationPersistence::retain(
    const std::span<const std::filesystem::path> live) {
  std::erase_if(entries_, [&](const auto &item) {
    if (std::ranges::find(live, item.first) != live.end()) return false;
    // The unsaved values of a deleted profile must not wait for another one
    // with the same id.
    std::error_code error;
    return !item.second.pending() ||
           (!std::filesystem::exists(item.first, error) && !error);
  });
}

const AutomationPersistence::Entry *
AutomationPersistence::find(const std::filesystem::path &path) const {
  const auto found = entries_.find(path);
  return found == entries_.end() ? nullptr : &found->second;
}

std::size_t AutomationPersistence::pending_count() const noexcept {
  return static_cast<std::size_t>(std::ranges::count_if(
      entries_, [](const auto &item) { return item.second.pending(); }));
}

std::vector<std::filesystem::path>
AutomationPersistence::pending_paths() const {
  std::vector<std::filesystem::path> paths;
  for (const auto &[path, entry] : entries_)
    if (entry.pending()) paths.push_back(path);
  return paths;
}

std::optional<layerc::core::TimePoint>
AutomationPersistence::next_deadline() const {
  std::optional<layerc::core::TimePoint> next;
  for (const auto &[path, entry] : entries_)
    if (entry.due.has_value() && (!next.has_value() || *entry.due < *next))
      next = entry.due;
  return next;
}

std::vector<std::string> AutomationPersistence::diagnostics() const {
  std::vector<std::string> lines;
  for (const auto &[path, entry] : entries_) {
    if (entry.checkpoint_error) lines.push_back(*entry.checkpoint_error);
    if (entry.state_load_error) lines.push_back(*entry.state_load_error);
  }
  return lines;
}

} // namespace layerc::platform
