#include "layerc/platform/profile_bundle_load.hpp"

#include "layerc/core/hash.hpp"
#include "layerc/core/json.hpp"
#include "layerc/platform/durable_file.hpp"

#include <algorithm>
#include <type_traits>
#include <utility>

namespace layerc::platform {

bool source_schema_before(const std::string_view source, const std::uint32_t current_schema) {
  const auto parsed = layerc::core::json::parse(source);
  const auto *root = std::get_if<layerc::core::json::Value>(&parsed);
  if (root == nullptr || !root->is_object()) return false;
  const auto *version = root->find("schemaVersion");
  return version != nullptr && version->is_number() &&
         version->as_number() < static_cast<double>(current_schema);
}

namespace {

std::string file_revision(const FileReadResult &read) {
  if (read.has_value()) return core::sha256(*read);
  if (read.status == FileReadStatus::missing) return {};
  return read.status == FileReadStatus::too_large ? "oversize" : "unreadable";
}

ProfileRevision::Sidecar sidecar_revision(const SidecarFiles &files) {
  if (files.marker_state == SidecarMarker::removed) return {SidecarMarker::removed, {}, {}};
  return {files.marker_state, file_revision(files.primary_read), file_revision(files.backup_read)};
}

} // namespace

bool matches_profile_revision(const std::filesystem::path &path, const ProfileRevision &expected) {
  const auto base = read_profile_file(path);
  if (!base || core::sha256(core::text_bytes(*base)) != expected.base) return false;
  std::vector<ProfileRevision::Sidecar> modules;
  core::ProfileModuleTable::for_each([&]<typename Module>(Module) {
    modules.push_back(sidecar_revision(read_sidecar_files(
        module_sidecar_path(path, Module::descriptor), Module::descriptor.max_bytes)));
  });
  return modules == expected.modules;
}

ProfileRevision planned_profile_revision(const std::filesystem::path &path,
                                         std::span<const ProfileFileMutation> mutations) {
  // Every bundle plan writes the base. A module either publishes all three
  // files, writes a tombstone, or is absent with no files on disk.
  const auto bytes = [&](const auto &target) -> std::span<const std::byte> {
    const auto it = std::ranges::find(mutations, target, &ProfileFileMutation::target);
    if (it == mutations.end() || !it->contents) return {};
    return *it->contents;
  };
  ProfileRevision result;
  result.base = core::sha256(bytes(path));
  core::ProfileModuleTable::for_each([&]<typename Module>(Module) {
    const auto paths = sidecar_paths(path, Module::descriptor.kind);
    auto &module = result.modules.emplace_back();
    const auto marker = bytes(paths.marker);
    if (marker.empty()) return;
    if (core::as_text(marker) == sidecar_marker_contents(false)) {
      module.marker = SidecarMarker::removed;
      return;
    }
    module.marker = SidecarMarker::active;
    module.primary = core::sha256(bytes(paths.primary));
    module.backup = core::sha256(bytes(paths.backup));
  });
  return result;
}

std::variant<ProfileBundleLoad, ProfileBundleLoadError>
load_profile_bundle(const std::filesystem::path &path) {
  const auto contents = read_profile_file(path);
  if (!contents) return ProfileBundleLoadError::unreadable;
  auto parsed = layerc::core::parse_profile_json(*contents);
  auto *profile = std::get_if<layerc::core::GameProfile>(&parsed);
  if (profile == nullptr) return ProfileBundleLoadError::invalid_profile;

  ProfileBundleLoad result;
  result.profile = std::move(*profile);
  result.legacy_base_schema =
      source_schema_before(*contents, layerc::core::legacy_profile_schema_version);
  result.base_schema_below_items =
      source_schema_before(*contents, layerc::core::profile_schema_version);
  // Fingerprint the very reads that provided the parsed values. A later
  // rescan could bind another writer's revision to our older document.
  auto &revision = result.revision.emplace();
  revision.base = core::sha256(core::text_bytes(*contents));
  core::ProfileModuleTable::for_each([&]<typename Module>(Module) {
    const auto files = read_sidecar_files(module_sidecar_path(path, Module::descriptor),
                                          Module::descriptor.max_bytes);
    revision.modules.push_back(sidecar_revision(files));
    auto &loaded = result.modules.get<Module>();
    loaded = interpret_sidecar_files<Module>(files, result.profile);
    if constexpr (std::is_same_v<Module, core::VisualModule>) {
      const auto &source =
          loaded.source_path() == files.backup ? files.backup_read : files.primary_read;
      result.legacy_visual_schema =
          source && source_schema_before(core::as_text(*source), core::visual_schema_version);
    }
  });
  return result;
}

} // namespace layerc::platform
