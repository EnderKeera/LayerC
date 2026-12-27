// Fault-injection entry points for transaction crash-recovery tests. Compiled
// into test targets only — never into layerd/layerE — so the production
// transaction TU includes no test-only headers (see
// profile_transaction_internal.hpp).

#include "linux/profile_transaction_test.hpp"

#include "profile_transaction_internal.hpp"

#include <vector>

namespace layerc::platform::linux_testing {

bool commit_profile_transaction_fail_after_publish(
    const ProfileStoreRoots &roots, const std::span<const ProfileFileMutation> mutations,
    const std::size_t publish_count) {
  if (publish_count == 0 || publish_count > mutations.size()) return false;
  TransactionFault fault;
  fault.cut = TransactionCut::published;
  fault.step = publish_count;
  return static_cast<bool>(run_profile_transaction_with_fault(roots, mutations, fault));
}

ProfileWriteResult commit_profile_transaction_with_fault(const ProfileTransactionScope &scope,
                                                         const ProfileMutationPlan &plan,
                                                         const TransactionFault &fault) {
  return run_profile_transaction_with_fault(scope, plan, fault);
}

ProfileWriteResult recover_profile_transactions_with_fault(const ProfileTransactionScope &scope,
                                                           const TransactionFault &fault) {
  return run_profile_transaction_with_fault(
      scope, [](std::vector<ProfileFileMutation> &) { return ProfileWriteResult{}; }, fault);
}

} // namespace layerc::platform::linux_testing
