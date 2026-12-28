#include "linux_editor_session_fixture.hpp"

void visual_candidates_history_and_recovery() {
  Fixture fixture;
  fixture.store(true);
  editor::EditorSession session(fixture.directory);
  expect(!session.open(0), "open a complete bundle for visual edits");
  const auto base = session.document().profile();
  const auto automation = session.document().automation();
  const auto initial = session.document().visual();
  const auto disk = layerc::test::read_file(platform::visual_sidecar_path(fixture.path));
  expect(!session.edit_visual([](auto &visual) -> std::optional<std::string> {
    std::get<core::PixelRule>(visual->observations.front()).name = "Edited observation";
    return std::nullopt;
  }) && session.has_unsaved_changes() &&
             session.can_undo(),
         "visual edits are one validated history transaction");
  const auto edited = session.document().visual();
  expect(layerc::test::read_file(platform::visual_sidecar_path(fixture.path)) == disk,
         "visual editing never publishes until an explicit Save");
  expect(session.edit_visual([](auto &visual) -> std::optional<std::string> {
                  visual->profile_id = "wrong";
                  return std::nullopt;
                })
                 .has_value() &&
             session.document().visual() == edited,
         "invalid candidates leave the whole document unchanged");
  expect(session.edit_visual([](auto &visual) -> std::optional<std::string> {
                  visual.reset();
                  return "refused";
                })
                 .has_value() &&
             session.document().visual() == edited,
         "a refused callback cannot partially remove the visual module");
  expect(session.undo() && session.document().visual() == initial &&
             !session.has_unsaved_changes() && session.redo() &&
             session.document().visual() == edited,
         "visual undo/redo cross the saved baseline without altering the base");
  expect(session.document().profile() == base && session.document().automation() == automation &&
             session.save([] { return true; }).saved(),
         "save the accepted visual edit");
  const auto reopened = load(fixture.path);
  expect(reopened && reopened->modules.get<core::VisualModule>().optional_profile() == edited &&
             reopened->modules.get<core::AutomationModule>().optional_profile() == automation &&
             reopened->modules.get<core::CompanionModule>().usable(),
         "visual round-trip preserves the unrelated modules");
  expect(!session.edit_visual([](auto &visual) -> std::optional<std::string> {
    visual.reset();
    return std::nullopt;
  }) && session.document().visual_state() == platform::ModuleSidecarState::absent &&
             session.undo() &&
             session.document().visual_state() == platform::ModuleSidecarState::valid &&
             session.redo() &&
             session.document().visual_state() == platform::ModuleSidecarState::absent,
         "module removals and history keep the visual sidecar state synchronized");
  expect(session.save([] { return true; }).saved(), "save the explicit removal intent");
  const auto removed = load(fixture.path);
  expect(removed && removed->modules.get<core::VisualModule>().state() ==
                        platform::ModuleSidecarState::absent,
         "visual removal is a durable tombstone, not loss of recovery files");

  fixture.store(true);
  const auto bad = platform::visual_sidecar_path(fixture.path);
  std::filesystem::remove(platform::recovery_backup_path(bad));
  expect(layerc::test::write_file(bad, "{broken") && !session.open_path(fixture.path),
         "open unreadable visual data without a recovery copy");
  const auto diagnostic = session.document().visual_error();
  bool called{};
  expect(session.edit_visual([&](auto &visual) -> std::optional<std::string> {
                  called = true;
                  visual.reset();
                  return std::nullopt;
                })
                 .has_value() &&
             !called && session.document().has_unreadable_module(),
         "ordinary editing never converts unreadable data to removal");
  const auto invalid_calibration =
      session.prepare_calibration("ability", core::VisualProfile{}, {}, {});
  expect(std::get_if<std::string>(&invalid_calibration) != nullptr &&
             session.document().has_unreadable_module(),
         "invalid calibration cannot weaken the unreadable-sidecar gate");
  const auto model = editor::CalibrationModel::open(base, "ability", std::nullopt);
  expect(model.has_value(), "seed an explicit repair calibration");
  if (!model) return;
  auto result = model->build_result(model->initial_controls(), {});
  const auto *visual = std::get_if<core::VisualProfile>(&result);
  expect(visual != nullptr, "a pixel calibration builds one valid observation and trigger");
  if (!visual) return;
  auto prepared_repair = session.prepare_calibration("ability", *visual, {}, {});
  auto *accepted_repair = std::get_if<editor::AcceptedCalibration>(&prepared_repair);
  expect(accepted_repair != nullptr, "a valid repair calibration prepares");
  expect(accepted_repair && !session.apply_calibration(std::move(*accepted_repair)) &&
             session.document().visual_state() == platform::ModuleSidecarState::valid &&
             session.document().dirty() && session.undo() &&
             session.document().has_unreadable_module() &&
             session.document().visual_error() == diagnostic && !session.has_unsaved_changes(),
         "undoing an unsaved calibration repair restores the unreadable state and diagnostic");
  const auto blocked = session.save([] { return true; });
  expect(!blocked.saved() && !blocked.reload &&
             layerc::test::read_file(bad) == std::optional<std::string>("{broken"),
         "Save after repair undo preserves all original failure evidence");
  expect(session.redo() && !session.document().has_unreadable_module(),
         "redo restores the explicit validated repair");
  {
#ifdef _WIN32
    platform::OwnedHandle lock(CreateFileW(bad.c_str(), GENERIC_READ,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!expect(lock.valid(), "prevent replacement of the disposable visual sidecar")) return;
#else
    const auto scope = platform::profile_transaction_scope(fixture.directory);
    if (!expect(scope.has_value(), "resolve the private transaction scope")) return;
    platform::TransactionFileLock lock(*scope);
    expect(lock.locked(), "take the disposable store writer lock");
#endif
    const auto failed = session.save([] { return true; });
    expect(!failed.saved() && !failed.reload && session.document().dirty() &&
               layerc::test::read_file(bad) == std::optional<std::string>("{broken"),
           "failed repair Save keeps the draft and original bytes without reload");
  }
  expect(session.save([] { return true; }).saved(),
         "the explicit calibration repair saves durably");
  expect(session.undo() &&
             session.document().visual_state() == platform::ModuleSidecarState::absent &&
             !session.document().has_unreadable_module() && session.redo(),
         "after commit undo is a normal editable removal, never a stale invalid flag");
  expect(!session.set_visual_runtime(core::VisualRuntime::isolated) &&
             session.document().profile().visual_runtime == core::VisualRuntime::isolated &&
             session.undo() &&
             session.document().profile().visual_runtime == core::VisualRuntime::inline_process,
         "visual runtime choice is a validated base-profile history edit");
  expect(session.set_visual_runtime(static_cast<core::VisualRuntime>(255)).has_value(),
         "unknown visual runtime values are refused");
}

namespace {
platform::EncodedCueSound test_sound(const std::int16_t level) {
  auto bytes = core::encode_cue_wav({48'000, std::vector<std::int16_t>(480, level)});
  auto asset = core::sha256(bytes);
  return {std::move(asset), std::move(bytes)};
}

core::CueDefinition file_cue(std::string asset) {
  core::CueDefinition cue;
  cue.shape.sound = core::CueSound::file;
  cue.asset = std::move(asset);
  return cue;
}

// Adds a cooldown like the first one, with these cues.
void add_cooldown(editor::EditorSession &session, const std::string &id, const std::string &name,
                  std::vector<core::CueDefinition> cues) {
  expect(!session.edit([&](core::GameProfile &profile) {
    auto copy = profile.cooldowns.front();
    copy.id = id;
    copy.name = name;
    copy.cues = std::move(cues);
    profile.cooldowns.push_back(std::move(copy));
  }),
         "add " + name);
}

void missing_sounds_block_nothing() {
  Fixture fixture;
  fixture.store(true);
  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open(0), "open a profile for sounds")) return;
  const auto missing = file_cue(std::string(64, 'a'));
  add_cooldown(session, "blink", "Blink", {missing});
  const auto sound = test_sound(100), other = test_sound(200);
  expect(!session.edit_cues(0, {file_cue(sound.asset)}, std::span(&sound, 1)) &&
             session.owned_cue_sounds().size() == 1,
         "a missing sound elsewhere does not block a new one");
  expect(session.document().profile().cooldowns.back().cues == std::vector{missing},
         "and keeps its reference");
  expect(!session.edit_cues(1, {file_cue(other.asset)}, std::span(&other, 1)) && session.undo(),
         "the missing sound itself can be replaced");
  if (!expect(!session.duplicate_current(), "a missing sound does not block Duplicate or Save as"))
    return;
  const auto &copy = session.document().profile().cooldowns;
  expect(copy.front().cues.front().asset == sound.asset && copy.back().cues == std::vector{missing},
         "the copy keeps both references");
  expect(session.owned_cue_sounds().size() == 1 && session.owned_cue_sounds().front() == sound,
         "and the bytes of the sound that exists");
  expect(session.save([] { return true; }).saved(), "the copy saves");
}

void sound_limits_name_the_cooldowns() {
  Fixture fixture;
  fixture.store(true);
  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open(0), "open a profile for many sounds")) return;
  const auto first = session.document().profile().cooldowns.front().name;
  std::vector<platform::EncodedCueSound> sounds;
  std::vector<core::CueDefinition> cues;
  for (std::int16_t level = 1; level <= 17; ++level) {
    sounds.push_back(test_sound(level));
    cues.push_back(file_cue(sounds.back().asset));
  }
  add_cooldown(session, "blink", "Blink", {});
  add_cooldown(session, "ward", "Ward", {});
  expect(!session.edit_cues(1, {cues.begin(), cues.begin() + 8}, sounds) &&
             !session.edit_cues(2, {cues.begin() + 8, cues.begin() + 16}, sounds) &&
             session.owned_cue_sounds().size() == 16,
         "a profile holds sixteen sounds");
  const auto before = session.document().profile();
  const auto refused = session.edit_cues(0, {cues.back()}, std::span(sounds).last(1));
  expect(refused == "Could not add the sound to " + first +
                        " because the profile uses more than 16 different sounds. Ward would lose "
                        "its sound. Remove another sound from this profile or use a shorter one, "
                        "then try again.",
         "the refusal names both cooldowns: " + refused.value_or("accepted"));
  expect(session.document().profile() == before && session.owned_cue_sounds().size() == 16,
         "a refused sound changes nothing");

  // A stored profile over the limit still copies every sound.
  for (const auto &sound : sounds) {
    const auto path = platform::profile_cue_sound_path(fixture.path, sound.asset);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    expect(layerc::test::write_file(
               path, {reinterpret_cast<const char *>(sound.bytes.data()), sound.bytes.size()}),
           "store a sound");
  }
  expect(!session.edit(
             [&](core::GameProfile &profile) { profile.cooldowns.front().cues = {cues.back()}; }) &&
             !session.duplicate_current() && session.owned_cue_sounds().size() == 17,
         "Duplicate drops no sound over the limit");
}
} // namespace

void cue_sounds_follow_history_and_save() {
  missing_sounds_block_nothing();
  sound_limits_name_the_cooldowns();
  Fixture fixture;
  fixture.store(true);
  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open(0), "open a cue destination")) return;
  const core::CueClip clip{48000, std::vector<std::int16_t>(4800, 100)};
  const auto bytes = core::encode_cue_wav(clip);
  const auto digest = core::sha256(bytes);
  const std::array sounds{platform::EncodedCueSound{digest, bytes}};
  core::CueDefinition cue;
  cue.shape.sound = core::CueSound::file;
  cue.asset = digest;
  const auto path = platform::profile_cue_sound_path(fixture.path, digest);
  if (!expect(!session.edit_cues(0, {cue}, sounds) && !std::filesystem::exists(path),
              "choosing a sound only edits the draft"))
    return;
  expect(session.undo() && session.owned_cue_sounds().size() == 1 && session.redo(),
         "redo retains the imported clip");
  std::filesystem::create_directories(path);
  expect(!session.save([] { return true; }).saved() && session.has_unsaved_changes() &&
             session.owned_cue_sounds().size() == 1,
         "a blocked sound destination keeps the draft for retry");
  std::filesystem::remove(path);
  if (!expect(session.save([] { return true; }).saved() && session.owned_cue_sounds().empty(),
              "retry publishes the clip with its reference"))
    return;
  if (!expect(!session.duplicate_current(), "duplicate snapshots stored sounds")) return;
  std::filesystem::remove(path);
  if (!expect(session.save([] { return true; }).saved(), "save copy without its source")) return;
  const auto loaded =
      platform::load_profile_cue_sounds(session.document().path(), session.document().profile());
  expect(loaded.find(digest) && *loaded.find(digest) == clip, "copy plays the same samples");
}

void duplicate_templates_retains_bytes_and_commits_atomically() {
  Fixture fixture;
  fixture.store(true);
  const auto &canonical = layerc::test::canonical_template_png_fixture();
  const std::array<std::uint8_t, 27> metadata{0,    0,    0,    15,   0x74, 0x45, 0x58, 0x74, 0x6f,
                                              0x72, 0x69, 0x67, 0x69, 0x6e, 0,    0x70, 0x6f, 0x72,
                                              0x74, 0x61, 0x62, 0x6c, 0x65, 0x39, 0x6a, 0x79, 0x61};
  auto original = canonical.bytes;
  original.insert(original.end() - 12, metadata.begin(), metadata.end());
  const auto digest = core::sha256(std::as_bytes(std::span(original)));
  const auto first = platform::profile_visual_asset_path(fixture.path, canonical.sha256);
  const auto second = platform::profile_visual_asset_path(fixture.path, digest);
  std::filesystem::create_directories(first.parent_path());
  expect(layerc::test::write_file(first, canonical.bytes) &&
             layerc::test::write_file(second, original),
         "prepare two encoded identities");
  editor::EditorSession session(fixture.directory);
  expect(!session.open_path(fixture.path), "open the source bundle");
  expect(!session.edit_visual([&](auto &visual) -> std::optional<std::string> {
    core::TemplateState state;
    state.id = "ready";
    state.name = "Ready";
    state.references = {{canonical.sha256}, {digest}};
    visual->observations.front() = state;
    return std::nullopt;
  }) && session.save([] { return true; }).saved(),
         "save valid template references");
  const auto source_visual = session.document().visual();
  std::filesystem::remove(second);
  expect(session.duplicate_current().has_value() && !session.is_draft() &&
             session.document().visual() == source_visual,
         "a missing winning reference refuses duplication without replacing the document");
  expect(layerc::test::write_file(second, original) && !session.duplicate_current() &&
             session.is_draft(),
         "a complete duplicate retains both encoded asset identities");
  // A second unsaved duplication must use owned bytes, not an empty source path.
  expect(!session.duplicate_current(), "a duplicate draft can itself be duplicated");
  const auto destination =
      editor::default_profile_path(fixture.directory, session.document().profile());
  const auto copied_first = platform::profile_visual_asset_path(destination, canonical.sha256);
  const auto copied_second = platform::profile_visual_asset_path(destination, digest);
  std::filesystem::remove_all(first.parent_path());
  std::filesystem::create_directories(copied_second); // Unsafe second target, after a valid first.
  const auto refused = session.save([] { return true; });
  expect(!refused.saved() && !refused.reload && session.is_draft() &&
             !std::filesystem::exists(destination) &&
             !std::filesystem::exists(platform::visual_sidecar_path(destination)) &&
             !std::filesystem::exists(copied_first),
         "refused copy Save publishes neither the bundle nor a prefix of the asset set");
  std::filesystem::remove(copied_second);
#ifdef _WIN32
  std::filesystem::create_directory(platform::visual_sidecar_path(destination));
#endif
  {
#ifndef _WIN32
    const auto scope = platform::profile_transaction_scope(fixture.directory);
    if (!expect(scope.has_value(), "resolve the private transaction scope")) return;
    platform::TransactionFileLock lock(*scope);
    expect(lock.locked(), "hold only the disposable store writer");
#endif
    const auto busy = session.save([] { return true; });
    expect(!busy.saved() && !busy.reload && !std::filesystem::exists(destination),
           "busy writer preserves the complete duplicate draft");
  }
#ifdef _WIN32
  std::filesystem::remove(platform::visual_sidecar_path(destination));
#endif
  expect(session.save([] { return true; }).saved() &&
             layerc::test::read_file(copied_first) == std::optional<std::string>(canonical.bytes) &&
             layerc::test::read_file(copied_second) == std::optional<std::string>(original),
         "retry atomically saves original encoded bytes independently of the deleted source");
  session.close_document();
  expect(!session.open_path(destination), "reopen the duplicate from its own namespace");
  for (const auto &reference :
       std::get<core::TemplateState>(session.document().visual()->observations.front()).references)
    expect(std::holds_alternative<core::TemplateImage>(
               platform::load_profile_template_asset(destination, reference.asset_sha256)),
           "every reopened template resolves without access to the source assets");
}

void calibration_assets_publish_with_bundle_and_survive_undo() {
  Fixture fixture;
  fixture.store(true);
  const auto &canonical = layerc::test::canonical_template_png_fixture();
  auto image = layerc::test::checker_template_image();
  image.asset_sha256 = canonical.sha256;
  editor::EditorSession session(fixture.directory);
  expect(!session.open_path(fixture.path), "open the calibration source");
  const auto asset = platform::profile_visual_asset_path(fixture.path, canonical.sha256);
  auto prepared = platform::prepare_profile_template_assets(fixture.path, std::span(&image, 1));
  auto *assets = std::get_if<std::vector<platform::EncodedTemplateAsset>>(&prepared);
  expect(assets && assets->size() == 1 && assets->front().asset_sha256 == canonical.sha256 &&
             !std::filesystem::exists(asset),
         "calibration images become owned canonical bytes without a store write");
  auto model = editor::CalibrationModel::open(session.document().profile(), "ability",
                                              session.document().visual());
  expect(model && model->add_reference({canonical.sha256}), "seed a template calibration");
  if (!model) return;
  auto controls = model->initial_controls();
  controls.predicate = editor::CalibrationPredicate::template_match;
  auto built = model->build_result(controls, std::vector<core::TemplateImage>{image});
  const auto *visual = std::get_if<core::VisualProfile>(&built);
  expect(visual != nullptr, "a template calibration builds one observation and trigger");
  if (!visual) return;
  const auto sidecar = platform::visual_sidecar_path(fixture.path);
  const auto before = layerc::test::read_file(sidecar);
  const auto update = [] { return editor::SharedObservationChoice::update_shared; };
  auto prepared_calibration =
      session.prepare_calibration("ability", *visual, std::span(&image, 1), update);
  auto *accepted_calibration = std::get_if<editor::AcceptedCalibration>(&prepared_calibration);
  expect(accepted_calibration != nullptr,
         "a typed template calibration prepares without publishing");
  expect(accepted_calibration && !session.apply_calibration(std::move(*accepted_calibration)) &&
             session.owned_template_assets().size() == 1 && !std::filesystem::exists(asset),
         "applying a calibration owns its assets and still publishes nothing");
  expect(std::holds_alternative<core::TemplateImage>(platform::load_profile_template_asset(
             fixture.path, canonical.sha256, session.owned_template_assets())) &&
             !std::holds_alternative<core::TemplateImage>(
                 platform::load_profile_template_asset(fixture.path, canonical.sha256)),
         "a reopened calibration reads unpublished owned bytes before the store");
  expect(session.undo() && session.owned_template_assets().size() == 1,
         "an undone calibration keeps its bytes while redo can restore it");
  expect(!session.edit_visual([](auto &candidate) -> std::optional<std::string> {
    std::get<core::PixelRule>(candidate->observations.front()).name = "New branch";
    return std::nullopt;
  }) && session.owned_template_assets().empty(),
         "an edit that discards the redo branch releases unreachable owned bytes");
  auto again = session.prepare_calibration("ability", *visual, std::span(&image, 1), update);
  auto *accepted_again = std::get_if<editor::AcceptedCalibration>(&again);
  expect(accepted_again && !session.apply_calibration(std::move(*accepted_again)) &&
             session.owned_template_assets().size() == 1,
         "the calibration applies again with fresh owned bytes");
  {
#ifdef _WIN32
    platform::OwnedHandle lock(CreateFileW(sidecar.c_str(), GENERIC_READ,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!expect(lock.valid(), "prevent replacement of the disposable visual sidecar")) return;
#else
    const auto scope = platform::profile_transaction_scope(fixture.directory);
    if (!expect(scope.has_value(), "resolve the private transaction scope")) return;
    platform::TransactionFileLock lock(*scope);
    expect(lock.locked(), "hold only the disposable store writer");
#endif
    const auto busy = session.save([] { return true; });
    expect(!busy.saved() && !busy.reload && !std::filesystem::exists(asset) &&
               layerc::test::read_file(sidecar) == before && session.document().dirty() &&
               session.owned_template_assets().size() == 1,
           "a refused calibration Save publishes neither assets nor the bundle");
  }
  expect(session.save([] { return true; }).saved() &&
             layerc::test::read_file(asset) == std::optional<std::string>(canonical.bytes) &&
             layerc::test::read_file(sidecar) != before && session.owned_template_assets().empty(),
         "Save publishes the calibration assets with the profile and sidecar");

  expect(!session.duplicate_current() && session.is_draft() &&
             session.owned_template_assets().size() == 1,
         "a duplicate owns its source template bytes");
  expect(!session.edit_visual([](auto &candidate) -> std::optional<std::string> {
    candidate.reset();
    return std::nullopt;
  }),
         "remove the duplicate's visual module before its first Save");
  const auto destination =
      editor::default_profile_path(fixture.directory, session.document().profile());
  const auto copied = platform::profile_visual_asset_path(destination, canonical.sha256);
  expect(session.save([] { return true; }).saved() &&
#ifdef _WIN32
             copied == asset &&
             layerc::test::read_file(copied) == std::optional<std::string>(canonical.bytes) &&
#else
             !std::filesystem::exists(copied) &&
#endif
             session.owned_template_assets().size() == 1,
         "an unreferenced owned asset stays owned after the first Save");
  std::filesystem::remove(asset);
  expect(session.undo() && session.document().visual() &&
             session.save([] { return true; }).saved() &&
             layerc::test::read_file(copied) == std::optional<std::string>(canonical.bytes) &&
             session.owned_template_assets().empty(),
         "Undo after Save restores a reference whose bytes the next Save publishes");
}

void calibration_prepare_is_inert_and_accepts_once() {
  Fixture fixture;
  fixture.store();
  editor::EditorSession session(fixture.directory);
  expect(!session.open(0), "open the shared-observation calibration fixture");
  expect(!session.edit([](auto &profile) {
    auto second = profile.cooldowns.front();
    second.id = "other";
    second.name = "Other";
    profile.cooldowns.push_back(second);
  }),
         "add a cooldown that shares the observation");
  core::VisualProfile shared;
  shared.schema_version = 2;
  shared.profile_id = session.document().profile().id;
  core::PixelRule shared_rule;
  shared_rule.id = "shared";
  shared_rule.name = "Shared";
  shared_rule.region = core::NormalizedRegion{0.4, 0.4, 0.2, 0.2};
  shared.observations.push_back(shared_rule);
  shared.triggers.push_back({.cooldown_id = "ability", .observation_id = "shared"});
  shared.triggers.push_back({.cooldown_id = "other", .observation_id = "shared"});
  expect(!session.edit_visual([&](auto &visual) -> std::optional<std::string> {
    visual = shared;
    return std::nullopt;
  }),
         "install one observation referenced by two cooldowns");
  auto model = editor::CalibrationModel::open(session.document().profile(), "ability",
                                              session.document().visual());
  expect(model.has_value(), "seed the shared-observation calibration");
  auto built = model->build_result(model->initial_controls(), {});
  const auto *calibration = std::get_if<core::VisualProfile>(&built);
  if (!expect(calibration != nullptr, "the shared calibration builds one observation and trigger"))
    return;
  const auto before_profile = session.document().profile();
  const auto before_visual = session.document().visual();
  const auto before_generation = session.edit_generation();
  const auto before_undo = session.can_undo();
  const auto before_assets = session.owned_template_assets().size();
  const auto sidecar = platform::visual_sidecar_path(fixture.path);
  const auto before_bytes = layerc::test::read_file(sidecar);
  int choices{};
  const auto chooser = [&] {
    ++choices;
    return editor::SharedObservationChoice::clone;
  };
  auto prepared = session.prepare_calibration("ability", *calibration, {}, chooser);
  auto *accepted = std::get_if<editor::AcceptedCalibration>(&prepared);
  expect(accepted != nullptr && choices == 1, "preparation asks the shared choice exactly once");
  expect(session.document().profile() == before_profile &&
             session.document().visual() == before_visual &&
             session.edit_generation() == before_generation && session.can_undo() == before_undo &&
             session.owned_template_assets().size() == before_assets &&
             layerc::test::read_file(sidecar) == before_bytes,
         "preparation changes no document, history, owned bytes or store file");
  const auto cancelled = session.prepare_calibration(
      "ability", *calibration, {}, [] { return editor::SharedObservationChoice::cancel; });
  expect(std::get_if<std::string>(&cancelled) != nullptr &&
             session.document().profile() == before_profile &&
             session.document().visual() == before_visual &&
             session.edit_generation() == before_generation && session.can_undo() == before_undo &&
             session.owned_template_assets().size() == before_assets &&
             layerc::test::read_file(sidecar) == before_bytes,
         "a cancelled shared choice changes no document, history, bytes or file");
  core::VisualProfile invalid;
  invalid.schema_version = 2;
  invalid.profile_id = session.document().profile().id;
  core::PixelRule invalid_rule;
  invalid_rule.id = "only";
  invalid_rule.name = "Only";
  invalid_rule.region = core::NormalizedRegion{0.4, 0.4, 0.2, 0.2};
  invalid.observations.push_back(invalid_rule);
  const auto rejected = session.prepare_calibration("ability", invalid, {}, chooser);
  expect(std::get_if<std::string>(&rejected) != nullptr && choices == 1 &&
             session.document().profile() == before_profile &&
             session.document().visual() == before_visual &&
             session.edit_generation() == before_generation &&
             session.owned_template_assets().size() == before_assets &&
             layerc::test::read_file(sidecar) == before_bytes,
         "an invalid typed result changes no document, history, bytes or file");
  auto retried = session.prepare_calibration("ability", *calibration, {}, chooser);
  expect(std::get_if<editor::AcceptedCalibration>(&retried) != nullptr && choices == 2,
         "retrying after a refusal prepares the same draft with a fresh choice");
  expect(accepted && !session.apply_calibration(std::move(*accepted)) && choices == 2 &&
             session.edit_generation() == before_generation + 1,
         "applying the accepted value asks nothing again and records one edit");
  const auto applied = session.document().visual();
  expect(applied && applied->observations.size() == 2 && applied->triggers.size() == 2 &&
             layerc::core::find_observation(*applied, "shared") != nullptr &&
             layerc::core::find_observation(*applied, "shared-2") != nullptr,
         "cloning keeps the shared observation and adds this cooldown's own");
  expect(session.undo() && session.document().visual() == before_visual && session.redo() &&
             session.document().visual() == applied,
         "one undo and redo restore the whole calibration module");
}

// Assets stay owned until Save, and generation/path tokens reject stale values
// before any ownership, history or document change.
void calibration_assets_and_stale_tokens() {
  Fixture fixture;
  fixture.store(true);
  const auto &canonical = layerc::test::canonical_template_png_fixture();
  auto image = layerc::test::checker_template_image();
  image.asset_sha256 = canonical.sha256;
  editor::EditorSession session(fixture.directory);
  expect(!session.open_path(fixture.path), "open the calibration asset fixture");
  auto model = editor::CalibrationModel::open(session.document().profile(), "ability",
                                              session.document().visual());
  expect(model && model->add_reference({canonical.sha256}), "seed a template calibration");
  auto controls = model->initial_controls();
  controls.predicate = editor::CalibrationPredicate::template_match;
  auto built = model->build_result(controls, std::vector<core::TemplateImage>{image});
  const auto *visual = std::get_if<core::VisualProfile>(&built);
  if (!expect(visual != nullptr, "a template calibration builds one observation and trigger"))
    return;
  const auto asset = platform::profile_visual_asset_path(fixture.path, canonical.sha256);
  const auto generation = session.edit_generation();
  auto prepared = session.prepare_calibration("ability", *visual, std::span(&image, 1), {});
  auto *accepted = std::get_if<editor::AcceptedCalibration>(&prepared);
  expect(accepted != nullptr && accepted->assets.size() == 1 &&
             accepted->assets.front().asset_sha256 == canonical.sha256 &&
             session.owned_template_assets().empty() && session.edit_generation() == generation &&
             !std::filesystem::exists(asset),
         "preparation owns canonical bytes without publishing or mutating the document");
  auto missing = image;
  missing.asset_sha256 = std::string(64, 'f');
  const auto before_refusal_visual = session.document().visual();
  const auto refused_assets =
      session.prepare_calibration("ability", *visual, std::span(&missing, 1), {});
  expect(std::get_if<std::string>(&refused_assets) != nullptr &&
             session.owned_template_assets().empty() && session.edit_generation() == generation &&
             session.document().visual() == before_refusal_visual,
         "an unavailable template asset refuses preparation without ownership");
  auto stale = session.prepare_calibration("ability", *visual, std::span(&image, 1), {});
  auto *stale_accepted = std::get_if<editor::AcceptedCalibration>(&stale);
  expect(stale_accepted != nullptr, "prepare a value that will become stale");
  expect(!session.edit([](auto &profile) { profile.name = "Edited after calibration"; }),
         "edit the document after preparing");
  const auto edited_generation = session.edit_generation();
  const auto edited_visual = session.document().visual();
  expect(stale_accepted &&
             session.apply_calibration(std::move(*stale_accepted)) ==
                 std::optional<std::string>("The active document changed during calibration.") &&
             session.edit_generation() == edited_generation &&
             session.document().visual() == edited_visual &&
             session.owned_template_assets().empty(),
         "a stale generation token is refused before any ownership or edit");
  auto closed = session.prepare_calibration("ability", *visual, std::span(&image, 1), {});
  auto *closed_accepted = std::get_if<editor::AcceptedCalibration>(&closed);
  session.close_document();
  expect(!session.open_path(fixture.path), "reopen the calibration document");
  expect(closed_accepted &&
             session.apply_calibration(std::move(*closed_accepted)) ==
                 std::optional<std::string>("The active document changed during calibration.") &&
             session.owned_template_assets().empty(),
         "a reopened document rejects the old generation token");
  auto drafted = session.prepare_calibration("ability", *visual, std::span(&image, 1), {});
  auto *drafted_accepted = std::get_if<editor::AcceptedCalibration>(&drafted);
  session.new_profile();
  expect(drafted_accepted &&
             session.apply_calibration(std::move(*drafted_accepted)) ==
                 std::optional<std::string>("The active document changed during calibration.") &&
             session.owned_template_assets().empty(),
         "a new draft rejects a token prepared for the saved path");
  expect(!session.open_path(fixture.path), "reopen the saved profile for the invalid result");
  auto corrupted = session.prepare_calibration("ability", *visual, std::span(&image, 1), {});
  auto *corrupted_accepted = std::get_if<editor::AcceptedCalibration>(&corrupted);
  if (!expect(corrupted_accepted != nullptr, "prepare a value to corrupt")) return;
  corrupted_accepted->visual.triggers.front().cooldown_id = "missing";
  const auto before_corrupt_generation = session.edit_generation();
  const auto before_corrupt_visual = session.document().visual();
  const auto error = session.apply_calibration(std::move(*corrupted_accepted));
  expect(error && !error->empty() && session.edit_generation() == before_corrupt_generation &&
             session.document().visual() == before_corrupt_visual &&
             session.owned_template_assets().empty() && !std::filesystem::exists(asset),
         "final validation refuses a corrupted accepted value before asset append");
  // An identical recalibration is a success, not an error: nothing changes and
  // no new step or bytes are adopted.
  auto applied_once = session.prepare_calibration("ability", *visual, std::span(&image, 1), {});
  auto *applied_once_accepted = std::get_if<editor::AcceptedCalibration>(&applied_once);
  if (!expect(applied_once_accepted != nullptr, "prepare the baseline recalibration")) return;
  expect(!session.apply_calibration(std::move(*applied_once_accepted)),
         "the baseline recalibration applies");
  auto again_prepared = session.prepare_calibration("ability", *visual, std::span(&image, 1), {});
  auto *again_accepted = std::get_if<editor::AcceptedCalibration>(&again_prepared);
  if (!expect(again_accepted != nullptr, "prepare the identical recalibration")) return;
  const auto before_identical_generation = session.edit_generation();
  const auto before_identical_visual = session.document().visual();
  const auto before_identical_assets = session.owned_template_assets().size();
  expect(!session.apply_calibration(std::move(*again_accepted)) &&
             session.edit_generation() == before_identical_generation &&
             session.document().visual() == before_identical_visual &&
             session.owned_template_assets().size() == before_identical_assets,
         "an identical recalibration succeeds without a step or new bytes");
}
