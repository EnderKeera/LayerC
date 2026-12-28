#pragma once

// User sounds for cues. Every stored sound has one canonical form, a mono
// 16-bit PCM WAV at its own rate, and is named by the SHA-256 of those bytes.

#include "layerc/core/cue_synth.hpp"
#include "layerc/core/types.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace layerc::core {

inline constexpr std::chrono::seconds max_cue_sound_length{5};
inline constexpr std::size_t cue_wav_header_bytes = 44;
// Five seconds of canonical audio at 48 kHz.
inline constexpr std::size_t max_cue_sound_bytes = cue_wav_header_bytes + 5U * 48'000U * 2U;
// A file the user picks may have more channels, wider samples and other chunks.
inline constexpr std::size_t max_cue_sound_source_bytes = 16U * 1024U * 1024U;
inline constexpr std::size_t max_profile_cue_sounds = 16;
inline constexpr std::size_t max_profile_cue_sound_bytes = 4U * 1024U * 1024U;

struct CueClip {
  std::uint32_t sample_rate{};
  std::vector<std::int16_t> frames;

  [[nodiscard]] CueSamples samples() const noexcept { return {frames, sample_rate}; }

  bool operator==(const CueClip &) const = default;
};

struct CueSoundError {
  // Why, as a clause without a full stop: "the file is not a WAV file".
  std::string message;
  // What to do about it, as a whole sentence; may be empty.
  std::string fix{};

  bool operator==(const CueSoundError &) const = default;
};

// The error as whole sentences for the person who picked the file.
[[nodiscard]] std::string cue_sound_error_text(const CueSoundError &error);

using CueClipResult = std::variant<CueClip, CueSoundError>;

// Reads PCM 16/24-bit or 32-bit float WAV at 44.1 or 48 kHz, 1 to 8 channels
// and at most max_cue_sound_length, and mixes it down to mono.
[[nodiscard]] CueClipResult decode_cue_wav(std::span<const std::byte> bytes);
[[nodiscard]] std::vector<std::byte> encode_cue_wav(const CueClip &clip);
// A stored sound: exactly the bytes encode_cue_wav() writes, or nothing.
[[nodiscard]] std::optional<CueClip> read_canonical_cue_wav(std::span<const std::byte> bytes);

// The digest of every user sound the profile's cues can play, each once, in
// the order they first appear.
[[nodiscard]] std::vector<std::string> cue_sound_assets(const GameProfile &profile);

} // namespace layerc::core
