#include "layerc/platform/cue_audio_settings.hpp"

#include "layerc/core/json.hpp"
#include "layerc/platform/durable_file.hpp"
#include "layerc/platform/profile_store_linux.hpp"

#include <cstddef>
#include <filesystem>
#include <span>
#include <system_error>
#include <variant>

namespace layerc::platform {
namespace {

namespace json = core::json;
constexpr std::size_t max_settings_bytes = 4U * 1024U;

std::filesystem::path settings_path() {
  const auto roots = profile_store_roots();
  if (roots.config_profiles.empty()) return {};
  return roots.config_profiles.parent_path() / "sound-settings.json";
}

} // namespace

CueAudioSettingsRead read_cue_audio_settings() {
  CueAudioSettingsRead result;
  const auto path = settings_path();
  if (path.empty()) return result;
  const auto bytes = read_durable_file(path, max_settings_bytes);
  if (bytes.status == FileReadStatus::missing) return result;
  if (!bytes.has_value()) {
    result.fault = "the sound settings could not be read";
    return result;
  }
  const auto parsed = json::parse(core::as_text(*bytes));
  const auto *root = std::get_if<json::Value>(&parsed);
  if (root == nullptr || !root->is_object()) {
    result.fault = "the sound settings file is damaged";
    return result;
  }
  if (const auto *volume = root->find("volume")) {
    if (volume->is_integer() && volume->as_integer() >= 0 &&
        volume->as_integer() <= CueAudioSettings::max_volume_percent)
      result.value.volume_percent = static_cast<std::uint32_t>(volume->as_integer());
    else
      result.fault = "the stored sound volume is not between 0 and 100";
  }
  if (const auto *muted = root->find("muted")) {
    if (muted->is_bool())
      result.value.muted = muted->as_bool();
    else
      result.fault = "the stored sound mute setting is not true or false";
  }
  return result;
}

bool write_cue_audio_settings(const CueAudioSettings &settings) {
  const auto path = settings_path();
  if (path.empty() || settings.volume_percent > CueAudioSettings::max_volume_percent) return false;
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (error || !flush_directory_hierarchy(path.parent_path())) return false;
  std::string text = "{\"volume\":";
  json::append_unsigned(text, settings.volume_percent);
  text += settings.muted ? ",\"muted\":true}\n" : ",\"muted\":false}\n";
  return write_durable_file(path, std::as_bytes(std::span(text))) != DurablePublishOutcome::failed;
}

} // namespace layerc::platform
