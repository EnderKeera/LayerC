#pragma once

// Stored user sounds for cues. Files are content-addressed: a name is the
// digest of the canonical bytes, so every read is checked against it.

#include "layerc/core/cue_sound.hpp"
#include "layerc/core/types.hpp"
#include "layerc/platform/profile_transaction.hpp"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace layerc::platform {

// A sound that is not stored yet, or the exact bytes of one that is.
struct EncodedCueSound {
  std::string asset;
  std::vector<std::byte> bytes;

  bool operator==(const EncodedCueSound &) const = default;
};

struct CueSoundFault {
  std::string asset;
  std::string message;

  bool operator==(const CueSoundFault &) const = default;
};

// The decoded sounds of one profile. Clips are shared so a voice can outlive
// the profile that started it.
struct ProfileCueSounds {
  struct Sound {
    std::string asset;
    std::shared_ptr<const core::CueClip> clip;
  };
  std::vector<Sound> sounds;
  std::vector<CueSoundFault> faults;

  // Null for a sound that is not loaded; the cue then plays the default sine.
  [[nodiscard]] std::shared_ptr<const core::CueClip> find(std::string_view asset) const noexcept;
};

// Loads the sounds the profile's cues use, at most max_profile_cue_sounds of
// them and max_profile_cue_sound_bytes together. A sound that is missing,
// damaged or over a limit becomes a fault. `owned` holds sounds of an unsaved
// draft and is searched before the store.
[[nodiscard]] ProfileCueSounds load_profile_cue_sounds(const std::filesystem::path &profile_path,
                                                       const core::GameProfile &profile,
                                                       std::span<const EncodedCueSound> owned = {});

using CueSoundImport = std::variant<EncodedCueSound, core::CueSoundError>;

// Reads a WAV file the user picked and returns its canonical form. Nothing is
// stored; add the result to a save with plan_profile_cue_sounds.
[[nodiscard]] CueSoundImport import_cue_sound(const std::filesystem::path &source);

// Adds the sounds to a profile transaction. Refuses bytes that are not
// canonical or do not match their digest.
[[nodiscard]] ProfileWriteResult
plan_profile_cue_sounds(const std::filesystem::path &profile_path,
                        std::span<const EncodedCueSound> sounds,
                        std::vector<ProfileFileMutation> &mutations);

} // namespace layerc::platform
