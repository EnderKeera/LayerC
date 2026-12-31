#include "layerc/bundle/profile_pack.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/profile_store_linux.hpp"
#include "profile_pack_recovery_cases.hpp"
#include "template_png_fixture.hpp"
#include "test_support.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

namespace {

using layerc::test::expect;
using layerc::test::read_file;
using layerc::test::write_file;

layerc::core::GameProfile profile() {
  layerc::core::GameProfile result;
  result.id = "linux-pack";
  result.name = "Linux pack";
  result.game.executable_name = "game";
  result.cooldowns.push_back({.id = "dash", .name = "Dash", .duration = std::chrono::seconds(5)});
  result.panels.push_back({.id = "main", .name = "Main", .bar = {}, .cooldown_ids = {"dash"}});
  result.bindings.push_back(
      {.cooldown_id = "dash",
       .chord = {.tokens = {{.device = layerc::core::InputDevice::keyboard, .code = 30}}}});
  return result;
}

layerc::core::VisualProfile visual_profile() {
  layerc::core::VisualProfile result;
  result.profile_id = "linux-pack";
  result.observations.push_back(layerc::core::TemplateState{
      .id = "ready",
      .name = "Ready",
      .search_region = {.x = 0.1, .y = 0.1, .width = 0.5, .height = 0.5},
      .expected_width = 0.2,
      .expected_height = 0.2,
      .references = {{.asset_sha256 = layerc::test::canonical_template_png_fixture().sha256}},
  });
  result.triggers.push_back({.cooldown_id = "dash", .observation_id = "ready"});
  return result;
}

} // namespace

void portable_pack_names() {
  using namespace layerc;
  const test::TempDirectory temp("layerc-pack-names");
  const test::ScopedEnvironment config("XDG_CONFIG_HOME", temp.path() / "config");
  const test::ScopedEnvironment data("XDG_DATA_HOME", temp.path() / "data");
  if (!expect(config.applied() && data.applied(), "use a private store")) return;
  const auto roots = platform::profile_store_roots();
  const auto legacy = roots.config_profiles / "aux.json";
  const auto portable = roots.config_profiles / "profile-aux.json";
  auto first = profile();
  first.id = "aux";
  if (!expect(platform::ensure_profile_store_roots(roots) &&
                  write_file(legacy, core::serialize_profile_json(first)) &&
                  write_file(portable, core::serialize_profile_json(profile())),
              "create a legacy device name and an existing portable name"))
    return;
  const std::array selection{legacy, portable};
  const auto archive = temp.path() / "portable.layercprofile";
  if (!expect(
          std::holds_alternative<std::monostate>(bundle::export_profile_pack(archive, selection)),
          "export a legacy profile without renaming the source"))
    return;
  const auto result = bundle::validate_profile_pack(archive);
  const auto *pack = std::get_if<bundle::ValidatedPack>(&result);
  expect(pack && pack->profiles.size() == 2 && pack->profiles[0].profile.id == "aux" &&
             pack->profiles[0].suggested_filename == "profile-aux-2.json" &&
             pack->profiles[1].suggested_filename == "profile-aux.json" &&
             std::filesystem::exists(legacy),
         "only the non-portable suggestion changes, keeping both profile identities");
}

void linux_profile_pack_contracts() {
  const layerc::test::TempDirectory temp("layerc-linux-pack");
  const auto &root = temp.path();
  const layerc::test::ScopedEnvironment home("HOME", root);
  const layerc::test::ScopedEnvironment config_home("XDG_CONFIG_HOME", root / "config");
  const layerc::test::ScopedEnvironment data_home("XDG_DATA_HOME", root / "data");
  if (!expect(home.applied() && config_home.applied() && data_home.applied(),
              "profile-pack test environment should be applied"))
    return;

  const auto roots = layerc::platform::profile_store_roots();
  const auto profile_path = roots.config_profiles / "linux-pack.json";
  const auto second_profile_path = roots.config_profiles / "linux-pack-two.json";
  const auto visual = visual_profile();
  auto second_profile = profile();
  second_profile.id = "linux-pack-two";
  second_profile.name = "Linux pack two";
  auto second_visual = visual_profile();
  second_visual.profile_id = second_profile.id;
  const std::string &asset_hash = layerc::test::canonical_template_png_fixture().sha256;
  const std::string &asset_png = layerc::test::canonical_template_png_fixture().bytes;
  bool passed = expect(layerc::platform::ensure_profile_store_roots(roots),
                       "XDG profile-pack roots should be created");
  passed &= expect(
      write_file(layerc::platform::profile_visual_asset_path(profile_path, asset_hash),
                 asset_png) &&
          write_file(layerc::platform::profile_visual_asset_path(second_profile_path, asset_hash),
                     asset_png),
      "profile-local visual assets should be written");
  passed &= expect(layerc::platform::write_profile_bundle(profile_path, profile(), visual) &&
                       layerc::platform::write_profile_bundle(second_profile_path, second_profile,
                                                              second_visual),
                   "cross-root profiles and sidecars should be written");

  const auto first_pack = root / "first.layercprofile";
  const auto second_pack = root / "second.layercprofile";
  const std::array selected{profile_path, second_profile_path};
  passed &= expect(std::holds_alternative<std::monostate>(
                       layerc::bundle::export_profile_pack(first_pack, selected)) &&
                       std::holds_alternative<std::monostate>(
                           layerc::bundle::export_profile_pack(second_pack, selected)),
                   "Linux profile pack should export twice");
  passed &= expect(read_file(first_pack) == read_file(second_pack),
                   "Linux profile pack bytes should be deterministic");

  auto validated_result = layerc::bundle::validate_profile_pack(first_pack);
  auto *validated = std::get_if<layerc::bundle::ValidatedPack>(&validated_result);
  passed &= expect(validated != nullptr && validated->profiles.size() == 2,
                   "Linux profile pack should validate");

  std::error_code error;
  std::filesystem::remove_all(roots.config_profiles, error);
  error.clear();
  std::filesystem::remove_all(roots.data_profiles, error);
  passed &= expect(layerc::platform::ensure_profile_store_roots(roots),
                   "import roots should be recreated");
  if (validated != nullptr) {
    const std::array choices{
        layerc::bundle::ImportChoice{.profile_index = 0,
                                     .action = layerc::bundle::ImportAction::replace},
        layerc::bundle::ImportChoice{.profile_index = 1,
                                     .action = layerc::bundle::ImportAction::replace}};
    passed &= expect(std::holds_alternative<std::monostate>(layerc::bundle::import_profile_pack(
                         *validated, choices, roots.config_profiles)),
                     "validated pack should import across XDG roots");
    const auto before = read_file(profile_path);
    std::vector<layerc::bundle::ImportChoice> replace_all;
    for (std::size_t index = 0; index < validated->profiles.size(); ++index)
      replace_all.push_back(
          {.profile_index = index, .action = layerc::bundle::ImportAction::replace});
    const auto preview =
        layerc::bundle::preview_profile_import(*validated, replace_all, roots.config_profiles);
    passed &= expect(!preview.error.has_value(), "an all-existing keep-existing preview is valid");
    auto skipped = preview.choices;
    for (std::size_t index = 0; index < preview.entries.size(); ++index) {
      passed &= expect(preview.entries[index].collides,
                       "existing profiles should be reported as collisions");
      skipped[index].action = layerc::bundle::ImportAction::skip;
    }
    passed &=
        expect(!layerc::bundle::validate_import_choices(*validated, skipped, roots.config_profiles)
                    .has_value(),
               "the exact all-skipped dry-run plan validates");
    passed &= expect(std::holds_alternative<std::monostate>(layerc::bundle::import_profile_pack(
                         *validated, skipped, roots.config_profiles)),
                     "an all-skipped import succeeds without a transaction");
    passed &= expect(read_file(profile_path) == before &&
                         !std::filesystem::exists(roots.store / "transactions"),
                     "an all-skipped import preserves files without a journal");
    auto invalid = skipped;
    invalid.push_back(invalid.front());
    passed &=
        expect(std::holds_alternative<layerc::bundle::PackError>(
                   layerc::bundle::import_profile_pack(*validated, invalid, roots.config_profiles)),
               "an all-skipped plan still rejects duplicate choices");
  }

  const auto loaded = layerc::platform::load_visual_sidecar(profile_path, profile());
  const auto second_loaded =
      layerc::platform::load_visual_sidecar(second_profile_path, second_profile);
  passed &= expect(std::filesystem::exists(profile_path) &&
                       std::filesystem::exists(second_profile_path) &&
                       loaded.state() == layerc::platform::ModuleSidecarState::valid &&
                       second_loaded.state() == layerc::platform::ModuleSidecarState::valid &&
                       std::filesystem::exists(
                           layerc::platform::profile_visual_asset_path(profile_path, asset_hash)) &&
                       std::filesystem::exists(layerc::platform::profile_visual_asset_path(
                           second_profile_path, asset_hash)),
                   "import should restore a shared asset into each profile-local store");

  passed &= expect(layerc::platform::write_profile_bundle(profile_path, profile(), visual).ok(),
                   "bundle save creates primary and recovery sidecars");
  const auto sidecar = layerc::platform::visual_sidecar_path(profile_path);
  auto backup = sidecar;
  backup += ".bak";
  const auto sidecar_bytes = read_file(sidecar);
  const auto backup_bytes = read_file(backup);
  passed &= expect(layerc::platform::write_profile_bundle(profile_path, profile(), std::nullopt) &&
                       layerc::platform::load_visual_sidecar(profile_path, profile()).state() ==
                           layerc::platform::ModuleSidecarState::absent,
                   "a removed marker disables the visual sidecar");
  passed &= expect(read_file(sidecar) == sidecar_bytes && read_file(backup) == backup_bytes,
                   "removal retains bytes instead of running unlocked cleanup");
  passed &= expect(layerc::platform::write_profile_bundle(profile_path, profile(), visual) &&
                       layerc::platform::load_visual_sidecar(profile_path, profile()).state() ==
                           layerc::platform::ModuleSidecarState::valid,
                   "a later writer can reactivate retained sidecars");

  (void)passed;
}

// Import and save share the store's recovery policy across split XDG roots.
void linux_pack_sidecar_recovery() {
  const layerc::test::TempDirectory temp("layerc-linux-pack-recovery");
  const auto &root = temp.path();
  const layerc::test::ScopedEnvironment home("HOME", root);
  const layerc::test::ScopedEnvironment config_home("XDG_CONFIG_HOME", root / "config");
  const layerc::test::ScopedEnvironment data_home("XDG_DATA_HOME", root / "data");
  const auto roots = layerc::platform::profile_store_roots();
  if (!expect(home.applied() && config_home.applied() && data_home.applied() &&
                  layerc::platform::ensure_profile_store_roots(roots),
              "recovery test XDG roots should be created"))
    return;
  layerc::test::pack_recovery::batch_import_all_or_nothing(roots.config_profiles);
  layerc::test::pack_recovery::sidecar_recovery_cases(roots.config_profiles);
  layerc::test::pack_recovery::export_takes_one_snapshot(roots.config_profiles,
                                                         root / "snapshot.layercprofile");
  layerc::test::pack_recovery::export_refuses_an_unimportable_pack(roots.config_profiles,
                                                                   root / "refused.layercprofile");
}

// A pack round-trips a typed #RRGGBB item color, a preserved extension
// color, and an opaque item payload unchanged.
void linux_pack_item_color_roundtrip() {
  namespace core = layerc::core;
  const layerc::test::TempDirectory temp("layerc-linux-pack-items");
  const auto &root = temp.path();
  const layerc::test::ScopedEnvironment home("HOME", root);
  const layerc::test::ScopedEnvironment config_home("XDG_CONFIG_HOME", root / "config");
  const layerc::test::ScopedEnvironment data_home("XDG_DATA_HOME", root / "data");
  if (!expect(home.applied() && config_home.applied() && data_home.applied(),
              "item pack test environment should be applied"))
    return;
  const auto roots = layerc::platform::profile_store_roots();
  if (!expect(layerc::platform::ensure_profile_store_roots(roots),
              "item pack roots should be created"))
    return;
  const auto profile_path = roots.config_profiles / "linux-pack.json";
  core::OverlayItem colored;
  colored.id = "colored";
  colored.content = core::CooldownItem{"dash"};
  colored.color = 0x112233U;
  core::OverlayItem preserved;
  preserved.id = "preserved";
  preserved.content = core::CooldownItem{"dash"};
  preserved.extra_fields.emplace("color", core::json::Value(true));
  core::OverlayItem future;
  future.content = core::OpaqueOverlayItem{core::json::Value(
      core::json::Value::Object{{"kind", core::json::Value(std::string("future-kind"))},
                                {"color", core::json::Value(std::string("#GGGGGG"))},
                                {"payload", core::json::Value(std::int64_t{7})}})};
  const std::vector<core::OverlayItem> expected{colored, preserved, future};
  auto base = profile();
  base.panels.front().items = expected;
  bool passed =
      expect(layerc::platform::write_profile_bundle(profile_path, base, std::nullopt).ok(),
             "profile with the item colors should save for export");
  const auto pack_path = root / "items.layercprofile";
  const std::array selected{profile_path};
  passed &= expect(std::holds_alternative<std::monostate>(
                       layerc::bundle::export_profile_pack(pack_path, selected)),
                   "item pack should export");
  auto validated_result = layerc::bundle::validate_profile_pack(pack_path);
  auto *validated = std::get_if<layerc::bundle::ValidatedPack>(&validated_result);
  passed &= expect(validated != nullptr && validated->profiles.size() == 1 &&
                       validated->profiles.front().profile.panels.front().items &&
                       *validated->profiles.front().profile.panels.front().items == expected,
                   "validated pack carries every item, opaque payload included");
  std::error_code error;
  std::filesystem::remove(profile_path, error);
  if (validated != nullptr) {
    const std::array choices{layerc::bundle::ImportChoice{
        .profile_index = 0, .action = layerc::bundle::ImportAction::replace}};
    passed &= expect(std::holds_alternative<std::monostate>(layerc::bundle::import_profile_pack(
                         *validated, choices, roots.config_profiles)),
                     "item pack should import into the store");
  }
  const auto imported_text = read_file(profile_path);
  passed &= expect(imported_text.has_value(), "imported profile should be readable");
  const auto imported =
      core::parse_profile_json(imported_text ? *imported_text : std::string_view{});
  const auto *imported_profile = std::get_if<core::GameProfile>(&imported);
  passed &=
      expect(imported_profile && imported_profile->panels.front().items &&
                 *imported_profile->panels.front().items == expected &&
                 imported_profile->panels.front().items->at(1).extra_fields.at("color").is_bool() &&
                 imported_profile->panels.front().items->at(1).extra_fields.at("color").as_bool(),
             "imported pack preserves every item with the exact extension bool");
  (void)passed;
}

int main() {
  return layerc::test::run({{"portable_pack_names", portable_pack_names},
                            {"linux_profile_pack_contracts", linux_profile_pack_contracts},
                            {"linux_pack_sidecar_recovery", linux_pack_sidecar_recovery},
                            {"linux_pack_item_color_roundtrip", linux_pack_item_color_roundtrip}});
}
