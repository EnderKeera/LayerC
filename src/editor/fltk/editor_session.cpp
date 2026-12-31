#include "editor_session.hpp"

#include "platform/services.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"
#include "layerc/core/input_display.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/core/profile_modules.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/platform/durable_file.hpp"
#include "layerc/platform/profile_bundle_load.hpp"
#include "layerc/platform/profile_deletion.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/profile_transaction.hpp"
#include "layerc/platform/text.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace {

namespace core = layerc::core;
namespace platform = layerc::platform;
namespace bundle = layerc::bundle;

bool references_template(const core::VisualProfile &visual, const std::string_view sha256) {
  return std::ranges::any_of(visual.observations, [&](const auto &observation) {
    const auto *state = std::get_if<core::TemplateState>(&observation);
    return state && std::ranges::any_of(state->references, [&](const auto &reference) {
             return reference.asset_sha256 == sha256;
           });
  });
}

// The first cooldown with a cue that plays this sound.
std::string cue_sound_owner(const core::GameProfile &profile, const std::string_view asset) {
  for (const auto &cooldown : profile.cooldowns)
    for (const auto &cue : cooldown.cues)
      if (core::cue_asset(cue) == asset) return cooldown.name;
  return {};
}

bool export_destination_allowed(const std::filesystem::path &destination,
                                const std::filesystem::path &directory) {
  const auto roots = platform::profile_transaction_scope(directory);
  if (!roots || destination.empty()) return false;
  const std::array protected_roots{roots->config_profiles, roots->data_profiles, roots->store};
  std::error_code error;
  const auto absolute = std::filesystem::absolute(destination, error);
  if (error) return false;
  for (auto parent = absolute; !parent.empty();) {
    for (const auto &root : protected_roots)
      if (platform::canonical_profile_key(parent) == platform::canonical_profile_key(root))
        return false;
    const auto next = parent.parent_path();
    if (next == parent) break;
    parent = next;
  }
  return true;
}

// The directory lists files in any order. The path settles equal labels.
void sort_by_label(std::vector<platform::StoredProfileSummary> &rows) {
  std::ranges::sort(rows, {}, [](const platform::StoredProfileSummary &row) {
    auto label =
        profile_list_text(row.profile.name, row.profile.game.executable_name, row.profile.enabled);
    auto folded = core::try_casefold_utf8(label);
    return std::pair(folded ? std::move(*folded) : std::move(label), row.path);
  });
}

std::string pack_error_text(const char *what, const bundle::PackError &error) {
  return std::string(what) + ": " + error.message;
}

} // namespace

EditorSession::EditorSession(std::filesystem::path directory) : directory_(std::move(directory)) {
  rescan();
}

void EditorSession::rescan(const RowOrder order) {
  auto next = platform::scan_profile_summaries(directory_);
  sort_by_label(next.profiles);
  // Keep surviving rows in place so an autosave doesn't retire the reader's
  // active list item, nor a check box move away from under the pointer.
  if (order == RowOrder::kept && !scan_.profiles.empty() && scan_.error.empty() &&
      next.error.empty()) {
    std::map<std::filesystem::path, std::size_t> positions;
    for (const auto &row : scan_.profiles) positions.emplace(row.path, positions.size());
    const auto position = [&](const auto &row) {
      const auto found = positions.find(row.path);
      return found == positions.end() ? positions.size() : found->second;
    };
    std::ranges::stable_sort(next.profiles, {}, position);
  }
  scan_ = std::move(next);
}

std::optional<std::size_t> EditorSession::current_row() const {
  if (!opened_ || document_.path().empty()) return std::nullopt;
  for (std::size_t row = 0; row < scan_.profiles.size(); ++row)
    if (is_document_path(document_, scan_.profiles[row].path)) return row;
  return std::nullopt;
}

bool EditorSession::has_unsaved_changes() const {
  // An untouched new profile is clean: its first edit marks the document dirty,
  // so leaving it never asks to save it. A copy is dirty from the start.
  return opened_ && document_.dirty();
}

std::optional<std::string> EditorSession::open(const std::size_t row) {
  if (!scan_.error.empty()) return scan_.error;
  if (row >= scan_.profiles.size()) return "No profile selected.";
  auto loaded = platform::load_profile_bundle(scan_.profiles[row].path);
  auto *loaded_bundle = std::get_if<platform::ProfileBundleLoad>(&loaded);
  if (!loaded_bundle) return "Could not read the selected profile; its files were not changed.";
  companion_ = loaded_bundle->modules.get<core::CompanionModule>();
  // The document keeps an unreadable visual sidecar itself, so undo can restore
  // exactly its state and diagnostic after an explicit calibration repair.
  document_.open(scan_.profiles[row].path, std::move(*loaded_bundle));
  owned_assets_.clear();
  owned_sounds_.clear();
  opened_ = true;
  mark_changed(false);
  return std::nullopt;
}

std::optional<std::string> EditorSession::open_path(const std::filesystem::path &path) {
  for (std::size_t row = 0; row < scan_.profiles.size(); ++row)
    if (scan_.profiles[row].path == path) return open(row);
  return "The selected profile is no longer in the profile list.";
}

void EditorSession::new_profile() {
  owned_assets_.clear();
  owned_sounds_.clear();
  companion_ = {};
  rescan(RowOrder::kept);
  auto profile = make_new_profile();
  profile.id =
      next_unique_id(profile.id, [&](const std::string &id) { return scan_.find(id) != nullptr; });
  document_.start_draft(std::move(profile), DraftOrigin::fresh);
  opened_ = true;
  mark_changed(false);
}

std::optional<std::string> EditorSession::duplicate_current() {
  if (!opened_) return "No profile is open.";
  if (document_.has_unreadable_module() ||
      companion_.state() == platform::ModuleSidecarState::invalid)
    return "Not duplicated: an unreadable module cannot be preserved in a copy.";
  const auto taken = [&](const std::string_view id) {
    return std::ranges::any_of(scan_.profiles,
                               [&](const auto &stored) { return stored.profile.id == id; }) ||
           document_.profile().id == id;
  };
  auto copy = duplicate_profile(document_.profile(), taken);
  if (const auto error = core::validate_profile(copy))
    return "Not duplicated: " + profile_error_line(*error);
  std::vector<platform::EncodedTemplateAsset> assets;
  if (document_.visual()) {
    auto snapshot = platform::snapshot_profile_template_assets(document_.path(),
                                                               *document_.visual(), owned_assets_);
    if (const auto *error = std::get_if<platform::VisualAssetError>(&snapshot))
      return "Not duplicated: " + error->message;
    assets = std::get<std::vector<platform::EncodedTemplateAsset>>(std::move(snapshot));
  }
  std::vector<platform::EncodedCueSound> sounds;
  for (const auto &asset : core::cue_sound_assets(copy)) {
    // One at a time: a profile over a sound limit still copies every sound.
    core::GameProfile single;
    auto &cue = single.cooldowns.emplace_back().cues.emplace_back();
    cue.shape.sound = core::CueSound::file;
    cue.asset = asset;
    if (const auto clip =
            platform::load_profile_cue_sounds(document_.path(), single, owned_sounds_).find(asset))
      sounds.push_back({asset, core::encode_cue_wav(*clip)});
    // A missing or damaged sound has nothing to copy; the copy keeps the same
    // reference. One that may still be intact is never left behind.
    else if (!document_.path().empty() &&
             platform::read_durable_file(platform::profile_cue_sound_path(document_.path(), asset),
                                         core::max_cue_sound_bytes)
                     .status == platform::FileReadStatus::io_error)
      return "Not duplicated: a sound of " + cue_sound_owner(copy, asset) +
             " could not be read. Close programs that may be using the file, then try again.";
  }
  if (auto companion = companion_.optional_profile()) {
    companion->profile_id = copy.id;
    companion_ = platform::CompanionSidecarLoad::valid(std::move(*companion), {});
  }
  auto visual = document_.visual();
  auto automation = document_.automation();
  if (visual) visual->profile_id = copy.id;
  if (automation) automation->profile_id = copy.id;
  owned_assets_ = std::move(assets);
  owned_sounds_ = std::move(sounds);
  // The copy keeps editable modules; their profile ids realign at commit, and a
  // copy is unsaved by construction.
  document_.start_draft(std::move(copy), DraftOrigin::copy, std::move(visual),
                        std::move(automation));
  mark_changed(false);
  return std::nullopt;
}

void EditorSession::close_document() {
  owned_assets_.clear();
  owned_sounds_.clear();
  document_.close();
  companion_ = {};
  opened_ = false;
  mark_changed(false);
}

void EditorSession::mark_changed(const bool text_change) {
  ++edit_generation_;
  last_edit_was_text_ = text_change;
  if (change_listener_) change_listener_();
}

void EditorSession::set_change_listener(std::function<void()> listener) {
  change_listener_ = std::move(listener);
}

std::optional<std::string>
EditorSession::edit(const std::function<void(core::GameProfile &)> &change,
                    const bool text_change) {
  if (!opened_) return "No profile is open.";
  const auto outcome = document_.edit_profile(
      change, text_change ? DocumentChangeKind::text : DocumentChangeKind::immediate,
      companion_.profile());
  if (outcome.accepted()) mark_changed(text_change);
  if (outcome.accepted() || outcome.status == ModuleEditStatus::unchanged) return std::nullopt;
  return outcome.message;
}

std::optional<std::string>
EditorSession::add_hid_binding(const std::string_view cooldown_id, core::HidControlBinding binding,
                               const ProfileDocument::BeforeProfileAccept &assign_slot) {
  if (!opened_) return "No profile is open.";
  const auto &profile = document_.profile();
  if (std::ranges::find(profile.cooldowns, cooldown_id, &core::CooldownDefinition::id) ==
      profile.cooldowns.end())
    return "The selected cooldown no longer exists.";
  if (profile.hid_bindings.size() >= core::max_hid_bindings)
    return "This profile already has the maximum number of HID bindings.";
  const auto outcome = document_.edit_profile(
      [&](core::GameProfile &candidate) {
        binding.id = next_unique_id(
            "hid-" + core::slugify(cooldown_id, "control"), [&](std::string_view id) {
              return std::ranges::find(candidate.hid_bindings, id, &core::HidControlBinding::id) !=
                     candidate.hid_bindings.end();
            });
        candidate.hid_bindings.push_back(std::move(binding));
        add_binding(candidate, cooldown_id,
                    {{{core::InputDevice::generic_hid,
                       static_cast<std::uint16_t>(candidate.hid_bindings.size()), 0}}});
      },
      DocumentChangeKind::immediate, companion_.profile(), assign_slot);
  if (!outcome.accepted()) return outcome.message;
  mark_changed(false);
  return std::nullopt;
}

std::optional<std::string> EditorSession::edit_items(
    const std::function<std::optional<std::string>(
        core::GameProfile &, std::optional<core::AutomationProfile> &)> &change) {
  if (!opened_) return "No profile is open.";
  const auto outcome = document_.edit_profile_and_automation(change, DocumentChangeKind::immediate,
                                                             companion_.profile());
  if (outcome.accepted()) mark_changed(false);
  if (outcome.accepted() || outcome.status == ModuleEditStatus::unchanged) return std::nullopt;
  return outcome.message;
}

std::optional<std::string> EditorSession::edit_automation(
    const std::function<std::optional<std::string>(std::optional<core::AutomationProfile> &)>
        &change,
    const bool text_change, const bool repair) {
  if (!opened_) return "No profile is open.";
  const auto outcome = document_.edit_automation(
      change, text_change ? DocumentChangeKind::text : DocumentChangeKind::immediate, repair);
  if (outcome.accepted()) mark_changed(text_change);
  if (outcome.accepted() || outcome.status == ModuleEditStatus::unchanged) return std::nullopt;
  return outcome.message;
}

std::optional<std::string>
EditorSession::edit_cues(const std::size_t index, std::vector<core::CueDefinition> cues,
                         const std::span<const platform::EncodedCueSound> sounds) {
  if (!opened_ || index >= document_.profile().cooldowns.size()) return "Select a cooldown first.";
  auto candidate = document_.profile();
  candidate.cooldowns[index].cues = cues;
  if (const auto invalid = core::validate_profile(candidate)) return profile_error_line(*invalid);
  const auto referenced = core::cue_sound_assets(candidate);
  const auto previous_size = owned_sounds_.size();
  for (const auto &sound : sounds) {
    if (std::ranges::find(referenced, sound.asset) != referenced.end() &&
        std::ranges::find(owned_sounds_, sound.asset, &platform::EncodedCueSound::asset) ==
            owned_sounds_.end())
      owned_sounds_.push_back(sound);
  }
  if (owned_sounds_.size() != previous_size) {
    // Refuse what this edit breaks. A sound that was unusable before keeps its
    // reference and must not hold up another one.
    const auto before = platform::load_profile_cue_sounds(
        document_.path(), document_.profile(), std::span(owned_sounds_).first(previous_size));
    const auto after =
        platform::load_profile_cue_sounds(document_.path(), candidate, owned_sounds_);
    const auto added = std::span(owned_sounds_).subspan(previous_size);
    const auto fault = std::ranges::find_if(after.faults, [&](const auto &item) {
      return std::ranges::find(added, item.asset, &platform::EncodedCueSound::asset) !=
                 added.end() ||
             std::ranges::find(before.faults, item.asset, &platform::CueSoundFault::asset) ==
                 before.faults.end();
    });
    if (fault != after.faults.end()) {
      const auto &name = candidate.cooldowns[index].name;
      const auto affected = cue_sound_owner(candidate, fault->asset);
      owned_sounds_.resize(previous_size);
      return "Could not add the sound to " + name + " because " + fault->message + ". " +
             (affected == name ? std::string{} : affected + " would lose its sound. ") +
             "Remove another sound from this profile or use a shorter one, then try again.";
    }
  }
  const auto error = edit([&](auto &profile) { profile.cooldowns[index].cues = std::move(cues); });
  if (error) owned_sounds_.resize(previous_size);
  release_unreachable_assets();
  return error;
}

void EditorSession::release_unreachable_assets() {
  std::erase_if(owned_sounds_, [&](const platform::EncodedCueSound &sound) {
    bool found = false;
    document_.history().for_each_cooldown_list([&](const auto &cooldowns) {
      if (found) return;
      for (const auto &cooldown : cooldowns)
        for (const auto &cue : cooldown.cues)
          if (core::cue_asset(cue) == sound.asset) found = true;
    });
    return !found;
  });
  std::erase_if(owned_assets_, [&](const platform::EncodedTemplateAsset &asset) {
    bool reachable{};
    document_.for_each_retained_visual([&](const std::optional<core::VisualProfile> &visual) {
      reachable = reachable || (visual && references_template(*visual, asset.asset_sha256));
    });
    return !reachable;
  });
}

std::optional<std::string> EditorSession::edit_visual(
    const std::function<std::optional<std::string>(std::optional<core::VisualProfile> &)> &change,
    const bool text_change) {
  if (!opened_) return "No profile is open.";
  const auto outcome = document_.edit_visual(change, text_change ? DocumentChangeKind::text
                                                                 : DocumentChangeKind::immediate);
  if (outcome.accepted()) {
    release_unreachable_assets();
    mark_changed(text_change);
  }
  if (outcome.accepted() || outcome.status == ModuleEditStatus::unchanged) return std::nullopt;
  return outcome.message;
}

CalibrationAcceptance EditorSession::prepare_calibration(
    const std::string_view cooldown_id, const core::VisualProfile &calibration,
    const std::span<const core::TemplateImage> images,
    const std::function<SharedObservationChoice()> &choose_shared) const {
  if (!opened_) return std::string("No profile is open.");
  const auto generation = edit_generation_;
  const auto path = document_.path();
  auto merged = merge_calibration_result(
      document_.visual(), document_.visual_state() == platform::ModuleSidecarState::invalid,
      document_.profile(), cooldown_id, calibration, choose_shared);
  // A nested shared-choice dialog can dispatch another editor command.
  if (!opened_ || edit_generation_ != generation || document_.path() != path)
    return std::string("The active document changed during calibration.");
  if (const auto *refusal = std::get_if<VisualMergeRefusal>(&merged)) return refusal->message;
  auto prepared = platform::prepare_profile_template_assets(path, images, owned_assets_);
  if (const auto *error = std::get_if<platform::VisualAssetError>(&prepared)) return error->message;
  return AcceptedCalibration{
      generation, path, std::get<core::VisualProfile>(std::move(merged)),
      std::get<std::vector<platform::EncodedTemplateAsset>>(std::move(prepared))};
}

std::optional<std::string> EditorSession::apply_calibration(AcceptedCalibration accepted) {
  if (!opened_ || accepted.generation != edit_generation_ || accepted.path != document_.path())
    return "The active document changed during calibration.";
  // The document validates against the current profile and records one step;
  // an invalid result returns its message before any byte is adopted.
  const auto outcome = document_.replace_visual_from_calibration(std::move(accepted.visual));
  // An identical recalibration is a success: nothing changed, no new step and
  // no new bytes are adopted for a module whose references are unchanged.
  if (outcome.status == ModuleEditStatus::unchanged) return std::nullopt;
  if (!outcome.accepted()) return outcome.message;
  // All refusals above are inert. Bytes remain owned until transactional Save.
  for (auto &asset : accepted.assets)
    if (std::ranges::find(owned_assets_, asset.asset_sha256,
                          &platform::EncodedTemplateAsset::asset_sha256) == owned_assets_.end())
      owned_assets_.push_back(std::move(asset));
  release_unreachable_assets();
  mark_changed();
  return std::nullopt;
}

std::optional<std::string> EditorSession::set_visual_runtime(const core::VisualRuntime runtime) {
  if (runtime != core::VisualRuntime::inline_process && runtime != core::VisualRuntime::isolated)
    return "Unknown visual runtime.";
  return edit([&](core::GameProfile &profile) { profile.visual_runtime = runtime; });
}

std::optional<std::string> EditorSession::remove_cooldown(const std::string_view id) {
  if (!opened_) return "No profile is open.";
  if (const auto error = document_.remove_cooldown(id, companion_.profile())) return error->message;
  mark_changed();
  return std::nullopt;
}

void EditorSession::end_text_edit() { document_.end_text_coalescing(); }

bool EditorSession::undo() {
  if (!document_.undo()) return false;
  mark_changed();
  return true;
}

bool EditorSession::redo() {
  if (!document_.redo()) return false;
  mark_changed();
  return true;
}

SessionSaveOutcome EditorSession::save(const ConfirmUpgrade &confirm_upgrade, const SaveMode mode) {
  const bool autosave = mode == SaveMode::autosave;
  if (!opened_)
    return {{CommitResult::invalid_fields, std::nullopt},
            std::nullopt,
            autosave ? "Not autosaved: no profile is open." : "Not saved: no profile is open.",
            StatusKind::failure};
  const bool draft = is_draft();
  const auto path =
      draft ? default_profile_path(directory_, document_.profile()) : document_.path();
  platform::ModuleIntent<core::CompanionProfile> companion = platform::KeepModule{};
  if (draft && companion_.profile()) companion = *companion_.profile();
  // Owned template bytes publish inside this bundle's transaction. A draft
  // must own every reference; a stored profile already holds the others.
  std::vector<platform::EncodedTemplateAsset> assets;
  if (document_.visual() && draft) {
    auto snapshot =
        platform::snapshot_profile_template_assets({}, *document_.visual(), owned_assets_);
    if (const auto *error = std::get_if<platform::VisualAssetError>(&snapshot))
      return {{CommitResult::invalid_fields, std::nullopt},
              std::nullopt,
              (autosave ? "Not autosaved: " : "Not saved: ") + error->message,
              StatusKind::failure};
    assets = std::get<std::vector<platform::EncodedTemplateAsset>>(std::move(snapshot));
  } else if (document_.visual()) {
    for (const auto &asset : owned_assets_)
      if (references_template(*document_.visual(), asset.asset_sha256)) assets.push_back(asset);
  }
  const auto referenced = core::cue_sound_assets(document_.profile());
  std::vector<platform::EncodedCueSound> sounds;
  for (const auto &sound : owned_sounds_)
    if (std::ranges::find(referenced, sound.asset) != referenced.end()) sounds.push_back(sound);
  const auto commit =
      commit_document(document_, path, {.prompt_upgrade = !autosave, .create_only = draft},
                      confirm_upgrade, std::move(companion), [&](auto &mutations) {
                        auto result =
                            platform::plan_profile_template_copies(path, assets, mutations);
                        if (result.failure) return result;
                        return platform::plan_profile_cue_sounds(path, sounds, mutations);
                      });
  std::optional<ReloadResult> reload;
  if (commit.ok()) {
    // Published bytes now live in the store; unpublished ones stay owned
    // while history can still restore a reference to them.
    std::erase_if(owned_sounds_, [&](const platform::EncodedCueSound &owned) {
      return std::ranges::find(referenced, owned.asset) != referenced.end();
    });
    std::erase_if(owned_assets_, [&](const platform::EncodedTemplateAsset &owned) {
      return std::ranges::find(assets, owned.asset_sha256,
                               &platform::EncodedTemplateAsset::asset_sha256) != assets.end();
    });
    release_unreachable_assets();
    reload = request_daemon_reload(
        CommittedProfile{path, layerc::core::serialize_profile_json(document_.profile())});
    rescan(autosave ? RowOrder::kept : RowOrder::by_label);
    mark_changed(false);
  }
  std::string report = save_report_text(commit, reload, mode);
  if (autosave && commit.result == CommitResult::upgrade_declined &&
      document_.requires_items_upgrade(document_.profile()))
    report = "Autosave paused \u2014 overlay items or active durations need schema 5. "
             "Use Save to approve.";
  return {commit, reload, std::move(report), save_report_kind(commit, reload, mode)};
}

OperationOutcome EditorSession::reload_report(const std::string &done,
                                              const std::optional<CommittedProfile> &committed,
                                              const RowOrder order) {
  rescan(order);
  const auto reload = request_daemon_reload(committed);
  auto [kind, text] = change_report(done, reload);
  return {kind, true, std::move(text)};
}

OperationOutcome EditorSession::set_enabled(const std::size_t row, const bool enabled,
                                            const ConfirmUpgrade &confirm_upgrade) {
  if (row >= scan_.profiles.size()) return {StatusKind::failure, false, "No profile selected."};
  const auto path = scan_.profiles[row].path;
  const bool is_current = opened_ && is_document_path(document_, path);
  auto selected =
      profile_enablement_bundle(document_, is_current, path, OpenDocumentEnablement::require_clean);
  if (const auto *refusal = std::get_if<EnablementRefusal>(&selected)) {
    if (*refusal == EnablementRefusal::dirty_open_document)
      return {StatusKind::failure, false,
              "Save or undo the open profile's changes before turning it on or off."};
    rescan(RowOrder::kept); // the file changed or went away outside the editor
    return {StatusKind::failure, false, "Could not read that profile; it was not changed."};
  }
  auto candidate = std::get<ProfileBundle>(std::move(selected));
  if (candidate.profile.enabled == enabled) {
    rescan(RowOrder::kept); // the list still shows what the file held before
    // So does the open profile, and it would ask for this same state again.
    if (is_current)
      if (auto error = open_path(path)) return {StatusKind::failure, false, std::move(*error)};
    return {StatusKind::information, true, "No change."};
  }
  candidate.profile.enabled = enabled;
  const auto commit = commit_profile_bundle(path, candidate, {}, confirm_upgrade);
  if (!commit.ok())
    return {save_report_kind(commit, std::nullopt, SaveMode::manual), false,
            commit.result == CommitResult::write_failed
                ? "Not changed. " + write_failure_text(commit.write_error) + "."
            : commit.result == CommitResult::upgrade_declined
                ? std::string("Not changed: the profile format upgrade was declined.")
                : std::string("Not changed: the profile or its modules need repair.")};
  const auto outcome =
      reload_report(enabled ? "Profile enabled." : "Profile disabled.",
                    CommittedProfile{path, layerc::core::serialize_profile_json(candidate.profile)},
                    RowOrder::kept);
  if (is_current) {
    // One undoable step, so the open profile keeps its undo history.
    document_.accept_commit(path, std::move(candidate), CommitRecord::record_edit);
    mark_changed(false);
  }
  return outcome;
}

OperationOutcome EditorSession::delete_current() {
  if (!opened_) return {StatusKind::failure, false, "No profile is open."};
  if (is_draft()) {
    close_document();
    return {StatusKind::success, true, "Draft discarded."};
  }
  const auto path = document_.path();
  // The store removes the profile itself, as a whole or not at all. For a
  // Recycle Bin the same transaction leaves a copy in one folder, and only that
  // folder is handed to the shell: a move the shell stops half way cannot split
  // the profile, and nothing waits for the shell while the store is locked.
  const bool recycle = recycle_bin_supported();
  platform::DeletedProfileCopy copy{.name = document_.profile().name, .directory = {}};
  const auto result = platform::commit_profile_transaction(
      platform::ProfileTransactionScope(directory_),
      [&](std::vector<platform::ProfileFileMutation> &mutations) {
        if (document_.revision() &&
            !platform::matches_profile_revision(path, *document_.revision()))
          return platform::ProfileWriteResult{platform::ProfileWriteError::source_changed};
        return platform::plan_profile_deletion(path, mutations, recycle ? &copy : nullptr);
      });
  if (!result.ok()) {
    platform::remove_empty_deleted_copies(copy.directory);
    return {
        result.failure == platform::ProfileWriteError::durability_unconfirmed ? StatusKind::warning
                                                                              : StatusKind::failure,
        false,
        std::string("Not deleted: ") + platform::profile_write_error_text(*result.failure) + "."};
  }
  close_document();
  // LayerD drops the profile first; the shell may still ask the user something.
  auto outcome = reload_report({});
  std::string done = "Profile deleted.";
  if (recycle) {
    const bool recycled = recycle_files(std::span(&copy.directory, 1));
    platform::remove_empty_deleted_copies(copy.directory);
    std::error_code error;
    if (recycled) {
      done = "Profile moved to the Recycle Bin.";
    } else if (std::filesystem::exists(copy.directory, error) || error) {
      outcome.kind = most_severe(outcome.kind, StatusKind::warning);
      done = "Profile deleted, but its copy could not be moved to the Recycle Bin. "
             "The copy is kept in " +
             platform::path_to_utf8(copy.directory).value_or("the _deleted folder") + ".";
    }
  }
  outcome.text = done + outcome.text;
  return outcome;
}

OperationOutcome EditorSession::export_json(const std::filesystem::path &destination,
                                            const std::size_t row) {
  if (!export_destination_allowed(destination, directory_))
    return {StatusKind::failure, false,
            "Export failed: choose a destination outside the live profile store."};
  if (row >= scan_.profiles.size())
    return {StatusKind::failure, false, "No saved profile selected."};
  const auto bytes = platform::read_profile_file(scan_.profiles[row].path);
  if (!bytes || !std::holds_alternative<core::GameProfile>(core::parse_profile_json(*bytes)))
    return {StatusKind::failure, false,
            "Export failed: the saved base profile is unreadable or invalid."};
  const auto published = platform::write_durable_file(destination, core::owned_bytes(*bytes));
  if (published == platform::DurablePublishOutcome::failed)
    return {StatusKind::failure, false, "JSON export failed; the destination was not changed."};
  if (published == platform::DurablePublishOutcome::published_unconfirmed)
    return {StatusKind::warning, false,
            "JSON is exported, but its crash durability could not be confirmed."};
  return {StatusKind::success, true,
          "Exported the saved base JSON to " +
              platform::path_to_utf8(destination.filename()).value_or("the selected file") +
              " (without module sidecars). Use a profile pack to export the complete bundle."};
}

OperationOutcome EditorSession::export_pack(const std::filesystem::path &destination,
                                            const std::vector<std::size_t> &rows) {
  if (!export_destination_allowed(destination, directory_))
    return {StatusKind::failure, false,
            "Export failed: choose a destination outside the live profile store."};
  std::vector<std::filesystem::path> paths;
  for (const auto row : rows) {
    if (row >= scan_.profiles.size())
      return {StatusKind::failure, false,
              "Export failed: the profile selection is no longer valid."};
    paths.push_back(scan_.profiles[row].path);
  }
  if (paths.empty())
    return {StatusKind::failure, false, "Select at least one saved profile to export."};
  const auto result = bundle::export_profile_pack(destination, paths);
  if (const auto *error = std::get_if<bundle::PackError>(&result))
    return {StatusKind::failure, false, pack_error_text("Export failed", *error)};
  return {StatusKind::success, true,
          "Exported " + std::to_string(paths.size()) + " profile(s) to " +
              platform::path_to_utf8(destination.filename()).value_or("the selected file") + "."};
}

std::variant<ImportPlan, std::string>
EditorSession::plan_import(const std::filesystem::path &source) {
  bundle::PackValidationResult validation;
  const bool base_only = platform::has_json_extension(source);
  if (base_only) {
    const auto bytes = platform::read_profile_file(source);
    if (!bytes) return std::string("Import failed: the JSON file could not be read.");
    auto parsed = core::parse_profile_json(*bytes);
    auto *profile = std::get_if<core::GameProfile>(&parsed);
    if (!profile)
      return "Import failed: " + profile_error_line(std::get<core::ProfileError>(parsed));
    bundle::PackProfile item{.suggested_filename =
                                 platform::path_to_utf8(source.filename()).value_or("profile.json"),
                             .base_json = *bytes,
                             .profile = std::move(*profile),
                             .modules = {},
                             .asset_sha256 = {}};
    validation =
        bundle::ValidatedPack{.producer_version = {}, .profiles = {std::move(item)}, .assets = {}};
  } else {
    validation = bundle::validate_profile_pack(source);
  }
  auto *pack = std::get_if<bundle::ValidatedPack>(&validation);
  if (!pack)
    return pack_error_text("Not a valid profile pack", std::get<bundle::PackError>(validation));
  std::vector<bundle::ImportChoice> copies;
  for (std::size_t index = 0; index < pack->profiles.size(); ++index)
    copies.push_back({.profile_index = index,
                      .action = bundle::ImportAction::copy,
                      .keep_missing_modules = base_only});
  const auto preview = bundle::preview_profile_import(*pack, copies, directory_);
  if (preview.error) return pack_error_text("Import preview failed", *preview.error);
  ImportPlan plan{source, std::move(*pack), {}, preview.choices};
  for (const auto &entry : preview.entries) {
    const auto &item = plan.pack.profiles[entry.profile_index];
    std::string notice;
    const auto &automation = item.module<core::AutomationModule>();
    for (const auto &line :
         core::import_notices(item.profile, automation ? &automation->profile : nullptr,
                              entry.missing_sounds.size()))
      notice += (notice.empty() ? "" : " ") + line;
    plan.rows.push_back({item.profile.name,
                         platform::path_to_utf8(entry.target.filename()).value_or("Profile file"),
                         entry.collides, bundle::ImportAction::copy, std::move(notice)});
  }
  return plan;
}

std::optional<std::string> EditorSession::review_import(ImportPlan &plan) {
  if (plan.rows.size() != plan.reviewed.size())
    return std::string("Import failed: the reviewed plan is incomplete.");
  auto choices = plan.reviewed;
  for (std::size_t index = 0; index < plan.rows.size(); ++index) {
    choices[index].action = plan.rows[index].action;
    choices[index].expected_target.reset();
    choices[index].require_absent = false;
  }
  auto preview = bundle::preview_profile_import(plan.pack, choices, directory_);
  if (preview.error) return pack_error_text("Import preview failed", *preview.error);
  plan.reviewed = std::move(preview.choices);
  for (std::size_t index = 0; index < preview.entries.size(); ++index)
    plan.rows[index].filename =
        platform::path_to_utf8(preview.entries[index].target.filename()).value_or("Profile file");
  return std::nullopt;
}

OperationOutcome EditorSession::import_pack(const ImportPlan &plan, const bool pending_fields) {
  if (plan.rows.size() != plan.reviewed.size())
    return {StatusKind::failure, false, "Import failed: the reviewed plan is incomplete."};
  std::vector<bundle::ImportChoice> choices;
  std::size_t imported = 0;
  for (std::size_t index = 0; index < plan.rows.size(); ++index) {
    auto choice = plan.reviewed[index];
    if (choice.action != plan.rows[index].action || !choice.expected_target)
      return {StatusKind::failure, false,
              "Import actions changed; review their destinations again."};
    if (choice.action != bundle::ImportAction::skip) ++imported;
    choices.push_back(std::move(choice));
  }
  if (imported == 0) return {StatusKind::information, true, "Nothing imported."};
  const bool replaces_current =
      opened_ && !is_draft() && std::ranges::any_of(choices, [&](const auto &choice) {
        return choice.action != bundle::ImportAction::skip &&
               is_document_path(document_, *choice.expected_target);
      });
  if (replaces_current && (pending_fields || has_unsaved_changes()))
    return {StatusKind::failure, false,
            "Save or discard the open profile's edits before replacing it."};
  const auto path = document_.path();
  const auto result = bundle::import_profile_pack(plan.pack, choices, directory_);
  if (const auto *error = std::get_if<bundle::PackError>(&result))
    return {StatusKind::failure, false, pack_error_text("Import failed", *error)};
  auto outcome = reload_report("Imported " + std::to_string(imported) + " profile(s).");
  if (replaces_current) {
    if (const auto error = open_path(path)) {
      close_document();
      outcome.kind = most_severe(outcome.kind, StatusKind::warning);
      outcome.text += " Could not reopen the replaced profile: " + *error;
    }
  }
  return outcome;
}

} // namespace layerc::editor
