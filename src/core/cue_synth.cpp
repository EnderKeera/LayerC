#include "layerc/core/cue_synth.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

namespace layerc::core {
namespace {

// One voice at full gain, before the limiter. Leaves room for a second one.
constexpr double voice_amplitude = 0.5;
// The mix is linear up to here and bends smoothly towards 1 above it.
constexpr double limiter_knee = 0.8;

[[nodiscard]] double soft_limit(const double value) noexcept {
  const auto size = std::abs(value);
  if (size <= limiter_knee) return value;
  constexpr double room = 1.0 - limiter_knee;
  return std::copysign(limiter_knee + room * std::tanh((size - limiter_knee) / room), value);
}

[[nodiscard]] double toward(const double value, const double target, const double step) noexcept {
  return value < target ? std::min(target, value + step) : std::max(target, value - step);
}

// An edge that starts and ends level instead of with a corner.
[[nodiscard]] double smooth(const double edge) noexcept { return edge * edge * (3.0 - 2.0 * edge); }

// Rounds a square's step over the frames beside it, which removes most of the
// aliasing a bare step has.
[[nodiscard]] double step_correction(const double turn, const double increment) noexcept {
  if (turn < increment) {
    const auto x = turn / increment;
    return x + x - x * x - 1.0;
  }
  if (turn > 1.0 - increment) {
    const auto x = (turn - 1.0) / increment;
    return x * x + x + x + 1.0;
  }
  return 0.0;
}

} // namespace

CueMixer::CueMixer(const std::uint32_t sample_rate) noexcept
    : rate_(std::max(8'000.0, static_cast<double>(sample_rate))),
      slew_(1'000.0 / (static_cast<double>(min_cue_fade.count()) * rate_)) {}

std::uint64_t CueMixer::frames_in(const Milliseconds time) const noexcept {
  return static_cast<std::uint64_t>(
      std::ceil(static_cast<double>(std::max<std::int64_t>(0, time.count())) * rate_ / 1'000.0));
}

double CueMixer::frames_until(const TimePoint time, const TimePoint first) const noexcept {
  return std::chrono::duration<double>(time - first).count() * rate_;
}

CueMixer::Voice *CueMixer::find(const CueVoiceId voice) noexcept {
  const auto found = std::ranges::find_if(voices_, [&](const Voice &item) {
    return item.phase != Voice::Phase::empty && item.id == voice;
  });
  return found == voices_.end() ? nullptr : &*found;
}

CueMixer::Voice *CueMixer::make_room() noexcept {
  const auto counted = static_cast<std::size_t>(std::ranges::count_if(
      voices_, [](const Voice &v) { return v.phase != Voice::Phase::empty && !v.evicted; }));
  if (counted >= max_cue_voices) {
    // Already ending, then fixed length, then sustained; the oldest of each.
    const auto rank = [](const Voice &voice) {
      if (voice.phase == Voice::Phase::releasing) return 0;
      return voice.anchor ? 2 : 1;
    };
    Voice *victim = nullptr;
    for (auto &voice : voices_) {
      if (voice.phase == Voice::Phase::empty || voice.evicted) continue;
      if (victim == nullptr || rank(voice) < rank(*victim) ||
          (rank(voice) == rank(*victim) && voice.order < victim->order))
        victim = &voice;
    }
    if (victim == nullptr) return nullptr;
    // Without a slot to fade in, the newest start is the one to lose.
    if (std::ranges::none_of(
            voices_, [](const Voice &voice) { return voice.phase == Voice::Phase::empty; }) &&
        victim->phase != Voice::Phase::waiting)
      return nullptr;
    begin_release(*victim, min_cue_fade);
    victim->evicted = true;
  }
  const auto free = std::ranges::find(voices_, Voice::Phase::empty, &Voice::phase);
  return free == voices_.end() ? nullptr : &*free;
}

bool CueMixer::start(const CueStart &command, const CueSamples samples) noexcept {
  auto *voice = make_room();
  if (voice == nullptr) return false;
  *voice = {};
  voice->phase = Voice::Phase::waiting;
  voice->id = command.voice;
  voice->order = ++next_order_;
  voice->shape = command.shape;
  voice->start = command.start;
  voice->latest_start = command.latest_start;
  voice->anchor = command.anchor;
  voice->noise = 0x9E3779B9U ^ static_cast<std::uint32_t>(next_order_ * 0x01000193U);
  if (voice->noise == 0) voice->noise = 1;

  auto length = frames_in(command.length.value_or(default_cue_length));
  if (command.shape.sound == CueSound::file) {
    if (samples.frames.empty() || samples.sample_rate == 0) {
      voice->shape.sound = CueSound::sine;
    } else {
      voice->samples = samples;
      // The release has to fit in before the last frame, in the second half.
      const Milliseconds whole{
          static_cast<std::int64_t>(samples.frames.size() * 1'000U / samples.sample_rate)};
      voice->shape.release = std::min(command.shape.release, whole / 2);
      const auto fade = std::max(voice->shape.release, min_cue_fade);
      const auto until_fade = frames_in(whole - fade);
      length = command.length ? std::min(length, until_fade) : until_fade;
    }
  }
  voice->length = length;
  return true;
}

void CueMixer::retarget(const CueRetarget &command) noexcept {
  auto *voice = find(command.voice);
  if (voice == nullptr || !voice->anchor || voice->phase == Voice::Phase::releasing) return;
  voice->start = command.start;
  voice->anchor = command.anchor;
}

void CueMixer::stop(const CueVoiceId voice) noexcept {
  if (auto *found = find(voice)) begin_release(*found, found->shape.release);
}

void CueMixer::release_all() noexcept {
  for (auto &voice : voices_) begin_release(voice, voice.shape.release);
}

void CueMixer::set_volume(const double volume) noexcept {
  volume_target_ = std::isfinite(volume) ? std::clamp(volume, 0.0, 1.0) : 0.0;
  // Nothing sounds, so the next voice starts at the new volume.
  if (idle()) volume_ = volume_target_;
}

std::size_t CueMixer::active_voices() const noexcept {
  return static_cast<std::size_t>(std::ranges::count_if(
      voices_, [](const Voice &v) { return v.phase != Voice::Phase::empty; }));
}

bool CueMixer::uses(const CueSamples samples) const noexcept {
  return std::ranges::any_of(voices_, [&](const Voice &voice) {
    return voice.phase != Voice::Phase::empty && !voice.samples.frames.empty() &&
           voice.samples.frames.data() == samples.frames.data();
  });
}

void CueMixer::begin_release(Voice &voice, const Milliseconds fade) noexcept {
  if (voice.phase == Voice::Phase::empty) return;
  if (voice.phase == Voice::Phase::waiting) {
    // Never heard, so there is nothing to fade.
    voice.phase = Voice::Phase::empty;
    return;
  }
  const auto step = 1.0 / static_cast<double>(frames_in(std::max(fade, min_cue_fade)));
  voice.release_step =
      voice.phase == Voice::Phase::releasing ? std::max(voice.release_step, step) : step;
  voice.phase = Voice::Phase::releasing;
}

double CueMixer::oscillate(Voice &voice, const double pitch) const noexcept {
  const auto increment = std::clamp(pitch / rate_, 0.0, 0.45);
  const auto turn = voice.phase_turns;
  voice.phase_turns += increment;
  if (voice.phase_turns >= 1.0) voice.phase_turns -= 1.0;
  switch (voice.shape.sound) {
  case CueSound::triangle:
    // Starts at zero and rises, like the sine.
    return turn < 0.25 ? 4.0 * turn : turn < 0.75 ? 2.0 - 4.0 * turn : 4.0 * turn - 4.0;
  case CueSound::square: {
    const auto opposite = turn < 0.5 ? turn + 0.5 : turn - 0.5;
    return (turn < 0.5 ? 1.0 : -1.0) + step_correction(turn, increment) -
           step_correction(opposite, increment);
  }
  case CueSound::noise:
    voice.noise ^= voice.noise << 13U;
    voice.noise ^= voice.noise >> 17U;
    voice.noise ^= voice.noise << 5U;
    return static_cast<double>(voice.noise) / 2'147'483'648.0 - 1.0;
  case CueSound::sine:
  case CueSound::file:
    break;
  }
  return std::sin(2.0 * std::numbers::pi * turn);
}

double CueMixer::read_file(Voice &voice) const noexcept {
  const auto &frames = voice.samples.frames;
  const auto index = static_cast<std::size_t>(voice.sample_position);
  // Past the end the last value is held, so the release can fade it.
  if (index + 1 >= frames.size()) return static_cast<double>(frames.back()) / 32'768.0;
  const auto part = voice.sample_position - static_cast<double>(index);
  const double here = frames[index];
  const double next = frames[index + 1];
  voice.sample_position += static_cast<double>(voice.samples.sample_rate) / rate_;
  return (here + (next - here) * part) / 32'768.0;
}

void CueMixer::render_voice(Voice &voice, const std::span<float> frames,
                            const TimePoint first) noexcept {
  std::size_t frame{};
  if (voice.phase == Voice::Phase::waiting) {
    if (voice.latest_start < first || (voice.anchor && *voice.anchor <= first)) {
      voice.phase = Voice::Phase::empty;
      return;
    }
    const auto wait = std::ceil(frames_until(voice.start, first));
    if (wait >= static_cast<double>(frames.size())) return;
    frame = wait > 0.0 ? static_cast<std::size_t>(wait) : 0U;
    voice.phase = Voice::Phase::sounding;
  }

  const auto &shape = voice.shape;
  const auto attack_step =
      1.0 / static_cast<double>(frames_in(std::max(shape.attack, min_cue_fade)));
  // Where in the block a sustained voice reaches its anchor, and its ramp.
  const auto anchor_frame = voice.anchor ? std::ceil(frames_until(*voice.anchor, first)) : 0.0;
  const auto start_frame = voice.anchor ? frames_until(voice.start, first) : 0.0;
  const auto ramp_frames =
      voice.anchor ? frames_until(*voice.anchor, voice.start) : static_cast<double>(voice.length);

  for (; frame < frames.size(); ++frame) {
    const auto position =
        voice.anchor ? static_cast<double>(frame) - start_frame : static_cast<double>(voice.played);
    if (voice.phase == Voice::Phase::sounding &&
        (voice.anchor ? static_cast<double>(frame) >= anchor_frame ||
                            (voice.samples.sample_rate != 0 && voice.played >= voice.length)
                      : voice.played >= voice.length))
      begin_release(voice, shape.release);

    const auto ramp = ramp_frames > 0.0 ? std::clamp(position / ramp_frames, 0.0, 1.0) : 1.0;
    const auto gain = (shape.gain + (shape.gain_end - shape.gain) * ramp) / max_cue_gain;
    const auto target = voice.pulse_turns < 0.5 ? gain : 0.0;
    voice.level = voice.played == 0 ? target : toward(voice.level, target, slew_);
    if (shape.pulse_hz > 0.0) {
      voice.pulse_turns += shape.pulse_hz / rate_;
      if (voice.pulse_turns >= 1.0) voice.pulse_turns -= 1.0;
    }

    const auto wave =
        voice.samples.sample_rate != 0
            ? read_file(voice)
            : oscillate(voice, shape.pitch_hz + (shape.pitch_end_hz - shape.pitch_hz) * ramp);
    frames[frame] += static_cast<float>(wave * voice.level * smooth(voice.attack) *
                                        smooth(voice.release) * voice_amplitude);
    ++voice.played;
    voice.attack = std::min(1.0, voice.attack + attack_step);
    if (voice.phase != Voice::Phase::releasing) continue;
    voice.release -= voice.release_step;
    if (voice.release <= 0.0) {
      voice.phase = Voice::Phase::empty;
      return;
    }
  }
}

void CueMixer::render(const std::span<float> frames, const TimePoint first) noexcept {
  std::ranges::fill(frames, 0.0F);
  for (auto &voice : voices_)
    if (voice.phase != Voice::Phase::empty) render_voice(voice, frames, first);
  for (auto &frame : frames) {
    volume_ = toward(volume_, volume_target_, slew_);
    frame = static_cast<float>(soft_limit(static_cast<double>(frame) * volume_));
  }
}

} // namespace layerc::core
