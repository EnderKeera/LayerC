// Sound cues in profile JSON: optional, minimal when written, tolerant of a
// newer version's sounds and strict about types and ranges.

#include "cue_test_cases.hpp"
#include "cue_test_support.hpp"

#include "layerc/core/json.hpp"
#include "layerc/core/profile.hpp"

#include <cmath>
#include <functional>
#include <string_view>
#include <variant>

namespace layerc::test {
namespace {
using namespace layerc::core;
using namespace std::chrono_literals;

GameProfile base_profile() {
  GameProfile profile;
  profile.id = "fixture";
  profile.name = "Fixture";
  profile.game.executable_name = "fixture.exe";
  profile.cooldowns.push_back(cue_cooldown("ability", 5s));
  Panel panel;
  panel.id = panel.name = "main";
  panel.cooldown_ids = {"ability"};
  profile.panels.push_back(std::move(panel));
  InputBinding binding;
  binding.cooldown_id = "ability";
  binding.chord.tokens.push_back({InputDevice::keyboard, 69, 0});
  profile.bindings.push_back(std::move(binding));
  return profile;
}

// The fixture's JSON with `cues` as the cooldown's cues member.
std::string with_cues(const std::string_view cues) {
  auto source = serialize_profile_json(base_profile());
  const std::string_view key = "\"durationMs\"";
  source.insert(source.find(key), "\"cues\": " + std::string(cues) + ", ");
  return source;
}

std::string failing_path(const std::string_view cues) {
  const auto result = parse_profile_json(with_cues(cues));
  const auto *error = std::get_if<ProfileError>(&result);
  return error == nullptr ? std::string{} : error->path;
}

std::optional<GameProfile> parsed(const std::string_view source) {
  auto result = parse_profile_json(source);
  auto *profile = std::get_if<GameProfile>(&result);
  return profile == nullptr ? std::nullopt : std::optional(std::move(*profile));
}

const std::string digest(64, 'a');

} // namespace

void cue_json_round_trips_and_omits_defaults() {
  auto profile = base_profile();
  auto &cues = profile.cooldowns.front().cues;
  cues.push_back({});
  auto rising = cue_at(CueAnchor::ready, -500ms, std::nullopt, 400.0);
  rising.shape.pitch_end_hz = 900.5;
  rising.shape.release = 5ms;
  cues.push_back(rising);
  CueDefinition full;
  full.anchor = CueAnchor::triggered;
  full.offset = 250ms;
  full.length = 1200ms;
  full.shape = {.sound = CueSound::file,
                .pitch_hz = 100.0,
                .pitch_end_hz = 200.0,
                .gain = 10.0,
                .gain_end = 20.0,
                .pulse_hz = 4.0,
                .attack = 12ms,
                .release = 34ms};
  full.asset = digest;
  full.each_charge = true;
  full.extra_fields.emplace("later", json::Value(std::int64_t{7}));
  cues.push_back(full);
  cues.push_back(cue_at(CueAnchor::active_end, 0ms, std::nullopt));

  const auto source = serialize_profile_json(profile);
  const auto again = parsed(source);
  expect(again && *again == profile, "every cue field survives a round trip");
  expect(again && serialize_profile_json(*again) == source, "a second write is byte-identical");
  expect(profile_serialization_schema(profile) == legacy_profile_schema_version,
         "cues do not raise the profile schema");

  const auto root = std::get<json::Value>(json::parse(source));
  const auto &written = root.find("cooldowns")->as_array()[0].find("cues")->as_array();
  expect(written[0].as_object().empty(), "a default cue writes nothing");
  expect(written[1].as_object().size() == 4 && written[1].find("lengthMs") == nullptr &&
             written[1].find("gainEnd") == nullptr,
         "only values that differ are written, and never a default length");

  const auto steady = parsed(with_cues(R"([{"pitchHz": 300, "gain": 40}])"));
  expect(steady && steady->cooldowns[0].cues[0].shape.pitch_end_hz == 300.0 &&
             steady->cooldowns[0].cues[0].shape.gain_end == 40.0,
         "an absent end value means steady");
}

void cue_json_leaves_profiles_without_cues_unchanged() {
  // Written out in full: the bytes a build without cues produced.
  const std::string_view old =
      "      \"durationMs\": 5000,\r\n      \"id\": \"ability\",\r\n      \"maxCharges\": 1,\r\n"
      "      \"name\": \"ability\",\r\n      \"recovery\": \"single\",\r\n"
      "      \"retrigger\": \"ignore\"\r\n    }\r\n";
  const auto source = serialize_profile_json(base_profile());
  expect(source.find(old) != std::string::npos && source.find("cues") == std::string::npos,
         "a cooldown without cues keeps its exact bytes");
  const auto again = parsed(source);
  expect(again && serialize_profile_json(*again) == source, "and keeps them through a round trip");
  const auto empty = parsed(with_cues("[]"));
  expect(empty && serialize_profile_json(*empty) == source, "an empty list is written as none");
}

void cue_json_preserves_unknown_sounds_and_anchors() {
  const std::string_view cues =
      R"([{"sound": "choir", "offsetMs": 9999999, "voices": [1, 2]}, {"anchor": "halfway"}, {}])";
  const auto profile = parsed(with_cues(cues));
  expect(profile.has_value(), "a newer sound or anchor does not make a profile unloadable");
  if (!profile) return;
  const auto source = serialize_profile_json(*profile);
  const auto root = std::get<json::Value>(json::parse(source));
  expect(*root.find("cooldowns")->as_array()[0].find("cues") ==
             std::get<json::Value>(json::parse(cues)),
         "an unknown cue is written back as it was");
  const auto reported = unplayable_cues(*profile);
  expect(reported.size() == 2 && reported[0].path == "$.cooldowns[0].cues[0]" &&
             reported[1].path == "$.cooldowns[0].cues[1]",
         "unknown cues are reported");

  CueTracker tracker(profile->cooldowns);
  CooldownEngine engine(profile->cooldowns);
  const TimePoint start{};
  (void)tracker.update(engine.snapshot(start), engine.revision(), start, true);
  (void)engine.trigger("ability", start);
  const auto &update =
      tracker.update(engine.snapshot(start + 5s), engine.revision(), start + 5s, true);
  expect(update.starts.size() == 1 && update.starts[0].cue == 2, "unknown cues stay silent");

  const auto files = parsed(with_cues(R"([{"sound": "file"}, {"sound": "file", "asset": "../x"},
                                          {"sound": "file", "asset": ")" +
                                      digest + "\"}]"));
  expect(files && unplayable_cues(*files).size() == 2 &&
             cue_asset(files->cooldowns[0].cues[1]).empty() &&
             cue_asset(files->cooldowns[0].cues[2]) == digest,
         "a file cue without a usable digest loads, is reported, and names no file");
}

void cue_json_rejects_malformed_cues() {
  const std::string at = "$.cooldowns[0].cues";
  expect(failing_path("{}") == at, "cues must be an array");
  expect(failing_path("null") == at, "cues must not be null");
  expect(failing_path("[5]") == at + "[0]", "a cue must be an object");
  expect(failing_path(R"([{}, {"sound": 5}])") == at + "[1].sound", "a sound must be a string");
  expect(failing_path(R"([{"sound": "choir", "anchor": 1}])") == at + "[0].anchor",
         "an anchor must be a string even beside an unknown sound");
  expect(failing_path(R"([{"offsetMs": "1"}])") == at + "[0].offsetMs", "an offset is a number");
  expect(failing_path(R"([{"lengthMs": null}])") == at + "[0].lengthMs", "a length is a number");
  expect(failing_path(R"([{"lengthMs": 100.5}])") == at + "[0].lengthMs", "times are whole");
  expect(failing_path(R"([{"pitchHz": true}])") == at + "[0].pitchHz", "a pitch is a number");
  expect(failing_path(R"([{"eachCharge": 1}])") == at + "[0].eachCharge", "eachCharge is a flag");
  expect(failing_path(R"([{"asset": 1}])") == at + "[0].asset", "an asset is a string");
  expect(failing_path(R"([{"offsetMs": 1}])") == at + "[0].offsetMs", "ready cannot start late");
  expect(failing_path("[{},{},{},{},{},{},{},{},{}]") == at, "nine cues are too many");
  expect(failing_path("[{},{},{},{},{},{},{},{}]").empty(), "eight cues are allowed");
}

void cue_validation_bounds_every_field() {
  struct Bound {
    std::string_view field;
    std::function<void(CueDefinition &)> good, bad;
  };
  const auto shape = [](auto member, auto value) {
    return [=](CueDefinition &cue) { cue.shape.*member = value; };
  };
  const auto offset = [](const CueAnchor anchor, const Milliseconds value) {
    return [=](CueDefinition &cue) {
      cue.anchor = anchor;
      cue.offset = value;
    };
  };
  const auto length = [](const Milliseconds value) {
    return [=](CueDefinition &cue) { cue.length = value; };
  };
  const std::vector<Bound> bounds{
      {"offsetMs", offset(CueAnchor::ready, -600'000ms), offset(CueAnchor::ready, -600'001ms)},
      {"offsetMs", offset(CueAnchor::ready, 0ms), offset(CueAnchor::ready, 1ms)},
      {"offsetMs", offset(CueAnchor::active_end, -1ms), offset(CueAnchor::active_end, 1ms)},
      {"offsetMs", offset(CueAnchor::triggered, 600'000ms),
       offset(CueAnchor::triggered, 600'001ms)},
      {"offsetMs", offset(CueAnchor::triggered, 0ms), offset(CueAnchor::triggered, -1ms)},
      {"lengthMs", length(20ms), length(19ms)},
      {"lengthMs", length(5'000ms), length(5'001ms)},
      {"pitchHz", shape(&CueShape::pitch_hz, 60.0), shape(&CueShape::pitch_hz, 59.9)},
      {"pitchHz", shape(&CueShape::pitch_hz, 8'000.0), shape(&CueShape::pitch_hz, 8'000.1)},
      {"pitchEndHz", shape(&CueShape::pitch_end_hz, 60.0), shape(&CueShape::pitch_end_hz, 0.0)},
      {"gain", shape(&CueShape::gain, 0.0), shape(&CueShape::gain, -0.1)},
      {"gainEnd", shape(&CueShape::gain_end, 100.0), shape(&CueShape::gain_end, 100.1)},
      {"gain", shape(&CueShape::gain, 1.0), shape(&CueShape::gain, std::nan(""))},
      {"pulseHz", shape(&CueShape::pulse_hz, 30.0), shape(&CueShape::pulse_hz, 30.1)},
      {"attackMs", shape(&CueShape::attack, 0ms), shape(&CueShape::attack, -1ms)},
      {"releaseMs", shape(&CueShape::release, 2'000ms), shape(&CueShape::release, 2'001ms)},
  };
  for (const auto &bound : bounds) {
    auto profile = base_profile();
    auto &cue = profile.cooldowns.front().cues.emplace_back();
    bound.good(cue);
    expect(!validate_profile(profile), std::string(bound.field) + " accepts its limit");
    bound.bad(cue);
    const auto error = validate_profile(profile);
    expect(error && error->path == "$.cooldowns[0].cues[0]." + std::string(bound.field),
           std::string(bound.field) + " refuses a value past its limit");
  }

  auto profile = base_profile();
  auto &cue = profile.cooldowns.front().cues.emplace_back();
  cue.extra_fields.emplace("gain", json::Value(std::int64_t{1}));
  expect(validate_profile(profile).has_value(), "an extension cannot shadow a cue field");
  cue = {};
  cue.unsupported = json::Value(json::Value::Object{});
  expect(validate_profile(profile).has_value(), "a known cue cannot pose as an unknown one");
}

} // namespace layerc::test
