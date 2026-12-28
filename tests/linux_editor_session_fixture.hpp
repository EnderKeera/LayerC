#pragma once

#include "editor_session.hpp"
#include "profile_mutations.hpp"
#include "profile_edit.hpp"
#include "automation_presets.hpp"
#include "automation_simulator.hpp"
#include "layerc/platform/text.hpp"
#include "visual_calibration.hpp"
#include "layerc/platform/profile_file_guard.hpp"
#include "editor_test_environment.hpp"
#include "template_png_fixture.hpp"
#include <array>
#include <span>
#include "layerc/core/companion.hpp"
#include "layerc/platform/profile_bundle_load.hpp"
#ifdef _WIN32
#include "layerc/platform/win32_handle.hpp"
#endif

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace {
namespace core = layerc::core;
namespace platform = layerc::platform;
namespace editor = layerc::editor;
namespace bundle = layerc::bundle;
using layerc::test::expect;

class Fixture {
public:
  Fixture()
      : temp_("layerc-editor-session", layerc::test::EditorTestScope::store,
              "the control namespace is private and disposable") {
    directory = platform::profile_directory();
    path = directory / "fixture.json";
    external = temp_.path() / "export";
    std::filesystem::create_directories(external);
    profile = editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
  }
  void store(const bool with_modules = false) {
    if (!with_modules) {
      expect(platform::write_profile_file(path, core::serialize_profile_json(profile)).ok(),
             "store the private base profile");
      return;
    }
    core::VisualProfile visual;
    visual.profile_id = profile.id;
    core::PixelRule pixel;
    pixel.id = "ready";
    pixel.name = "Ready";
    visual.observations.push_back(pixel);
    core::AutomationProfile automation;
    automation.profile_id = profile.id;
    automation.automations.push_back(editor::make_automation_preset(
        editor::AutomationPreset::input_cooldown, "auto", "ability", "main"));
    core::CompanionProfile companion;
    companion.profile_id = profile.id;
    core::CompanionSlotMapping slot;
    slot.panel_id = "main";
    companion.slots.push_back(slot);
    expect(platform::write_profile_bundle(
               path, profile, platform::ProfileModuleIntents{visual, automation, companion})
               .ok(),
           "store all three modules under the existing durable writer");
  }
  std::filesystem::path directory, path, external;
  core::GameProfile profile;

private:
  layerc::test::EditorTestEnvironment temp_;
};

inline std::optional<platform::ProfileBundleLoad> load(const std::filesystem::path &path) {
  auto result = platform::load_profile_bundle(path);
  if (auto *loaded = std::get_if<platform::ProfileBundleLoad>(&result)) return std::move(*loaded);
  return std::nullopt;
}
} // namespace

void visual_candidates_history_and_recovery();
void cue_sounds_follow_history_and_save();
void duplicate_templates_retains_bytes_and_commits_atomically();
void calibration_assets_publish_with_bundle_and_survive_undo();
void calibration_prepare_is_inert_and_accepts_once();
void calibration_assets_and_stale_tokens();
