// Rendered cue audio: placed to the frame, without steps, always in range.

#include "cue_test_cases.hpp"
#include "cue_test_support.hpp"

#include "layerc/core/cue_synth.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace layerc::test {
namespace {
using namespace layerc::core;
using namespace std::chrono_literals;

constexpr std::uint32_t rate = 48'000;
constexpr std::size_t block = 480;
constexpr TimePoint zero{};

TimePoint time_of(const std::size_t frame) {
  return zero + std::chrono::duration_cast<TimePoint::duration>(
                    std::chrono::duration<double>(static_cast<double>(frame) / rate));
}

struct Output {
  CueMixer mixer{rate};
  std::vector<float> frames{};

  void render(const Milliseconds time) {
    const auto until = frames.size() + static_cast<std::size_t>(time.count()) * rate / 1'000;
    while (frames.size() < until) {
      const auto first = frames.size();
      const auto count = std::min(block, until - first);
      frames.resize(first + count);
      mixer.render(std::span(frames).subspan(first, count), time_of(first));
    }
  }
  [[nodiscard]] float largest_step() const {
    float result = frames.empty() ? 0.0F : std::abs(frames.front());
    for (std::size_t i = 1; i < frames.size(); ++i)
      result = std::max(result, std::abs(frames[i] - frames[i - 1]));
    return result;
  }
  [[nodiscard]] float peak(const std::size_t from, const std::size_t to) const {
    float result{};
    for (auto i = from; i < std::min(to, frames.size()); ++i)
      result = std::max(result, std::abs(frames[i]));
    return result;
  }
  [[nodiscard]] std::size_t first_sound() const {
    return static_cast<std::size_t>(
        std::ranges::find_if(frames, [](const float f) { return f != 0.0F; }) - frames.begin());
  }
  // One past the last frame that is not silent.
  [[nodiscard]] std::size_t last_sound() const {
    auto i = frames.size();
    while (i > 0 && frames[i - 1] == 0.0F) --i;
    return i;
  }
};

CueStart fixed(const CueVoiceId id, const TimePoint start, const Milliseconds length,
               CueShape shape = {}) {
  return {
      .voice = id, .shape = shape, .start = start, .latest_start = start + 1s, .length = length};
}

CueStart sustained(const CueVoiceId id, const TimePoint start, const TimePoint anchor,
                   CueShape shape = {}) {
  return {.voice = id, .shape = shape, .start = start, .latest_start = anchor, .anchor = anchor};
}

// The steepest a full-gain sine of this pitch gets, with room for its edges.
float sine_step(const double pitch) {
  return static_cast<float>(0.5 * 2.0 * std::numbers::pi * pitch / rate + 0.5 * 1.5 / (3 * 48));
}

std::size_t crossings(const std::vector<float> &frames, const std::size_t from,
                      const std::size_t to) {
  std::size_t result{};
  for (auto i = from + 1; i < to; ++i) result += frames[i - 1] < 0.0F && frames[i] >= 0.0F;
  return result;
}

} // namespace

void cue_synth_edges_have_no_steps() {
  // Asking for no edges at all still gets the 3 ms ones.
  for (const double pitch : {60.0, 440.0, 1'234.0}) {
    CueShape shape;
    shape.pitch_hz = shape.pitch_end_hz = pitch;
    shape.attack = shape.release = 0ms;
    for (const auto length : {20ms, 37ms, 101ms}) {
      Output out;
      (void)out.mixer.start(fixed(1, zero + 3ms, length, shape));
      out.render(300ms);
      expect(out.largest_step() <= sine_step(pitch), "a tone starts and ends without a step");
      expect(out.mixer.idle() && out.frames.back() == 0.0F, "and ends in silence");
      expect(out.peak(0, out.frames.size()) > 0.4F, "and is audible in between");
    }
  }
  // A sounding level is irrelevant for noise and squares; their edges are not.
  for (const auto sound : {CueSound::noise, CueSound::square, CueSound::triangle}) {
    CueShape shape;
    shape.sound = sound;
    shape.attack = shape.release = 0ms;
    Output out;
    (void)out.mixer.start(fixed(1, zero, 50ms, shape));
    out.render(100ms);
    const auto last = out.last_sound();
    expect(out.peak(0, 6) < 0.01F && out.peak(last - 6, last) < 0.01F,
           "every sound fades in and out");
  }
}

// An output is large, so cases with several are split to bound the stack of
// each function under /analyze (C6262).
void cue_synth_places_starts_and_anchors_by_frame() {
  Output out;
  CueShape shape;
  shape.release = 10ms;
  (void)out.mixer.start(sustained(1, time_of(700), time_of(5'000), shape));
  out.render(200ms);
  // The first frame of a sine is zero, and so is the start of its edge.
  expect(out.first_sound() >= 700 && out.first_sound() <= 703, "a voice starts at its frame");
  expect(out.last_sound() <= 5'000 + 482 && out.last_sound() >= 5'000 + 440 && out.mixer.idle(),
         "a sustained voice releases at its anchor without being told");
}

void cue_synth_ends_fixed_voices_by_length() {
  CueShape shape;
  shape.release = 10ms;
  Output length;
  (void)length.mixer.start(fixed(1, zero, 100ms, shape));
  length.render(200ms);
  expect(length.last_sound() <= 4'800 + 482 && length.last_sound() >= 4'800 + 440,
         "a fixed voice releases after its length");

  Output bare;
  auto tone = fixed(1, zero, 1ms, shape);
  tone.length.reset();
  (void)bare.mixer.start(tone);
  bare.render(400ms);
  expect(bare.last_sound() <= 9'600 + 482 && bare.last_sound() >= 9'600 + 440,
         "a built-in sound without length or anchor plays 200 ms");
}

void cue_synth_ramps_pitch_and_gain() {
  CueShape rising;
  rising.pitch_hz = 400.0;
  rising.pitch_end_hz = 800.0;
  rising.gain = 0.0;
  Output out;
  (void)out.mixer.start(sustained(1, zero, zero + 1s, rising));
  out.render(1s);
  const auto early = crossings(out.frames, 4'800, 9'600);
  const auto late = crossings(out.frames, 38'400, 43'200);
  expect(early >= 45 && early <= 47 && late >= 73 && late <= 75, "the pitch ramps in a line");
  expect(out.peak(4'800, 5'280) < 0.07F && out.peak(43'200, 43'680) > 0.42F, "so does the gain");

  Output joined;
  (void)joined.mixer.start(sustained(1, zero - 500ms, zero + 500ms, rising));
  joined.render(500ms);
  const auto middle = crossings(joined.frames, 4'800, 9'600);
  expect(middle >= 65 && middle <= 67, "a tone joined late is where it would have been");
  expect(joined.largest_step() <= sine_step(800.0), "and joins without a step");
}

void cue_synth_pulses_without_steps() {
  CueShape beeping;
  beeping.pulse_hz = 10.0;
  // Not a whole number of turns per pulse, so it switches away from zero.
  beeping.pitch_hz = beeping.pitch_end_hz = 1'003.0;
  Output beeps;
  (void)beeps.mixer.start(fixed(1, zero, 1s, beeping));
  beeps.render(1s);
  expect(beeps.peak(1'000, 2'000) > 0.45F && beeps.peak(2'700, 4'700) == 0.0F &&
             beeps.peak(5'800, 6'800) > 0.45F,
         "pulses switch on and off");
  expect(beeps.largest_step() <= sine_step(1'003.0), "without steps");
}

void cue_synth_retargets_and_stops_without_a_step() {
  Output out;
  (void)out.mixer.start(sustained(1, zero, zero + 1s));
  out.render(100ms);
  out.mixer.retarget({.voice = 1, .start = zero - 800ms, .anchor = zero + 200ms});
  out.mixer.retarget({.voice = 9, .start = zero, .anchor = zero});
  out.render(200ms);
  expect(out.mixer.idle() && out.last_sound() <= 9'600 + 1'442 && out.last_sound() > 9'600,
         "a retargeted voice ends at its new anchor");
  (void)out.mixer.start(sustained(2, zero + 300ms, zero + 2s));
  out.render(100ms);
  out.mixer.stop(2);
  out.mixer.stop(2);
  (void)out.mixer.start(fixed(3, zero + 1s, 100ms));
  out.mixer.stop(3);
  out.render(100ms);
  expect(out.mixer.idle(), "stop ends a sounding voice and drops a waiting one");
  (void)out.mixer.start(fixed(4, zero + 500ms, 500ms));
  out.render(100ms);
  out.mixer.set_volume(0.0);
  out.render(100ms);
  expect(out.frames.back() == 0.0F, "volume 0 is silence");
  out.mixer.set_volume(1.0);
  out.mixer.release_all();
  out.render(100ms);
  expect(out.mixer.idle() && out.largest_step() <= sine_step(880.0), "none of it makes a step");
}

void cue_synth_makes_room_from_fixed_voices_first() {
  Output out;
  // Mostly sustained and older; the two fixed ones came last.
  CueShape shape;
  shape.gain = shape.gain_end = 5.0;
  for (CueVoiceId id = 1; id <= max_cue_voices; ++id)
    expect(out.mixer.start(id <= 14 ? sustained(id, zero, zero + 2s, shape)
                                    : fixed(id, zero, 2s, shape)),
           "sixteen voices fit");
  out.render(10ms);
  expect(out.mixer.active_voices() == max_cue_voices, "sixteen voices sound");
  for (CueVoiceId id = 17; id <= 19; ++id)
    expect(out.mixer.start(sustained(id, zero, zero + 2s, shape)), "a newer voice gets room");
  out.render(10ms);
  expect(out.mixer.active_voices() == max_cue_voices, "never more than sixteen after the fade");
  // 15, 16 and 1 are gone: ending all others must leave silence.
  for (CueVoiceId id = 2; id <= 19; ++id)
    if (id != 15 && id != 16) out.mixer.stop(id);
  out.render(100ms);
  expect(out.mixer.idle(), "fixed voices went first, then the oldest sustained one");

  // More starts in one block than there are slots to fade in.
  for (CueVoiceId id = 1; id <= 16; ++id) (void)out.mixer.start(fixed(id, zero, 2s, shape));
  out.render(10ms);
  std::size_t refused{};
  for (CueVoiceId id = 101; id <= 140; ++id)
    refused += out.mixer.start(fixed(id, zero + 120ms, 100ms, shape)) ? 0U : 1U;
  out.render(10ms);
  expect(out.mixer.active_voices() == max_cue_voices && refused == 0,
         "a burst replaces its own waiting starts");
}

void cue_synth_keeps_the_mix_in_range() {
  for (const auto sound : {CueSound::sine, CueSound::square, CueSound::noise}) {
    CueShape shape;
    shape.sound = sound;
    Output out;
    for (CueVoiceId id = 1; id <= max_cue_voices; ++id)
      (void)out.mixer.start(sustained(id, zero, zero + 200ms, shape));
    out.render(300ms);
    const bool in_range = std::ranges::all_of(
        out.frames, [](const float f) { return std::isfinite(f) && std::abs(f) <= 1.0F; });
    expect(in_range && out.peak(0, out.frames.size()) > 0.9F, "sixteen loud voices stay in range");
  }
  Output one;
  (void)one.mixer.start(fixed(1, zero, 100ms));
  one.render(100ms);
  const auto peak = one.peak(1'000, 4'000);
  expect(peak > 0.49F && peak < 0.51F, "a single voice is not limited");
}

namespace {

// 100 ms of 441 Hz at its own rate, ending abruptly at full level.
std::vector<std::int16_t> file_samples() {
  std::vector<std::int16_t> samples(4'410);
  for (std::size_t i{}; i < samples.size(); ++i)
    samples[i] = static_cast<std::int16_t>(
        32'000.0 * std::cos(2.0 * std::numbers::pi * 441.0 * static_cast<double>(i) / 44'100.0));
  return samples;
}

CueShape file_shape() {
  CueShape shape;
  shape.sound = CueSound::file;
  return shape;
}

auto whole_file() {
  auto command = fixed(1, zero, 20ms, file_shape());
  command.length.reset();
  return command;
}

} // namespace

void cue_synth_plays_decoded_files() {
  const auto samples = file_samples();
  const CueSamples decoded{.frames = samples, .sample_rate = 44'100};
  const auto command = whole_file();
  Output whole;
  (void)whole.mixer.start(command, decoded);
  whole.render(300ms);
  const auto turns = crossings(whole.frames, 480, 2'880);
  expect(turns >= 21 && turns <= 23, "a file keeps its pitch at another rate");
  expect(whole.last_sound() > 4'600 && whole.last_sound() <= 4'802 && whole.mixer.idle(),
         "it plays once and does not loop");
  expect(whole.largest_step() <= sine_step(441.0), "and its end has no step");

  Output missing;
  (void)missing.mixer.start(command);
  missing.render(300ms);
  const auto sine = crossings(missing.frames, 480, 5'280);
  expect(sine >= 87 && sine <= 89, "a missing file plays the sine instead");
}

void cue_synth_cuts_files_at_their_anchor() {
  const auto samples = file_samples();
  const CueSamples decoded{.frames = samples, .sample_rate = 44'100};
  const auto shape = file_shape();
  Output cut;
  (void)cut.mixer.start(sustained(1, zero, zero + 50ms, shape), decoded);
  cut.render(200ms);
  expect(cut.last_sound() <= 2'400 + 1'442 && cut.last_sound() > 2'400, "an anchor cuts it");
  Output shorter;
  (void)shorter.mixer.start(sustained(1, zero, zero + 1s, shape), decoded);
  shorter.render(300ms);
  expect(shorter.last_sound() <= 4'802 && shorter.mixer.idle(), "before an anchor it plays once");
}

void cue_synth_plays_tiny_files_without_a_step() {
  const auto samples = file_samples();
  const auto command = whole_file();
  for (const std::size_t size : {std::size_t{1}, std::size_t{40}}) {
    Output tiny;
    (void)tiny.mixer.start(command,
                           {.frames = std::span(samples).first(size), .sample_rate = 44'100});
    tiny.render(100ms);
    expect(tiny.mixer.idle() && tiny.largest_step() <= sine_step(441.0),
           "a file shorter than its edges has no step either");
  }
}

void cue_synth_drops_late_starts() {
  Output out;
  out.render(500ms);
  auto late = fixed(1, zero + 100ms, 50ms);
  late.latest_start = zero + 350ms;
  (void)out.mixer.start(late);
  (void)out.mixer.start(sustained(2, zero + 100ms, zero + 400ms));
  out.render(100ms);
  expect(out.mixer.idle() && out.peak(0, out.frames.size()) == 0.0F,
         "a start past its limit or anchor is dropped");
  (void)out.mixer.start(fixed(3, zero + 100ms, 50ms));
  out.render(200ms);
  expect(out.peak(0, out.frames.size()) > 0.4F && out.mixer.idle(),
         "one within its limit plays its whole length");
}

} // namespace layerc::test
