// The shared per-profile automation persistence owner (layer45 F-D1): both
// daemons attach sessions to it, so checkpoint and state-load faults, retry,
// and unsaved values behave identically on Windows and Linux.

#include "layerc/core/automation.hpp"
#include "layerc/platform/automation_persistence.hpp"
#include "layerc/platform/profile_deletion.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/profile_transaction.hpp"
#include "layerc/platform/text.hpp"
#include "storable_profile.hpp"
#include "test_support.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using layerc::core::AutomationPersistentValues;
using layerc::core::AutomationProfile;
using layerc::core::AutomationValue;
using layerc::core::AutomationValueType;
using layerc::core::AutomationVariable;
using layerc::core::TimePoint;
using layerc::platform::AutomationPersistence;
using layerc::platform::ProfileWriteError;
using layerc::test::expect;
using namespace std::chrono_literals;

AutomationProfile counter_profile(const std::string &id = "game") {
  AutomationProfile profile;
  profile.profile_id = id;
  profile.variables.push_back(AutomationVariable{.id = "count",
                                                 .type = AutomationValueType::integer,
                                                 .default_value = AutomationValue(std::int64_t{0}),
                                                 .persistent = true});
  return profile;
}

layerc::core::GameProfile base_profile(const std::string &id = "game") {
  layerc::core::GameProfile profile;
  profile.id = id;
  profile.name = "Counter " + id;
  profile.game.global = true;
  return layerc::test::storable_profile(std::move(profile));
}

AutomationPersistentValues count(const std::int64_t value) {
  return {{"count", AutomationValue(value)}};
}

// Isolated store roots for both platform layouts.
struct Store {
  layerc::test::TempDirectory temp{"layerc-automation-persistence"};
  layerc::test::ScopedEnvironment profiles{"LAYERC_PROFILE_DIR", temp.path() / "profiles"};
  layerc::test::ScopedEnvironment home{"HOME", temp.path()};
  layerc::test::ScopedEnvironment config{"XDG_CONFIG_HOME", temp.path() / "config"};
  layerc::test::ScopedEnvironment data{"XDG_DATA_HOME", temp.path() / "data"};
  std::filesystem::path directory = layerc::platform::profile_directory();
  std::filesystem::path path = directory / "game.json";
  std::filesystem::path state = layerc::platform::automation_state_path(path);

  // Stores a profile whose automation has one persistent counter.
  [[nodiscard]] bool save(const std::string &id = "game") const {
    return expect(!directory.empty() &&
                      layerc::platform::write_profile_bundle(path, base_profile(id), std::nullopt,
                                                             counter_profile(id))
                          .ok(),
                  "the profile and its automation are stored");
  }
  [[nodiscard]] bool remove() const {
    return expect(layerc::platform::commit_profile_transaction(
                      directory,
                      [&](std::vector<layerc::platform::ProfileFileMutation> &mutations) {
                        return layerc::platform::plan_profile_deletion(path, mutations);
                      })
                      .ok(),
                  "the profile is deleted");
  }
  [[nodiscard]] bool has_state() const {
    return std::filesystem::exists(state) ||
           std::filesystem::exists(layerc::platform::recovery_backup_path(state));
  }
  [[nodiscard]] AutomationPersistentValues stored(const std::string &id) const {
    const auto loaded = layerc::platform::load_automation_state(path, counter_profile(id));
    expect(!loaded.error, "the stored state is readable by its own profile");
    return loaded.values;
  }
};

void test_faults_show_paths_as_the_system_does() {
  const auto shown = layerc::platform::path_for_display(std::filesystem::path(u8"Spi\u00EBl") /
                                                        std::filesystem::path(u8"\u6E38.json"));
  const std::string separator(1, static_cast<char>(std::filesystem::path::preferred_separator));
  expect(shown == "Spi\xC3\xABl" + separator + "\xE6\xB8\xB8.json",
         "a path in a message is UTF-8 with the separators of the system");
}

void test_checkpoint_faults_retry_and_recovery() {
  const Store store;
  if (!store.save()) return;
  std::error_code error;
  const auto &path = store.path;
  const auto &state_path = store.state;
  const auto profile = counter_profile();
  const TimePoint start = TimePoint{} + 10s;

  layerc::platform::AutomationPersistence owner;
  const auto &fresh = owner.attach(path, profile, start);
  expect(fresh.values.empty() && !fresh.pending() && owner.diagnostics().empty(),
         "a profile without stored state attaches settled and healthy");

  owner.publish(path, "game", count(1), start);
  expect(owner.pending_count() == 1 && owner.next_deadline() == start + 1s,
         "a published change arms the shared one-second debounce");
  expect(owner.checkpoint(start + 500ms).empty() && owner.pending_count() == 1,
         "nothing is written before the debounce deadline");

  // A directory where the state file belongs makes every write fail.
  std::filesystem::create_directories(state_path, error);
  if (!expect(!error, "the state destination is faulted")) return;
  for (int attempt = 1; attempt <= 3; ++attempt) {
    const auto now = start + std::chrono::seconds{2 * attempt};
    expect(owner.checkpoint(now).empty() && owner.pending_count() == 1,
           "a failed write keeps the values pending");
    const auto diagnostics = owner.diagnostics();
    expect(diagnostics.size() == 1 &&
               diagnostics.front().starts_with("automation checkpoint failed (") &&
               diagnostics.front().find(path.string()) != std::string::npos,
           "repeated failures report one current checkpoint fault");
    expect(owner.next_deadline() == now + 1s, "a failed write retries one debounce later");
  }
  owner.retain({});
  expect(owner.find(path) != nullptr, "unsaved values outlive every session until written");

  std::filesystem::remove(state_path, error);
  if (!expect(!error, "the state fault is removed")) return;
  const auto saved = owner.checkpoint(start + 10s, true);
  expect(saved.size() == 1 && saved.front() == path && owner.pending_count() == 0 &&
             owner.diagnostics().empty(),
         "a successful write clears the fault and the pending state");
  const auto persisted = layerc::platform::load_automation_state(path, profile);
  expect(!persisted.error && persisted.values.at("count") == AutomationValue(std::int64_t{1}),
         "the durable store holds the published value");
  owner.retain({});
  expect(owner.find(path) == nullptr, "settled entries without a live session are forgotten");

  // A corrupt store is a current load fault until a good write repairs it.
  if (!expect(layerc::test::write_file(state_path, "{invalid"), "the stored state is corrupted"))
    return;
  const auto &corrupt = owner.attach(path, profile, start + 20s);
  expect(corrupt.state_load_error.has_value() && corrupt.pending() &&
             owner.diagnostics().size() == 1,
         "an unreadable store reports one load fault and schedules a repair");
  expect(owner.checkpoint(start + 22s).size() == 1 && owner.diagnostics().empty() &&
             !layerc::platform::load_automation_state(path, profile).error,
         "the repair write clears the load fault");

  // Explicit reloads re-read the store only while nothing is unsaved.
  owner.publish(path, "game", count(7), start + 30s);
  const auto &kept = owner.attach(path, profile, start + 30s, true);
  expect(kept.values.at("count") == AutomationValue(std::int64_t{7}),
         "a reload keeps unsaved values");
  auto renamed = profile;
  renamed.variables.front().id = "total";
  const auto &changed = owner.attach(path, renamed, start + 30s);
  expect(changed.pending() && changed.values.empty(),
         "a changed profile keeps only values its variables still accept");
}

// A cannot write its last values; then B, with the same variable and state of
// its own, takes over A's path.
void test_reused_path_belongs_to_the_new_profile() {
  for (const bool retry_before_attach : {false, true}) {
    const Store store;
    if (!store.save("a")) return;
    const TimePoint start = TimePoint{} + 10s;
    AutomationPersistence owner;
    (void)owner.attach(store.path, counter_profile("a"), start);
    owner.publish(store.path, "a", count(5), start);
    std::error_code error;
    std::filesystem::create_directories(store.state, error);
    expect(!error && owner.checkpoint(start, true, &store.path).empty() &&
               owner.pending_count() == 1 && owner.diagnostics().size() == 1,
           "the last write of the first profile fails and stays pending");
    std::filesystem::remove(store.state, error);

    if (error || !store.remove() || !store.save("b")) return;
    if (!expect(
            layerc::platform::write_automation_state(store.path, counter_profile("b"), count(40))
                .ok(),
            "the second profile has state of its own"))
      return;
    if (retry_before_attach)
      expect(owner.checkpoint(start + 5s).empty() && owner.pending_count() == 0 &&
                 owner.diagnostics().empty() && store.stored("b") == count(40),
             "a late retry of the first profile is dropped, not written");
    const auto &entry = owner.attach(store.path, counter_profile("b"), start + 6s);
    expect(entry.values == count(40) && !entry.pending() && owner.diagnostics().empty(),
           "the second profile starts from its own state");
    owner.publish(store.path, "a", count(6), start + 6s);
    expect(owner.checkpoint(start + 20s, true).empty() && store.stored("b") == count(40),
           "nothing of the first profile reaches the second one's store");
    owner.publish(store.path, "b", count(41), start + 21s);
    expect(owner.checkpoint(start + 23s).size() == 1 && store.stored("b") == count(41),
           "the second profile's own changes are saved");
  }
}

void test_deleted_profile_leaves_no_state() {
  const Store store;
  if (!store.save()) return;
  const TimePoint start = TimePoint{} + 10s;
  AutomationPersistence owner;
  (void)owner.attach(store.path, counter_profile(), start);
  owner.publish(store.path, "game", count(3), start);
  if (!expect(owner.checkpoint(start, true).size() == 1 && store.has_state(),
              "the profile has stored state"))
    return;
  owner.publish(store.path, "game", count(4), start + 1s);
  if (!store.remove()) return;
  expect(owner.checkpoint(start + 1s, true, &store.path).empty() && owner.pending_count() == 0 &&
             !owner.next_deadline() && owner.diagnostics().empty() && !store.has_state(),
         "unsaved values end with their profile, without a fault or a retry");
  owner.publish(store.path, "game", count(5), start + 2s);
  expect(owner.checkpoint(start + 10s, true).empty() && !store.has_state(),
         "no later write brings the state back");
  if (!store.save()) return;
  AutomationPersistence restarted;
  expect(restarted.attach(store.path, counter_profile(), start + 20s).values.empty(),
         "a new profile with the same id starts without the deleted values");
}

// The unsaved values were never written, because the store was busy.
void test_recreated_profile_does_not_inherit() {
  const Store store;
  if (!store.save()) return;
  const TimePoint start = TimePoint{} + 10s;
  AutomationPersistence owner;
  (void)owner.attach(store.path, counter_profile(), start);
  owner.publish(store.path, "game", count(4), start);
  if (!store.remove()) return;
  owner.retain({});
  expect(owner.pending_count() == 0, "a deleted profile leaves nothing to write");
  if (!store.save()) return;
  expect(owner.attach(store.path, counter_profile(), start + 1s).values.empty() &&
             owner.checkpoint(start + 5s, true).empty() && !store.has_state(),
         "a new profile with the same id does not get the deleted values");
}

// The profile was deleted and stored again before the owner reloaded.
void test_missed_deletion_starts_over() {
  const TimePoint start = TimePoint{} + 10s;
  for (const bool unsaved : {false, true}) {
    const Store store;
    if (!store.save()) return;
    AutomationPersistence owner;
    (void)owner.attach(store.path, counter_profile(), start);
    owner.publish(store.path, "game", count(3), start);
    expect(owner.forget_replaced().empty() && owner.pending_count() == 1,
           "values that were never stored are not taken for deleted ones");
    if (!expect(owner.checkpoint(start, true).size() == 1 && store.has_state(),
                "the first profile has stored state"))
      return;
    if (unsaved) owner.publish(store.path, "game", count(4), start + 1s);
    expect(owner.forget_replaced().empty() && owner.find(store.path) != nullptr,
           "a reload keeps the values of a profile that is still stored");
    if (!store.remove() || !store.save()) return;
    // A write that falls due before the reload must not hide the deletion.
    expect(owner.checkpoint(start + 5s).empty() && !store.has_state(),
           "unsaved values are not written into the new profile");
    expect(owner.forget_replaced() == std::vector<std::filesystem::path>{store.path} &&
               owner.find(store.path) == nullptr && owner.pending_count() == 0,
           "the deleted profile is told apart from the new one");
    owner.publish(store.path, "game", count(5), start + 2s);
    expect(owner.checkpoint(start + 9s, true).empty() && !store.has_state(),
           "the ended session cannot write into the new profile");
    expect(owner.attach(store.path, counter_profile(), start + 10s, true).values.empty(),
           "the new profile starts without the deleted values");
  }
}

void test_replaced_profile_file_keeps_its_session() {
  const Store store;
  if (!store.save()) return;
  const TimePoint start = TimePoint{} + 10s;
  AutomationPersistence owner;
  (void)owner.attach(store.path, counter_profile(), start);
  owner.publish(store.path, "game", count(1), start);
  const auto aside = store.directory / "game.moved";
  std::error_code error;
  std::filesystem::rename(store.path, aside, error);
  expect(!error && owner.checkpoint(start + 2s).empty() && owner.pending_count() == 0 &&
             owner.diagnostics().empty(),
         "a write while the profile file is away is dropped");
  std::filesystem::rename(aside, store.path, error);
  owner.publish(store.path, "game", count(1), start + 3s);
  expect(!error && owner.checkpoint(start + 5s).size() == 1 && store.stored("game") == count(1),
         "the running session saves again once the file is back");
}

void test_state_writes_need_their_owner() {
  const Store store;
  const auto write = [&](const std::string &id) {
    return layerc::platform::write_automation_state(store.path, counter_profile(id), count(1))
        .failure;
  };
  expect(write("game") == ProfileWriteError::owner_retired &&
             !std::filesystem::exists(store.directory),
         "a state write does not create a store");
  if (!store.save()) return;
  expect(write("other") == ProfileWriteError::owner_retired && !store.has_state(),
         "another profile's state is refused");
  expect(!write("game") && store.has_state(), "the owner's state is written");

  const auto stored = layerc::test::read_file(store.path);
  if (!expect(stored.has_value() && layerc::test::write_file(store.path, "{damaged"),
              "the base profile is damaged"))
    return;
  const auto damaged = write("game");
  expect(damaged && *damaged != ProfileWriteError::owner_retired,
         "an unreadable base profile does not prove that the owner is gone");
  if (!expect(layerc::test::write_file(store.path, *stored) &&
                  layerc::platform::write_profile_bundle(store.path, base_profile(), std::nullopt,
                                                         std::nullopt)
                      .ok(),
              "the automation is removed from the profile"))
    return;
  std::error_code error;
  std::filesystem::remove(store.state, error);
  expect(write("game") == ProfileWriteError::owner_retired && !store.has_state(),
         "state ends with the automation that owns it");
}

} // namespace

int main() {
  return layerc::test::run({
      {"test_faults_show_paths_as_the_system_does", test_faults_show_paths_as_the_system_does},
      {"test_checkpoint_faults_retry_and_recovery", test_checkpoint_faults_retry_and_recovery},
      {"test_reused_path_belongs_to_the_new_profile", test_reused_path_belongs_to_the_new_profile},
      {"test_deleted_profile_leaves_no_state", test_deleted_profile_leaves_no_state},
      {"test_recreated_profile_does_not_inherit", test_recreated_profile_does_not_inherit},
      {"test_missed_deletion_starts_over", test_missed_deletion_starts_over},
      {"test_replaced_profile_file_keeps_its_session",
       test_replaced_profile_file_keeps_its_session},
      {"test_state_writes_need_their_owner", test_state_writes_need_their_owner},
  });
}
