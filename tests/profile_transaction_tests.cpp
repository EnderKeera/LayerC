// Interrupted profile transactions: every stop between the first stage file and
// the last cleanup step must reopen as the complete old or the complete new
// store, and stay that way. Runs on both store layouts.

#include "../src/platform/linux/profile_transaction_test.hpp"

#include "layerc/core/profile_modules.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/platform/profile_deletion.hpp"
#include "layerc/platform/profile_file_guard.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/profile_transaction.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include "layerc/platform/win32_handle.hpp"

#include <windows.h>
#endif

namespace {

namespace platform = layerc::platform;
using layerc::core::owned_bytes;
using layerc::test::expect;
using layerc::test::read_file;
using layerc::test::write_file;
using platform::ProfileFileMutation;
using platform::ProfileWriteError;
using platform::TransactionCut;
using platform::TransactionFault;
using platform::linux_testing::commit_profile_transaction_with_fault;
using platform::linux_testing::recover_profile_transactions_with_fault;

// Every step that runs once a transaction is finished.
constexpr std::array cleanup_cuts{
    TransactionCut::stages_removed,  TransactionCut::retired,
    TransactionCut::journal_removed, TransactionCut::backups_removed,
    TransactionCut::directory_removed};

platform::ProfileStoreRoots roots_under(const std::filesystem::path &root) {
#ifdef _WIN32
  return *platform::profile_transaction_scope(root);
#else
  return {.config_profiles = root / "config" / "layerc" / "profiles",
          .data_profiles = root / "data" / "layerc" / "profiles",
          .store = root / "data" / "layerc" / "store"};
#endif
}

// One plan with every kind of operation: two files replaced, one created and
// one deleted.
class Store {
public:
  Store() : roots(roots_under(temp_.path())) {
    base = roots.config_profiles / "game.json";
    module = roots.data_profiles / "module.bin";
    created = roots.data_profiles / "created.bin";
    removed = roots.data_profiles / "removed.bin";
    transactions = roots.store / platform::transaction_directory_name();
    ready = expect(platform::ensure_guard_transaction_roots(roots) &&
                       write_file(base, "old-base") &&
                       write_file(module, "old-module") &&
                       write_file(removed, "old-removed"),
                   "the disposable store holds its old generation");
  }

  [[nodiscard]] std::vector<ProfileFileMutation> plan() const {
    return {{.target = module, .contents = owned_bytes("new-module")},
            {.target = created, .contents = owned_bytes("new-created")},
            {.target = removed, .contents = std::nullopt},
            {.target = base, .contents = owned_bytes("new-base")}};
  }
  [[nodiscard]] bool is_old() const {
    return read_file(base) == "old-base" && read_file(module) == "old-module" &&
           read_file(removed) == "old-removed" &&
           !std::filesystem::exists(created);
  }
  [[nodiscard]] bool is_new() const {
    return read_file(base) == "new-base" && read_file(module) == "new-module" &&
           read_file(created) == "new-created" &&
           !std::filesystem::exists(removed);
  }
  [[nodiscard]] std::size_t stages() const {
    std::size_t count{};
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator
             entry(temp_.path(), error), end;
         !error && entry != end; entry.increment(error))
      count += entry->path().extension() == ".stage" ? 1U : 0U;
    return count;
  }
  // The only transaction directory, whatever it is called now.
  [[nodiscard]] std::filesystem::path only_transaction() const {
    std::filesystem::path found;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(transactions, error), end;
         !error && entry != end; entry.increment(error)) {
      if (!found.empty()) return {};
      found = entry->path();
    }
    return found;
  }
  // Reopens twice, writes once more, and reopens again. A finished transaction
  // that is still live would undo that last write.
  void settles(const bool expect_new, const std::string &label) const {
    const auto complete = [&] { return expect_new ? is_new() : is_old(); };
    expect(platform::recover_profile_transactions(roots).ok() && complete(),
           label + ": the first reopen finds one complete generation");
    expect(platform::recover_profile_transactions(roots).ok() && complete(),
           label + ": the second reopen changes nothing");
    expect(stages() == 0 && !std::filesystem::exists(transactions),
           label + ": reopening leaves no residue");
    const std::vector<ProfileFileMutation> later{
        {.target = base, .contents = owned_bytes("later-base")}};
    expect(platform::commit_profile_transaction(roots, later).ok() &&
               platform::recover_profile_transactions(roots).ok() &&
               read_file(base) == "later-base",
           label + ": a later write is never undone");
  }

private:
  layerc::test::TempDirectory temp_{"layerc-transaction"};

public:
  platform::ProfileStoreRoots roots;
  std::filesystem::path base, module, created, removed, transactions;
  bool ready{};
};

std::string label_for(const char *const what, const TransactionCut cut,
                      const bool refuse_retire) {
  return std::string(what) + ", cut " + std::to_string(static_cast<int>(cut)) +
         (refuse_retire ? ", no rename" : "");
}

// With the rename refused, cleanup never passes through the retired name.
bool reached(const TransactionCut cut, const bool refuse_retire) {
  return !refuse_retire || cut != TransactionCut::retired;
}

void committed_transactions_are_never_replayed() {
  auto cuts = std::vector(cleanup_cuts.begin(), cleanup_cuts.end());
  cuts.push_back(TransactionCut::commit_marked);
  for (const bool refuse_retire : {false, true})
    for (const auto cut : cuts) {
      const auto label = label_for("commit cleanup", cut, refuse_retire);
      const Store store;
      if (!store.ready) return;
      TransactionFault fault;
      fault.cut = cut;
      fault.refuse_retire = refuse_retire;
      const auto result =
          commit_profile_transaction_with_fault(store.roots, store.plan(), fault);
      expect(result.ok() == !reached(cut, refuse_retire) && store.is_new(),
             label + ": the interrupted commit is already published");
      store.settles(true, label);
    }
}

// Deletion order inside a directory is up to the file system: the commit marker
// or the rollback copies can go before the journal does.
void retired_transactions_are_only_deleted() {
  for (const bool without_backups : {false, true}) {
    const Store store;
    if (!store.ready) return;
    TransactionFault fault;
    fault.cut = TransactionCut::retired;
    (void)commit_profile_transaction_with_fault(store.roots, store.plan(), fault);
    const auto retired = store.only_transaction();
    if (!expect(retired.filename().string().ends_with(".retired") &&
                    std::filesystem::exists(retired / "journal.json"),
                "a finished transaction is renamed before anything is deleted"))
      return;
    std::error_code error;
    std::filesystem::remove(retired / "committed", error);
    if (without_backups) std::filesystem::remove_all(retired / "backup", error);
    store.settles(true, without_backups ? "retired without marker and copies"
                                        : "retired without marker");
  }
}

void recovery_cleanup_is_final() {
  for (const bool committed : {true, false})
    for (const bool refuse_retire : {false, true})
      for (const auto cut : cleanup_cuts) {
        const auto label =
            label_for(committed ? "recovered commit" : "recovered rollback", cut,
                      refuse_retire);
        const Store store;
        if (!store.ready) return;
        TransactionFault interrupted;
        interrupted.cut =
            committed ? TransactionCut::commit_marked : TransactionCut::published;
        // The marker is written once; the rollback starts after three files.
        if (!committed) interrupted.step = 3;
        if (!expect(!commit_profile_transaction_with_fault(
                         store.roots, store.plan(), interrupted)
                         .ok(),
                    label + ": the writer stops before its cleanup"))
          return;
        TransactionFault fault;
        fault.cut = cut;
        fault.refuse_retire = refuse_retire;
        const auto result =
            recover_profile_transactions_with_fault(store.roots, fault);
        expect(result.ok() == !reached(cut, refuse_retire) &&
                   (committed ? store.is_new() : store.is_old()),
               label + ": recovery decided before it cleaned up");
        store.settles(committed, label);
      }
}

void in_process_rollback_cleanup_is_final() {
  for (const bool refuse_retire : {false, true})
    for (const auto cut : cleanup_cuts) {
      const auto label = label_for("rollback cleanup", cut, refuse_retire);
      const Store store;
      if (!store.ready) return;
      TransactionFault fault;
      fault.cut = cut;
      fault.refuse_publish = 3;
      fault.refuse_retire = refuse_retire;
      expect(commit_profile_transaction_with_fault(store.roots, store.plan(), fault)
                         .failure == ProfileWriteError::io_failed &&
                 store.is_old(),
             label + ": a failed publish restores every earlier operation");
      store.settles(false, label);
    }
}

// When neither the rename nor the journal deletion works, the directory must
// stay whole. Whether writers may go on depends on how it ended.
void unretired_transactions_stay_complete() {
  TransactionFault stuck;
  stuck.refuse_retire = true;
  stuck.refuse_journal_removal = true;
  {
    const Store store;
    if (!store.ready) return;
    expect(commit_profile_transaction_with_fault(store.roots, store.plan(), stuck)
                   .ok() &&
               store.is_new(),
           "cleanup trouble does not fail a durable commit");
    const auto left = store.only_transaction();
    expect(std::filesystem::exists(left / "journal.json") &&
               std::filesystem::exists(left / "committed") &&
               std::filesystem::exists(left / "backup"),
           "a commit that cannot be retired keeps its marker and copies");
    expect(recover_profile_transactions_with_fault(store.roots, stuck).ok() &&
               store.is_new(),
           "a commit that cannot be retired does not block writers");
    store.settles(true, "stuck commit");
  }
  const Store store;
  if (!store.ready) return;
  TransactionFault interrupted;
  interrupted.cut = TransactionCut::published;
  interrupted.step = 2;
  (void)commit_profile_transaction_with_fault(store.roots, store.plan(), interrupted);
  expect(recover_profile_transactions_with_fault(store.roots, stuck).failure ==
                 ProfileWriteError::recovery_blocked &&
             store.is_old(),
         "a rollback that could still replay blocks the next writer");
  expect(commit_profile_transaction_with_fault(store.roots, store.plan(), stuck)
                     .failure == ProfileWriteError::recovery_blocked &&
             store.is_old(),
         "no new write lands under a live rollback journal");
  store.settles(false, "stuck rollback");
}

void interrupted_staging_leaves_nothing() {
  // The plan writes three files; the deletion needs no stage.
  for (std::size_t step = 1; step <= 3; ++step) {
    const auto label = "stop after stage " + std::to_string(step);
    const Store store;
    if (!store.ready) return;
    TransactionFault fault;
    fault.cut = TransactionCut::stage_written;
    fault.step = step;
    expect(commit_profile_transaction_with_fault(store.roots, store.plan(), fault)
                       .failure == ProfileWriteError::io_failed &&
               store.stages() == step && store.is_old(),
           label + ": stage files stand beside untouched targets");
    // Not part of any transaction, so recovery has no claim to it.
    const auto foreign = store.roots.data_profiles / ".layerc-other-0.stage";
    expect(write_file(foreign, "foreign"), label + ": a foreign file is stored");
    expect(platform::recover_profile_transactions(store.roots).ok() &&
               store.stages() == 1 && read_file(foreign) == "foreign",
           label + ": recovery removes exactly the listed stage files");
    std::error_code error;
    std::filesystem::remove(foreign, error);
    store.settles(false, label);
  }
}

void unreadable_and_damaged_inventories() {
  TransactionFault fault;
  fault.cut = TransactionCut::stage_written;
  fault.step = 2;
  {
    const Store store;
    if (!store.ready) return;
    (void)commit_profile_transaction_with_fault(store.roots, store.plan(), fault);
    const auto inventory = store.only_transaction() / "staging.json";
    const auto aside = store.roots.store / "inventory-aside";
    std::error_code error;
    std::filesystem::rename(inventory, aside, error);
    if (!expect(!error && std::filesystem::create_directory(inventory, error),
                "the inventory is made unreadable"))
      return;
    expect(platform::recover_profile_transactions(store.roots).failure ==
                   ProfileWriteError::recovery_blocked &&
               store.stages() == 2,
           "an unreadable inventory keeps its evidence and blocks writers");
    std::filesystem::remove(inventory, error);
    std::filesystem::rename(aside, inventory, error);
    expect(!error, "the inventory is readable again");
    store.settles(false, "restored inventory");
  }
  const Store store;
  if (!store.ready) return;
  (void)commit_profile_transaction_with_fault(store.roots, store.plan(), fault);
  expect(write_file(store.only_transaction() / "staging.json", "not json"),
         "the inventory is damaged");
  expect(platform::recover_profile_transactions(store.roots).ok() &&
             store.is_old() && !std::filesystem::exists(store.transactions),
         "a damaged inventory proves that nothing was published");
}

// The active store of either platform, below one disposable directory.
struct ActiveStore {
  layerc::test::TempDirectory temp{"layerc-profile-deletion"};
  layerc::test::ScopedEnvironment profiles{"LAYERC_PROFILE_DIR",
                                           temp.path() / "profiles"};
  layerc::test::ScopedEnvironment home{"HOME", temp.path()};
  layerc::test::ScopedEnvironment config{"XDG_CONFIG_HOME",
                                         temp.path() / "config"};
  layerc::test::ScopedEnvironment data{"XDG_DATA_HOME", temp.path() / "data"};
  std::filesystem::path directory = platform::profile_directory();
  std::filesystem::path path = directory / "game.json";
};

using Files = std::vector<std::pair<std::filesystem::path, std::string>>;

bool holds(const Files &files) {
  return std::ranges::all_of(files, [](const auto &file) {
    return read_file(file.first) == file.second;
  });
}

bool holds_none(const Files &files) {
  return std::ranges::none_of(files, [](const auto &file) {
    return std::filesystem::exists(file.first);
  });
}

#ifdef _WIN32
constexpr bool keeps_copy = true;
#else
constexpr bool keeps_copy = false; // a split store deletes without a copy
#endif

// Its paths lead out of the store, so it must not name a file to delete.
void hostile_inventories_delete_nothing() {
  TransactionFault fault;
  fault.cut = TransactionCut::stage_written;
  const Store store;
  if (!store.ready) return;
  (void)commit_profile_transaction_with_fault(store.roots, store.plan(), fault);
  const auto transaction = store.only_transaction();
  auto inventory = read_file(transaction / "staging.json").value_or("");
  const auto name = inventory.find("created.bin");
  if (!expect(name != std::string::npos, "the inventory names a created file")) return;
  inventory.insert(name, "../");
  std::vector<std::filesystem::path> outside;
  for (int index = 0; index < 4; ++index)
    outside.push_back(store.roots.data_profiles.parent_path() /
                      (".layerc-" + transaction.filename().string() + "-" +
                       std::to_string(index) + ".stage"));
  expect(write_file(transaction / "staging.json", inventory) &&
             std::ranges::all_of(outside, [](const auto &file) {
               return write_file(file, "outside");
             }),
         "the inventory points out of the store");
  expect(platform::recover_profile_transactions(store.roots).ok() && store.is_old() &&
             std::ranges::all_of(outside, [](const auto &file) {
               return read_file(file) == "outside";
             }),
         "recovery deletes nothing outside the store");
  std::error_code error;
  for (const auto &file : outside) std::filesystem::remove(file, error);
}

#ifdef _WIN32
// What a scanner does: reading without letting others delete.
platform::OwnedHandle hold(const std::filesystem::path &file) {
  return platform::OwnedHandle(CreateFileW(file.c_str(), GENERIC_READ,
                                           FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                           FILE_ATTRIBUTE_NORMAL, nullptr));
}

void held_stages_are_deleted_later() {
  const Store store;
  if (!store.ready) return;
  TransactionFault fault;
  fault.cut = TransactionCut::published;
  (void)commit_profile_transaction_with_fault(store.roots, store.plan(), fault);
  std::filesystem::path stage;
  for (const auto &entry :
       std::filesystem::directory_iterator(store.roots.data_profiles))
    if (entry.path().extension() == ".stage") stage = entry.path();
  auto held = hold(stage);
  if (!expect(held.valid(), "a stage file is held open")) return;
  expect(platform::recover_profile_transactions(store.roots).ok() &&
             store.is_old() && std::filesystem::exists(stage) &&
             !std::filesystem::exists(store.only_transaction() / "journal.json"),
         "the rollback is final although a stage file stays");
  held.reset();
  store.settles(false, "released stage");
}

void a_held_target_undoes_the_rest() {
  const Store store;
  if (!store.ready) return;
  auto held = hold(store.removed);
  expect(held.valid() &&
             platform::commit_profile_transaction(store.roots, store.plan())
                     .failure == ProfileWriteError::io_failed &&
             store.is_old(),
         "a deletion that is refused rolls back the operations before it");
  held.reset();
  store.settles(false, "released target");
}

void a_deep_store_still_gets_its_copy() {
  const layerc::test::TempDirectory temp{"layerc-deep"};
  constexpr std::size_t depth = 150;
  const auto used = temp.path().native().size() + 1U;
  if (!expect(used < depth, "the temporary directory is short enough")) return;
  const auto directory = temp.path() / std::string(depth - used, 'd');
  const auto path = directory / "game.json";
  const auto module =
      platform::sidecar_paths(path, layerc::core::ProfileModuleKind::visual).primary;
  if (!expect(platform::recover_profile_transactions(directory).ok() &&
                  write_file(path, "base") && write_file(module, "module"),
              "a profile deep in the file system is stored"))
    return;
  platform::DeletedProfileCopy copy{.name = std::string(60, 'n'), .directory = {}};
  expect(platform::commit_profile_transaction(
             directory,
             [&](std::vector<ProfileFileMutation> &mutations) {
               return platform::plan_profile_deletion(path, mutations, &copy);
             })
                 .ok() &&
             !std::filesystem::exists(path) &&
             read_file(copy.directory / "game.json") == "base" &&
             read_file(copy.directory / module.lexically_relative(directory)) ==
                 "module",
         "its copy gets a shorter folder name instead of failing");
}
#endif

void interrupted_deletion_is_all_or_nothing() {
  const auto visual = layerc::core::ProfileModuleKind::visual;
  // Six files: base, its backup, a module with its marker, and state.
  constexpr std::size_t file_count = 6;
  constexpr std::size_t operations = keeps_copy ? 2 * file_count : file_count;
  // One stop after every operation, and one after the commit marker.
  for (std::size_t step = 1; step <= operations + 1; ++step) {
    const bool committed = step > operations;
    const auto label = "deletion stopped after operation " + std::to_string(step);
    const ActiveStore store;
    const auto &path = store.path;
    const auto sidecar = platform::sidecar_paths(path, visual);
    const auto state = platform::automation_state_path(path);
    const Files files{{path, "base"},
                      {platform::recovery_backup_path(path), "base backup"},
                      {sidecar.primary, "module"},
                      {sidecar.backup, "module backup"},
                      {sidecar.marker, "marker"},
                      {state, "state"}};
    // Creates private store directories on Linux before the files are written.
    if (!expect(files.size() == file_count &&
                    platform::recover_profile_transactions(store.directory).ok() &&
                    std::ranges::all_of(files,
                                        [](const auto &file) {
                                          return write_file(file.first, file.second);
                                        }),
                label + ": a profile with recovery copies and state is stored"))
      return;
    platform::DeletedProfileCopy copy{.name = "My: game", .directory = {}};
    const auto plan = [&](std::vector<ProfileFileMutation> &mutations) {
      return platform::plan_profile_deletion(path, mutations,
                                             keeps_copy ? &copy : nullptr);
    };
    TransactionFault fault;
    fault.cut = committed ? TransactionCut::commit_marked : TransactionCut::published;
    fault.step = committed ? 1 : step;
    expect(commit_profile_transaction_with_fault(store.directory, plan, fault)
                   .failure == ProfileWriteError::io_failed,
           label + ": the deletion was interrupted");
    expect(platform::recover_profile_transactions(store.directory).ok() &&
               (committed ? holds_none(files) : holds(files)),
           label + ": reopening finds the whole profile or none of it");
    if constexpr (keeps_copy) {
      expect(copy.directory == store.directory / "_deleted" / "My_ game-1",
             label + ": the copy has a readable folder of its own");
      Files copies;
      for (const auto &[file, contents] : files)
        copies.emplace_back(
            copy.directory / file.lexically_relative(store.directory), contents);
      expect(committed ? holds(copies) : holds_none(copies),
             label + ": the copy is complete exactly when the profile is gone");
      platform::remove_empty_deleted_copies(copy.directory);
      expect(committed ? holds(copies)
                       : !std::filesystem::exists(store.directory / "_deleted"),
             label + ": only empty copy folders are tidied away");
    }
  }
}

void deletion_refuses_what_it_cannot_restore() {
  const ActiveStore store;
  if (!expect(platform::recover_profile_transactions(store.directory).ok(),
              "the store exists"))
    return;
  const auto remove = [&] {
    return platform::commit_profile_transaction(
        store.directory, [&](std::vector<ProfileFileMutation> &mutations) {
          return platform::plan_profile_deletion(store.path, mutations);
        });
  };
  expect(remove().failure == ProfileWriteError::invalid_input,
         "a profile without files cannot be deleted");
  std::error_code error;
  std::filesystem::create_directory(platform::recovery_backup_path(store.path), error);
  expect(!error && write_file(store.path, "base") &&
             remove().failure == ProfileWriteError::io_failed &&
             read_file(store.path) == "base",
         "a directory in place of a profile file stops the whole deletion");
}

} // namespace

int main() {
  return layerc::test::run({
      LAYERC_TEST_CASE(committed_transactions_are_never_replayed),
      LAYERC_TEST_CASE(retired_transactions_are_only_deleted),
      LAYERC_TEST_CASE(recovery_cleanup_is_final),
      LAYERC_TEST_CASE(in_process_rollback_cleanup_is_final),
      LAYERC_TEST_CASE(unretired_transactions_stay_complete),
      LAYERC_TEST_CASE(interrupted_staging_leaves_nothing),
      LAYERC_TEST_CASE(unreadable_and_damaged_inventories),
      LAYERC_TEST_CASE(hostile_inventories_delete_nothing),
#ifdef _WIN32
      LAYERC_TEST_CASE(held_stages_are_deleted_later),
      LAYERC_TEST_CASE(a_held_target_undoes_the_rest),
      LAYERC_TEST_CASE(a_deep_store_still_gets_its_copy),
#endif
      LAYERC_TEST_CASE(interrupted_deletion_is_all_or_nothing),
      LAYERC_TEST_CASE(deletion_refuses_what_it_cannot_restore),
  });
}
