#pragma once

#include "pack_sidecar_table.hpp"

#include "layerc/core/json_reader.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/core/visual.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace layerc::bundle::detail {

using EntryMap = std::map<std::string, std::vector<std::byte>, std::less<>>;

template <typename Result>
Result pack_error(std::string message) {
  return PackError{std::move(message)};
}

inline std::string pack_limit_message() {
  return "pack would exceed " + std::to_string(max_pack_entries) + " entries or " +
         std::to_string(max_pack_bytes / (1024U * 1024U)) + " MiB uncompressed";
}

// "128 MiB" / "256 KiB": the user-facing spelling of a byte limit.
inline std::string size_limit_text(const std::size_t bytes) {
  constexpr std::size_t mib = 1024U * 1024U;
  return bytes % mib == 0U ? std::to_string(bytes / mib) + " MiB"
                           : std::to_string(bytes / 1024U) + " KiB";
}

// Durable importer without notification. False means an all-skipped no-op;
// true means publication completed. Only the public importer broadcasts reload.
// Tests use this boundary exclusively with disposable stores.
using ImportCommitResult = std::variant<bool, PackError>;
[[nodiscard]] ImportCommitResult
commit_profile_import(const ValidatedPack &pack, std::span<const ImportChoice> choices,
                      const std::filesystem::path &profile_directory);

// export_profile_pack with a test hook, called after a stored module's files
// were read and before anything that depends on them is.
[[nodiscard]] PackOperationResult
export_profile_pack_observed(const std::filesystem::path &destination,
                             std::span<const std::filesystem::path> profile_paths,
                             const std::function<void()> &module_read);

// validate_profile_pack for an archive in memory. Export runs it on the exact
// bytes it is about to publish.
[[nodiscard]] PackValidationResult validate_pack_archive(std::span<const std::byte> archive);

inline constexpr std::uint32_t base_pack_schema_version = 1U;
// Adds `sounds` to the manifest and to each profile in it. Older builds refuse
// the pack, so it is written only when there is a sound to carry.
inline constexpr std::uint32_t sound_pack_schema_version = 2U;

// The bytes of a stored cue sound, or nothing when it is missing or damaged.
[[nodiscard]] std::optional<std::vector<std::byte>>
read_stored_cue_sound(const std::filesystem::path &profile_path, std::string_view hash);

// Writes every sound in the canonical form of core/cue_sound.hpp and renames
// it in the cues that use it. A sound that cannot be decoded fails the pack.
[[nodiscard]] PackValidationResult canonicalize_pack_sounds(ValidatedPack pack);

// Stored template assets use one canonical PNG format on every platform.
// Decodable non-canonical assets are re-encoded and their new content hashes
// replace the old ones in every visual reference; undecodable assets fail.
[[nodiscard]] PackValidationResult canonicalize_pack_assets(ValidatedPack pack);

[[nodiscard]] std::string asset_entry_path(std::string_view hash);
[[nodiscard]] std::string sound_entry_path(std::string_view hash);
bool safe_entry_path(std::string_view path);
std::filesystem::path asset_path_for_profile(const std::filesystem::path &profile_path,
                                             std::string_view hash);

std::string manifest_json(const std::vector<PackProfile> &profiles,
                          const std::map<std::string, PackAsset, std::less<>> &assets,
                          const std::map<std::string, PackAsset, std::less<>> &sounds,
                          const std::vector<std::string> &base_paths,
                          const SidecarPathLists &sidecar_paths);
} // namespace layerc::bundle::detail
