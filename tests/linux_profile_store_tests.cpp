#include "layerc/core/companion.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/platform/durable_file.hpp"
#include "layerc/platform/profile_store_linux.hpp"
#include "layerc/platform/profile_transaction.hpp"
#include "profile_transaction_test.hpp"
#include "storable_profile.hpp"
#include "test_support.hpp"
#include "visual_asset_load_contract.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

using layerc::test::expect;

enum class DirectoryFault { none, backup, transactions, ancestor, target, commit };
DirectoryFault directory_fault{};
std::filesystem::path fault_target;
std::filesystem::path fault_ancestor;
int failures_remaining{};
int injected_failures{};

using layerc::core::owned_bytes;
using layerc::test::read_file;
using layerc::test::write_file;

void test_bounded_file_read_statuses() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto path = temporary.path() / "bounded-read.bin";
  expect(write_file(path, "abcde"), "bounded-read fixture should be written");
  const auto missing = layerc::platform::read_durable_file(temporary.path() / "missing.bin", 4U);
  const auto oversized = layerc::platform::read_durable_file(path, 4U);
  const auto successful = layerc::platform::read_durable_file(path, 5U);
  expect(missing.status == layerc::platform::FileReadStatus::missing &&
             oversized.status == layerc::platform::FileReadStatus::too_large &&
             successful.status == layerc::platform::FileReadStatus::ok &&
             successful.bytes.size() == 5U,
         "bounded reads should distinguish missing, oversize, and successful files");
}

std::string profile_json(std::string id) {
  layerc::core::GameProfile profile;
  profile.id = std::move(id);
  profile.name = profile.id;
  profile.game.executable_name = "game.exe";
  profile.cooldowns.push_back({.id = "dash", .name = "Dash", .duration = std::chrono::seconds(5)});
  profile.panels.push_back({.id = "main", .name = "Main", .bar = {}, .cooldown_ids = {"dash"}});
  profile.bindings.push_back(
      {.cooldown_id = "dash",
       .chord = {.tokens = {{.device = layerc::core::InputDevice::keyboard, .code = 30}}}});
  return layerc::core::serialize_profile_json(profile);
}

layerc::platform::ProfileStoreRoots roots_under(const std::filesystem::path &root) {
  return {.config_profiles = root / "config" / "layerc" / "profiles",
          .data_profiles = root / "data" / "layerc" / "profiles",
          .store = root / "data" / "layerc" / "store"};
}

bool owner_only_directory(const std::filesystem::path &path) {
  struct stat status{};
  return ::lstat(path.c_str(), &status) == 0 && S_ISDIR(status.st_mode) &&
         (status.st_mode & 0777) == 0700 && status.st_uid == ::geteuid();
}

bool owner_only_file(const std::filesystem::path &path) {
  struct stat status{};
  return ::lstat(path.c_str(), &status) == 0 && S_ISREG(status.st_mode) &&
         (status.st_mode & 0777) == 0600 && status.st_uid == ::geteuid();
}

std::size_t stage_file_count(const std::filesystem::path &directory) {
  std::error_code error;
  std::size_t count{};
  for (std::filesystem::directory_iterator iterator(directory, error), end;
       !error && iterator != end; iterator.increment(error))
    if (iterator->path().extension() == ".stage") ++count;
  return error ? 0U : count;
}

void test_xdg_roots_and_permissions() {
  const auto fallback = layerc::platform::profile_store_roots_from(
      "/home/tester", "relative-config", "relative-data");
  expect(fallback.config_profiles == "/home/tester/.config/layerc/profiles" &&
             fallback.data_profiles == "/home/tester/.local/share/layerc/profiles" &&
             fallback.store == "/home/tester/.local/share/layerc/store",
         "relative XDG roots should use absolute HOME fallbacks");

  const auto overridden =
      layerc::platform::profile_store_roots_from("/home/tester", "/config", "/data");
  expect(overridden.config_profiles == "/config/layerc/profiles" &&
             overridden.data_profiles == "/data/layerc/profiles" &&
             overridden.store == "/data/layerc/store",
         "absolute XDG roots should be retained");
  expect(layerc::platform::profile_store_roots_from("relative").store.empty(),
         "relative HOME should not produce storage roots");

  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto roots = roots_under(temporary.path());
  expect(layerc::platform::ensure_profile_store_roots(roots),
         "LayerC XDG directories should be created");
  expect(owner_only_directory(roots.config_profiles.parent_path()) &&
             owner_only_directory(roots.config_profiles) &&
             owner_only_directory(roots.data_profiles.parent_path()) &&
             owner_only_directory(roots.data_profiles) && owner_only_directory(roots.store),
         "LayerC XDG directories should be owner-only");

  const auto outside = temporary.path() / "outside";
  std::error_code error;
  std::filesystem::create_directory(outside, error);
  const auto link = temporary.path() / "linked-config";
  std::filesystem::create_directory_symlink(outside, link, error);
  auto linked_roots = roots;
  linked_roots.config_profiles = link / "profiles";
  expect(!error && !layerc::platform::ensure_profile_store_roots(linked_roots),
         "XDG roots containing symlinks should be rejected");
}

void test_profile_directory_scan_resolves_ids() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto profiles = temporary.path() / "profiles";
  std::error_code error;
  std::filesystem::create_directories(profiles / "nested", error);
  expect(!error && write_file(profiles / "Friendly Name.JSON", profile_json("actual-id")) &&
             write_file(profiles / "nested" / "ignored.json", profile_json("nested-id")) &&
             write_file(profiles / "broken.json", "not json"),
         "profile scan fixtures should be written");

  const auto scan = layerc::platform::scan_profile_directory(profiles);
  const auto *resolved = scan.find("actual-id");
  expect(scan.error.empty() && !scan.faults.empty() && !scan.warning_text().empty() &&
             resolved != nullptr && resolved->path.filename() == "Friendly Name.JSON" &&
             scan.find("nested-id") == nullptr,
         "profile scan should casefold JSON extensions, warn on invalid data, "
         "stay top-level, and resolve parsed ids");

  expect(write_file(profiles / "duplicate.json", profile_json("actual-id")),
         "duplicate profile fixture should be written");
  const auto duplicate = layerc::platform::scan_profile_directory(profiles);
  expect(duplicate.error.find("duplicate profile id 'actual-id'") != std::string::npos,
         "profile scan should reject duplicate parsed ids explicitly");

  const auto not_directory = temporary.path() / "not-a-directory";
  expect(write_file(not_directory, "fixture"), "non-directory scan fixture should be written");
  const auto failed = layerc::platform::scan_profile_directory(not_directory);
  expect(!failed.error.empty(), "profile scan should report directory enumeration failure");
}

void test_transaction_parameter_lifetimes() {
  using layerc::platform::ProfileFileMutation;
  using layerc::platform::ProfileMutationPlan;
  using layerc::platform::ProfileTransactionScope;
  static_assert(std::is_copy_constructible_v<ProfileMutationPlan>);
  static_assert(std::is_copy_constructible_v<ProfileTransactionScope>);

  const layerc::test::TempDirectory temporary("layerc-store-test");
  const ProfileTransactionScope scope(roots_under(temporary.path()));
  const auto copied_scope = scope;
  expect(layerc::platform::ensure_profile_store_roots(*copied_scope.resolve()),
         "lifetime test roots should be created");
  const auto target = roots_under(temporary.path()).config_profiles / "owned.json";
  const auto plan = [&] {
    const ProfileMutationPlan original(std::vector<ProfileFileMutation>{
        {.target = target, .contents = owned_bytes("owned mutation bytes")}});
    const ProfileMutationPlan copy = original;
    return copy;
  }();
  expect(layerc::platform::commit_profile_transaction(copied_scope, plan).ok() &&
             read_file(target) == "owned mutation bytes",
         "copied plans and scopes should own temporary mutations and roots");
  expect(layerc::platform::recover_profile_transactions(copied_scope).ok(),
         "retained temporary roots should support recovery");
}

void test_transaction_validation_and_locking() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto roots = roots_under(temporary.path());
  expect(layerc::platform::ensure_profile_store_roots(roots),
         "transaction roots should be created");

  const layerc::platform::ProfileFileMutation outside = {
      .target = temporary.path() / "outside.json", .contents = owned_bytes("x")};
  expect(layerc::platform::commit_profile_transaction(roots, std::span(&outside, 1)).failure ==
             layerc::platform::ProfileWriteError::scope_rejected,
         "transaction targets outside config/data roots should be rejected");
  expect(layerc::platform::commit_profile_transaction(
             roots, std::span<const layerc::platform::ProfileFileMutation>{})
                 .failure == layerc::platform::ProfileWriteError::invalid_input,
         "an empty transaction should report invalid input");
  const layerc::platform::ProfileFileMutation create = {
      .target = roots.config_profiles / "create-only.json", .contents = owned_bytes("first")};
  expect(
      static_cast<bool>(layerc::platform::commit_profile_transaction(roots, std::span(&create, 1))),
      "the first create-only write should publish");
  auto create_again = create;
  create_again.must_be_absent = true;
  expect(layerc::platform::commit_profile_transaction(roots, std::span(&create_again, 1)).failure ==
             layerc::platform::ProfileWriteError::target_exists,
         "a create-only write over an existing file should report target_exists");
  const layerc::platform::ProfileFileMutation traversal = {
      .target = roots.config_profiles / ".." / "escape.json", .contents = owned_bytes("x")};
  expect(!layerc::platform::commit_profile_transaction(roots, std::span(&traversal, 1)),
         "transaction traversal should be rejected");

  const auto symlink_parent = roots.data_profiles / "linked";
  std::error_code error;
  std::filesystem::create_directory(temporary.path() / "outside-data", error);
  std::filesystem::create_directory_symlink(temporary.path() / "outside-data", symlink_parent,
                                            error);
  const layerc::platform::ProfileFileMutation escaped = {.target = symlink_parent / "asset.bin",
                                                         .contents = owned_bytes("x")};
  expect(!error && !layerc::platform::commit_profile_transaction(roots, std::span(&escaped, 1)),
         "transaction symlink escape should be rejected");

  const auto target = roots.config_profiles / "locked.json";
  const layerc::platform::ProfileFileMutation mutation = {.target = target,
                                                          .contents = owned_bytes("new")};
  const auto lock_path = roots.store / "lock";
  const int lock = ::open(lock_path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  expect(lock >= 0 && ::flock(lock, LOCK_EX | LOCK_NB) == 0, "test should acquire the store lock");
  expect(layerc::platform::commit_profile_transaction(roots, std::span(&mutation, 1)).failure ==
             layerc::platform::ProfileWriteError::lock_busy,
         "a second writer should not bypass the store lock");
  if (lock >= 0) {
    (void)::flock(lock, LOCK_UN);
    ::close(lock);
  }
  expect(owner_only_file(lock_path), "the writer lock should be owner-only");
}

void test_corrupt_journal_self_heals() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto roots = roots_under(temporary.path());
  expect(layerc::platform::ensure_profile_store_roots(roots),
         "corrupt-journal test directories should be created");

  const auto transaction = roots.store / "transactions" / "corrupt";
  expect(write_file(transaction / "journal.json", "not json"),
         "corrupt journal fixture should be written");
  expect(layerc::platform::recover_profile_transactions(roots).ok(),
         "recovery should survive an unparseable journal");
  bool quarantined{};
  for (std::filesystem::directory_iterator iterator(roots.store / "transactions"), end;
       iterator != end; ++iterator)
    quarantined =
        quarantined || iterator->path().filename().string().find(".corrupt-") != std::string::npos;
  expect(quarantined, "unparseable journals should be quarantined, not "
                      "deleted, preserving the only record of the "
                      "half-published transaction");
  expect(!std::filesystem::exists(transaction),
         "the original corrupt directory should be renamed aside");
  expect(layerc::platform::recover_profile_transactions(roots).ok(),
         "a second recovery should leave quarantined evidence alone");

  const auto target = roots.config_profiles / "recovered.json";
  const layerc::platform::ProfileFileMutation mutation = {.target = target,
                                                          .contents = owned_bytes("committed")};
  expect(layerc::platform::commit_profile_transaction(roots, std::span(&mutation, 1)) &&
             read_file(target) == "committed",
         "a later transaction should commit after corrupt recovery");
}

void test_precreated_stage_symlink_is_rejected() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto victim = temporary.path() / "victim";
  const auto stage = temporary.path() / "precreated.stage";
  expect(write_file(victim, "untouched"), "symlink victim should be written");

  std::error_code error;
  std::filesystem::create_symlink(victim, stage, error);
  const auto replacement = owned_bytes("replaced");
  expect(!error && !layerc::platform::create_durable_file(stage, replacement) &&
             read_file(victim) == "untouched",
         "durable create should reject a precreated stage symlink");
}

void test_concurrent_create_only_has_one_winner() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto roots = roots_under(temporary.path());
  expect(layerc::platform::ensure_profile_store_roots(roots),
         "concurrent-writer test directories should be created");

  int gate[2]{};
  expect(::pipe(gate) == 0, "concurrent writers should create a start gate");
  const auto target = roots.config_profiles / "create-only.json";
  const std::array<std::string_view, 2> contents{"writer-a", "writer-b"};
  std::array<pid_t, 2> children{};
  for (std::size_t index{}; index < children.size(); ++index) {
    children[index] = ::fork();
    if (children[index] == 0) {
      ::close(gate[1]);
      char token{};
      if (::read(gate[0], &token, 1) != 1) _exit(2);
      ::close(gate[0]);
      const layerc::platform::ProfileFileMutation mutation = {
          .target = target, .contents = owned_bytes(contents[index]), .must_be_absent = true};
      _exit(layerc::platform::commit_profile_transaction(roots, std::span(&mutation, 1)) ? 0 : 1);
    }
  }
  ::close(gate[0]);
  const char tokens[] = {'a', 'b'};
  const bool started =
      ::write(gate[1], tokens, sizeof(tokens)) == static_cast<ssize_t>(sizeof(tokens));
  ::close(gate[1]);

  std::array<int, 2> statuses{};
  bool waited = started;
  for (std::size_t index{}; index < children.size(); ++index)
    waited = children[index] > 0 &&
             ::waitpid(children[index], &statuses[index], 0) == children[index] && waited;

  std::size_t winners{};
  std::optional<std::size_t> winner;
  for (std::size_t index{}; index < statuses.size(); ++index) {
    if (WIFEXITED(statuses[index]) && WEXITSTATUS(statuses[index]) == 0) {
      ++winners;
      winner = index;
    }
  }
  expect(waited && winners == 1 && winner.has_value() && read_file(target) == contents[*winner],
         "concurrent create-only writers should preserve exactly one winner");
}

void test_cross_root_publish_and_recovery() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto roots = roots_under(temporary.path());
  expect(layerc::platform::ensure_profile_store_roots(roots),
         "cross-root test directories should be created");

  const auto profile = roots.config_profiles / "game.json";
  const auto visual = roots.data_profiles / "game" / "visual.json";
  const auto automation = roots.data_profiles / "game" / "automation.json";
  const std::array mutations{
      layerc::platform::ProfileFileMutation{.target = profile,
                                            .contents = owned_bytes("new-profile")},
      layerc::platform::ProfileFileMutation{.target = visual,
                                            .contents = owned_bytes("new-visual")},
      layerc::platform::ProfileFileMutation{.target = automation,
                                            .contents = owned_bytes("new-automation")},
  };

  for (std::size_t publish_count = 1; publish_count <= mutations.size(); ++publish_count) {
    expect(write_file(profile, "old-profile") && write_file(visual, "old-visual") &&
               write_file(automation, "old-automation"),
           "baseline files should be reset");
    expect(!layerc::platform::linux_testing::commit_profile_transaction_fail_after_publish(
               roots, mutations, publish_count),
           "fault injection should interrupt the transaction");
    expect(std::filesystem::exists(roots.store / "transactions"),
           "faulted transactions should retain a data-root journal");
    if (publish_count < mutations.size())
      expect(read_file(profile) == "old-profile",
             "profile JSON should publish after every data mutation");
    if (publish_count == 1)
      expect(stage_file_count(visual.parent_path()) == 1 &&
                 stage_file_count(profile.parent_path()) == 1,
             "unpublished files should remain staged beside destinations");

    expect(layerc::platform::recover_profile_transactions(roots).ok(),
           "faulted cross-root transaction should recover");
    expect(read_file(profile) == "old-profile" && read_file(visual) == "old-visual" &&
               read_file(automation) == "old-automation",
           "recovery should restore the complete prior profile");
    expect(!std::filesystem::exists(roots.store / "transactions"),
           "recovery should remove transaction residue");
  }

  expect(layerc::platform::commit_profile_transaction(roots, mutations).ok(),
         "cross-root transaction should commit");
  expect(read_file(profile) == "new-profile" && read_file(visual) == "new-visual" &&
             read_file(automation) == "new-automation",
         "successful transaction should publish data first and profile last");
}

void test_directory_durability_failures() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto roots = roots_under(temporary.path());
  expect(layerc::platform::ensure_profile_store_roots(roots),
         "durability fixture roots should be created");
  const auto target = roots.config_profiles / "durable.json";
  const layerc::platform::ProfileFileMutation mutation{.target = target,
                                                       .contents = owned_bytes("new")};
  fault_target = target;
  fault_ancestor = roots.store.parent_path();
  const auto inject = [](const DirectoryFault fault, const int remaining = -1) {
    directory_fault = fault;
    failures_remaining = remaining;
    injected_failures = 0;
  };

  for (const auto fault :
       {DirectoryFault::backup, DirectoryFault::transactions, DirectoryFault::ancestor}) {
    expect(write_file(target, "old"), "reset pre-publication fixture");
    inject(fault);
    const bool committed =
        layerc::platform::commit_profile_transaction(roots, std::span{&mutation, 1}).ok();
    directory_fault = DirectoryFault::none;
    expect(!committed && injected_failures > 0 && read_file(target) == "old",
           "a failed backup or ancestor barrier prevents target publication");
    expect(layerc::platform::recover_profile_transactions(roots).ok(),
           "a failed preparation remains recoverable");
  }

  expect(write_file(target, "old"), "reset publication fixture");
  inject(DirectoryFault::target);
  const bool committed =
      layerc::platform::commit_profile_transaction(roots, std::span{&mutation, 1}).ok();
  directory_fault = DirectoryFault::none;
  expect(!committed && injected_failures >= 2 && read_file(target) == "new" &&
             std::filesystem::exists(roots.store / "transactions"),
         "persistent publication fsync failure reports failure and retains evidence");
  expect(layerc::platform::recover_profile_transactions(roots) && read_file(target) == "old" &&
             layerc::platform::recover_profile_transactions(roots),
         "unacknowledged publication recovers the old document idempotently");

  inject(DirectoryFault::target, 1);
  const bool retried =
      layerc::platform::commit_profile_transaction(roots, std::span{&mutation, 1}).ok();
  directory_fault = DirectoryFault::none;
  expect(retried && injected_failures == 1 && read_file(target) == "new" &&
             !std::filesystem::exists(roots.store / "transactions"),
         "a transient publication fault is acknowledged only after a successful retry");

  expect(write_file(target, "old"), "reset commit-marker fixture");
  inject(DirectoryFault::commit);
  const bool marker_confirmed =
      layerc::platform::commit_profile_transaction(roots, std::span{&mutation, 1}).ok();
  expect(!marker_confirmed && injected_failures > 0 &&
             std::filesystem::exists(roots.store / "transactions"),
         "an unconfirmed commit marker retains evidence");
  expect(!layerc::platform::recover_profile_transactions(roots) &&
             std::filesystem::exists(roots.store / "transactions"),
         "recovery also retains evidence while the commit flush keeps failing");
  directory_fault = DirectoryFault::none;
  expect(layerc::platform::recover_profile_transactions(roots) && read_file(target) == "new" &&
             layerc::platform::recover_profile_transactions(roots),
         "confirmed committed recovery keeps new bytes and is idempotent");
}

} // namespace

// Linker wrapping is confined to this test executable, with no production
// switches or changes to the actual durable-file implementation.
extern "C" int __real_fsync(int descriptor);
extern "C" int __wrap_fsync(const int descriptor) {
  if (directory_fault != DirectoryFault::none && failures_remaining != 0) {
    struct stat status{};
    if (::fstat(descriptor, &status) == 0 && S_ISDIR(status.st_mode)) {
      std::array<char, 4096> buffer{};
      const auto fd_path = "/proc/self/fd/" + std::to_string(descriptor);
      const auto length = ::readlink(fd_path.c_str(), buffer.data(), buffer.size() - 1);
      if (length > 0) {
        const std::filesystem::path directory{
            std::string(buffer.data(), static_cast<std::size_t>(length))};
        std::error_code error;
        const bool fail =
            (directory_fault == DirectoryFault::backup && directory.filename() == "backup") ||
            (directory_fault == DirectoryFault::transactions &&
             directory.filename() == "transactions") ||
            (directory_fault == DirectoryFault::ancestor && directory == fault_ancestor) ||
            (directory_fault == DirectoryFault::target && directory == fault_target.parent_path() &&
             read_file(fault_target) == "new") ||
            (directory_fault == DirectoryFault::commit &&
             std::filesystem::exists(directory / "committed", error));
        if (fail) {
          ++injected_failures;
          if (failures_remaining > 0) --failures_remaining;
          errno = EIO;
          return -1;
        }
      }
    }
  }
  return __real_fsync(descriptor);
}

namespace {
void test_profile_store_filename_policy() {
  using layerc::platform::profile_store_filename;
  expect(profile_store_filename("My Game_2") == "my-game-2.json" &&
             profile_store_filename("../etc/passwd") == "etc-passwd.json" &&
             profile_store_filename("--") == "profile.json",
         "profile ids map to one flat, sanitized store filename");
  expect(profile_store_filename("AuX") == "profile-aux.json" &&
             profile_store_filename("COM1", 2) == "profile-com1-2.json" &&
             profile_store_filename("lpt9") == "profile-lpt9.json" &&
             profile_store_filename("com10") == "com10.json",
         "flat names avoid reserved device basenames on other platforms");
  const std::string prefix(300, 'a');
  expect(profile_store_filename(prefix, 1024).string().size() <= 240 &&
             profile_store_filename(prefix) != profile_store_filename(prefix + "x"),
         "long ids keep distinct bounded filenames with room for collision suffixes");
}

void test_directory_capacity() {
  using namespace layerc::platform;
  const layerc::test::TempDirectory temporary("layerc-store-limit");
  const auto roots = roots_under(temporary.path());
  if (!expect(ensure_profile_store_roots(roots), "create the bounded store")) return;
  const auto &directory = roots.config_profiles;
  for (std::size_t i = 1; i < max_profile_directory_entries; ++i)
    if (!expect(write_file(directory / std::to_string(i), ""), "fill the store")) return;
  const auto path = directory / "last.json";
  const ProfileFileMutation create{path, owned_bytes("first")};
  expect(commit_profile_transaction(roots, std::span(&create, 1)).ok(),
         "the final available entry is usable");
  const std::array replace{ProfileFileMutation{path, owned_bytes("second")},
                           ProfileFileMutation{recovery_backup_path(path), owned_bytes("first")}};
  expect(check_profile_directory_capacity(directory, replace).failure ==
                 ProfileWriteError::resource_limit &&
             commit_profile_transaction(roots, replace).failure ==
                 ProfileWriteError::resource_limit &&
             layerc::test::read_file(path) == "first" &&
             !std::filesystem::exists(recovery_backup_path(path)),
         "preview and commit reject a new backup beyond the scan limit before publishing");
  const std::array swap{ProfileFileMutation{directory / "1", std::nullopt}, replace[0], replace[1]};
  expect(commit_profile_transaction(roots, swap).ok() &&
             commit_profile_transaction(roots, replace).ok(),
         "a removal makes space and overwriting an existing backup uses no extra entry");
}

void test_profile_path_avoids_sanitized_collisions() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  const auto profiles = temporary.path() / "profiles";
  std::error_code error;
  std::filesystem::create_directories(profiles, error);
  expect(!error && write_file(profiles / "Evil.json", profile_json("../evil")) &&
             write_file(profiles / "evil-2.json", "not json"),
         "sanitized-collision fixtures should be written");
  const auto scan = layerc::platform::scan_profile_directory(profiles);
  expect(scan.error.empty() && scan.path_for(profiles, "../evil") == profiles / "Evil.json" &&
             scan.path_for(profiles, "evil") == profiles / "evil-3.json" &&
             scan.path_for(profiles, "fresh") == profiles / "fresh.json",
         "store paths keep an id's own file and never reuse another file's "
         "casefolded name, even an unparseable one");
}

void test_companion_save_keeps_newer_profile() {
  using namespace layerc::core;
  using namespace layerc::platform;
  const layerc::test::TempDirectory directory("LayerC-companion-race");
  const layerc::test::ScopedEnvironment config("XDG_CONFIG_HOME", directory.path() / "config");
  const layerc::test::ScopedEnvironment data("XDG_DATA_HOME", directory.path() / "data");
  const auto path = profile_directory() / "newer.json";
  GameProfile base;
  base.id = "newer";
  base.name = "Loaded by LayerD";
  base.game.global = true;
  base = layerc::test::storable_profile(std::move(base));
  VisualProfile visual;
  visual.profile_id = base.id;
  auto saved = base;
  saved.name = "Saved by LayerE";
  expect(write_profile_bundle(path, saved, visual).ok(), "the editor saves last");

  CompanionProfile companion;
  companion.profile_id = base.id;
  companion.slots = {{.slot_index = 0, .panel_id = base.panels.front().id}};
  const auto json = serialize_companion_profile_json(companion);
  expect(write_companion_sidecar(path, json).ok(), "the Game Bar preference is saved");
  const auto stored = read_profile_file(path);
  const auto parsed = parse_profile_json(stored.value_or(std::string{}));
  const auto *profile = std::get_if<GameProfile>(&parsed);
  expect(profile != nullptr && profile->name == "Saved by LayerE" &&
             load_visual_sidecar(path, *profile).usable() &&
             load_companion_sidecar(path, *profile).usable(),
         "a Game Bar preference never brings back an older profile");

  expect(write_file(layerc::platform::visual_sidecar_path(path), "not json") &&
             !write_companion_sidecar(path, json).ok(),
         "a module that needs repair blocks the save");
}

void test_visual_asset_load_contract() {
  const layerc::test::TempDirectory temporary("layerc-store-test");
  layerc::test::visual_asset_load_contract(temporary.path());
}
} // namespace

int main() {
  return layerc::test::run({
      {"test_visual_asset_load_contract", test_visual_asset_load_contract},
      {"test_companion_save_keeps_newer_profile", test_companion_save_keeps_newer_profile},
      {"test_directory_capacity", test_directory_capacity},
      {"test_profile_store_filename_policy", test_profile_store_filename_policy},
      {"test_xdg_roots_and_permissions", test_xdg_roots_and_permissions},
      {"test_bounded_file_read_statuses", test_bounded_file_read_statuses},
      {"test_profile_directory_scan_resolves_ids", test_profile_directory_scan_resolves_ids},
      {"test_profile_path_avoids_sanitized_collisions",
       test_profile_path_avoids_sanitized_collisions},
      {"test_transaction_parameter_lifetimes", test_transaction_parameter_lifetimes},
      {"test_transaction_validation_and_locking", test_transaction_validation_and_locking},
      {"test_corrupt_journal_self_heals", test_corrupt_journal_self_heals},
      {"test_precreated_stage_symlink_is_rejected", test_precreated_stage_symlink_is_rejected},
      {"test_concurrent_create_only_has_one_winner", test_concurrent_create_only_has_one_winner},
      {"test_cross_root_publish_and_recovery", test_cross_root_publish_and_recovery},
      {"test_directory_durability_failures", test_directory_durability_failures},
  });
}
