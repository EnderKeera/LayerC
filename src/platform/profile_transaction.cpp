#include "layerc/platform/profile_transaction.hpp"

#include "layerc/core/json.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/platform/durable_file.hpp"
#include "layerc/platform/profile_file_guard.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/text.hpp"

#include "profile_transaction_internal.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace layerc::platform {
namespace {

constexpr std::size_t max_transaction_bytes = 128U * 1024U * 1024U;
constexpr std::size_t max_transaction_operations = 512U;
constexpr std::size_t max_journal_bytes = 256U * 1024U;
constexpr std::string_view journal_name = "journal.json";
// The planned operations, written before the first stage file. It lets recovery
// find stage files whose writer stopped before the journal existed.
constexpr std::string_view inventory_name = "staging.json";
constexpr std::string_view retired_suffix = ".retired";
std::atomic_uint64_t transaction_sequence{};

// Test-only simulated process loss (profile_transaction_internal.hpp). Thrown
// only for an injected fault: unwinding releases the lock and cleans nothing.
struct TransactionInterrupted {};

void reach(const TransactionFault *const fault, const TransactionCut cut,
           const std::size_t step = 1U) {
  if (fault != nullptr && fault->cut == cut && fault->step == step) throw TransactionInterrupted{};
}

enum class RootKind { config, data };

struct JournalOperation {
  RootKind root{};
  std::filesystem::path relative;
  std::filesystem::path target;
  std::filesystem::path stage;
  bool existed{};
  bool must_be_absent{};
  std::optional<std::vector<std::byte>> contents;
};

bool valid_relative(const std::filesystem::path &relative) {
  if (relative.empty() || relative.is_absolute() || relative.has_root_name() ||
      relative.has_root_directory())
    return false;
  // The journal directory nests below the target roots on unified stores,
  // so its name is reserved there; split stores keep it outside both roots
  // and reserve nothing. The guard owns the topology, not this loop.
  bool first = true;
  for (const auto &part : relative) {
    const auto name = path_to_utf8(part);
    if (!name.has_value() || name->empty() || *name == "." || *name == ".." ||
        name->size() > 255U || std::ranges::any_of(*name, [](const char character) {
          return static_cast<unsigned char>(character) < 0x20U;
        }))
      return false;
    if (first && transaction_reserved_first_component(*name)) return false;
    first = false;
  }
  return true;
}

std::optional<std::filesystem::path> relative_target(const std::filesystem::path &root,
                                                     const std::filesystem::path &target) {
  if (!root.is_absolute() || !target.is_absolute()) return std::nullopt;
  const auto relative = target.lexically_normal().lexically_relative(root.lexically_normal());
  return valid_relative(relative) ? std::optional(relative) : std::nullopt;
}

bool ensure_target_parent(const std::filesystem::path &root,
                          const std::filesystem::path &relative) {
  if (!file_guard_owned_directory(root) || file_guard_is_symlink(root)) return false;
  auto current = root;
  for (const auto &part : relative.parent_path()) {
    current /= part;
    if (!file_guard_ensure_directory(current)) return false;
  }
  return true;
}

bool safe_target(const std::filesystem::path &root, const std::filesystem::path &relative) {
  if (!ensure_target_parent(root, relative)) return false;
  return file_guard_absent_or_regular(root / relative);
}

bool durable_write_new(const std::filesystem::path &path, const std::span<const std::byte> bytes) {
  return file_guard_owned_directory(path.parent_path()) &&
         !file_guard_is_symlink(path.parent_path()) && create_durable_file(path, bytes);
}

bool durable_write_replacing(const std::filesystem::path &path,
                             const std::span<const std::byte> bytes) {
  if (!file_guard_owned_directory(path.parent_path()) || file_guard_is_symlink(path.parent_path()))
    return false;
  return write_durable_file(path, bytes) == DurablePublishOutcome::published_durable;
}

bool durable_write_new(const std::filesystem::path &path, const std::string_view text) {
  return durable_write_new(path, layerc::core::text_bytes(text));
}

bool durable_write_replacing(const std::filesystem::path &path, const std::string_view text) {
  return durable_write_replacing(path, layerc::core::text_bytes(text));
}

bool copy_durable(const std::filesystem::path &source, const std::filesystem::path &destination) {
  const auto bytes = read_durable_file(source, max_transaction_bytes);
  return bytes.has_value() && durable_write_new(destination, *bytes);
}

bool replace_from_file(const std::filesystem::path &source, const std::filesystem::path &target) {
  const auto bytes = read_durable_file(source, max_transaction_bytes);
  return bytes.has_value() && durable_write_replacing(target, *bytes);
}

bool delete_target(const std::filesystem::path &target) { return remove_durable_file(target); }

std::filesystem::path root_path(const ProfileStoreRoots &roots, const RootKind kind) {
  return kind == RootKind::config ? roots.config_profiles : roots.data_profiles;
}

std::filesystem::path stage_path(const std::filesystem::path &target,
                                 const std::string_view transaction_name, const std::size_t index) {
  return target.parent_path() /
         (".layerc-" + std::string(transaction_name) + "-" + std::to_string(index) + ".stage");
}

std::string journal_json(const std::vector<JournalOperation> &operations) {
  std::string output = "{\"schemaVersion\":2,\"operations\":[";
  core::json::Join separator;
  for (const auto &operation : operations) {
    const auto relative = path_to_utf8(operation.relative);
    if (!relative.has_value()) return {};
    separator(output);
    output += "{\"root\":";
    core::json::append_quoted(output, operation.root == RootKind::config ? "config" : "data");
    output += ",\"target\":";
    core::json::append_quoted(output, *relative);
    output += ",\"existed\":";
    core::json::append_bool(output, operation.existed);
    output += '}';
  }
  output += "]}\n";
  return output;
}

// Structural differences between journal layouts live here only: v1 drops
// the per-entry `root` field and pins every operation to the config root;
// v2 tags each entry with its root. The walk below is shared.
struct JournalSchema {
  std::uint32_t version_tag{};
  // When set, the entry `root` field is absent and every operation is
  // defaulted to this root. The unified-roots topology gate must hold.
  std::optional<RootKind> root_default;
};

// V2.4/V2.5 journals predate the config/data root split: a single-root
// `{"schemaVersion":1,"operations":[{"target","existed"}]}` layout with
// no `root` field and no progress file. They can only be rolled back where
// the single-root topology still holds (Windows: config == data == store);
// anywhere else a v1 journal is unrecognized residue for quarantine, not a
// rollback candidate. Missing progress (`published`) keeps the old
// conservative full-rollback behavior.
[[nodiscard]] bool journal_schema_topology_ok(const ProfileStoreRoots &roots,
                                              const JournalSchema schema) {
  return !schema.root_default.has_value() || profile_roots_unified_targets(roots);
}

std::optional<std::vector<JournalOperation>>
parse_journal_operations(const ProfileStoreRoots &roots, const std::string_view transaction_name,
                         const std::string_view source, const JournalSchema schema) {
  if (!journal_schema_topology_ok(roots, schema)) return std::nullopt;
  const auto parsed = core::json::parse(source);
  const auto *value = std::get_if<core::json::Value>(&parsed);
  if (value == nullptr || !value->is_object()) return std::nullopt;
  const auto *version = value->find("schemaVersion");
  const auto *entries = value->find("operations");
  if (version == nullptr || !version->is_number() ||
      version->as_number() != static_cast<double>(schema.version_tag) || entries == nullptr ||
      !entries->is_array() || entries->as_array().size() > max_transaction_operations)
    return std::nullopt;

  std::vector<JournalOperation> operations;
  std::set<std::string, std::less<>> targets;
  for (const auto &entry : entries->as_array()) {
    if (!entry.is_object()) return std::nullopt;
    const auto *root = entry.find("root");
    const auto *target = entry.find("target");
    const auto *existed = entry.find("existed");
    RootKind kind = RootKind::config;
    if (!schema.root_default.has_value()) {
      if (root == nullptr || !root->is_string()) return std::nullopt;
      if (root->as_string() == "config")
        kind = RootKind::config;
      else if (root->as_string() == "data")
        kind = RootKind::data;
      else
        return std::nullopt;
    }
    if (target == nullptr || !target->is_string() || existed == nullptr || !existed->is_bool())
      return std::nullopt;
    const auto relative = path_from_utf8(target->as_string());
    if (!relative.has_value() || !valid_relative(*relative)) return std::nullopt;
    const auto key_part = transaction_relative_key(*relative);
    const auto root_key = std::string(kind == RootKind::config ? "c:" : "d:");
    if (!key_part.has_value() || !targets.insert(root_key + *key_part).second) return std::nullopt;
    const auto root_dir = root_path(roots, kind);
    const auto absolute = root_dir / *relative;
    if (!safe_target(root_dir, *relative)) return std::nullopt;
    const auto index = operations.size();
    operations.push_back({.root = kind,
                          .relative = *relative,
                          .target = absolute,
                          .stage = stage_path(absolute, transaction_name, index),
                          .existed = existed->as_bool(),
                          .contents = std::nullopt});
  }
  return operations;
}

std::filesystem::path transaction_root(const ProfileStoreRoots &roots) {
  return roots.store / transaction_directory_name();
}

[[nodiscard]] bool is_quarantined(const std::filesystem::path &transaction) {
  return transaction.filename().string().find(".corrupt-") != std::string::npos;
}

[[nodiscard]] bool is_retired(const std::filesystem::path &transaction) {
  return transaction.filename().string().ends_with(retired_suffix);
}

// Renames an unparseable transaction aside for operator inspection instead
// of deleting the only record of a half-published transaction.
[[nodiscard]] bool quarantine_transaction(const std::filesystem::path &transaction) {
  for (std::uint64_t attempt{}; attempt < 1'000U; ++attempt) {
    std::error_code error;
    const auto quarantined =
        std::filesystem::path(transaction.string() + ".corrupt-" + std::to_string(attempt));
    std::filesystem::rename(transaction, quarantined, error);
    if (!error) return true;
  }
  return false;
}

std::optional<std::size_t> read_published_count(const std::filesystem::path &transaction,
                                                const std::size_t operation_count) {
  const auto source = read_durable_text(transaction / "published", 32U);
  if (!source.has_value() || source->empty()) return std::nullopt;
  std::size_t value{};
  const auto [end, error] = std::from_chars(source->data(), source->data() + source->size(), value);
  const auto finish = source->data() + source->size();
  if (error != std::errc{} || (end != finish && !(end + 1 == finish && *end == '\n')) ||
      value > operation_count)
    return std::nullopt;
  return value;
}

bool write_published_count(const std::filesystem::path &transaction, const std::size_t count) {
  return durable_write_replacing(transaction / "published", std::to_string(count) + "\n");
}

bool rollback(const std::filesystem::path &transaction,
              const std::vector<JournalOperation> &operations, const std::size_t published_count) {
  if (published_count > operations.size()) return false;
  for (std::size_t offset = published_count; offset != 0; --offset) {
    const auto index = offset - 1U;
    if (operations[index].existed) {
      if (!replace_from_file(transaction / "backup" / (std::to_string(index) + ".bin"),
                             operations[index].target))
        return false;
    } else if (!delete_target(operations[index].target)) {
      return false;
    }
  }
  return true;
}

bool remove_stages(const std::vector<JournalOperation> &operations) {
  bool removed = true;
  for (const auto &operation : operations)
    if (!operation.stage.empty()) removed = remove_durable_file(operation.stage) && removed;
  return removed;
}

bool remove_journal(const std::filesystem::path &transaction, const TransactionFault *const fault) {
  if (fault != nullptr && fault->refuse_journal_removal) return false;
  return remove_durable_file(transaction / journal_name);
}

// Deletes a finished transaction directory. The journal goes first, durably: a
// journal without its commit marker or rollback copies would otherwise read as
// an interrupted transaction, also to an older LayerC sharing the store.
bool reap_transaction(const std::filesystem::path &transaction,
                      const TransactionFault *const fault) {
  if (!remove_journal(transaction, fault)) return false;
  reach(fault, TransactionCut::journal_removed);
  std::error_code error;
  std::filesystem::remove_all(transaction / "backup", error);
  if (error) return false;
  reach(fault, TransactionCut::backups_removed);
  std::filesystem::remove_all(transaction, error);
  if (error) return false;
  reach(fault, TransactionCut::directory_removed);
  return true;
}

// Ends a committed or rolled-back transaction. True means that no later
// recovery can replay it, even when some of its files could not be deleted.
// The rename takes the whole journal out of recovery at once. When something
// holds the directory (antivirus, sharing), deleting the journal does the same.
// When neither works, the directory stays complete, so a replay remains valid.
bool retire_transaction(const std::filesystem::path &transaction,
                        const TransactionFault *const fault) {
  auto retired = transaction;
  retired += retired_suffix;
  const auto renamed = fault != nullptr && fault->refuse_retire
                           ? DurablePublishOutcome::failed
                           : publish_durable_directory_checked(transaction, retired);
  if (renamed == DurablePublishOutcome::failed) {
    if (!remove_journal(transaction, fault)) return false;
    (void)reap_transaction(transaction, fault);
    return true;
  }
  reach(fault, TransactionCut::retired);
  // Delete nothing while a power loss could still bring the old name back. The
  // next commit flushes this directory before it publishes anything.
  if (renamed == DurablePublishOutcome::published_durable) (void)reap_transaction(retired, fault);
  return true;
}

// Cleans up a finished transaction; true means what it does above. A stage file
// that something still holds keeps the directory: without its journal nothing
// is replayed, and the inventory lets the next recovery delete the file.
bool finish_transaction(const std::filesystem::path &transaction,
                        const std::vector<JournalOperation> &operations,
                        const TransactionFault *const fault) {
  if (!remove_stages(operations)) return remove_journal(transaction, fault);
  reach(fault, TransactionCut::stages_removed);
  return retire_transaction(transaction, fault);
}

bool flush_target_directories(const std::vector<JournalOperation> &operations) {
  for (const auto &operation : operations)
    if (!flush_directory_hierarchy(operation.target.parent_path())) return false;
  return true;
}

// A transaction without a journal published nothing, or is already finished.
// Its inventory names the stage files the writer may have left beside their
// targets. False only when an existing inventory cannot be read.
bool recover_unjournalled(const ProfileStoreRoots &roots, const std::filesystem::path &transaction,
                          const TransactionFault *const fault) {
  const auto inventory = read_durable_file(transaction / inventory_name, max_journal_bytes);
  if (inventory.status == FileReadStatus::io_error) return false;
  if (inventory.has_value()) {
    const auto operations =
        parse_journal_operations(roots, transaction.filename().string(),
                                 layerc::core::as_text(*inventory), JournalSchema{2, std::nullopt});
    // Keep the inventory until every stage file it names is gone.
    if (operations.has_value() && !remove_stages(*operations)) return true;
  }
  (void)reap_transaction(transaction, fault);
  return true;
}

bool recover_locked(const ProfileStoreRoots &roots, const TransactionFault *const fault) {
  const auto transactions = transaction_root(roots);
  std::error_code error;
  if (!std::filesystem::exists(transactions, error)) return !error;
  if (error || file_guard_is_symlink(transactions) || !file_guard_owned_directory(transactions))
    return false;

  // List first: recovery renames and deletes entries of this directory.
  std::vector<std::filesystem::path> pending;
  for (std::filesystem::directory_iterator iterator(transactions, error), end;
       !error && iterator != end; iterator.increment(error)) {
    const auto status = iterator->symlink_status(error);
    if (error || status.type() != std::filesystem::file_type::directory) return false;
    pending.push_back(iterator->path());
  }
  if (error) return false;

  for (const auto &transaction : pending) {
    // Quarantined evidence from an earlier pass: leave it alone so repeated
    // recoveries neither rename it again nor report failure for keeping it.
    if (is_quarantined(transaction)) continue;
    // Finished: never read it back, and never block a writer over its files.
    if (is_retired(transaction)) {
      (void)reap_transaction(transaction, fault);
      continue;
    }
    const auto journal = read_durable_file(transaction / journal_name, max_journal_bytes);
    if (journal.status == FileReadStatus::missing) {
      if (!recover_unjournalled(roots, transaction, fault)) return false;
      continue;
    }
    // An existing unreadable journal may describe a partial publish. Keep all
    // rollback evidence and block writers until recovery can read it.
    if (journal.status == FileReadStatus::io_error) return false;
    // No writer produces an oversized journal, and it can never be read back:
    // quarantine it like an unparseable one instead of blocking forever.
    if (journal.status == FileReadStatus::too_large) {
      if (!quarantine_transaction(transaction)) return false;
      continue;
    }
    if (!journal.has_value()) return false;
    const auto journal_text = layerc::core::as_text(*journal);
    const auto name = transaction.filename().string();
    constexpr JournalSchema schema_v2{2, std::nullopt};
    constexpr JournalSchema schema_v1{1, RootKind::config};
    auto operations = parse_journal_operations(roots, name, journal_text, schema_v2);
    if (!operations.has_value())
      operations = parse_journal_operations(roots, name, journal_text, schema_v1);
    if (!operations.has_value()) {
      // Genuinely unparseable (and not a v1 upgrade journal): quarantine for
      // operator inspection instead of deleting the only record of a
      // half-published transaction. Validation failures inside
      // parse_journal_operations (e.g. a target whose ownership changed since
      // the crash) land here too, which is exactly when the evidence matters
      // most.
      if (!quarantine_transaction(transaction)) return false;
      continue;
    }

    const auto committed = file_guard_regular_file_exists(transaction / "committed");
    if (!committed.has_value()) return false;
    if (!*committed) {
      const auto published = read_published_count(transaction, operations->size());
      const auto count = published.value_or(operations->size());
      if (!rollback(transaction, *operations, count)) return false;
    }
    // A previous owner may have published a commit marker without confirming
    // its directory flush. Never reap evidence while durability is uncertain.
    if (!flush_target_directories(*operations) || !flush_directory_hierarchy(transaction))
      return false;
    // A committed transaction is never rolled back, so its leftovers can wait.
    // A rolled-back one that is still live would undo the next write.
    if (!finish_transaction(transaction, *operations, fault) && !*committed) return false;
  }
  // Best-effort: quarantined evidence and files that could not be deleted yet
  // keep the directory non-empty.
  std::error_code remove_error;
  std::filesystem::remove(transactions, remove_error);
  return true;
}

std::optional<RootKind> classify_target(const ProfileStoreRoots &roots,
                                        const std::filesystem::path &target,
                                        std::filesystem::path &relative) {
  const auto config = relative_target(roots.config_profiles, target);
  const auto data = relative_target(roots.data_profiles, target);
  if (profile_roots_unified_targets(roots) && config.has_value()) {
    relative = *config;
    return RootKind::config;
  }
  if (config.has_value() == data.has_value()) return std::nullopt;
  if (config.has_value()) {
    relative = *config;
    return RootKind::config;
  }
  relative = *data;
  return RootKind::data;
}

std::string transaction_name() {
  const auto ticks = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
  const auto process = current_process_id();
  return std::to_string(process) + "-" + std::to_string(ticks) + "-" +
         std::to_string(transaction_sequence.fetch_add(1, std::memory_order_relaxed));
}

// Phase 1 of commit: classify mutations against the store roots, enforce
// uniqueness and the size budget, order data before config, and record
// target existence. Pure planning — nothing is written.
[[nodiscard]] std::optional<std::vector<JournalOperation>>
prepare_ops(const ProfileStoreRoots &roots, const std::span<const ProfileFileMutation> &mutations,
            ProfileWriteError &failure) {
  std::vector<JournalOperation> operations;
  std::set<std::string, std::less<>> unique;
  std::size_t total_bytes{};
  operations.reserve(mutations.size());
  for (const auto &mutation : mutations) {
    std::filesystem::path relative;
    const auto kind = classify_target(roots, mutation.target, relative);
    const auto key_part = transaction_relative_key(relative);
    if (!kind.has_value()) {
      failure = ProfileWriteError::scope_rejected;
      return std::nullopt;
    }
    if (!key_part.has_value() || (mutation.must_be_absent && !mutation.contents.has_value()))
      return std::nullopt;
    if (!safe_target(root_path(roots, *kind), relative)) {
      failure = ProfileWriteError::scope_rejected;
      return std::nullopt;
    }
    const auto key = std::string(*kind == RootKind::config ? "c:" : "d:") + *key_part;
    if (!unique.insert(key).second) return std::nullopt;
    if (mutation.contents.has_value()) {
      if (mutation.contents->size() > max_transaction_bytes - total_bytes) return std::nullopt;
      total_bytes += mutation.contents->size();
    }
    operations.push_back({.root = *kind,
                          .relative = relative,
                          .target = mutation.target.lexically_normal(),
                          .stage = {},
                          .existed = false,
                          .must_be_absent = mutation.must_be_absent,
                          .contents = mutation.contents});
  }
  std::stable_sort(operations.begin(), operations.end(),
                   [](const JournalOperation &left, const JournalOperation &right) {
                     return left.root == RootKind::data && right.root == RootKind::config;
                   });

  for (auto &operation : operations) {
    const auto existed = file_guard_regular_file_exists(operation.target);
    if (!existed.has_value()) {
      failure = ProfileWriteError::io_failed;
      return std::nullopt;
    }
    if (operation.must_be_absent && *existed) {
      failure = ProfileWriteError::target_exists;
      return std::nullopt;
    }
    operation.existed = *existed;
  }
  return operations;
}

// Phase 2 of commit: create the transaction directory, record the staging
// inventory, stage contents and rollback copies, write the journal and progress
// counter, and establish the write-ahead durability barriers. Failure removes
// staged residue — nothing is visible yet.
[[nodiscard]] bool write_journal_and_barriers(const std::filesystem::path &transaction,
                                              const std::string_view name,
                                              std::vector<JournalOperation> &operations,
                                              ProfileWriteError &failure,
                                              const TransactionFault *const fault) {
  const auto abandon = [&] {
    (void)finish_transaction(transaction, operations, fault);
    return false;
  };
  if (!file_guard_ensure_directory(transaction) ||
      !file_guard_ensure_directory(transaction / "backup"))
    return abandon();

  const auto journal = journal_json(operations);
  if (journal.size() > max_journal_bytes) return abandon();
  if (std::ranges::any_of(operations, [](const JournalOperation &operation) {
        return operation.contents.has_value();
      })) {
    if (!durable_write_new(transaction / inventory_name, journal)) return abandon();
    if (!flush_directory_hierarchy(transaction)) {
      failure = ProfileWriteError::durability_unconfirmed;
      return abandon();
    }
  }

  bool prepared = true;
  std::size_t staged{};
  for (std::size_t index{}; index < operations.size(); ++index) {
    auto &operation = operations[index];
    operation.stage = stage_path(operation.target, name, index);
    if (operation.existed &&
        !copy_durable(operation.target,
                      transaction / "backup" / (std::to_string(index) + ".bin"))) {
      prepared = false;
      break;
    }
    if (operation.contents.has_value()) {
      if (!durable_write_new(operation.stage, *operation.contents)) {
        prepared = false;
        break;
      }
      reach(fault, TransactionCut::stage_written, ++staged);
    }
  }
  if (!prepared || !durable_write_new(transaction / journal_name, journal) ||
      !durable_write_new(transaction / "published", "0\n"))
    return abandon();
  // Checked write-ahead barrier: the journal hierarchy must be durable
  // before the first target publication, otherwise recovery could rely on
  // directory entries whose durability was never established. Nothing is
  // visible yet, so failing here is safe (no rollback of published bytes).
  if (!flush_directory_hierarchy(transaction / "backup") || !flush_target_directories(operations)) {
    failure = ProfileWriteError::durability_unconfirmed;
    return abandon();
  }
  return true;
}

struct PublishProgress {
  std::size_t published{};
  std::size_t rollback_count{};
  bool unconfirmed{};
};

// Phase 3 of commit: publish each operation under the write-ahead progress
// file.
[[nodiscard]] PublishProgress publish_ops(const std::filesystem::path &transaction,
                                          const std::vector<JournalOperation> &operations,
                                          const TransactionFault *const fault) {
  PublishProgress progress;
  for (std::size_t index{}; index < operations.size(); ++index) {
    if (!write_published_count(transaction, index + 1U)) break;
    if (fault != nullptr && fault->refuse_publish == index + 1U) {
      progress.rollback_count = index;
      break;
    }
    bool succeeded{};
    if (operations[index].contents.has_value()) {
      const auto outcome =
          publish_durable_file_checked(operations[index].stage, operations[index].target);
      progress.unconfirmed |= outcome == DurablePublishOutcome::published_unconfirmed;
      succeeded = outcome != DurablePublishOutcome::failed;
      // A failed rename publishes nothing on both platform implementations,
      // so the still-locked target must not be included in rollback.
      progress.rollback_count = succeeded ? index + 1U : index;
    } else {
      // A delete can remove the target before its durability barrier fails, so
      // a failed one is rolled back too unless the target is still there. A
      // locked target must not take part: restoring it would fail as well and
      // stop the rollback before the operations that did go through.
      succeeded = delete_target(operations[index].target);
      const bool untouched = !succeeded && operations[index].existed &&
                             file_guard_regular_file_exists(operations[index].target) == true;
      progress.rollback_count = untouched ? index : index + 1U;
    }
    if (!succeeded) break;
    progress.published = index + 1U;
    reach(fault, TransactionCut::published, progress.published);
  }
  return progress;
}

// Phase 4 of commit: mark committed and reap residue, or roll back an
// incomplete publish. Leaves recovery evidence whenever durability is
// unconfirmed. Rollback of an already-open recovery pass stays in
// recover_locked.
[[nodiscard]] ProfileWriteResult finish_or_recover(const std::filesystem::path &transaction,
                                                   const std::filesystem::path &transactions,
                                                   const std::vector<JournalOperation> &operations,
                                                   const PublishProgress &progress,
                                                   const TransactionFault *const fault) {
  // Leaving a rolled-back transaction behind is safe: the next writer cannot
  // start before recovery has retired it.
  const auto clean_up = [&] {
    (void)finish_transaction(transaction, operations, fault);
    std::error_code error;
    std::filesystem::remove(transactions, error);
  };
  if (progress.published != operations.size()) {
    if (progress.unconfirmed) return {ProfileWriteError::durability_unconfirmed};
    if (rollback(transaction, operations, progress.rollback_count)) clean_up();
    return {ProfileWriteError::io_failed};
  }
  // Retry unconfirmed publications before acknowledging the bundle. If the
  // barrier still fails, retain the uncommitted journal and rollback copies
  // for recovery under the next writer's ownership.
  if (progress.unconfirmed && !flush_target_directories(operations))
    return {ProfileWriteError::durability_unconfirmed};
  if (!durable_write_new(transaction / "committed", "committed\n")) {
    (void)remove_durable_file(transaction / "committed");
    if (rollback(transaction, operations, progress.published)) clean_up();
    return {ProfileWriteError::io_failed};
  }
  if (!fsync_parent_checked(transaction / "committed"))
    return {ProfileWriteError::durability_unconfirmed};
  // Cleanup is best-effort: the transaction is fully published and marked
  // committed above, so residue-removal failures (antivirus/sharing races)
  // must not flip a durable commit into a reported failure. Leftover residue
  // is exactly what recover_profile_transactions reaps on the next run.
  reach(fault, TransactionCut::commit_marked);
  clean_up();
  return {};
}

// Already-owned publication: the caller retains recovered writer ownership
// from before planning until this entire stage -> commit path has finished.
[[nodiscard]] ProfileWriteResult commit_owned(const ProfileStoreRoots &roots,
                                              const std::span<const ProfileFileMutation> mutations,
                                              const TransactionFault *const fault) {
  if (mutations.empty() || mutations.size() > max_transaction_operations)
    return {ProfileWriteError::invalid_input};
  ProfileWriteError failure = ProfileWriteError::invalid_input;
  auto operations = prepare_ops(roots, mutations, failure);
  if (!operations.has_value()) return {failure};
  const auto capacity = check_profile_directory_capacity(roots.config_profiles, mutations);
  if (!capacity) return capacity;

  const auto transactions = transaction_root(roots);
  if (!file_guard_ensure_directory(transactions)) return {ProfileWriteError::io_failed};
  const auto name = transaction_name();
  const auto transaction = transactions / name;
  failure = ProfileWriteError::io_failed;
  if (!write_journal_and_barriers(transaction, name, *operations, failure, fault)) return {failure};

  const auto progress = publish_ops(transaction, *operations, fault);
  return finish_or_recover(transaction, transactions, *operations, progress, fault);
}

// The one locked prologue: scope -> writer ownership -> journal recovery
// -> plan -> publish. Recovery is an empty plan.
[[nodiscard]] ProfileWriteResult run_owned(const ProfileTransactionScope &scope,
                                           const ProfileMutationPlan &plan,
                                           const TransactionFault *const fault) {
  const auto roots = scope.resolve();
  if (!roots.has_value() || !ensure_guard_transaction_roots(*roots))
    return {ProfileWriteError::scope_rejected};
  TransactionFileLock lock(*roots);
  if (!lock.locked()) return {ProfileWriteError::lock_busy};
  if (!recover_locked(*roots, fault)) return {ProfileWriteError::recovery_blocked};
  std::vector<ProfileFileMutation> mutations;
  const auto planned = plan(mutations);
  if (!planned || mutations.empty()) return planned;
  return commit_owned(*roots, mutations, fault);
}

} // namespace

ProfileWriteResult
check_profile_directory_capacity(const std::filesystem::path &directory,
                                 std::span<const ProfileFileMutation> mutations) {
  // A split store places sidecars outside this directory. In a unified
  // store several nested writes may create just one new top-level entry.
  std::set<std::filesystem::path> additions;
  std::size_t removed{};
  std::error_code error;
  // On the first write to a unified store the persistent journal directory
  // is also a new entry. The writer lock already exists by commit time.
  const auto scope = profile_transaction_scope(directory);
  if (!mutations.empty() && scope && scope->store == scope->config_profiles) {
    const auto journal = transaction_root(*scope);
    if (!std::filesystem::exists(journal, error)) additions.insert(journal);
    if (error) return {ProfileWriteError::io_failed};
  }
  for (const auto &mutation : mutations) {
    const auto relative = mutation.target.lexically_relative(directory);
    if (relative.empty() || *relative.begin() == ".." || relative == ".") continue;
    const auto top = directory / *relative.begin();
    const bool exists = std::filesystem::exists(top, error);
    if (error) return {ProfileWriteError::io_failed};
    if (mutation.contents && !exists) additions.insert(top);
    if (!mutation.contents && exists && !relative.has_parent_path()) ++removed;
  }
  if (additions.size() <= removed) return {};
  std::size_t entries = additions.size() - removed;
  if (std::filesystem::exists(directory, error)) {
    std::filesystem::directory_iterator it(directory, error), end;
    while (!error && it != end) {
      if (++entries > max_profile_directory_entries) return {ProfileWriteError::resource_limit};
      it.increment(error);
    }
  }
  if (error) return {ProfileWriteError::io_failed};
  if (entries > max_profile_directory_entries) return {ProfileWriteError::resource_limit};
  return {};
}

std::optional<ProfileStoreRoots> ProfileTransactionScope::resolve() const {
  if (const auto *roots = std::get_if<ProfileStoreRoots>(&target_)) return *roots;
  return profile_transaction_scope(std::get<std::filesystem::path>(target_));
}

// Internal bridge for test-only fault injection.
ProfileWriteResult run_profile_transaction_with_fault(const ProfileTransactionScope &scope,
                                                      const ProfileMutationPlan &plan,
                                                      const TransactionFault &fault) {
  try {
    return run_owned(scope, plan, &fault);
  } catch (const TransactionInterrupted &) {
    return {ProfileWriteError::io_failed};
  }
}

ProfileWriteResult commit_profile_transaction(const ProfileTransactionScope &scope,
                                              const ProfileMutationPlan &plan) {
  return run_owned(scope, plan, nullptr);
}

ProfileWriteResult recover_profile_transactions(const ProfileTransactionScope &scope) {
  return run_owned(
      scope, [](std::vector<ProfileFileMutation> &) { return ProfileWriteResult{}; }, nullptr);
}

} // namespace layerc::platform
