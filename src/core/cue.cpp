#include "layerc/core/cue.hpp"

#include "cue_codec.hpp"
#include "layerc/core/hash.hpp"
#include "layerc/core/profile.hpp"
#include "profile_extension_validation.hpp"
#include "profile_extensions.hpp"
#include "profile_keys.hpp"

#include <cmath>
#include <limits>
#include <string_view>
#include <utility>

namespace layerc::core {

std::string_view cue_asset(const CueDefinition &cue) noexcept {
  if (cue.shape.sound != CueSound::file || !is_lowercase_sha256(cue.asset)) return {};
  return cue.asset;
}

std::vector<ProfileError> unplayable_cues(const GameProfile &profile) {
  std::vector<ProfileError> result;
  for (std::size_t index{}; index < profile.cooldowns.size(); ++index) {
    const auto &cues = profile.cooldowns[index].cues;
    for (std::size_t item{}; item < cues.size(); ++item) {
      const auto path =
          "$.cooldowns[" + std::to_string(index) + "].cues[" + std::to_string(item) + "]";
      if (cues[item].unsupported)
        result.push_back({path, "sound or anchor is not supported by this version"});
      else if (cues[item].shape.sound == CueSound::file && cue_asset(cues[item]).empty())
        result.push_back({path + ".asset", "sound file is missing or not a SHA-256 digest"});
    }
  }
  return result;
}

namespace detail {
namespace {
namespace keys = profile_keys;
using json::Value;
using std::chrono::milliseconds;

// The known name a cue stores under `key`, its default when absent, and
// nullopt for a name this build does not know.
template <typename Enum, std::size_t N>
[[nodiscard]] std::optional<Enum> known_name(const Value &cue, const std::string_view key,
                                             const std::array<EnumWireEntry<Enum>, N> &table,
                                             const Enum fallback) {
  const auto *value = cue.find(key);
  if (value == nullptr) return fallback;
  return value->is_string() ? parse_enum_wire(table, value->as_string()) : std::nullopt;
}

[[nodiscard]] bool has_unknown_name(const Value &cue) {
  return !known_name(cue, keys::cue::anchor, cue_wire::anchor, CueAnchor::ready) ||
         !known_name(cue, keys::cue::sound, cue_wire::sound, CueSound::sine);
}

[[nodiscard]] bool read_cue(const Value &value, const std::string &path, json::Reader &fields,
                            CueDefinition &cue) {
  if (!value.is_object()) return fields.fail(path, "sound cue must be an object");
  for (const auto key : {keys::cue::anchor, keys::cue::sound})
    if (const auto *name = value.find(key); name != nullptr && !name->is_string())
      return fields.fail(path + "." + std::string(key), "expected string");
  if (has_unknown_name(value)) {
    cue.unsupported = value;
    return true;
  }
  cue.anchor = *known_name(value, keys::cue::anchor, cue_wire::anchor, CueAnchor::ready);
  cue.shape.sound = *known_name(value, keys::cue::sound, cue_wire::sound, CueSound::sine);

  const auto time = [&](const std::string_view key, const milliseconds fallback) {
    return milliseconds(fields
                            .integer(value, key, path, std::numeric_limits<std::int64_t>::min(),
                                     std::numeric_limits<std::int64_t>::max(), json::Required::no,
                                     fallback.count())
                            .value_or(0));
  };
  const auto number = [&](const std::string_view key, const double fallback) {
    return fields
        .number(value, key, path, std::numeric_limits<double>::lowest(),
                std::numeric_limits<double>::max(), json::Required::no, fallback)
        .value_or(0.0);
  };
  auto &shape = cue.shape;
  cue.offset = time(keys::cue::offset_ms, cue.offset);
  if (value.find(keys::cue::length_ms) != nullptr)
    cue.length = time(keys::cue::length_ms, default_cue_length);
  fields.string(value, keys::cue::asset, path, cue.asset, json::Required::no,
                json::EmptyString::allow);
  shape.pitch_hz = number(keys::cue::pitch_hz, shape.pitch_hz);
  // An absent end value means steady, not the default of a different start.
  shape.pitch_end_hz = number(keys::cue::pitch_end_hz, shape.pitch_hz);
  shape.gain = number(keys::cue::gain, shape.gain);
  shape.gain_end = number(keys::cue::gain_end, shape.gain);
  shape.pulse_hz = number(keys::cue::pulse_hz, shape.pulse_hz);
  shape.attack = time(keys::cue::attack_ms, shape.attack);
  shape.release = time(keys::cue::release_ms, shape.release);
  fields.boolean(value, keys::cue::each_charge, path, cue.each_charge, json::Required::no);
  if (!fields.ok()) return false;
  cue.extra_fields = unknown_profile_fields(value, ProfileObject::cue);
  return true;
}

[[nodiscard]] Value serialize_cue(const CueDefinition &cue) {
  if (cue.unsupported) return *cue.unsupported;
  const CueDefinition defaults;
  Value::Object fields;
  const auto name = [&](const std::string_view key, const std::optional<std::string_view> wire) {
    fields.emplace(key, Value(std::string(wire.value_or(""))));
  };
  const auto time = [&](const std::string_view key, const milliseconds value,
                        const milliseconds fallback) {
    if (value != fallback) fields.emplace(key, Value(static_cast<std::int64_t>(value.count())));
  };
  const auto number = [&](const std::string_view key, const double value, const double fallback) {
    if (value != fallback) fields.emplace(key, Value(value));
  };
  const auto &shape = cue.shape;
  if (cue.anchor != defaults.anchor)
    name(keys::cue::anchor, enum_wire_name(cue_wire::anchor, cue.anchor));
  if (shape.sound != defaults.shape.sound)
    name(keys::cue::sound, enum_wire_name(cue_wire::sound, shape.sound));
  time(keys::cue::offset_ms, cue.offset, defaults.offset);
  if (cue.length)
    fields.emplace(keys::cue::length_ms, Value(static_cast<std::int64_t>(cue.length->count())));
  if (!cue.asset.empty()) fields.emplace(keys::cue::asset, Value(cue.asset));
  number(keys::cue::pitch_hz, shape.pitch_hz, defaults.shape.pitch_hz);
  number(keys::cue::pitch_end_hz, shape.pitch_end_hz, shape.pitch_hz);
  number(keys::cue::gain, shape.gain, defaults.shape.gain);
  number(keys::cue::gain_end, shape.gain_end, shape.gain);
  number(keys::cue::pulse_hz, shape.pulse_hz, defaults.shape.pulse_hz);
  time(keys::cue::attack_ms, shape.attack, defaults.shape.attack);
  time(keys::cue::release_ms, shape.release, defaults.shape.release);
  if (cue.each_charge) fields.emplace(keys::cue::each_charge, Value(true));
  return with_profile_extensions(std::move(fields), cue.extra_fields, ProfileObject::cue);
}

[[nodiscard]] std::optional<ProfileError> validate_unsupported(const CueDefinition &cue,
                                                               const std::string &path) {
  CueDefinition bare;
  bare.unsupported = cue.unsupported;
  if (cue != bare) return ProfileError{path, "unsupported sound cue cannot carry typed fields"};
  if (!cue.unsupported->is_object()) return ProfileError{path, "sound cue must be an object"};
  if (!has_unknown_name(*cue.unsupported))
    return ProfileError{path, "unsupported sound cue requires an unknown sound or anchor"};
  return validate_opaque_value(*cue.unsupported, path, 4);
}

[[nodiscard]] std::optional<ProfileError> validate_cue(const CueDefinition &cue,
                                                       const std::string &path) {
  if (cue.unsupported) return validate_unsupported(cue, path);
  const auto fail = [&](const std::string_view key, const std::string_view message) {
    return ProfileError{path + "." + std::string(key), std::string(message)};
  };
  const auto time_fails = [](const milliseconds value, const milliseconds low,
                             const milliseconds high) { return value < low || value > high; };
  const auto number_fails = [](const double value, const double low, const double high) {
    return !std::isfinite(value) || value < low || value > high;
  };
  constexpr std::string_view integer_range = "integer is outside the supported range or encoding";
  constexpr std::string_view number_range = "number is outside the supported range";

  if (!enum_wire_name(cue_wire::anchor, cue.anchor))
    return fail(keys::cue::anchor, "unknown enum value");
  if (!enum_wire_name(cue_wire::sound, cue.shape.sound))
    return fail(keys::cue::sound, "unknown enum value");
  const bool after = cue.anchor == CueAnchor::triggered;
  if (time_fails(cue.offset, after ? milliseconds::zero() : -max_cue_offset,
                 after ? max_cue_offset : milliseconds::zero()))
    return fail(keys::cue::offset_ms, integer_range);
  if (cue.length && time_fails(*cue.length, min_cue_length, max_cue_length))
    return fail(keys::cue::length_ms, integer_range);
  if (!is_valid_utf8(cue.asset)) return fail(keys::cue::asset, "expected valid UTF-8");
  const auto &shape = cue.shape;
  if (number_fails(shape.pitch_hz, min_cue_pitch_hz, max_cue_pitch_hz))
    return fail(keys::cue::pitch_hz, number_range);
  if (number_fails(shape.pitch_end_hz, min_cue_pitch_hz, max_cue_pitch_hz))
    return fail(keys::cue::pitch_end_hz, number_range);
  if (number_fails(shape.gain, 0.0, max_cue_gain)) return fail(keys::cue::gain, number_range);
  if (number_fails(shape.gain_end, 0.0, max_cue_gain))
    return fail(keys::cue::gain_end, number_range);
  if (number_fails(shape.pulse_hz, 0.0, max_cue_pulse_hz))
    return fail(keys::cue::pulse_hz, number_range);
  if (time_fails(shape.attack, milliseconds::zero(), max_cue_edge))
    return fail(keys::cue::attack_ms, integer_range);
  if (time_fails(shape.release, milliseconds::zero(), max_cue_edge))
    return fail(keys::cue::release_ms, integer_range);
  return validate_extensions(cue.extra_fields, ProfileObject::cue, path, 5, profile_schema_version);
}

} // namespace

bool read_cues(const Value &cooldown, const std::string &path, json::Reader &fields,
               std::vector<CueDefinition> &out) {
  const auto *values = fields.array(cooldown, keys::cooldown::cues, path, json::Required::no);
  if (values == nullptr) return fields.ok();
  out.reserve(values->size());
  return fields.each(*values, path + ".cues", [&](const Value &value, const std::string &item) {
    CueDefinition cue;
    if (read_cue(value, item, fields, cue)) out.push_back(std::move(cue));
  });
}

Value serialize_cues(const std::vector<CueDefinition> &cues) {
  Value::Array result;
  result.reserve(cues.size());
  for (const auto &cue : cues) result.push_back(serialize_cue(cue));
  return Value(std::move(result));
}

std::optional<ProfileError> validate_cues(const std::vector<CueDefinition> &cues,
                                          const std::string &cooldown_path) {
  const auto path = cooldown_path + ".cues";
  if (cues.size() > max_cooldown_cues)
    return ProfileError{path, "at most 8 sound cues are allowed"};
  for (std::size_t index{}; index < cues.size(); ++index)
    if (auto error = validate_cue(cues[index], path + "[" + std::to_string(index) + "]"))
      return error;
  return std::nullopt;
}

} // namespace detail
} // namespace layerc::core
