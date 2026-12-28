#pragma once

// Sound cues: short sounds a cooldown plays around its own events. This is the
// stored model; cue_tracker.hpp decides when one plays and cue_synth.hpp turns
// it into audio frames.

#include "layerc/core/enum_wire.hpp"
#include "layerc/core/json.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace layerc::core {

inline constexpr std::size_t max_cooldown_cues = 8;
inline constexpr std::chrono::milliseconds max_cue_offset{600'000};
inline constexpr std::chrono::milliseconds min_cue_length{20};
inline constexpr std::chrono::milliseconds max_cue_length{5'000};
// How long a cue without a length plays when there is no anchor ahead of it.
inline constexpr std::chrono::milliseconds default_cue_length{200};
inline constexpr double min_cue_pitch_hz = 60.0;
inline constexpr double max_cue_pitch_hz = 8'000.0;
inline constexpr double max_cue_gain = 100.0;
inline constexpr double max_cue_pulse_hz = 30.0;
inline constexpr std::chrono::milliseconds max_cue_edge{2'000};

enum class CueAnchor : std::uint8_t {
  // The cooldown can be used again.
  ready,
  // An accepted trigger of this cooldown.
  triggered,
  // Its active window ran out.
  active_end,
};

enum class CueSound : std::uint8_t { sine, triangle, square, noise, file };

// What a voice sounds like. Pitch and gain ramp in a straight line from the
// first value to the second over the whole cue; equal values are steady. Noise
// and files ignore the pitch.
struct CueShape {
  CueSound sound{CueSound::sine};
  double pitch_hz{880.0};
  double pitch_end_hz{880.0};
  double gain{100.0};
  double gain_end{100.0};
  // On and off this often, half of the time each; 0 is continuous.
  double pulse_hz{};
  // Stored as written. The synth never fades faster than min_cue_fade.
  std::chrono::milliseconds attack{5};
  std::chrono::milliseconds release{30};

  bool operator==(const CueShape &) const = default;
};

struct CueDefinition {
  CueAnchor anchor{CueAnchor::ready};
  // Start relative to the anchor: zero or negative for ready and activeEnd,
  // zero or positive for triggered.
  std::chrono::milliseconds offset{};
  // Time until the release starts. Absent: until the anchor when the cue
  // starts before it, otherwise the whole file or default_cue_length.
  std::optional<std::chrono::milliseconds> length{};
  CueShape shape{};
  // SHA-256 of a user sound, used only by CueSound::file. Read it through
  // cue_asset(), which refuses anything that is not a digest.
  std::string asset{};
  // Ready only. False plays when the cooldown goes from unusable to usable,
  // true whenever charges come back.
  bool each_charge{};

  // Opaque, value-owned JSON fields not interpreted by this build.
  json::Value::Object extra_fields{};
  // The whole stored cue when its sound or anchor is unknown to this build:
  // it is written back unchanged, never plays, and is reported. All other
  // members keep their defaults then.
  std::optional<json::Value> unsupported{};

  bool operator==(const CueDefinition &) const = default;
};

namespace cue_wire {
inline constexpr std::array anchor{
    EnumWireEntry{CueAnchor::ready, "ready"},
    EnumWireEntry{CueAnchor::triggered, "triggered"},
    EnumWireEntry{CueAnchor::active_end, "activeEnd"},
};
inline constexpr std::array sound{
    EnumWireEntry{CueSound::sine, "sine"},     EnumWireEntry{CueSound::triangle, "triangle"},
    EnumWireEntry{CueSound::square, "square"}, EnumWireEntry{CueSound::noise, "noise"},
    EnumWireEntry{CueSound::file, "file"},
};
} // namespace cue_wire

// The cue sounds from its start until its anchor instead of for a fixed time.
[[nodiscard]] constexpr bool cue_sustains(const CueDefinition &cue) noexcept {
  return !cue.length.has_value() && cue.offset < std::chrono::milliseconds::zero();
}

// The digest of the cue's user sound; empty for a built-in sound and for a
// file cue whose stored asset is missing or not a lowercase SHA-256.
[[nodiscard]] std::string_view cue_asset(const CueDefinition &cue) noexcept;

} // namespace layerc::core
