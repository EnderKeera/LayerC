#pragma once

#include "layerc/platform/profile_transaction.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace layerc::platform {

// Every file that belongs to one stored profile: the base file, its recovery
// copy, each module sidecar with its backup and marker, and automation state.
[[nodiscard]] std::vector<std::filesystem::path>
profile_bundle_files(const std::filesystem::path &profile_path);

// A byte-identical copy of a deleted profile in one folder of its own,
// `<profile directory>/_deleted/<name>-<n>`, laid out like the store. The folder
// is outside every profile scan, which reads only the top level.
struct DeletedProfileCopy {
  std::string name;                // in: readable name for the folder
  std::filesystem::path directory; // out: the folder the plan creates
};

// Plans the removal of a whole stored profile, for a planner of
// commit_profile_transaction. With `copy`, the same transaction creates the
// copy, so either the profile is complete in the store or its copy is. A copy
// needs a unified store; a split store reports invalid_input.
[[nodiscard]] ProfileWriteResult plan_profile_deletion(const std::filesystem::path &profile_path,
                                                       std::vector<ProfileFileMutation> &mutations,
                                                       DeletedProfileCopy *copy = nullptr);

// Removes the empty folders a rolled-back or recycled copy leaves behind,
// including `_deleted` itself. Files are never touched.
void remove_empty_deleted_copies(const std::filesystem::path &copy_directory);

} // namespace layerc::platform
