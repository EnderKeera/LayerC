#include "layerc/core/cue_sound.hpp"
#include "layerc/core/hash.hpp"
#include "layerc/platform/profile_cue_sounds.hpp"
#include "test_support.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

namespace {
using namespace layerc;
using test::expect;

void canonical_wav_round_trip() {
  for (const auto rate : {44'100U, 48'000U}) {
    const core::CueClip clip{rate, {-32768, -1, 0, 1, 32767}};
    auto bytes = core::encode_cue_wav(clip);
    expect(core::read_canonical_cue_wav(bytes) == clip, "canonical PCM preserves signed samples");
    for (std::size_t n = 0; n < bytes.size(); ++n)
      expect(!core::read_canonical_cue_wav(std::span{bytes}.first(n)), "reject truncated WAV");
    bytes[0] = std::byte{};
    expect(std::holds_alternative<core::CueSoundError>(core::decode_cue_wav(bytes)),
           "reject a missing RIFF signature");
  }
}

void sounds_are_verified_before_use() {
  test::TempDirectory root("cue-storage");
  const auto path = root.path() / "game.json";
  const auto source = root.path() / "sample.wav";
  const core::CueClip clip{48'000, {2, -3, 7, 8}};
  const auto bytes = core::encode_cue_wav(clip);
  const std::string_view contents{reinterpret_cast<const char *>(bytes.data()), bytes.size()};
  expect(test::write_file(source, contents), "write the chosen file");
  const auto imported = platform::import_cue_sound(source);
  const auto *sound = std::get_if<platform::EncodedCueSound>(&imported);
  expect(sound && sound->bytes == bytes && sound->asset == core::sha256(bytes),
         "import names the canonical bytes by digest");
  if (!sound) return;
  core::GameProfile profile;
  core::CueDefinition cue;
  cue.shape.sound = core::CueSound::file;
  cue.asset = sound->asset;
  profile.cooldowns.emplace_back().cues = {cue, cue};
  std::array owned{*sound, *sound};
  const auto draft = platform::load_profile_cue_sounds(path, profile, owned);
  expect(draft.sounds.size() == 1 && draft.find(sound->asset) && *draft.find(sound->asset) == clip,
         "two cues share one draft sound");
  expect(platform::load_profile_cue_sounds(path, profile).faults.size() == 1,
         "import alone does not save a file");
  std::vector<platform::ProfileFileMutation> plan;
  expect(platform::plan_profile_cue_sounds(path, owned, plan).ok() && plan.size() == 1,
         "plan one transaction entry per sound");
  if (plan.empty()) return;
  expect(test::write_file(plan.front().target, contents), "supply the stored sound");
  expect(platform::load_profile_cue_sounds(path, profile).sounds.size() == 1,
         "load a verified clip from storage");
  owned.front().bytes.back() ^= std::byte{1};
  expect(!platform::plan_profile_cue_sounds(path, owned, plan), "refuse changed bytes on save");
  expect(platform::load_profile_cue_sounds(path, profile, owned).faults.size() == 1,
         "a corrupt draft cannot silently fall back to disk");
  expect(test::write_file(plan.front().target, "corrupt"), "damage the stored file");
  expect(platform::load_profile_cue_sounds(path, profile).faults.size() == 1,
         "reject damaged stored audio");
}

// A WAV file with one format chunk and this many bytes of audio.
std::string wav_file(const std::uint16_t format, const std::uint16_t channels,
                     const std::uint32_t rate, const std::uint16_t bits, const std::size_t bytes) {
  std::string out = "RIFF....WAVEfmt ";
  const auto append = [&](const std::uint32_t value, const int width) {
    for (int index = 0; index < width; ++index)
      out += static_cast<char>((value >> (8 * index)) & 0xFFU);
  };
  const std::uint32_t block = channels * bits / 8U;
  append(16, 4);
  append(format, 2);
  append(channels, 2);
  append(rate, 4);
  append(rate * block, 4);
  append(block, 2);
  append(bits, 2);
  out += "data";
  append(static_cast<std::uint32_t>(bytes), 4);
  out.append(bytes, '\0');
  return out;
}

void import_errors_are_sentences_with_a_fix() {
  const test::TempDirectory root("cue-import");
  const auto path = root.path() / "sample.wav";
  const auto text = [&](const std::string_view contents) -> std::string {
    if (!expect(test::write_file(path, contents), "write the chosen file")) return {};
    const auto result = platform::import_cue_sound(path);
    const auto *error = std::get_if<core::CueSoundError>(&result);
    return error ? core::cue_sound_error_text(*error) : "imported";
  };
  const auto cut = wav_file(1, 1, 48'000, 16, 96);
  const std::array cases{
      std::pair{std::string("just some notes, not audio"),
                "the file is not a WAV file. Choose a file saved as WAV."},
      std::pair{wav_file(1, 1, 48'000, 8, 96), "this WAV format is not supported. Save it as "
                                               "16-bit, 24-bit or 32-bit float."},
      std::pair{wav_file(1, 9, 48'000, 16, 180),
                "the WAV file does not have 1 to 8 channels. Save it as mono or stereo."},
      std::pair{wav_file(1, 1, 22'050, 16, 96), "the WAV file does not use a 44.1 kHz or 48 kHz "
                                                "sample rate. Save it at 44.1 kHz or 48 kHz."},
      std::pair{wav_file(1, 1, 48'000, 16, 480'002),
                "the sound is longer than 5 seconds. Choose or export a shorter sound."},
      std::pair{wav_file(1, 1, 48'000, 16, 0),
                "the WAV file contains no audio. Choose another WAV file."},
      std::pair{cut.substr(0, cut.size() - 10), "the WAV file is cut off or damaged. Export it "
                                                "again, or choose another WAV file."},
  };
  for (const auto &[contents, expected] : cases) {
    const auto actual = text(contents);
    expect(actual == "Could not use this sound because " + std::string(expected), actual);
  }
  expect(text(wav_file(1, 2, 44'100, 24, 600)) == "imported", "a good file has no error");
  std::filesystem::remove(path);
  const auto gone = platform::import_cue_sound(path);
  const auto *error = std::get_if<core::CueSoundError>(&gone);
  expect(error && core::cue_sound_error_text(*error) ==
                      "Could not use this sound because the WAV file is missing or not a regular "
                      "file. Choose another WAV file.",
         "a file that went away asks for another one");
}
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(import_errors_are_sentences_with_a_fix),
                 LAYERC_TEST_CASE(canonical_wav_round_trip),
                 LAYERC_TEST_CASE(sounds_are_verified_before_use))
