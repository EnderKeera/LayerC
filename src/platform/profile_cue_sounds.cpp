#include "layerc/platform/profile_cue_sounds.hpp"

#include "layerc/core/hash.hpp"
#include "layerc/platform/durable_file.hpp"
#include "layerc/platform/profile_store.hpp"

#include <algorithm>
#include <optional>
#include <system_error>
#include <utility>

namespace layerc::platform {
namespace {

// A clip only when the bytes are the canonical sound `asset` names.
[[nodiscard]] std::optional<core::CueClip> verified_clip(const std::span<const std::byte> bytes,
                                                         const std::string_view asset) {
  if (bytes.size() > core::max_cue_sound_bytes || core::sha256(bytes) != asset) return std::nullopt;
  return core::read_canonical_cue_wav(bytes);
}

} // namespace

std::shared_ptr<const core::CueClip>
ProfileCueSounds::find(const std::string_view asset) const noexcept {
  const auto found = std::ranges::find(sounds, asset, &Sound::asset);
  return found == sounds.end() ? nullptr : found->clip;
}

ProfileCueSounds load_profile_cue_sounds(const std::filesystem::path &profile_path,
                                         const core::GameProfile &profile,
                                         const std::span<const EncodedCueSound> owned) {
  ProfileCueSounds result;
  std::size_t total{};
  for (auto &asset : core::cue_sound_assets(profile)) {
    const auto refuse = [&](const std::string_view message) {
      result.faults.push_back({std::move(asset), std::string(message)});
    };
    if (result.sounds.size() == core::max_profile_cue_sounds) {
      refuse("the profile uses more than 16 different sounds");
      continue;
    }
    std::vector<std::byte> stored;
    std::span<const std::byte> bytes;
    if (const auto draft = std::ranges::find(owned, asset, &EncodedCueSound::asset);
        draft != owned.end()) {
      bytes = draft->bytes;
    } else {
      auto read = profile_path.empty()
                      ? FileReadResult{}
                      : read_durable_file(profile_cue_sound_path(profile_path, asset),
                                          core::max_cue_sound_bytes);
      if (!read.has_value()) {
        refuse(profile_path.empty() || read.status == FileReadStatus::missing
                   ? "the sound file is missing"
                   : "the sound file could not be read");
        continue;
      }
      stored = std::move(*read);
      bytes = stored;
    }
    if (bytes.size() > core::max_profile_cue_sound_bytes - total) {
      refuse("the profile's sounds are larger than 4 MiB together");
      continue;
    }
    auto clip = verified_clip(bytes, asset);
    if (!clip) {
      refuse("the sound file is damaged");
      continue;
    }
    total += bytes.size();
    result.sounds.push_back(
        {std::move(asset), std::make_shared<const core::CueClip>(std::move(*clip))});
  }
  return result;
}

CueSoundImport import_cue_sound(const std::filesystem::path &source) {
  std::error_code error;
  if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(source, error)) || error)
    return core::CueSoundError{"the WAV file is missing or not a regular file"};
  const auto read = read_durable_file(source, core::max_cue_sound_source_bytes);
  if (read.status == FileReadStatus::too_large)
    return core::CueSoundError{"the WAV file is larger than 16 MiB"};
  if (!read.has_value()) return core::CueSoundError{"the WAV file could not be read"};
  auto decoded = core::decode_cue_wav(*read);
  if (auto *failure = std::get_if<core::CueSoundError>(&decoded)) return std::move(*failure);
  auto bytes = core::encode_cue_wav(std::get<core::CueClip>(decoded));
  auto asset = core::sha256(bytes);
  return EncodedCueSound{.asset = std::move(asset), .bytes = std::move(bytes)};
}

ProfileWriteResult plan_profile_cue_sounds(const std::filesystem::path &profile_path,
                                           const std::span<const EncodedCueSound> sounds,
                                           std::vector<ProfileFileMutation> &mutations) {
  for (const auto &sound : sounds) {
    const auto target = profile_cue_sound_path(profile_path, sound.asset);
    if (target.empty() || !verified_clip(sound.bytes, sound.asset))
      return {ProfileWriteError::invalid_input};
    if (std::ranges::find(mutations, target, &ProfileFileMutation::target) == mutations.end())
      mutations.push_back({.target = target, .contents = sound.bytes});
  }
  return {};
}

} // namespace layerc::platform
