// Manual check of the real audio device. It makes sound, so it is no CTest.
// It plays four short cues, waits for the device to be released and plays one
// more, and prints this process's private bytes closed, open and after closing.
//
//   layerc_audio_smoke [volume percent, default 70]
//
// Exit codes: 0 fine, 1 a step failed, 2 this build or system has no audio.

#include "layerc/audio/cue_player.hpp"

#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <fstream>
#include <string>
#endif

namespace {

using namespace layerc;
using namespace std::chrono_literals;

[[nodiscard]] std::uint64_t private_bytes() {
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS_EX counters{};
  counters.cb = sizeof(counters);
  if (!K32GetProcessMemoryInfo(GetCurrentProcess(),
                               reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
                               sizeof(counters)))
    return 0;
  return counters.PrivateUsage;
#else
  std::ifstream rollup("/proc/self/smaps_rollup");
  std::uint64_t total{};
  for (std::string line; std::getline(rollup, line);) {
    unsigned long long kilobytes{};
    if (std::sscanf(line.c_str(), "Private_Clean: %llu", &kilobytes) == 1 ||
        std::sscanf(line.c_str(), "Private_Dirty: %llu", &kilobytes) == 1)
      total += kilobytes * 1024U;
  }
  return total;
#endif
}

[[nodiscard]] const char *name_of(const audio::AudioState state) {
  switch (state) {
  case audio::AudioState::closed:
    return "closed";
  case audio::AudioState::opening:
    return "opening";
  case audio::AudioState::open:
    return "open";
  case audio::AudioState::fault:
    return "fault";
  case audio::AudioState::unavailable:
    return "unavailable";
  }
  return "?";
}

void report(const char *const step, const audio::CuePlayer &player) {
  const auto status = player.status();
  std::printf("%-12s state=%s reason=%s dropped=%llu private_kib=%llu\n", step,
              name_of(status.state), status.reason.empty() ? "-" : status.reason.c_str(),
              static_cast<unsigned long long>(status.dropped),
              static_cast<unsigned long long>(private_bytes() / 1024U));
  std::fflush(stdout);
}

// How long the player took to reach the state.
[[nodiscard]] std::optional<std::chrono::milliseconds>
wait_for(const audio::CuePlayer &player, const audio::AudioState state,
         const std::chrono::milliseconds limit) {
  const auto begin = core::MonotonicClock::now();
  for (;;) {
    const auto waited =
        std::chrono::duration_cast<std::chrono::milliseconds>(core::MonotonicClock::now() - begin);
    if (player.status().state == state) return waited;
    if (waited > limit) return std::nullopt;
    std::this_thread::sleep_for(5ms);
  }
}

[[nodiscard]] core::CueStart cue(const core::CueVoiceId voice, const core::CueSound sound,
                                 const double pitch, const core::TimePoint start) {
  core::CueStart command;
  command.voice = voice;
  command.shape.sound = sound;
  command.shape.pitch_hz = command.shape.pitch_end_hz = pitch;
  command.start = start;
  command.latest_start = start + 1s;
  command.length = 150ms;
  return command;
}

// A falling chirp, standing in for a user's file.
[[nodiscard]] audio::CuePlayer::Clip chirp() {
  auto clip = std::make_shared<core::CueClip>();
  clip->sample_rate = 44'100;
  double phase{};
  for (std::size_t frame{}; frame < 13'230; ++frame) {
    const double progress = static_cast<double>(frame) / 13'230.0;
    phase += (1'200.0 - 800.0 * progress) / 44'100.0;
    clip->frames.push_back(static_cast<std::int16_t>(
        std::lround(12'000.0 * (1.0 - progress) * std::sin(phase * 6.283185307179586))));
  }
  return clip;
}

} // namespace

int main(const int argc, char **const argv) {
  std::uint32_t volume = 70;
  if (argc > 1) {
    const auto *const end = argv[1] + std::strlen(argv[1]);
    if (std::from_chars(argv[1], end, volume).ptr != end || volume == 0 || volume > 100) {
      std::fputs("usage: layerc_audio_smoke [volume 1-100]\n", stderr);
      return 1;
    }
  }
  audio::CuePlayer player;
  player.set_volume(volume, false);
  report("closed", player);
  if (player.status().state == audio::AudioState::unavailable) return 2;

  int failures{};
  const auto check = [&failures](const bool passed, const char *const what) {
    std::printf("%s: %s\n", passed ? "ok" : "FAILED", what);
    if (!passed) ++failures;
  };

  // Announced like a predictable cue, so the device opens ahead of it.
  const auto first = core::MonotonicClock::now() + 1'900ms;
  player.expect(first);
  const auto opened = wait_for(player, audio::AudioState::open, 3s);
  report("open", player);
  check(opened.has_value(), "the device streams within 3 s");
  if (opened) std::printf("opened after %lld ms\n", static_cast<long long>(opened->count()));

  core::CueUpdate update;
  update.starts.push_back(cue(1, core::CueSound::sine, 880.0, first));
  update.starts.push_back(cue(2, core::CueSound::triangle, 660.0, first + 300ms));
  auto rising = cue(3, core::CueSound::sine, 440.0, first + 600ms);
  rising.shape.pitch_end_hz = 880.0;
  rising.shape.gain = 20.0;
  rising.length.reset();
  rising.anchor = first + 1'600ms;
  update.starts.push_back(rising);
  auto file = cue(4, core::CueSound::file, 880.0, first + 1'900ms);
  file.length.reset();
  update.starts.push_back(file);
  player.apply(update, [clip = chirp()](const core::CueStart &) { return clip; });
  player.expect(std::nullopt);
  std::puts("listen: a beep, a softer beep, a rising tone of one second, a falling chirp");
  std::this_thread::sleep_until(first + 2'400ms);
  report("played", player);

  check(wait_for(player, audio::AudioState::closed, 8s).has_value(),
        "the device is released after the last cue");
  report("released", player);

  update.starts.assign(1, cue(5, core::CueSound::sine, 880.0, core::MonotonicClock::now()));
  update.starts.front().latest_start += 1s;
  player.apply(update);
  std::puts("listen: one more beep");
  check(wait_for(player, audio::AudioState::open, 3s).has_value(), "the device opens again");
  report("open again", player);
  check(wait_for(player, audio::AudioState::closed, 9s).has_value(),
        "the device is released again");
  report("released", player);

  check(player.status().dropped == 0, "no cue was dropped");
  const auto begin = core::MonotonicClock::now();
  check(player.shutdown(), "shutdown finished in time");
  std::printf("shutdown took %lld ms\n",
              static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                         core::MonotonicClock::now() - begin)
                                         .count()));
  return failures == 0 ? 0 : 1;
}
