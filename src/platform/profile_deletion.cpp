#include "layerc/platform/profile_deletion.hpp"

#include "layerc/core/profile_modules.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/platform/durable_file.hpp"
#include "layerc/platform/profile_store.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

namespace layerc::platform {
namespace {

constexpr std::size_t max_deleted_file_bytes = 128U * 1024U * 1024U;
constexpr std::size_t max_folder_name_units = 40U;
// Windows refuses longer paths, and a copy lies deeper than its original. Room
// for "_deleted", the copy's number and the transaction's stage file name.
constexpr std::size_t max_path_units = 259U;
constexpr std::size_t copy_folder_units = 17U;
constexpr std::size_t stage_name_units = 54U;
constexpr unsigned max_copies = 1'000U;

// The profile name as one folder name every Windows volume accepts. Dots go too:
// a reserved device name stays reserved in front of one.
std::wstring folder_name(const std::string_view profile_name,
                         const std::size_t max_units) {
  std::wstring name;
  for (const auto character :
       core::try_utf8_to_wide(profile_name).value_or(std::wstring{})) {
    if (name.size() >= max_units) break;
    const bool replaced =
        character < 0x20 || character == 0x7F ||
        std::wstring_view(L"<>:\"/\\|?*.").find(character) !=
            std::wstring_view::npos;
    name.push_back(replaced ? L'_' : character);
  }
  // The length limit must not split a surrogate pair.
  if (!name.empty() && name.back() >= 0xD800 && name.back() <= 0xDBFF)
    name.pop_back();
  const auto first = name.find_first_not_of(L' ');
  name.erase(0, std::min(first, name.size()));
  while (!name.empty() && name.back() == L' ') name.pop_back();
  return name.empty() ? L"Profile" : name;
}

// How long the copy's folder name may be, so that the copy of every file fits.
std::size_t folder_name_limit(const std::filesystem::path &profile_path) {
  std::size_t longest{};
  for (const auto &file : profile_bundle_files(profile_path))
    longest = std::max(longest, file.parent_path().native().size() +
                                    std::max(file.filename().native().size(),
                                             stage_name_units));
  const auto used = longest + copy_folder_units;
  return used >= max_path_units
             ? 1U
             : std::min(max_path_units - used, max_folder_name_units);
}

// True when nothing but folders is left there, so the number can be used again.
bool holds_no_file(const std::filesystem::path &directory) {
  std::error_code error;
  const auto type = std::filesystem::symlink_status(directory, error).type();
  if (type == std::filesystem::file_type::not_found) return true;
  if (error || type != std::filesystem::file_type::directory) return false;
  for (std::filesystem::recursive_directory_iterator entry(directory, error), end;
       !error && entry != end; entry.increment(error))
    if (entry->symlink_status(error).type() !=
            std::filesystem::file_type::directory ||
        error)
      return false;
  return !error;
}

std::optional<std::filesystem::path>
unused_copy_directory(const std::filesystem::path &profile_path,
                      const std::string_view profile_name) {
  const auto profile_directory = profile_path.parent_path();
  const auto name = folder_name(profile_name, folder_name_limit(profile_path));
  for (unsigned number = 1; number <= max_copies; ++number) {
    auto directory = profile_directory / "_deleted" /
                     (name + L"-" + std::to_wstring(number));
    if (holds_no_file(directory)) return directory;
  }
  return std::nullopt;
}

} // namespace

std::vector<std::filesystem::path>
profile_bundle_files(const std::filesystem::path &profile_path) {
  std::vector<std::filesystem::path> files{profile_path,
                                           recovery_backup_path(profile_path)};
  for (const auto &module : core::ProfileModuleTable::descriptors) {
    const auto sidecar = sidecar_paths(profile_path, module.kind);
    files.insert(files.end(),
                 {sidecar.primary, sidecar.backup, sidecar.marker});
  }
  const auto state = automation_state_path(profile_path);
  files.insert(files.end(), {state, recovery_backup_path(state)});
  return files;
}

ProfileWriteResult
plan_profile_deletion(const std::filesystem::path &profile_path,
                      std::vector<ProfileFileMutation> &mutations,
                      DeletedProfileCopy *const copy) {
  const auto profile_directory = profile_path.parent_path();
  if (copy != nullptr) {
    auto directory = unused_copy_directory(profile_path, copy->name);
    if (!directory.has_value()) return {ProfileWriteError::io_failed};
    copy->directory = std::move(*directory);
  }
  std::vector<ProfileFileMutation> copies;
  std::vector<ProfileFileMutation> deletions;
  for (auto &file : profile_bundle_files(profile_path)) {
    if (file.empty()) continue;
    std::error_code error;
    const auto type = std::filesystem::symlink_status(file, error).type();
    if (type == std::filesystem::file_type::not_found) continue;
    if (error || type != std::filesystem::file_type::regular)
      return {ProfileWriteError::io_failed};
    if (copy != nullptr) {
      const auto relative = file.lexically_relative(profile_directory);
      if (relative.empty() || *relative.begin() == "..")
        return {ProfileWriteError::invalid_input};
      auto contents = read_durable_file(file, max_deleted_file_bytes);
      if (contents.status == FileReadStatus::too_large)
        return {ProfileWriteError::resource_limit};
      if (!contents.has_value()) return {ProfileWriteError::io_failed};
      copies.push_back({.target = copy->directory / relative,
                        .contents = std::move(contents.bytes),
                        .must_be_absent = true});
    }
    deletions.push_back({.target = std::move(file), .contents = std::nullopt});
  }
  if (deletions.empty()) return {ProfileWriteError::invalid_input};
  std::ranges::move(copies, std::back_inserter(mutations));
  std::ranges::move(deletions, std::back_inserter(mutations));
  return {};
}

void remove_empty_deleted_copies(const std::filesystem::path &copy_directory) {
  if (copy_directory.empty()) return;
  std::error_code error;
  if (holds_no_file(copy_directory))
    std::filesystem::remove_all(copy_directory, error);
  // Refuses, as it should, while another copy is still kept there. A link in
  // its place is not ours to delete.
  const auto parent = copy_directory.parent_path();
  if (std::filesystem::symlink_status(parent, error).type() ==
      std::filesystem::file_type::directory)
    std::filesystem::remove(parent, error);
}

} // namespace layerc::platform
