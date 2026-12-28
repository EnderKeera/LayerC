// The audio thread's decisions, driven without a device, a thread or a clock.

#include "audio_test_cases.hpp"
#include "test_support.hpp"

#include "cue_mailbox.hpp"
#include "cue_pump.hpp"
#include "sleep_watch.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace layerc::test {
namespace {

using namespace layerc::audio;
using namespace std::chrono_literals;
using core::Milliseconds;
using core::TimePoint;

constexpr std::uint32_t rate = 48'000;
constexpr Milliseconds tick{10};
const TimePoint origin{1h};

struct FakeOutput final : AudioOutput {
  int opens{};
  int closes{};
  bool is_open{};
  std::optional<AudioFault> refuse;
  bool space_fails{};
  std::string_view reason{"test_lost"};
  std::vector<float> block = std::vector<float>(rate / 100);
  std::vector<float> heard;
  TimePoint next{};

  void wake() noexcept override {}
  std::optional<AudioFault> open() noexcept override {
    ++opens;
    if (refuse) return refuse;
    is_open = true;
    return std::nullopt;
  }
  AudioEvent wait(Milliseconds) noexcept override { return AudioEvent::none; }
  std::uint32_t sample_rate() const noexcept override { return rate; }
  std::optional<AudioSpace> space(const TimePoint now) noexcept override {
    if (space_fails) return std::nullopt;
    next = now;
    return AudioSpace{.frames = block, .first = now};
  }
  bool submit() noexcept override {
    heard.insert(heard.end(), block.begin(), block.end());
    return true;
  }
  std::string_view fault() const noexcept override { return reason; }
  void close() noexcept override {
    ++closes;
    is_open = false;
  }
};

[[nodiscard]] core::CueStart start_at(const core::CueVoiceId voice, const TimePoint start,
                                      const Milliseconds length = 200ms) {
  core::CueStart result;
  result.voice = voice;
  result.start = start;
  result.latest_start = start + 250ms;
  result.length = length;
  return result;
}

struct Rig {
  FakeOutput output;
  CueMailbox mailbox;
  CuePump pump{output, mailbox};
  TimePoint now{origin};

  bool step(const AudioEvent event) { return pump.step(event, now); }
  // Streams for this long, ten milliseconds at a time.
  void stream(const Milliseconds time) {
    for (const auto end = now + time; now < end;) {
      now += tick;
      (void)step(AudioEvent::ready);
    }
  }
  // Opens the device with one short cue.
  void open_with_cue() {
    mailbox.start(start_at(1, now), nullptr);
    (void)step(AudioEvent::none);
    (void)step(AudioEvent::ready);
  }
  [[nodiscard]] AudioState state() const { return pump.status().state; }
};

[[nodiscard]] float peak(const std::vector<float> &frames) {
  float result{};
  for (const auto frame : frames) result = std::max(result, std::abs(frame));
  return result;
}

[[nodiscard]] CueCommands taken(CueMailbox &mailbox, const bool streaming = true) {
  CueCommands result;
  mailbox.take(result, streaming, origin);
  return result;
}

} // namespace

void audio_mailbox_keeps_stops_when_full() {
  CueMailbox mailbox;
  for (std::size_t index{}; index < max_queued_starts + 3; ++index)
    mailbox.start(start_at(1'000 + index, origin), nullptr);
  expect(mailbox.dropped() == 3, "starts beyond the queue are dropped and counted");
  for (std::size_t index{}; index < max_queued_stops; ++index) mailbox.stop(index + 1);
  auto commands = taken(mailbox);
  expect(commands.starts.size() == max_queued_starts && !commands.release_all &&
             commands.stops.size() == max_queued_stops,
         "a full start queue leaves every stop in place");

  mailbox.start(start_at(5'000, origin), nullptr);
  for (std::size_t index{}; index < max_queued_stops + 1; ++index) mailbox.stop(index + 1);
  commands = taken(mailbox);
  expect(commands.release_all, "one stop too many becomes a release of every voice");
  expect(commands.starts.size() == 1, "a queued start outlives the overflow");
  expect(!taken(mailbox).release_all, "a command is taken once");

  for (std::size_t index{}; index < max_queued_retargets + 1; ++index)
    mailbox.retarget({.voice = index + 1, .start = origin, .anchor = origin + 1s});
  commands = taken(mailbox);
  expect(commands.retargets.size() == max_queued_retargets &&
             commands.stops == std::vector<core::CueVoiceId>{max_queued_retargets + 1},
         "a voice whose retarget does not fit is stopped");
}

void audio_mailbox_merges_commands_for_one_voice() {
  CueMailbox mailbox;
  mailbox.start(start_at(1, origin), nullptr);
  mailbox.retarget({.voice = 1, .start = origin + 1s, .anchor = origin + 2s});
  mailbox.start(start_at(2, origin), nullptr);
  mailbox.stop(2);
  mailbox.retarget({.voice = 3, .start = origin, .anchor = origin + 1s});
  mailbox.retarget({.voice = 3, .start = origin, .anchor = origin + 5s});
  mailbox.retarget({.voice = 4, .start = origin, .anchor = origin + 1s});
  mailbox.stop(4);
  mailbox.stop(4);
  const auto commands = taken(mailbox);
  expect(commands.starts.size() == 1 && commands.starts[0].command.voice == 1 &&
             commands.starts[0].command.start == origin + 1s &&
             commands.starts[0].command.anchor == origin + 2s,
         "a queued start takes its new times, and a stopped one never plays");
  expect(commands.retargets.size() == 1 && commands.retargets[0].voice == 3 &&
             commands.retargets[0].anchor == origin + 5s,
         "the last retarget of a voice wins, and a stop ends it");
  expect(commands.stops == std::vector<core::CueVoiceId>{4}, "a voice is stopped once");
}

void audio_mailbox_mute_releases_everything() {
  CueMailbox mailbox;
  mailbox.start(start_at(1, origin), nullptr);
  mailbox.stop(9);
  expect(mailbox.set_volume(0.0), "muting changes the volume");
  mailbox.start(start_at(2, origin), nullptr);
  expect(!mailbox.has_demand(), "a muted mailbox needs no audio thread");
  auto commands = taken(mailbox);
  expect(commands.release_all && commands.starts.empty() && commands.volume == 0.0,
         "muting releases every voice and forgets what was queued");
  expect(!mailbox.set_volume(0.0), "muting again changes nothing");
  mailbox.set_volume(std::nan(""));
  expect(taken(mailbox).volume == 0.0, "a volume that is no number is silent");
  mailbox.set_volume(7.0);
  expect(taken(mailbox).volume == 1.0, "a volume never exceeds the full one");

  mailbox.start(start_at(3, origin), nullptr);
  mailbox.release_all();
  commands = taken(mailbox);
  expect(commands.release_all && commands.starts.empty(), "release-all empties the queue");
  expect(mailbox.request_stop() && !mailbox.request_stop(), "stopping is requested once");
  mailbox.start(start_at(4, origin), nullptr);
  commands = taken(mailbox);
  expect(commands.stopping && commands.starts.empty(), "nothing starts after a stop request");
}

void audio_mailbox_drops_late_starts_while_closed() {
  CueMailbox mailbox;
  mailbox.start(start_at(1, origin - 1s), nullptr);
  mailbox.start(start_at(2, origin), nullptr);
  mailbox.stop(8);
  auto commands = taken(mailbox, false);
  expect(commands.starts.empty() && commands.starts_waiting && mailbox.dropped() == 1,
         "while closed, a start waits until it is too late");
  commands = taken(mailbox);
  expect(commands.starts.size() == 1 && commands.starts[0].command.voice == 2 &&
             commands.stops.empty(),
         "the waiting start arrives once the device streams");
}

void audio_pump_opens_only_on_demand() {
  Rig rig;
  for (int index{}; index < 5; ++index) {
    expect(rig.step(AudioEvent::none), "an idle pump keeps running");
    rig.now += 10s;
  }
  expect(rig.output.opens == 0 && rig.state() == AudioState::closed,
         "no device opens without a cue");
  rig.mailbox.start(start_at(1, rig.now), nullptr);
  (void)rig.step(AudioEvent::none);
  expect(rig.output.opens == 1 && rig.state() == AudioState::opening, "a cue opens the device");
  (void)rig.step(AudioEvent::none);
  expect(rig.output.opens == 1, "the device opens once");
  (void)rig.step(AudioEvent::ready);
  expect(rig.state() == AudioState::open && rig.output.heard.size() == rig.output.block.size(),
         "the first ready event starts the stream and writes at once");
}

void audio_pump_plays_and_closes_after_the_last_voice() {
  Rig rig;
  rig.open_with_cue();
  rig.stream(400ms);
  expect(peak(rig.output.heard) > 0.05F, "the cue is heard");
  rig.output.heard.clear();
  rig.stream(audio_close_delay - 400ms);
  expect(peak(rig.output.heard) == 0.0F && rig.state() == AudioState::open,
         "the device stays open for a while after the last voice");
  rig.stream(500ms);
  expect(rig.state() == AudioState::closed && !rig.output.is_open,
         "the device is released five seconds after the last voice");
  rig.open_with_cue();
  expect(rig.output.opens == 2 && rig.state() == AudioState::open, "the next cue opens it again");
}

void audio_pump_opens_ahead_of_an_expected_cue() {
  Rig rig;
  const auto due = origin + 60s;
  rig.mailbox.expect(due);
  (void)rig.step(AudioEvent::none);
  const auto wait = rig.pump.wait_time(rig.now);
  expect(rig.output.opens == 0 && wait == 60s - audio_open_lead,
         "the pump sleeps until shortly before the cue");
  rig.now += wait;
  (void)rig.step(AudioEvent::none);
  expect(rig.output.opens == 1, "the device opens ahead of the cue");
  (void)rig.step(AudioEvent::ready);
  rig.stream(audio_open_lead + audio_open_grace + audio_close_delay - 100ms);
  expect(rig.state() == AudioState::open, "the device waits for a tracker that is late");
  rig.stream(200ms);
  expect(rig.state() == AudioState::closed, "a cue that never came lets the device go");
  rig.now += 10s;
  (void)rig.step(AudioEvent::none);
  expect(rig.output.opens == 1, "a time that has passed opens nothing");
}

void audio_pump_backs_off_after_faults() {
  Rig rig;
  rig.output.refuse = AudioFault{.reason = "test_refused"};
  auto delay = audio_first_retry;
  for (int attempt{1}; attempt <= 9; ++attempt) {
    rig.mailbox.start(start_at(static_cast<core::CueVoiceId>(attempt), rig.now + 1h), nullptr);
    (void)rig.step(AudioEvent::none);
    expect(rig.output.opens == attempt, "the device is tried again when the pause is over");
    expect(rig.pump.status() == PumpStatus{AudioState::fault, "test_refused"},
           "the fault stays visible");
    expect(rig.pump.wait_time(rig.now) == delay, "each pause is twice the last, up to a minute");
    rig.now += delay - 1ms;
    (void)rig.step(AudioEvent::none);
    expect(rig.output.opens == attempt, "a cue does not cut the pause short");
    rig.now += 1ms;
    delay = std::min(delay * 2, audio_last_retry);
  }
  rig.output.refuse.reset();
  (void)rig.step(AudioEvent::none);
  expect(rig.state() == AudioState::fault, "a retry alone does not clear the fault");
  (void)rig.step(AudioEvent::ready);
  expect(rig.pump.status() == PumpStatus{AudioState::open, {}}, "a stream clears it");
}

void audio_pump_forgives_a_healthy_stream() {
  const auto pause_after = [](const Milliseconds streamed) {
    Rig rig;
    rig.output.refuse = AudioFault{.reason = "test_refused"};
    rig.mailbox.start(start_at(1, rig.now + 1h), nullptr);
    (void)rig.step(AudioEvent::none);
    rig.output.refuse.reset();
    rig.now += audio_first_retry;
    (void)rig.step(AudioEvent::none);
    (void)rig.step(AudioEvent::ready);
    rig.mailbox.expect(rig.now + 1s);
    rig.stream(streamed);
    (void)rig.step(AudioEvent::lost);
    expect(rig.pump.status() == PumpStatus{AudioState::fault, "test_lost"} && !rig.output.is_open,
           "a lost stream is a fault and is closed");
    rig.mailbox.start(start_at(2, rig.now + 1h), nullptr);
    (void)rig.step(AudioEvent::none);
    return rig.pump.wait_time(rig.now);
  };
  expect(pause_after(1s) == audio_first_retry * 2,
         "a stream that breaks at once keeps backing off");
  expect(pause_after(audio_healthy_after) == audio_first_retry,
         "a stream that lasted starts over with a short pause");
}

void audio_pump_gives_up_on_a_permanent_fault() {
  Rig rig;
  rig.output.refuse = AudioFault{.reason = "test_missing", .permanent = true};
  for (int index{}; index < 5; ++index) {
    rig.mailbox.start(start_at(1, rig.now + 1h), nullptr);
    (void)rig.step(AudioEvent::none);
    rig.now += 10min;
  }
  expect(rig.output.opens == 1 &&
             rig.pump.status() == PumpStatus{AudioState::unavailable, "test_missing"},
         "a fault that cannot heal is reported and never retried");
  expect(rig.pump.wait_time(rig.now) == audio_closed_wait, "an unavailable output does not spin");
}

// A rig is large, so cases with several are split to bound the stack of each
// function under /analyze (C6262).
void audio_pump_gives_up_on_a_device_that_never_streams() {
  Rig opening;
  opening.mailbox.start(start_at(1, opening.now + 1h), nullptr);
  (void)opening.step(AudioEvent::none);
  opening.now += audio_stream_timeout - 1ms;
  (void)opening.step(AudioEvent::none);
  expect(opening.state() == AudioState::opening, "opening has some time");
  opening.now += 1ms;
  (void)opening.step(AudioEvent::none);
  expect(opening.pump.status() == PumpStatus{AudioState::fault, "audio_not_streaming"} &&
             opening.output.closes == 1,
         "a device that never streams is given up");
}

void audio_pump_notices_a_device_that_stops_asking() {
  Rig stalled;
  stalled.open_with_cue();
  stalled.now += audio_stream_timeout;
  (void)stalled.step(AudioEvent::none);
  expect(stalled.pump.status() == PumpStatus{AudioState::fault, "audio_stalled"} &&
             !stalled.output.is_open,
         "a device that stops asking for frames is given up");

  Rig broken;
  broken.open_with_cue();
  broken.output.space_fails = true;
  broken.output.reason = {};
  (void)broken.step(AudioEvent::ready);
  expect(broken.pump.status() == PumpStatus{AudioState::fault, "audio_device_lost"},
         "a fault without a reason still names one");
}

void audio_pump_closes_when_the_system_resumes() {
  Rig rig;
  rig.output.refuse = AudioFault{.reason = "test_refused"};
  rig.mailbox.start(start_at(1, rig.now + 1h), nullptr);
  (void)rig.step(AudioEvent::none);
  rig.output.refuse.reset();
  (void)rig.step(AudioEvent::resumed);
  expect(rig.output.opens == 2, "waking up ends the pause after a fault");
  (void)rig.step(AudioEvent::ready);
  expect(rig.state() == AudioState::open, "the device streams again");
  rig.now += 2h;
  (void)rig.step(AudioEvent::resumed);
  expect(rig.state() == AudioState::closed && !rig.output.is_open,
         "waking up closes the stream without a fault");
}

void audio_pump_stays_closed_while_muted() {
  Rig rig;
  rig.mailbox.set_volume(0.0);
  rig.mailbox.expect(rig.now);
  rig.mailbox.start(start_at(1, rig.now), nullptr);
  (void)rig.step(AudioEvent::none);
  expect(rig.output.opens == 0 && rig.pump.wait_time(rig.now) == audio_closed_wait,
         "a muted cue opens nothing and wakes nobody");

  Rig sounding;
  sounding.mailbox.start(start_at(1, sounding.now, 5s), nullptr);
  (void)sounding.step(AudioEvent::none);
  sounding.stream(100ms);
  sounding.mailbox.set_volume(0.0);
  sounding.stream(100ms);
  sounding.output.heard.clear();
  sounding.stream(100ms);
  expect(peak(sounding.output.heard) == 0.0F, "muting silences a sounding voice");
  sounding.mailbox.set_volume(1.0);
  sounding.stream(100ms);
  expect(peak(sounding.output.heard) == 0.0F, "it does not come back");
}

void audio_pump_fades_out_before_stopping() {
  Rig rig;
  rig.mailbox.start(start_at(1, rig.now, 5s), nullptr);
  (void)rig.step(AudioEvent::none);
  rig.stream(100ms);
  rig.output.heard.clear();
  rig.mailbox.request_stop();
  const auto asked = rig.now;
  while (rig.pump.step(AudioEvent::ready, rig.now)) rig.now += tick;
  expect(rig.now - asked == audio_stop_fade && !rig.output.is_open,
         "stopping takes the fade and closes the device");
  float step{};
  for (std::size_t index{1}; index < rig.output.heard.size(); ++index)
    step = std::max(step, std::abs(rig.output.heard[index] - rig.output.heard[index - 1]));
  expect(!rig.output.heard.empty() && rig.output.heard.back() == 0.0F && step < 0.15F,
         "the voice fades to silence without a click");
}

void audio_pump_stops_without_a_running_stream() {
  Rig stuck;
  stuck.open_with_cue();
  stuck.mailbox.request_stop();
  (void)stuck.step(AudioEvent::none);
  stuck.now += audio_stop_fade;
  expect(!stuck.step(AudioEvent::none) && !stuck.output.is_open,
         "a device that asks for nothing does not hold up the stop");

  Rig idle;
  idle.mailbox.request_stop();
  expect(!idle.step(AudioEvent::none), "a closed pump stops at once");
}

void audio_pump_keeps_a_clip_while_it_sounds() {
  Rig rig;
  auto clip = std::make_shared<const core::CueClip>(
      core::CueClip{.sample_rate = rate, .frames = std::vector<std::int16_t>(rate / 5, 8'000)});
  const std::weak_ptr<const core::CueClip> watch = clip;
  auto start = start_at(1, rig.now);
  start.length.reset();
  start.shape.sound = core::CueSound::file;
  rig.mailbox.start(start, std::move(clip));
  (void)rig.step(AudioEvent::none);
  rig.stream(100ms);
  expect(!watch.expired() && peak(rig.output.heard) > 0.05F, "the clip lives while it plays");
  rig.stream(400ms);
  expect(watch.expired() && rig.state() == AudioState::open, "and is freed after its last frame");
}

void audio_pump_waits_are_always_bounded() {
  const auto bounded = [](const Rig &rig) {
    const auto wait = rig.pump.wait_time(rig.now);
    return wait >= 1ms && wait <= audio_closed_wait;
  };
  Rig rig;
  expect(bounded(rig), "before the first step");
  rig.mailbox.expect(origin + 24h);
  (void)rig.step(AudioEvent::none);
  expect(bounded(rig), "with a cue tomorrow");
  rig.mailbox.expect(origin + audio_open_lead + 100us);
  (void)rig.step(AudioEvent::none);
  expect(rig.pump.wait_time(rig.now) == 1ms, "a part of a millisecond is rounded up");
  rig.open_with_cue();
  expect(rig.pump.wait_time(rig.now) == audio_open_wait, "and while the device is open");
}

void audio_sleep_watch_sees_only_real_sleep() {
  SleepWatch watch;
  expect(!watch.resumed(100'000ms, 40'000ms), "the first look only remembers");
  expect(!watch.resumed(160'000ms, 100'000ms), "time awake is no sleep");
  expect(!watch.resumed(160'016ms, 100'000ms), "a clock step is no sleep");
  expect(watch.resumed(170'016ms, 100'000ms), "the clocks part while the system sleeps");
  expect(!watch.resumed(170'020ms, 100'004ms), "one sleep is reported once");
}

} // namespace layerc::test
