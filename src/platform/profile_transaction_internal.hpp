#pragma once

// Internal bridge between the transaction engine and the fault-injection TU
// compiled into test targets only (profile_transaction_testing.cpp). Not
// part of the public platform API: production code reaches the engine
// through commit_profile_transaction (profile_transaction.hpp), which never
// carries a fault.
//
// Kept in its own header (rather than ifdef'd into the production TU) so
// src/platform/profile_transaction.cpp includes no test-only headers.

#include "layerc/platform/profile_transaction.hpp"

#include <cstddef>
#include <cstdint>

namespace layerc::platform {

// Where a simulated process loss stops the engine, in execution order. The
// cleanup cuts apply to every finished transaction: committed, rolled back,
// or found by recovery.
enum class TransactionCut : std::uint8_t {
  none,
  stage_written,     // after stage write `step`
  published,         // after operation `step` was published
  commit_marked,     // the commit marker is durable, nothing is cleaned up
  stages_removed,    // the stage files are gone, the journal is still live
  retired,           // renamed aside, nothing deleted yet
  journal_removed,   // the journal is gone, the rollback copies are not
  backups_removed,   // the rollback copies are gone too
  directory_removed, // the whole transaction directory is gone
};

struct TransactionFault {
  TransactionCut cut{TransactionCut::none};
  std::size_t step{1}; // one-based, for stage_written and published
  std::size_t refuse_publish{}; // one-based operation that fails to publish
  bool refuse_retire{};         // the rename to the retired name fails
  bool refuse_journal_removal{};
};

// Runs one transaction with `fault`. A cut unwinds without any cleanup, as if
// the process had ended there, and reports io_failed.
[[nodiscard]] ProfileWriteResult
run_profile_transaction_with_fault(const ProfileTransactionScope &scope,
                                   const ProfileMutationPlan &plan,
                                   const TransactionFault &fault);

} // namespace layerc::platform
