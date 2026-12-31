#include "linux_editor_session_fixture.hpp"
#include "platform/services.hpp"
#include "layerc/platform/profile_transaction.hpp"

#include <algorithm>
#include <map>
#include <vector>

namespace {
void drafts_and_history() {
  Fixture fixture;
  editor::EditorSession session(fixture.directory);
  expect(!session.has_document() && session.profiles().profiles.empty(),
         "an empty store has no accidental selection");
  session.new_profile();
  expect(session.is_draft() && !session.has_unsaved_changes(),
         "an untouched new draft has nothing to save");
  expect(!session.edit([](auto &profile) { profile.game.executable_name = "draft.exe"; }),
         "give the draft a valid matching executable");
  expect(session.is_draft() && session.has_unsaved_changes(),
         "the first edit makes the draft unsaved");
  expect(!session.edit([](auto &profile) { profile.name = "Draft"; }, true) &&
             !session.edit([](auto &profile) { profile.name = "Draft typed"; }, true),
         "successive text edits coalesce");
  expect(session.undo() && session.document().profile().name == "New Profile" && session.redo() &&
             session.document().profile().name == "Draft typed",
         "one undo and redo restore a coalesced text edit");
  session.end_text_edit();
  expect(!session.edit([](auto &profile) { profile.name = "Saved name"; }, true),
         "a new text field edit gets a new history entry");
  const auto saved = session.save([] { return true; });
  expect(saved.saved() && saved.reload &&
             saved.reload->state == editor::ReloadState::daemon_unavailable &&
             !session.has_unsaved_changes() && !session.is_draft(),
         "a durable save is clean and reports the private daemon absent");
  expect(session.undo() && session.has_unsaved_changes() && session.redo() &&
             !session.has_unsaved_changes(),
         "history crosses the saved baseline without losing cleanliness");
  const auto first_id = session.document().profile().id;
  session.new_profile();
  expect(session.document().profile().id != first_id && session.is_draft(),
         "a second New gets an unused profile identity");
  expect(!session.edit([](auto &profile) { profile.game.executable_name = "next.exe"; }),
         "the next draft is valid");
  expect(session.save([] { return true; }).saved() && session.profiles().profiles.size() == 2,
         "saving a new draft never replaces the previous New profile");
}

void profile_rows_survive_rescan() {
  Fixture fixture;
  fixture.store();
  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open_path(fixture.path), "open the original profile")) return;
  const auto add = [&](const char *id) {
    auto profile = fixture.profile;
    profile.id = id;
    const auto path = fixture.directory / (profile.id + ".json");
    expect(platform::write_profile_file(path, core::serialize_profile_json(profile)).ok(),
           "store another profile with the same display name");
    session.rescan(editor::RowOrder::kept);
  };
  add("z-last");
  add("a-first");
  const auto &rows = session.profiles().profiles;
  if (!expect(rows.size() == 3, "all three profiles are listed")) return;
  expect(session.current_row() == 0 && rows[1].profile.id == "z-last" &&
             rows[2].profile.id == "a-first",
         "new files append without displacing existing profile rows");
  expect(!session.edit([](auto &profile) { profile.name = "Renamed"; }, true) &&
             session.save({}, editor::SaveMode::autosave).saved(),
         "autosave atomically replaces the selected file");
  expect(rows.size() == 3 && session.current_row() == 0 && rows[0].profile.name == "Renamed" &&
             rows[1].profile.id == "z-last" && rows[2].profile.id == "a-first",
         "refresh updates the saved name without reordering the profile list");
  std::filesystem::remove(fixture.directory / "z-last.json");
  session.rescan(editor::RowOrder::kept);
  expect(rows.size() == 2 && session.current_row() == 0 && rows[1].profile.id == "a-first",
         "deleted files leave the list without changing survivor order");
}

void mutation_candidates_and_preservation() {
  Fixture fixture;
  fixture.profile.bindings.push_back(
      {"ability", core::InputChord{{{core::InputDevice::controller, 1, 0}}}});
  fixture.store(true);
  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open(0), "open the complete private bundle")) return;
  const auto before = session.document().profile();
  expect(session.edit([](auto &profile) { profile.panels.clear(); }).has_value() &&
             session.document().profile() == before,
         "a candidate cannot invalidate a preserved automation or companion reference");
  expect(session.edit([](auto &profile) { profile.name.clear(); }).has_value() &&
             session.document().profile() == before && !session.can_undo(),
         "an invalid edit is atomic and adds no history entry");
  std::string added;
  expect(!session.edit([&](auto &profile) { added = editor::add_cooldown(profile); }),
         "add a cooldown with a fresh id");
  std::string panel;
  expect(!session.edit([&](auto &profile) { panel = editor::add_panel(profile); }),
         "add another panel");
  expect(!session.edit(
             [&](auto &profile) { (void)editor::set_panel_member(profile, panel, added, false); }),
         "panel membership is editable");
  expect(session.remove_cooldown("ability").has_value() &&
             session.document().profile().cooldowns.front().id == "ability",
         "an automation dependency refuses a destructive cooldown edit");
  expect(!session.remove_cooldown(added), "an unreferenced cooldown can be removed");
  expect(session.save([] { return true; }).saved(), "save accepted mutations");
  const auto reopened = load(fixture.path);
  expect(reopened && reopened->profile.bindings == before.bindings &&
             reopened->modules.get<core::VisualModule>().usable() &&
             reopened->modules.get<core::AutomationModule>().usable() &&
             reopened->modules.get<core::CompanionModule>().usable(),
         "unedited controller bindings and all read-only modules survive Save");
  const auto original_id = session.document().profile().id;
  if (!expect(!session.duplicate_current() && session.is_draft(),
              "a complete profile can be duplicated"))
    return;
  const auto copy_id = session.document().profile().id;
  expect(!session.edit([](auto &profile) { profile.name = "Edited copy"; }),
         "a duplicate with preserved modules remains editable before its first Save");
  expect(copy_id != original_id && session.save([] { return true; }).saved(),
         "the duplicate has a fresh identity and saves independently");
  const auto copied = load(session.document().path());
  expect(copied && copied->profile.bindings == before.bindings &&
             copied->modules.get<core::VisualModule>().usable() &&
             copied->modules.get<core::AutomationModule>().usable() &&
             copied->modules.get<core::CompanionModule>().usable() &&
             copied->modules.get<core::VisualModule>().profile()->profile_id == copy_id &&
             copied->modules.get<core::AutomationModule>().profile()->profile_id == copy_id &&
             copied->modules.get<core::CompanionModule>().profile()->profile_id == copy_id,
         "a duplicate keeps visual, automation and companion data aligned");
  expect(platform::read_profile_file(fixture.path).has_value(),
         "duplication never modifies or deletes the source");
}

void concurrent_profile_edits() {
  Fixture fixture;
  fixture.store(true);
  editor::EditorSession first(fixture.directory), second(fixture.directory);
  if (!expect(!first.open(0) && !second.open(0), "open one bundle in two editors")) return;
  const auto confirm = [] { return true; };
  expect(!first.edit([](auto &profile) { profile.name = "First"; }) &&
             first.save(confirm).saved() && first.undo() && first.save(confirm).saved() &&
             first.redo() && first.save(confirm).saved(),
         "a writer keeps its latest disk revision across undo and redo");
  const auto saved = layerc::test::read_file(fixture.path);
  expect(second.save(confirm).commit.write_error == platform::ProfileWriteError::source_changed,
         "even a clean stale save cannot replace the first editor's changes");
  expect(!second.edit([](auto &profile) { profile.name = "Second"; }) &&
             second.save(confirm, editor::SaveMode::autosave).commit.write_error ==
                 platform::ProfileWriteError::source_changed &&
             !second.delete_current().ok && second.has_unsaved_changes() &&
             second.document().profile().name == "Second" &&
             layerc::test::read_file(fixture.path) == saved,
         "failed autosave and delete preserve both the draft and the newer file");
  expect(!second.open_path(fixture.path) && second.document().profile().name == "First",
         "reopening accepts the current revision");
  const auto sidecar = platform::automation_sidecar_path(fixture.path);
  const auto changed = layerc::test::read_file(sidecar).value_or("") + " ";
  expect(layerc::test::write_file(sidecar, changed) &&
             second.save(confirm).commit.write_error ==
                 platform::ProfileWriteError::source_changed &&
             layerc::test::read_file(sidecar) == changed,
         "a change to a module alone invalidates the snapshot");
  expect(!second.open_path(fixture.path) && second.save(confirm).saved() &&
             std::filesystem::remove(fixture.path) &&
             second.save(confirm).commit.write_error ==
                 platform::ProfileWriteError::source_changed &&
             !std::filesystem::exists(fixture.path),
         "saving an open file cannot resurrect a deleted profile");
}

void save_and_delete_failures() {
  Fixture fixture;
  fixture.store(true);
  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open(0), "open the profile to exercise failures")) return;
  const auto original = layerc::test::read_file(fixture.path);
  session.new_profile();
  expect(!session.edit([&](auto &profile) {
    profile = fixture.profile;
    profile.name = "Cannot overwrite";
  }),
         "prepare a draft with a colliding identity");
  const auto collision = session.save([] { return true; });
  expect(!collision.saved() &&
             collision.commit.write_error == platform::ProfileWriteError::target_exists &&
             !collision.reload && session.is_draft() && session.has_unsaved_changes() &&
             layerc::test::read_file(fixture.path) == original,
         "create-only is checked under transaction ownership and retains the draft");
  expect(!session.open_path(fixture.path), "reopen the saved source");
  const auto automation_path = platform::automation_sidecar_path(fixture.path);
  const auto bad_backup = platform::recovery_backup_path(automation_path);
  const auto backup = layerc::test::read_file(bad_backup);
  std::filesystem::remove(bad_backup);
  std::filesystem::create_directory(bad_backup);
  expect(!session.delete_current().ok && session.has_document() &&
             layerc::test::read_file(fixture.path) == original,
         "a deletion planning failure leaves the base and document intact");
  std::filesystem::remove(bad_backup);
  if (backup) expect(layerc::test::write_file(bad_backup, *backup), "restore the original backup");
  expect(session.delete_current().ok && !session.has_document() &&
             !std::filesystem::exists(fixture.path),
         "confirmed deletion removes the saved base");
  for (const auto &desc : core::ProfileModuleTable::descriptors) {
    const auto paths = platform::sidecar_paths(fixture.path, desc.kind);
    expect(!std::filesystem::exists(paths.primary) && !std::filesystem::exists(paths.backup) &&
               !std::filesystem::exists(paths.marker),
           "deletion removes every module file, backup and marker atomically");
  }
}

// The next test fixture installs the recording stand-in again. Until then the
// folder is only removed, so the real Recycle Bin stays out of reach.
class BinReplacement final {
public:
  explicit BinReplacement(editor::RecycleFiles recycle) {
    editor::set_recycle_files_for_testing(std::move(recycle));
  }
  ~BinReplacement() { editor::set_recycle_files_for_testing(remove_all); }
  BinReplacement(const BinReplacement &) = delete;
  BinReplacement &operator=(const BinReplacement &) = delete;

  static bool remove_all(const std::span<const std::filesystem::path> files) {
    return std::ranges::all_of(files, [](const auto &file) {
      std::error_code error;
      return std::filesystem::remove_all(file, error) != 0 && !error;
    });
  }
};

// The bytes of every file below `root`, by path relative to it.
std::map<std::filesystem::path, std::string> files_below(const std::filesystem::path &root) {
  std::map<std::filesystem::path, std::string> files;
  for (const auto &entry : std::filesystem::recursive_directory_iterator(root))
    if (entry.is_regular_file())
      files.emplace(entry.path().lexically_relative(root),
                    layerc::test::read_file(entry.path()).value_or("unreadable"));
  return files;
}

void delete_takes_every_profile_file() {
  Fixture fixture;
  fixture.store(true);
  fixture.store(true); // the second write leaves recovery copies
  const auto state = platform::automation_state_path(fixture.path);
  expect(layerc::test::write_file(state, "{}") &&
             layerc::test::write_file(platform::recovery_backup_path(state), "{}"),
         "store automation state and its recovery copy");
  std::vector<std::filesystem::path> candidates{fixture.path,
                                                platform::recovery_backup_path(fixture.path), state,
                                                platform::recovery_backup_path(state)};
  for (const auto &module : core::ProfileModuleTable::descriptors) {
    const auto paths = platform::sidecar_paths(fixture.path, module.kind);
    candidates.insert(candidates.end(), {paths.primary, paths.backup, paths.marker});
  }
  std::map<std::filesystem::path, std::string> expected, recycled;
  for (const auto &file : candidates)
    if (std::filesystem::exists(file))
      expected.emplace(file.lexically_relative(fixture.directory),
                       layerc::test::read_file(file).value_or("missing"));
  expect(expected.size() >= 8, "the profile has a base, three modules and recovery copies");
  std::vector<std::filesystem::path> handed_over;
  bool gone_before_the_shell{};

  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open(0), "open the profile to delete")) return;
  const BinReplacement bin([&](const std::span<const std::filesystem::path> files) {
    handed_over.assign(files.begin(), files.end());
    if (files.size() == 1) recycled = files_below(files.front());
    // The shell may take its time: the store must be free and settled by now.
    gone_before_the_shell = !std::filesystem::exists(fixture.path) &&
                            platform::recover_profile_transactions(fixture.directory).ok();
    return BinReplacement::remove_all(files);
  });
  const auto outcome = session.delete_current();
  expect(outcome.ok && !session.has_document() && session.profiles().profiles.empty() &&
             std::ranges::none_of(candidates,
                                  [](const auto &file) { return std::filesystem::exists(file); }),
         "a delete leaves no file of the profile behind");
  if (editor::recycle_bin_supported()) {
    expect(handed_over.size() == 1 && recycled == expected &&
               outcome.text.starts_with("Profile moved to the Recycle Bin."),
           "one folder with a byte-identical copy of the profile goes to the Recycle Bin");
    expect(gone_before_the_shell, "the shell is asked only after the deletion is complete");
    expect(!std::filesystem::exists(fixture.directory / "_deleted"),
           "no empty folder of deleted profiles stays in the store");
  } else {
    expect(handed_over.empty() && outcome.text.starts_with("Profile deleted."),
           "without a Recycle Bin the store removes the files");
  }
}

// The deletion is complete before the shell sees the copy, so whatever the
// shell does with that copy cannot split the stored profile.
void failed_recycle_keeps_a_complete_copy() {
  if (!editor::recycle_bin_supported()) return;
  Fixture fixture;
  fixture.profile.name = "Copy: kept";
  editor::EditorSession session(fixture.directory);
  const auto store_and_delete = [&](const editor::RecycleFiles &recycle) {
    fixture.store(true);
    session.rescan();
    if (!expect(!session.open(0), "open the profile to delete")) return editor::OperationOutcome{};
    const BinReplacement bin(recycle);
    return session.delete_current();
  };
  const auto deleted = fixture.directory / "_deleted";
  const auto first = deleted / "Copy_ kept-1";

  const auto refused =
      store_and_delete([](std::span<const std::filesystem::path>) { return false; });
  const auto shown = platform::path_to_utf8(first).value_or("");
  expect(refused.ok && !shown.empty() &&
             refused.text.find("The copy is kept in " + shown + ".") != std::string::npos &&
             refused.kind != editor::StatusKind::success &&
             refused.kind != editor::StatusKind::information,
         "a refused move warns and says where the copy is");
  const auto copy = load(first / fixture.path.filename());
  expect(!session.has_document() && !std::filesystem::exists(fixture.path) &&
             session.profiles().profiles.empty() && copy && copy->profile.name == "Copy: kept" &&
             copy->modules.get<core::VisualModule>().usable() &&
             copy->modules.get<core::AutomationModule>().usable() &&
             copy->modules.get<core::CompanionModule>().usable(),
         "the profile is deleted, its copy is complete and is not listed as a profile");

  // One file taken, then the shell gives up.
  std::size_t left{};
  const auto partial = store_and_delete([&](const std::span<const std::filesystem::path> files) {
    std::error_code error;
    std::filesystem::remove(files.front() / fixture.path.filename(), error);
    left = files_below(files.front()).size();
    return false;
  });
  expect(partial.ok && left != 0 && !std::filesystem::exists(fixture.path) &&
             std::filesystem::exists(deleted / "Copy_ kept-2") &&
             load(first / fixture.path.filename()),
         "a move that stopped after one file affects only its own copy");

  // The shell took everything but reported a failure: nothing is kept.
  const auto emptied = store_and_delete([](const std::span<const std::filesystem::path> files) {
    (void)BinReplacement::remove_all(files);
    return false;
  });
  expect(emptied.ok && emptied.text.starts_with("Profile deleted."),
         "no copy is promised where none is left");
}

void new_cooldown_defaults_and_keys() {
  using core::InputDevice;
  auto profile = editor::make_new_profile();
  const auto key_uses = [&](const core::InputToken &wanted) {
    std::ptrdiff_t uses{};
    for (const auto &binding : profile.bindings)
      uses += std::ranges::count(binding.chord.tokens, wanted);
    return uses;
  };
  // The binding an add or a copy appended: one keyboard key of its own.
  const auto own_key = [&](const std::string &id) -> std::optional<std::uint16_t> {
    const auto &binding = profile.bindings.back();
    if (binding.cooldown_id != id || binding.chord.tokens.size() != 1) return std::nullopt;
    const auto &token = binding.chord.tokens.front();
    if (token.device != InputDevice::keyboard || token.code == 0 || key_uses(token) != 1)
      return std::nullopt;
    return token.code;
  };
  // The starting profile uses 0x12. These take 0x13 inside a chord; the mouse
  // binding shares the number 0x14 but not the key.
  profile.bindings.push_back(
      {"ability", {{{InputDevice::keyboard, 0x1D, 0}, {InputDevice::keyboard, 0x13, 0}}}});
  profile.bindings.push_back({"ability", {{{InputDevice::mouse, 0x14, 0}}}});
  const auto first = editor::add_cooldown(profile);
  const auto added = profile.cooldowns.back();
  expect(first == "ability-1" && added.id == first && added.name == "Ability 1" &&
             added.duration == core::Milliseconds(5000) && added.max_charges == 1 &&
             added.retrigger == core::RetriggerPolicy::ignore,
         "a new cooldown is Ability 1 with 5 seconds and one charge");
  expect(own_key(first) == std::uint16_t{0x14},
         "its key skips keys used in chords and ignores mouse numbers");
  expect(editor::add_cooldown(profile) == "ability-2" &&
             profile.cooldowns.back().name == "Ability 2" && own_key("ability-2").has_value(),
         "the next cooldown takes the next number and another key");
  std::erase_if(profile.cooldowns, [&](const auto &item) { return item.id == first; });
  std::erase_if(profile.bindings, [&](const auto &item) { return item.cooldown_id == first; });
  expect(editor::add_cooldown(profile) == first && profile.cooldowns.back().name == "Ability 1",
         "a freed number is used again for the id and the name");

  auto &source = profile.cooldowns.front();
  source.duration = core::Milliseconds(7250);
  source.max_charges = 3;
  source.recovery = core::RecoveryMode::sequential;
  source.retrigger = core::RetriggerPolicy::restart;
  auto wanted = source;
  const auto copy = editor::duplicate_cooldown(profile, wanted.id);
  wanted.id = copy;
  wanted.name += " copy";
  expect(!copy.empty() && copy != "ability" && profile.cooldowns.back() == wanted &&
             own_key(copy).has_value(),
         "a duplicate copies the timing and gets a key of its own");
  const auto before = profile;
  expect(editor::duplicate_cooldown(profile, "missing").empty() && profile == before,
         "duplicating a missing cooldown changes nothing");

  // Letters, digits, F1 and F2: every key the editor prefers.
  for (std::uint16_t code = 0x02; code <= 0x3C; ++code)
    profile.bindings.push_back({"ability", {{{InputDevice::keyboard, code, 0}}}});
  const auto crowded = editor::add_cooldown(profile);
  expect(own_key(crowded).has_value(), "with every usual key taken it finds another free one");
}

void enablement_follows_the_file() {
  Fixture fixture;
  fixture.store();
  editor::EditorSession session(fixture.directory);
  session.rescan();
  if (!expect(session.profiles().profiles.size() == 1, "list the closed profile")) return;
  const auto listed_on = [&] { return session.profiles().profiles.front().profile.enabled; };
  fixture.profile.enabled = false;
  fixture.store();
  expect(listed_on() && session.set_enabled(0, false, [] { return true; }).ok && !listed_on(),
         "a profile turned off outside the editor is listed as off after a click");
  expect(session.set_enabled(0, true, [] { return true; }).ok && listed_on() &&
             load(fixture.path)->profile.enabled,
         "the next click turns it on again");

  if (!expect(!session.open(0), "open the profile")) return;
  fixture.profile.enabled = false;
  fixture.store();
  const auto opened_on = [&] { return session.document().profile().enabled; };
  expect(opened_on() && session.set_enabled(0, false, [] { return true; }).ok && !opened_on() &&
             !listed_on() && !session.has_unsaved_changes(),
         "the open profile follows a file turned off outside the editor");
  expect(session.set_enabled(0, true, [] { return true; }).ok && opened_on() && listed_on() &&
             load(fixture.path)->profile.enabled,
         "the open profile can be turned on again");
  session.close_document();

  const auto tree = core::json::parse(layerc::test::read_file(fixture.path).value_or(""));
  const auto *root = std::get_if<core::json::Value>(&tree);
  if (!expect(root && root->is_object(), "read the stored profile")) return;
  auto object = root->as_object();
  object["schemaVersion"] = core::json::Value(std::int64_t{3});
  object.erase("cooldownGroups"); // this field is legal only from schema 4
  std::string older;
  core::json::append_value(older, core::json::Value(std::move(object)), 2);
  expect(layerc::test::write_file(fixture.path, older) && load(fixture.path).has_value(),
         "store the profile in an older, still valid format");
  const auto declined = session.set_enabled(0, false, [] { return false; });
  expect(!declined.ok && declined.kind == editor::StatusKind::information &&
             declined.text == "Not changed: the profile format upgrade was declined." &&
             layerc::test::read_file(fixture.path) == older,
         "declining the upgrade is not reported as damage");
}

void enablement_and_invalid_modules() {
  Fixture fixture;
  fixture.store(true);
  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open(0), "open for enablement")) return;
  expect(session.set_enabled(0, false, [] { return true; }).ok &&
             !session.document().profile().enabled && !session.has_unsaved_changes(),
         "disablement publishes only the saved profile and refreshes cleanliness");
  expect(!session.edit([](auto &profile) { profile.name = "Pending"; }), "prepare pending edits");
  expect(!session.set_enabled(0, true, [] { return true; }).ok &&
             !load(fixture.path)->profile.enabled && session.document().dirty(),
         "enablement cannot silently publish or discard pending edits");
  expect(session.undo(), "undo back to the saved baseline");
  expect(session.set_enabled(0, true, [] { return true; }).ok,
         "enablement succeeds from the saved baseline");
  const auto bad = platform::visual_sidecar_path(fixture.path);
  std::filesystem::remove(platform::recovery_backup_path(bad));
  expect(layerc::test::write_file(bad, "{broken"),
         "inject invalid module evidence without a usable backup");
  expect(!session.open_path(fixture.path), "an invalid module does not hide the base");
  expect(session.duplicate_current().has_value() && !session.is_draft(),
         "duplication refuses to drop an unreadable module");
  const auto blocked = session.save([] { return true; });
  expect(!blocked.saved() && blocked.commit.result == editor::CommitResult::blocked_by_sidecar &&
             layerc::test::read_file(bad) == std::optional<std::string>("{broken"),
         "saving never repairs invalid module evidence by discarding it");
}

void reviewed_import_export() {
  Fixture fixture;
  fixture.store(true);
  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open(0), "select a profile for export")) return;
  const std::string utf8 = "\xE6\x97\xA5\xE6\x9C\xAC-\xC3\xA9";
  const auto directory = platform::path_from_utf8(utf8);
  const auto pack_name = platform::path_from_utf8(utf8 + ".layercprofile");
  const auto trace_name = platform::path_from_utf8(utf8 + ".layerctrace");
  if (!expect(directory && pack_name && trace_name, "decode the UTF-8 fixture paths")) return;
  const auto external = fixture.external / *directory;
  std::filesystem::create_directories(external);
  const auto pack = external / *pack_name;
  const auto json = external / "fixture.json";
  const auto packed = session.export_pack(pack, {0});
  const auto exported = session.export_json(json, 0);
  expect(packed.ok && packed.text.find(utf8 + ".layercprofile") != std::string::npos &&
             exported.ok && exported.text.find("fixture.json") != std::string::npos,
         "pack and JSON export through a UTF-8 directory and report the filenames");
  const auto trace = external / *trace_name;
  expect(editor::write_trace_file(trace, editor::trace_from_events({})) &&
             std::holds_alternative<editor::LoadedTrace>(editor::read_trace_file(trace)),
         "automation trace save and load use the converted path");
  const auto original = layerc::test::read_file(fixture.path);
  expect(!session.export_pack(fixture.path, {0}).ok && !session.export_json(fixture.path, 0).ok &&
             layerc::test::read_file(fixture.path) == original,
         "export cannot bypass the store transaction by overwriting a live profile");
  auto result = session.plan_import(pack);
  auto *plan = std::get_if<editor::ImportPlan>(&result);
  if (!expect(plan && plan->rows.size() == 1 && plan->rows.front().collides,
              "a pack preview shows the colliding profile"))
    return;
  plan->rows.front().action = bundle::ImportAction::skip;
  expect(!session.import_pack(*plan).ok,
         "changing an import action requires a new complete preview");
  if (!expect(!session.review_import(*plan) && session.import_pack(*plan).ok &&
                  session.profiles().profiles.size() == 1 &&
                  layerc::test::read_file(fixture.path) == original,
              "a reviewed skip publishes nothing"))
    return;
  result = session.plan_import(pack);
  plan = std::get_if<editor::ImportPlan>(&result);
  if (!expect(plan && session.import_pack(*plan).ok && session.profiles().profiles.size() == 2,
              "a reviewed copy keeps the existing profile"))
    return;
  result = session.plan_import(json);
  plan = std::get_if<editor::ImportPlan>(&result);
  if (!expect(plan != nullptr, "plain validated JSON uses the same reviewed importer")) return;
  plan->rows.front().action = bundle::ImportAction::replace;
  if (!expect(!session.review_import(*plan), "review a JSON replacement of the original")) return;
  expect(!session.import_pack(*plan, true).ok && layerc::test::read_file(fixture.path) == original,
         "replacement preserves an unapplied editor field buffer and the saved profile");
  expect(!session.edit([](auto &profile) { profile.name = "Pending"; }),
         "prepare an edit before import");
  expect(!session.import_pack(*plan).ok && session.document().dirty(),
         "import cannot overwrite the open document's unsaved edits");
  expect(session.undo() && session.import_pack(*plan).ok,
         "a reviewed replacement succeeds after the edit is undone");
  const auto replaced = load(fixture.path);
  expect(replaced && replaced->modules.get<core::VisualModule>().usable() &&
             replaced->modules.get<core::AutomationModule>().usable() &&
             replaced->modules.get<core::CompanionModule>().usable() &&
             !session.has_unsaved_changes(),
         "base JSON replacement keeps all module data and refreshes the open document");
}

void import_destination_race_and_invalid_json() {
  Fixture fixture;
  fixture.store();
  editor::EditorSession session(fixture.directory);
  const auto json = fixture.external / "fixture.json";
  expect(session.export_json(json, 0).ok, "export the input JSON");
  auto result = session.plan_import(json);
  auto *plan = std::get_if<editor::ImportPlan>(&result);
  if (!expect(plan != nullptr, "preview a copy")) return;
  auto raced = fixture.profile;
  raced.id = "another-writer";
  expect(platform::write_profile_file(*plan->reviewed.front().expected_target,
                                      core::serialize_profile_json(raced))
             .ok(),
         "another writer occupies the reviewed destination");
  expect(!session.import_pack(*plan).ok,
         "a moved copy destination is rejected, never silently rebound at commit");
  session.rescan();
  expect(session.profiles().profiles.size() == 2, "the failed import publishes no partial copy");
  const auto broken = fixture.external / "broken.json";
  expect(layerc::test::write_file(broken, "{broken"), "write an invalid import");
  expect(std::holds_alternative<std::string>(session.plan_import(broken)) &&
             session.profiles().profiles.size() == 2,
         "invalid JSON import is rejected without changing the store");
}

void automation_candidates_history_and_recovery() {
  Fixture fixture;
  fixture.store(true);
  editor::EditorSession session(fixture.directory);
  expect(!session.open(0), "open a complete bundle for automation edits");
  const auto base = session.document().profile();
  const auto initial = session.document().automation();
  const auto disk = layerc::test::read_file(platform::automation_sidecar_path(fixture.path));
  expect(!session.edit_automation([](auto &graph) -> std::optional<std::string> {
    graph->automations.front().name = "Edited automation";
    return std::nullopt;
  }) && session.has_unsaved_changes() &&
             session.can_undo(),
         "accepted automation edits enter shared document history");
  const auto edited = session.document().automation();
  expect(layerc::test::read_file(platform::automation_sidecar_path(fixture.path)) == disk,
         "automation editing never publishes before explicit Save");
  expect(session.edit_automation([](auto &graph) -> std::optional<std::string> {
                  graph->profile_id = "wrong";
                  return std::nullopt;
                })
                 .has_value() &&
             session.document().automation() == edited,
         "validate the complete module identity before accepting a candidate");
  expect(session.edit_automation([](auto &graph) -> std::optional<std::string> {
                  graph.reset();
                  return "refused";
                })
                 .has_value() &&
             session.document().automation() == edited,
         "a callback refusal cannot partially remove the module");
  expect(
      !session.edit_automation([](auto &) -> std::optional<std::string> { return std::nullopt; }),
      "a no-op module edit is accepted without new history");
  expect(session.undo() && session.document().automation() == initial &&
             !session.has_unsaved_changes() && session.redo() &&
             session.document().automation() == edited,
         "module undo and redo cross the saved baseline correctly");
  expect(session.document().profile() == base && session.save([] { return true; }).saved(),
         "editing automation does not alter the base and saves durably");
  const auto reopened = load(fixture.path);
  expect(reopened && reopened->modules.get<core::AutomationModule>().usable() &&
             *reopened->modules.get<core::AutomationModule>().profile() == *edited &&
             reopened->modules.get<core::VisualModule>().usable() &&
             reopened->modules.get<core::CompanionModule>().usable(),
         "automation round-trip keeps unrelated modules intact");
  expect(!session.edit_automation([](auto &graph) -> std::optional<std::string> {
    graph.reset();
    return std::nullopt;
  }) && session.document().automation_state() == platform::ModuleSidecarState::absent,
         "an explicit removal updates the sidecar intent");
  expect(session.undo() &&
             session.document().automation_state() == platform::ModuleSidecarState::valid &&
             session.redo() &&
             session.document().automation_state() == platform::ModuleSidecarState::absent,
         "history restores the module state as well as its value");
  expect(session.save([] { return true; }).saved(), "save the removal intent");
  const auto removed = load(fixture.path);
  expect(removed && removed->modules.get<core::AutomationModule>().state() ==
                        platform::ModuleSidecarState::absent,
         "the durable tombstone deactivates automation while retaining recovery bytes");
  fixture.store(true);
  const auto bad = platform::automation_sidecar_path(fixture.path);
  std::filesystem::remove(platform::recovery_backup_path(bad));
  expect(layerc::test::write_file(bad, "{broken") && !session.open_path(fixture.path),
         "load unreadable automation with no recovery copy");
  bool called{};
  expect(session.edit_automation([&](auto &graph) -> std::optional<std::string> {
                  called = true;
                  graph.reset();
                  return std::nullopt;
                })
                 .has_value() &&
             !called && session.document().has_unreadable_module(),
         "an unreadable module cannot become an implicit deletion intent");
  const auto blocked = session.save([] { return true; });
  expect(!blocked.saved() && !blocked.reload &&
             layerc::test::read_file(bad) == std::optional<std::string>("{broken"),
         "failed module edits and saves preserve the original recovery evidence");
}

void field_parser_contracts() {
  expect(editor::parse_anchor("0.25") == 0.25 && !editor::parse_anchor("nan") &&
             !editor::parse_anchor("1.01") && !editor::parse_anchor("0.2junk"),
         "anchor parsing requires a complete finite normalized value");
  expect(editor::parse_rgb("#aB12ef") == 0xAB12EFU && !editor::parse_rgb("#fff") &&
             !editor::parse_rgb("#zzzzzz"),
         "RGB values are exact six-digit hexadecimal colors");
  expect(editor::parse_count("8", 1, 8) == 8U && !editor::parse_count("9", 1, 8) &&
             !editor::parse_count("1x", 1, 8),
         "integer fields honor the parser-derived limits");
  for (const auto *text : {"", "+5", "-1", "-5", " 5", "5 "})
    expect(!editor::parse_count(text, 0, 255),
           "integer fields refuse signed, padded or empty text: '" + std::string(text) + "'");
  expect(editor::parse_count("0", 0, 255) == 0U && editor::parse_count("255", 0, 255) == 255U &&
             !editor::parse_count("256", 0, 255) && !editor::parse_count("4294967296", 0, 255),
         "integer fields refuse out-of-range input instead of wrapping it");
  expect(editor::parse_rgb("FFFFFF") == 0xFFFFFFU && editor::parse_rgb("#FFFFFF") == 0xFFFFFFU,
         "RGB values reach their maximum with or without the leading #");
  for (const auto *text : {"", "#", "-FFFFF", "+FFFFF", " FFFFF", "FFFFF ", "#-FFFFF", "#+FFFFF",
                           "# FFFFF", "#FFFFF "})
    expect(!editor::parse_rgb(text),
           "RGB fields refuse signed, padded or empty text: '" + std::string(text) + "'");
  const auto profile = editor::make_new_profile();
  expect(editor::chord_label(profile.bindings.front().chord, profile) == "E" &&
             editor::format_seconds(core::Milliseconds(1234)) == "1.234" &&
             editor::format_rgb(0xAB12EFU) == "#AB12EF",
         "display formatting round-trips values and names the physical binding");
}

// R5: removing the only cooldown of a companion-mapped panel must be
// refused before history, generation or durable bytes change. Nothing
// else blocks the removal (no automation references either cooldown),
// and an independent second bar stays removable.
void companion_cooldown_removal_refused() {
  Fixture fixture;
  auto &profile = fixture.profile;
  core::CooldownDefinition second;
  second.id = "second";
  second.name = "Second";
  second.duration = core::Milliseconds(3000);
  profile.cooldowns.push_back(second);
  // Removing either cooldown must leave a valid binding for the other.
  profile.bindings.push_back({.cooldown_id = second.id,
                              .chord = core::InputChord{{{core::InputDevice::keyboard, 0x13, 0}}}});
  core::Panel second_panel;
  second_panel.id = "second-panel";
  second_panel.name = "Second panel";
  second_panel.style = core::PanelStyle::bar;
  second_panel.bar = editor::new_bar_appearance();
  second_panel.anchor_x = 0.5;
  second_panel.anchor_y = 0.75;
  second_panel.cooldown_ids = {second.id};
  profile.panels.push_back(second_panel);
  core::CompanionProfile companion;
  companion.profile_id = profile.id;
  core::CompanionSlotMapping slot;
  slot.slot_index = 0;
  slot.panel_id = "main";
  companion.slots.push_back(slot);
  core::VisualProfile visual;
  visual.profile_id = profile.id;
  expect(platform::write_profile_bundle(
             fixture.path, profile,
             platform::ProfileModuleIntents{visual, platform::RemoveModule{}, companion})
             .ok(),
         "store a companion mapped to the one-cooldown first panel");
  editor::EditorSession session(fixture.directory);
  if (!expect(!session.open(0), "open the companion-mapped bundle")) return;
  const auto before = session.document().profile();
  const auto generation = session.edit_generation();
  const auto can_undo = session.can_undo();
  const auto companion_path = platform::companion_sidecar_path(fixture.path);
  const auto base_bytes = layerc::test::read_file(fixture.path);
  const auto companion_bytes = layerc::test::read_file(companion_path);
  if (!expect(base_bytes && companion_bytes, "capture durable bytes before the removal")) return;
  const auto refused = session.remove_cooldown("ability");
  expect(refused && refused->find("companion") != std::string::npos &&
             session.document().profile() == before && session.can_undo() == can_undo &&
             session.edit_generation() == generation &&
             layerc::test::read_file(fixture.path) == base_bytes &&
             layerc::test::read_file(companion_path) == companion_bytes,
         "R5: removing the companion-mapped cooldown is refused, "
         "mentioning the companion, before profile, history, generation "
         "or bytes change: " +
             refused.value_or("-"));
  expect(!session.remove_cooldown(second.id),
         "R5: the unmapped independent cooldown can be removed");
  expect(session.document().profile().panels.size() == 1 &&
             session.document().profile().panels.front().id == "main" &&
             session.document().profile().cooldowns.size() == 1 &&
             session.document().profile().cooldowns.front().id == "ability",
         "only the second bar and its cooldown are gone");
  expect(session.save([] { return true; }).saved(), "save the accepted removal");
  const auto reopened = load(fixture.path);
  expect(reopened && reopened->modules.get<core::CompanionModule>().usable() &&
             *reopened->modules.get<core::CompanionModule>().profile() == companion &&
             reopened->profile.panels.size() == 1 && reopened->profile.cooldowns.size() == 1,
         "R5: save/reopen retains the companion mapping");
  editor::EditorSession reopened_session(fixture.directory);
  expect(!reopened_session.open_path(fixture.path) &&
             reopened_session.document().profile() == session.document().profile(),
         "a fresh session reopens the retained companion bundle");
}
// Calibration is prepared once into a typed value: preparation is inert and
// the accepted value applies without asking the shared-choice dialog again.
} // namespace

// Every accepted transition notifies the listener exactly once, at the final
// state, with the generation already advanced; refusals never notify.
void change_listener_contracts() {
  Fixture fixture;
  fixture.store();
  editor::EditorSession session(fixture.directory);
  int notifications{};
  std::uint64_t observed_generation{};
  const auto listen = [&] {
    notifications = 0;
    observed_generation = 0;
    session.set_change_listener([&] {
      ++notifications;
      observed_generation = session.edit_generation();
    });
  };
  const auto advance = [&] { return session.edit_generation(); };
  listen();
  expect(!session.open(0), "open the stored fixture");
  expect(notifications == 1 && observed_generation == advance(),
         "open notifies once after the document is installed");
  const auto accept = [&](const std::function<void(core::GameProfile &)> &change) {
    notifications = 0;
    const auto outcome = session.edit(change);
    expect(!outcome && notifications == 1 && observed_generation == advance(),
           "an accepted base edit notifies once at the final state");
  };
  accept([](auto &profile) { profile.name = "Notified"; });
  const auto profile_id = session.document().profile().id;
  const auto visual_profile_id = profile_id;
  notifications = 0;
  expect(session.edit([](auto &profile) {
                  profile.cooldowns.front().duration = core::Milliseconds(0);
                })
                 .has_value() &&
             notifications == 0,
         "a refused edit notifies nobody");
  notifications = 0;
  expect(!session.edit_visual([visual_profile_id =
                                   profile_id](auto &visual) -> std::optional<std::string> {
                   if (!visual) {
                     core::PixelRule rule;
                     rule.id = "ready";
                     rule.name = "Ready";
                     visual = core::VisualProfile{};
                     visual->profile_id = visual_profile_id;
                     visual->observations.push_back(rule);
                   }
                   std::get<core::PixelRule>(visual->observations.front()).name = "Notified rule";
                   return std::nullopt;
                 })
                 .has_value() &&
             notifications == 1 && observed_generation == advance(),
         "an accepted visual edit notifies once");
  notifications = 0;
  expect(!session.edit_automation(
                     [profile_id = profile_id](auto &automation) -> std::optional<std::string> {
                       core::AutomationDefinition definition;
                       definition.id = "automation-1";
                       if (!automation) automation = core::AutomationProfile{};
                       automation->profile_id = profile_id;
                       automation->automations.push_back(definition);
                       return std::nullopt;
                     })
                 .has_value() &&
             notifications == 1 && observed_generation == advance(),
         "an accepted automation edit notifies once");
  notifications = 0;
  expect(!session.edit([](auto &profile) { profile.name = profile.name; }).has_value() &&
             notifications == 0,
         "an unchanged edit notifies nobody");
  notifications = 0;
  expect(session.undo() && notifications == 1 && observed_generation == advance(),
         "undo notifies once");
  notifications = 0;
  expect(session.redo() && notifications == 1 && observed_generation == advance(),
         "redo notifies once");
  const auto blocked = platform::recovery_backup_path(session.document().path());
  std::filesystem::remove_all(blocked);
  std::filesystem::create_directory(blocked);
  notifications = 0;
  expect(!session.save([] { return true; }).saved() && notifications == 0,
         "a failed save notifies nobody");
  std::filesystem::remove_all(blocked);
  notifications = 0;
  expect(session.save([] { return true; }).saved() && notifications == 1 &&
             observed_generation == advance(),
         "a successful save notifies once after rescan");
  notifications = 0;
  session.close_document();
  expect(notifications == 1 && observed_generation == advance(), "close notifies once");
  notifications = 0;
  session.new_profile();
  expect(notifications == 1 && observed_generation == advance(), "new notifies once");
  expect(!session.edit([](auto &profile) { profile.game.executable_name = "fixture.exe"; }),
         "give the fresh draft a matching executable");
  notifications = 0;
  const auto duplicated = session.duplicate_current();
  expect(!duplicated.has_value() && notifications == 1 && observed_generation == advance(),
         "duplicate notifies once: notifications=" + std::to_string(notifications) +
             " error=" + duplicated.value_or("-"));
  session.set_change_listener({});
  notifications = 0;
  session.close_document();
  session.new_profile();
  expect(notifications == 0, "a cleared listener is never called");
}

LAYERC_TEST_MAIN(
    LAYERC_TEST_CASE(drafts_and_history), LAYERC_TEST_CASE(profile_rows_survive_rescan),
    LAYERC_TEST_CASE(mutation_candidates_and_preservation),
    LAYERC_TEST_CASE(concurrent_profile_edits), LAYERC_TEST_CASE(save_and_delete_failures),
    LAYERC_TEST_CASE(delete_takes_every_profile_file),
    LAYERC_TEST_CASE(failed_recycle_keeps_a_complete_copy),
    LAYERC_TEST_CASE(new_cooldown_defaults_and_keys), LAYERC_TEST_CASE(enablement_follows_the_file),
    LAYERC_TEST_CASE(enablement_and_invalid_modules), LAYERC_TEST_CASE(reviewed_import_export),
    LAYERC_TEST_CASE(change_listener_contracts),
    LAYERC_TEST_CASE(import_destination_race_and_invalid_json),
    LAYERC_TEST_CASE(automation_candidates_history_and_recovery),
    LAYERC_TEST_CASE(visual_candidates_history_and_recovery),
    LAYERC_TEST_CASE(cue_sounds_follow_history_and_save),
    LAYERC_TEST_CASE(duplicate_templates_retains_bytes_and_commits_atomically),
    LAYERC_TEST_CASE(calibration_assets_publish_with_bundle_and_survive_undo),
    LAYERC_TEST_CASE(calibration_prepare_is_inert_and_accepts_once),
    LAYERC_TEST_CASE(calibration_assets_and_stale_tokens),
    LAYERC_TEST_CASE(companion_cooldown_removal_refused), LAYERC_TEST_CASE(field_parser_contracts))
