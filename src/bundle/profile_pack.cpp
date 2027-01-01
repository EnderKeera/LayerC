// Profile-pack export: takes one snapshot of the selected profiles while owning
// their store, then writes a byte-stable ZIP the importer accepts.
#include "layerc/bundle/profile_pack.hpp"

#include "layerc/core/cue_sound.hpp"
#include "layerc/core/hash.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/durable_file.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/profile_transaction.hpp"
#include "layerc/platform/text.hpp"
#include "pack_detail.hpp"
#include "pack_sidecar_table.hpp"

#include "miniz.h"

#include <algorithm>
#include <chrono>
#include <set>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>

namespace layerc::bundle {
namespace {

using core::owned_bytes;
using detail::asset_path_for_profile;
using detail::EntryMap;
using detail::kSidecars;
using detail::manifest_json;
using detail::pack_error;
using detail::SidecarPathLists;

template <typename Sidecar>
std::optional<PackError> sidecar_export_error(const Sidecar &sidecar,
                                              const std::filesystem::path &profile_path,
                                              const std::string_view kind) {
  if (sidecar.state() == platform::ModuleSidecarState::invalid)
    return PackError{std::string(kind) +
                     " sidecar is invalid: " + platform::path_for_display(profile_path)};
  if (sidecar.state() == platform::ModuleSidecarState::recovered_backup)
    return PackError{"save the recovered " + std::string(kind) +
                     " sidecar before exporting: " + platform::path_for_display(profile_path)};
  return std::nullopt;
}

// Everything an export takes from the store, read under its ownership.
struct ExportSnapshot {
  std::vector<PackProfile> profiles;
  std::map<std::string, PackAsset, std::less<>> assets;
  std::map<std::string, PackAsset, std::less<>> sounds;
  std::set<std::string, std::less<>> ids;
  std::size_t bytes{};
  std::size_t entries{1U}; // manifest.json

  [[nodiscard]] bool reserve_entry(const std::size_t size) {
    if (entries >= max_pack_entries || size > max_pack_bytes - bytes) return false;
    ++entries;
    bytes += size;
    return true;
  }
};

// Reads one profile, each file once: what is packed is what was parsed, and the
// asset list comes from that same text.
std::optional<PackError> read_profile_for_export(const std::filesystem::path &path,
                                                 ExportSnapshot &snapshot,
                                                 const std::function<void()> &module_read) {
  const auto base = platform::read_profile_file(path);
  if (!base.has_value())
    return PackError{"profile could not be read: " + platform::path_for_display(path)};
  const auto parsed = core::parse_profile_json(*base);
  const auto *profile = std::get_if<core::GameProfile>(&parsed);
  if (profile == nullptr)
    return PackError{"profile is invalid: " + platform::path_for_display(path)};
  if (!snapshot.ids.insert(profile->id).second)
    return PackError{"selected profiles contain duplicate IDs"};
  if (!snapshot.reserve_entry(base->size())) return PackError{detail::pack_limit_message()};

  PackProfile item;
  item.suggested_filename = platform::path_to_utf8(path.filename()).value_or("");
  item.base_json = *base;
  item.profile = *profile;
  for (const auto &desc : kSidecars) {
    const auto sidecar_error = detail::visit_sidecar(
        item, desc, [&](auto &payload, const auto &traits) -> std::optional<PackError> {
          using Traits = std::remove_cvref_t<decltype(traits)>;
          using SidecarProfile = typename Traits::Profile;
          const auto files = Traits::read(path);
          if (module_read) module_read();
          const auto sidecar = Traits::interpret(files, *profile);
          if (auto error = sidecar_export_error(sidecar, path, desc.name)) return error;
          if (sidecar.state() != platform::ModuleSidecarState::valid || !sidecar.usable())
            return std::nullopt;
          // A valid sidecar was parsed from the primary.
          if (!snapshot.reserve_entry(files.primary_read->size()))
            return PackError{detail::pack_limit_message()};
          payload = ModulePayload<SidecarProfile>{.json = core::as_text(*files.primary_read),
                                                  .profile = *sidecar.profile()};
          const auto references = Traits::assets(*sidecar.profile());
          if (!references.empty()) item.asset_sha256 = references;
          for (const auto &hash : references) {
            if (snapshot.assets.contains(hash)) continue;
            auto bytes = platform::read_durable_file(asset_path_for_profile(path, hash),
                                                     max_pack_asset_bytes);
            if (!bytes.has_value() || core::sha256(*bytes) != hash)
              return PackError{"visual asset is missing or corrupt: " + hash};
            if (!snapshot.reserve_entry(bytes->size()))
              return PackError{detail::pack_limit_message()};
            snapshot.assets.try_emplace(hash,
                                        PackAsset{.sha256 = hash, .bytes = std::move(*bytes)});
          }
          return std::nullopt;
        });
    if (sidecar_error) return sidecar_error;
  }
  // A cue without its sound still plays, so a missing one stays out of the pack
  // instead of failing the export. The importer reports it.
  for (auto &hash : core::cue_sound_assets(*profile)) {
    if (!snapshot.sounds.contains(hash)) {
      auto bytes = detail::read_stored_cue_sound(path, hash);
      if (!bytes) continue;
      if (!snapshot.reserve_entry(bytes->size())) return PackError{detail::pack_limit_message()};
      snapshot.sounds.try_emplace(hash, PackAsset{.sha256 = hash, .bytes = std::move(*bytes)});
    }
    item.sound_sha256.push_back(std::move(hash));
  }
  snapshot.profiles.push_back(std::move(item));
  return std::nullopt;
}

// Adds the profiles of one directory to the snapshot. An empty plan is a locked,
// recovered read, so no save can fall between two of its files.
std::optional<PackError>
read_directory_for_export(const std::filesystem::path &directory,
                          const std::span<const std::filesystem::path> paths,
                          ExportSnapshot &snapshot, const std::function<void()> &module_read) {
  // Split stores refuse a busy lock at once; unified ones have already waited
  // for longer than this.
  constexpr auto busy_budget = std::chrono::seconds(2);
  constexpr auto busy_pause = std::chrono::milliseconds(25);
  const auto deadline = std::chrono::steady_clock::now() + busy_budget;
  std::optional<PackError> read_error;
  const auto read =
      [&](std::vector<platform::ProfileFileMutation> &) -> platform::ProfileWriteResult {
    for (const auto &path : paths)
      if ((read_error = read_profile_for_export(path, snapshot, module_read)))
        return {platform::ProfileWriteError::invalid_input};
    return {};
  };
  for (;;) {
    const auto owned = platform::commit_profile_transaction(directory, read);
    if (read_error) return read_error;
    if (!owned.failure) return std::nullopt;
    if (owned.failure != platform::ProfileWriteError::lock_busy ||
        std::chrono::steady_clock::now() >= deadline)
      return PackError{std::string("profiles could not be read: ") +
                       platform::profile_write_error_text(*owned.failure)};
    std::this_thread::sleep_for(busy_pause);
  }
}

bool add_zip_entry(mz_zip_archive &zip, const std::string &path,
                   const std::span<const std::byte> bytes) {
  // Fixed entry timestamp keeps pack export byte-stable across runs.
  MZ_TIME_T fixed_time = static_cast<MZ_TIME_T>(315662400);
  return mz_zip_writer_add_mem_ex_v2(&zip, path.c_str(), bytes.data(), bytes.size(), nullptr, 0,
                                     MZ_BEST_COMPRESSION, 0, 0, &fixed_time, nullptr, 0, nullptr,
                                     0) != 0;
}
} // namespace

PackOperationResult
export_profile_pack(const std::filesystem::path &destination,
                    const std::span<const std::filesystem::path> profile_paths) {
  return detail::export_profile_pack_observed(destination, profile_paths, {});
}

PackOperationResult
detail::export_profile_pack_observed(const std::filesystem::path &destination,
                                     const std::span<const std::filesystem::path> profile_paths,
                                     const std::function<void()> &module_read) {
  if (profile_paths.empty() || profile_paths.size() > max_pack_profiles)
    return pack_error<PackOperationResult>(
        "select between 1 and " + std::to_string(max_pack_profiles) + " profiles to export");

  // One snapshot for each profile directory, normally just one.
  std::map<std::filesystem::path, std::vector<std::filesystem::path>> directories;
  for (const auto &path : profile_paths) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error).lexically_normal();
    if (error)
      return pack_error<PackOperationResult>("profile could not be read: " +
                                             platform::path_for_display(path));
    directories[absolute.parent_path()].push_back(absolute);
  }
  ExportSnapshot snapshot;
  snapshot.profiles.reserve(profile_paths.size());
  for (const auto &[directory, paths] : directories)
    if (auto error = read_directory_for_export(directory, paths, snapshot, module_read))
      return *error;
  auto &profiles = snapshot.profiles;
  const auto &assets = snapshot.assets;
  std::ranges::sort(profiles, {}, [](const PackProfile &profile) { return profile.profile.id; });
  // Older stores can contain device names or overlong components.
  // Allocate suggestions in stable ID order and keep logical IDs unchanged.
  std::set<std::string> names;
  const auto reserve_name = [&](const std::string &name) {
    const auto folded = core::try_casefold_utf8(name);
    return folded && names.insert(*folded).second;
  };
  for (auto &profile : profiles) {
    auto &name = profile.suggested_filename;
    if (name.size() > 240 || !detail::safe_entry_path(name) || !reserve_name(name)) name.clear();
  }
  for (auto &profile : profiles) {
    auto &name = profile.suggested_filename;
    if (!name.empty()) continue;
    for (std::size_t suffix = 1;; ++suffix) {
      name = platform::profile_store_filename(profile.profile.id, suffix).string();
      if (reserve_name(name)) break;
    }
  }
  std::vector<std::string> base_paths(profiles.size());
  SidecarPathLists sidecar_paths;
  for (auto &paths : sidecar_paths) paths.resize(profiles.size());

  EntryMap entries;
  for (std::size_t index = 0; index < profiles.size(); ++index) {
    const auto ordinal = std::to_string(1000U + index).substr(1);
    base_paths[index] = "profiles/" + ordinal + ".json";
    entries.emplace(base_paths[index], owned_bytes(profiles[index].base_json));
    auto stage_module = [&](const auto &module, std::string &out_path,
                            const std::string_view suffix) {
      if (!module.has_value()) return;
      out_path = "modules/" + ordinal + std::string(suffix);
      entries.emplace(out_path, owned_bytes(module->json));
    };
    for (const auto &desc : kSidecars) {
      detail::visit_sidecar(profiles[index], desc, [&](const auto &module, const auto &) {
        stage_module(module, sidecar_paths[detail::sidecar_index(desc)][index],
                     detail::sidecar_suffix(desc));
      });
    }
  }
  for (const auto &[hash, asset] : assets)
    entries.emplace(detail::asset_entry_path(hash), asset.bytes);
  for (const auto &[hash, sound] : snapshot.sounds)
    entries.emplace(detail::sound_entry_path(hash), sound.bytes);
  const auto manifest = manifest_json(profiles, assets, snapshot.sounds, base_paths, sidecar_paths);
  if (manifest.size() > max_pack_bytes - snapshot.bytes)
    return pack_error<PackOperationResult>(
        "pack would exceed " + detail::size_limit_text(max_pack_bytes) + " uncompressed");

  mz_zip_archive zip{};
  if (!mz_zip_writer_init_heap(&zip, 0, 128U * 1024U))
    return pack_error<PackOperationResult>("could not initialize ZIP writer");
  bool ok = add_zip_entry(zip, "manifest.json", owned_bytes(manifest));
  for (const auto &[path, bytes] : entries) ok = ok && add_zip_entry(zip, path, bytes);
  void *archive_data{};
  size_t archive_size{};
  ok = ok && mz_zip_writer_finalize_heap_archive(&zip, &archive_data, &archive_size);
  mz_zip_writer_end(&zip);
  if (!ok || archive_data == nullptr || archive_size > max_pack_bytes) {
    if (archive_data != nullptr) mz_free(archive_data);
    return pack_error<PackOperationResult>("pack ZIP creation failed or exceeded " +
                                           detail::size_limit_text(max_pack_bytes));
  }
  const auto archive = std::span(reinterpret_cast<const std::byte *>(archive_data), archive_size);
  // A pack its own importer refuses is no backup: say so now and leave the
  // destination alone.
  const auto checked = detail::validate_pack_archive(archive);
  if (const auto *error = std::get_if<PackError>(&checked)) {
    mz_free(archive_data);
    return pack_error<PackOperationResult>("the exported pack could not be imported again: " +
                                           error->message);
  }
  std::error_code directory_error;
  if (!destination.parent_path().empty())
    std::filesystem::create_directories(destination.parent_path(), directory_error);
  const bool written = !directory_error && platform::write_durable_file(destination, archive) ==
                                               platform::DurablePublishOutcome::published_durable;
  mz_free(archive_data);
  return written ? PackOperationResult{std::monostate{}}
                 : pack_error<PackOperationResult>("pack file could not be written");
}

} // namespace layerc::bundle
