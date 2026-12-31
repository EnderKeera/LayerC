#pragma once

#include "layerc/core/profile.hpp"
#include "layerc/platform/profile_store.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace layerc::platform {

// Byte identity of the authored files, separate from editable values and undo.
// A removed module's marker supersedes both retained copies.
struct ProfileRevision {
  struct Sidecar {
    SidecarMarker marker{SidecarMarker::absent};
    std::string primary;
    std::string backup;
    bool operator==(const Sidecar &) const = default;
  };
  std::string base;
  std::vector<Sidecar> modules;
  bool operator==(const ProfileRevision &) const = default;
};

// Compare under recovered writer ownership. Derive the next revision from
// that same transaction's complete bundle plan before releasing ownership.
[[nodiscard]] bool matches_profile_revision(const std::filesystem::path &path,
                                            const ProfileRevision &expected);
[[nodiscard]] ProfileRevision
planned_profile_revision(const std::filesystem::path &path,
                         std::span<const ProfileFileMutation> mutations);

// A base profile plus its module sidecars, loaded through the same readers the
// daemon uses. Legacy flags derive from the core schema constants so callers
// never compare schema literals themselves.
struct ProfileBundleLoad {
  layerc::core::GameProfile profile;
  ProfileModuleLoads modules;
  bool legacy_base_schema{};
  bool legacy_visual_schema{};
  bool base_schema_below_items{};
  std::optional<ProfileRevision> revision{};
};

enum class ProfileBundleLoadError { unreadable, invalid_profile };

[[nodiscard]] std::variant<ProfileBundleLoad, ProfileBundleLoadError>
load_profile_bundle(const std::filesystem::path &path);

// True when `source` is a JSON object whose numeric schemaVersion is older
// than `current_schema`; malformed input is not treated as legacy.
[[nodiscard]] bool source_schema_before(std::string_view source, std::uint32_t current_schema);

} // namespace layerc::platform
