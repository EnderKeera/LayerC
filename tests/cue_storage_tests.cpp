#include "layerc/core/cue_sound.hpp"
#include "layerc/core/hash.hpp"
#include "layerc/platform/profile_cue_sounds.hpp"
#include "test_support.hpp"

#include <array>
#include <string_view>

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
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(canonical_wav_round_trip),
                 LAYERC_TEST_CASE(sounds_are_verified_before_use))
