#pragma once

// App-wide sound settings of this computer. They are never part of a profile.

#include <cstdint>
#include <string>

namespace layerc::platform {

struct CueAudioSettings {
  static constexpr std::uint32_t max_volume_percent = 100;

  std::uint32_t volume_percent{70};
  bool muted{};

  bool operator==(const CueAudioSettings &) const = default;
};

struct CueAudioSettingsRead {
  // The default for anything that is missing or could not be read.
  CueAudioSettings value{};
  // Why a stored setting was ignored; empty when nothing was.
  std::string fault{};
};

// Windows keeps them beside the other options; Linux in sound-settings.json in
// the LayerC configuration directory.
[[nodiscard]] CueAudioSettingsRead read_cue_audio_settings();
// Stores both values, or neither. Refuses a volume above max_volume_percent.
[[nodiscard]] bool write_cue_audio_settings(const CueAudioSettings &settings);

} // namespace layerc::platform
