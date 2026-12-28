// When sound cues play. Every case drives a real engine; times are absolute.

#include "cue_test_cases.hpp"
#include "cue_test_support.hpp"

#include <algorithm>
#include <span>

namespace layerc::test {
namespace {
using namespace layerc::core;
using namespace std::chrono_literals;

constexpr TimePoint zero{};

struct Heard {
  TimePoint at{};
  CueStart start{};
};

// An engine and its tracker, driven the way a daemon would: update after every
// change, and wake only at the tracker's own deadline.
struct Rig {
  std::vector<CooldownDefinition> cooldowns;
  CooldownEngine engine;
  CueTracker tracker;
  bool audible{true};
  std::vector<Heard> heard{};
  std::vector<CueVoiceId> stopped{};
  std::vector<CueRetarget> moved{};

  explicit Rig(std::vector<CooldownDefinition> definitions, std::vector<CooldownGroup> groups = {})
      : cooldowns(std::move(definitions)), engine(cooldowns, groups), tracker(cooldowns) {
    look(zero);
  }

  void look(const TimePoint now) {
    const auto states = engine.snapshot(now);
    const auto &update = tracker.update(states, engine.revision(), now, audible);
    for (const auto &start : update.starts) heard.push_back({now, start});
    stopped.insert(stopped.end(), update.stops.begin(), update.stops.end());
    moved.insert(moved.end(), update.retargets.begin(), update.retargets.end());
  }
  void run(const TimePoint until) {
    while (tracker.next_deadline() && *tracker.next_deadline() <= until) {
      const auto deadline = *tracker.next_deadline();
      look(deadline);
      if (tracker.next_deadline() && *tracker.next_deadline() <= deadline) {
        expect(false, "a deadline that was handled must not come back");
        return;
      }
    }
  }
  // Also looks when nothing asked for it, as other work in a daemon does.
  void watch(TimePoint from, const TimePoint until) {
    for (; from <= until; from += 500ms) {
      run(from);
      look(from);
    }
  }
  void trigger(const TimePoint now, const char *id = "a") {
    run(now);
    (void)engine.trigger(id, now);
    look(now);
  }
  [[nodiscard]] std::vector<TimePoint> starts() const {
    std::vector<TimePoint> result;
    for (const auto &item : heard) result.push_back(item.start.start);
    return result;
  }
};

using Times = std::vector<TimePoint>;

CooldownDefinition with(CooldownDefinition cooldown, std::vector<CueDefinition> cues) {
  cooldown.cues = std::move(cues);
  return cooldown;
}

const auto warning = cue_at(CueAnchor::ready, -3s, 120ms, 600.0);
const auto chime = cue_at(CueAnchor::ready, 0ms, std::nullopt, 900.0);
const auto rising = cue_at(CueAnchor::ready, -500ms, std::nullopt, 400.0);

CooldownDefinition restarting(std::vector<CueDefinition> cues, const Milliseconds duration = 10s) {
  return with(cue_cooldown("a", duration, 1, RecoveryMode::single, RetriggerPolicy::restart),
              std::move(cues));
}

} // namespace

void cue_tracker_plays_one_sound_per_event() {
  Rig rig({with(cue_cooldown("a", 10s), {warning, chime, rising})});
  rig.trigger(zero);
  expect(rig.heard.empty() && rig.tracker.next_deadline() == zero + 7s,
         "the first cue is announced ahead of time");
  rig.run(zero + 60s);
  expect(rig.starts() == Times{zero + 7s, zero + 9'500ms, zero + 10s}, "each cue plays once");
  if (rig.heard.size() != 3) return;
  const auto &early = rig.heard[0].start;
  const auto &tone = rig.heard[1].start;
  const auto &ready = rig.heard[2].start;
  expect(early.length == 120ms && !early.anchor && early.cue == 0, "a fixed cue has a length");
  expect(tone.anchor == zero + 10s && !tone.length && tone.cue == 2,
         "a sustained cue carries its anchor");
  expect(!ready.anchor && !ready.length && ready.cue == 1,
         "a cue at its anchor without a length has neither");
  expect(rig.stopped.empty() && !rig.tracker.next_deadline(), "nothing is left to do");
  rig.look(zero + 61s);
  expect(rig.heard.size() == 3, "later updates repeat nothing");
}

void cue_tracker_catches_a_cooldown_used_again_at_once() {
  Rig rig({with(cue_cooldown("a", 1s), {chime})});
  (void)rig.engine.trigger("a", zero);
  rig.look(zero);
  // The daemon handles a key press before it got to the due deadline.
  (void)rig.engine.trigger("a", zero + 1'005ms);
  rig.look(zero + 1'005ms);
  expect(rig.starts() == Times{zero + 1s}, "a ready moment hidden by the next use still sounds");
  rig.run(zero + 10s);
  expect(rig.starts() == Times{zero + 1s, zero + 2'005ms}, "and so does the next one, once");
}

void cue_tracker_is_silent_on_load_attach_and_reload() {
  const std::vector cooldowns{
      with(cue_cooldown("a", 10s), {warning, chime, cue_at(CueAnchor::triggered, 0ms, 50ms)})};
  // A tracker attached to an engine with a past and a running cooldown.
  CooldownEngine engine(cooldowns);
  (void)engine.trigger("a", zero);
  (void)engine.snapshot(zero + 10s);
  (void)engine.trigger("a", zero + 11s);
  CueTracker late(cooldowns);
  expect(late.needs_update(engine.revision(), zero + 19s, true), "a new tracker wants to look");
  const auto &first = late.update(engine.snapshot(zero + 19s), engine.revision(), zero + 19s, true);
  expect(first.empty(), "attaching is silent, also for a warning that is already due");
  expect(late.next_deadline() == zero + 21s, "a cue still ahead plays");
  expect(
      late.update(engine.snapshot(zero + 21s), engine.revision(), zero + 21s, true).starts.size() ==
          1,
      "the rest of a running cooldown is heard");

  Rig rig({with(cue_cooldown("a", 10s), {rising, chime})});
  rig.trigger(zero);
  rig.run(zero + 9'600ms);
  expect(rig.heard.size() == 1, "the tone sounds");
  rig.engine.reconfigure(rig.cooldowns, {}, zero + 9'700ms);
  rig.tracker.reconfigure(rig.cooldowns);
  rig.look(zero + 9'700ms);
  expect(rig.heard.size() == 1 && rig.stopped == std::vector{rig.heard[0].start.voice},
         "a reload releases the sounding voice and starts nothing");
  rig.run(zero + 60s);
  expect(rig.starts() == Times{zero + 9'500ms, zero + 10s},
         "a cue still ahead of the reload plays, a consumed one does not");

  // Editing a sound must not touch the running cooldown.
  Rig edited({with(cue_cooldown("a", 10s), {warning, chime})});
  edited.trigger(zero);
  auto changed = edited.cooldowns;
  changed[0].cues[1].shape.pitch_hz = 300.0;
  edited.engine.reconfigure(changed, {}, zero + 5s);
  edited.tracker.reconfigure(changed);
  edited.look(zero + 5s);
  edited.run(zero + 60s);
  expect(edited.starts() == Times{zero + 7s, zero + 10s} &&
             edited.heard[1].start.shape.pitch_hz == 300.0,
         "an edited cue is heard in the same cooldown");

  rig.tracker.reconfigure({});
  expect(rig.tracker.empty(), "a profile without cues needs no tracker");
}

void cue_tracker_consumes_cues_while_silent() {
  Rig rig({with(cue_cooldown("a", 10s), {warning, chime, rising})});
  rig.trigger(zero);
  rig.audible = false;
  rig.look(zero + 1s);
  expect(!rig.tracker.next_deadline(), "a silent tracker asks for no wake-up");
  rig.look(zero + 8s);
  rig.audible = true;
  rig.look(zero + 8s + 1ms);
  expect(rig.heard.empty(), "a warning missed while muted does not sound on return");
  rig.run(zero + 60s);
  expect(rig.starts() == Times{zero + 9'500ms, zero + 10s}, "later cues do");

  // Nobody looked while silent: the return itself has to consume.
  rig.trigger(zero + 100s);
  rig.heard.clear();
  rig.audible = false;
  rig.look(zero + 101s);
  rig.audible = true;
  rig.look(zero + 109'600ms);
  expect(rig.heard.empty(), "a sustained tone does not join when the game comes back");
  rig.audible = false;
  rig.look(zero + 109'700ms);
  rig.audible = true;
  rig.look(zero + 110'100ms);
  rig.run(zero + 200s);
  expect(rig.heard.empty(), "neither does a ready moment that passed");

  rig.trigger(zero + 300s);
  rig.run(zero + 309'600ms);
  const auto sounding = rig.heard.back().start.voice;
  rig.stopped.clear();
  rig.audible = false;
  rig.look(zero + 309'700ms);
  // The warning ended long ago; only the tone is left to release.
  expect(rig.stopped == std::vector{sounding}, "going silent releases what sounds");

  Rig muted({restarting({warning, chime})});
  muted.trigger(zero);
  muted.audible = false;
  muted.look(zero + 7'500ms);
  (void)muted.engine.trigger("a", zero + 8s);
  muted.look(zero + 8s);
  muted.audible = true;
  muted.look(zero + 9s);
  expect(muted.heard.empty(), "a restart while muted sounds nothing on return");
  muted.run(zero + 60s);
  expect(muted.starts() == Times{zero + 15s, zero + 18s}, "its new cycle is heard");
}

void cue_tracker_handles_refund_reduce_and_reset() {
  for (const int kind : {0, 1, 2}) {
    Rig rig({with(cue_cooldown("a", 10s), {warning, rising, chime})});
    rig.trigger(zero);
    rig.run(zero + 9'600ms);
    const auto now = zero + 9'700ms;
    if (kind == 0) (void)rig.engine.refund("a", now);
    if (kind == 1) (void)rig.engine.reduce("a", 5s, false, now);
    if (kind == 2) (void)rig.engine.reset("a");
    rig.look(now);
    rig.run(zero + 60s);
    expect(rig.starts() == Times{zero + 7s, zero + 9'500ms, now},
           "ready through a refund, reduction or reset sounds once");
    if (rig.heard.size() != 3) continue;
    expect(rig.stopped == std::vector{rig.heard[1].start.voice}, "and stops the early tone");
    expect(rig.heard[2].start.latest_start == now + max_untimed_cue_lateness,
           "an unpredicted cue has a short limit");
    if (kind == 2) {
      (void)rig.engine.reset("a");
      rig.look(zero + 61s);
      expect(rig.heard.size() == 3, "a reset that gives nothing back is silent");
    }
  }

  // Reductions that jump over the warning's start.
  Rig jumped({with(cue_cooldown("a", 10s), {warning, rising, chime})});
  jumped.trigger(zero);
  (void)jumped.engine.reduce("a", 8s, false, zero + 1'700ms);
  jumped.look(zero + 1'700ms);
  expect(jumped.heard.size() == 1 && jumped.heard[0].start.cue == 1 &&
             jumped.heard[0].start.start == zero + 1'500ms &&
             jumped.heard[0].start.anchor == zero + 2s,
         "a jumped warning is skipped and a sustained tone joins midway");
  jumped.run(zero + 60s);
  expect(jumped.heard.size() == 2, "a skipped warning does not come back");

  for (const auto &[at, expected] :
       {std::pair{2'100ms, Times{zero + 2s}}, std::pair{2'101ms, Times{}}}) {
    Rig near_by({with(cue_cooldown("a", 10s), {warning})});
    near_by.trigger(zero);
    (void)near_by.engine.reduce("a", 5s, false, zero + at);
    near_by.look(zero + at);
    expect(near_by.starts() == expected, "a warning jumped by at most 100 ms still plays");
  }

  Rig pulled({with(cue_cooldown("a", 10s), {rising})});
  pulled.trigger(zero);
  pulled.run(zero + 9'600ms);
  (void)pulled.engine.reduce("a", 200ms, false, zero + 9'600ms);
  pulled.look(zero + 9'600ms);
  expect(pulled.heard.size() == 1 && pulled.stopped.empty() && pulled.moved.size() == 1 &&
             pulled.moved[0].voice == pulled.heard[0].start.voice &&
             pulled.moved[0].anchor == zero + 9'800ms && pulled.moved[0].start == zero + 9'300ms,
         "a sounding tone follows a nearer deadline");
}

void cue_tracker_handles_an_offset_longer_than_the_cooldown() {
  Rig rig(
      {with(cue_cooldown("a", 2s), {warning, cue_at(CueAnchor::ready, -5s, std::nullopt), chime})});
  rig.trigger(zero + 1s);
  expect(rig.heard.size() == 1 && rig.heard[0].start.cue == 1 &&
             rig.heard[0].start.start == zero + 1s && rig.heard[0].start.anchor == zero + 3s,
         "a sustained cue starts with the cooldown, a fixed one is skipped");
  rig.run(zero + 60s);
  expect(rig.heard.size() == 2 && rig.heard[1].start.cue == 2, "the ready cue is unaffected");

  // The last charge goes while the first is nearly back: the wait is short.
  Rig charges({with(cue_cooldown("a", 10s, 2, RecoveryMode::sequential), {warning, rising})});
  charges.trigger(zero);
  charges.trigger(zero + 9'800ms);
  expect(charges.heard.size() == 1 && charges.heard[0].start.cue == 1 &&
             charges.heard[0].start.start == zero + 9'800ms,
         "a wait counts from when the cooldown became unusable");
}

void cue_tracker_follows_a_restarted_deadline() {
  Rig before({restarting({warning, chime})});
  before.trigger(zero);
  before.trigger(zero + 5s);
  before.run(zero + 60s);
  expect(before.starts() == Times{zero + 12s, zero + 15s}, "a restart before the warning moves it");

  Rig after({restarting({warning, chime})});
  after.trigger(zero);
  after.trigger(zero + 8s);
  after.run(zero + 60s);
  expect(after.starts() == Times{zero + 7s, zero + 15s, zero + 18s},
         "a restart after the warning warns again");

  Rig presses({restarting({warning, chime})});
  for (int press{}; press < 50; ++press) presses.trigger(zero + press * 200ms);
  expect(presses.heard.empty(), "quick presses never reach the warning");
  presses.run(zero + 60s);
  expect(presses.starts() == Times{zero + 16'800ms, zero + 19'800ms}, "it follows the last one");

  // Shorter than the offset, so a restart only extends by what has passed.
  const auto two_seconds = cue_at(CueAnchor::ready, -2s, 120ms);
  Rig across({restarting({two_seconds}, 3s)});
  across.trigger(zero);
  across.trigger(zero + 1'100ms);
  across.run(zero + 60s);
  expect(across.starts() == Times{zero + 1s, zero + 2'100ms},
         "an extension that crosses the offset again warns twice");

  // Less than 3 s remain before and after the move. A restart always gives the
  // whole duration, so the snapshot is edited to show a smaller one.
  Rig within({restarting({warning, rising}, 3'050ms)});
  within.trigger(zero);
  within.run(zero + 60ms);
  expect(within.heard.size() == 1, "the warning sounds");
  (void)within.engine.reduce("a", 1s, false, zero + 100ms);
  within.look(zero + 100ms);
  const auto states = [&](const TimePoint anchor) {
    auto result = within.engine.snapshot(zero + 200ms);
    result[0].next_charge_at = anchor;
    return result;
  };
  const auto &extended = within.tracker.update(states(zero + 2'500ms), within.engine.revision() + 1,
                                               zero + 200ms, true);
  expect(extended.empty() && within.tracker.next_deadline() == zero + 2s,
         "an extension that does not cross the offset stays quiet");

  auto window = cue_cooldown("a", 1s);
  window.active_duration = 5s;
  Rig active({with(window, {cue_at(CueAnchor::active_end, -2s, 100ms)})});
  active.trigger(zero);
  active.trigger(zero + 4s);
  active.run(zero + 60s);
  expect(active.starts() == Times{zero + 3s, zero + 7s}, "an extended active window warns again");
}

void cue_tracker_restarts_a_sustained_tone() {
  Rig rig({restarting({rising, chime})});
  rig.trigger(zero);
  rig.trigger(zero + 9'700ms);
  expect(rig.heard.size() == 1 && rig.stopped == std::vector{rig.heard[0].start.voice} &&
             rig.moved.empty(),
         "a restart releases the sounding tone");
  rig.run(zero + 60s);
  expect(rig.starts() == Times{zero + 9'500ms, zero + 19'200ms, zero + 19'700ms} &&
             rig.heard[1].start.anchor == zero + 19'700ms && rig.stopped.size() == 1,
         "and it starts again near the new deadline");

  // Longer than the cooldown: the new start is the restart itself.
  Rig whole({restarting({cue_at(CueAnchor::ready, -20s, std::nullopt)})});
  whole.trigger(zero);
  whole.trigger(zero + 4s);
  expect(whole.heard.size() == 1 && whole.stopped.empty() && whole.moved.size() == 1 &&
             whole.moved[0].start == zero + 4s && whole.moved[0].anchor == zero + 14s,
         "a tone whose new start is not ahead keeps sounding to the new deadline");
}

void cue_tracker_plays_each_charge_only_when_asked() {
  auto each = chime;
  each.each_charge = true;
  each.shape.pitch_hz = each.shape.pitch_end_hz = 1'000.0;
  auto each_warning = warning;
  each_warning.each_charge = true;
  for (const auto mode : {RecoveryMode::sequential, RecoveryMode::parallel}) {
    const auto base = cue_cooldown("a", 10s, 3, mode);
    const bool parallel = mode == RecoveryMode::parallel;
    Rig off({with(base, {warning, chime})});
    Rig on({with(base, {each_warning, each})});
    for (auto *rig : {&off, &on}) {
      for (int use{}; use < 3; ++use) rig->trigger(zero + use * 1s);
      rig->watch(zero + 3s, zero + 60s);
    }
    expect(off.starts() == Times{zero + 7s, zero + 10s}, "off: only becoming usable sounds");
    // In parallel recovery the later warnings would have come before the first
    // charge was back; a warning counts down to one charge at a time.
    expect(on.starts() == (parallel ? Times{zero + 7s, zero + 10s, zero + 11s, zero + 12s}
                                    : Times{zero + 7s, zero + 10s, zero + 17s, zero + 20s,
                                            zero + 27s, zero + 30s}),
           "on: every charge sounds once");

    // Charges still usable: nothing becomes ready, but a charge comes back.
    Rig spare_off({with(base, {warning, chime})});
    Rig spare_on({with(base, {each})});
    for (auto *rig : {&spare_off, &spare_on}) {
      rig->trigger(zero);
      rig->watch(zero, zero + 60s);
    }
    expect(spare_off.heard.empty() && spare_on.starts() == Times{zero + 10s},
           "a spare charge coming back sounds only with eachCharge");
  }

  Rig several({with(cue_cooldown("a", 100ms, 3, RecoveryMode::sequential), {each})});
  for (int use{}; use < 3; ++use) (void)several.engine.trigger("a", zero);
  several.look(zero);
  several.look(zero + 350ms);
  expect(several.starts() == Times{zero + 300ms}, "charges back in one update sound once");
}

void cue_tracker_plays_shared_and_identical_cues_once() {
  const std::vector members{with(cue_cooldown("a", 10s), {warning, rising, chime}),
                            with(cue_cooldown("b", 10s), {warning, rising, chime}),
                            with(cue_cooldown("c", 10s), {chime})};
  Rig pool(members, {cue_pool({"a", "b"}, 10s)});
  pool.trigger(zero);
  pool.run(zero + 9'600ms);
  (void)pool.engine.reduce("b", 100ms, false, zero + 9'600ms);
  pool.look(zero + 9'600ms);
  expect(pool.moved.size() == 1 && pool.stopped.empty(), "a shared tone is retargeted once");
  pool.run(zero + 60s);
  expect(pool.starts() == Times{zero + 7s, zero + 9'500ms, zero + 9'900ms},
         "pool members with the same cues sound once");

  Rig both(members);
  (void)both.engine.trigger("a", zero);
  (void)both.engine.trigger("b", zero + 5ms);
  (void)both.engine.trigger("c", zero + 11ms);
  both.look(zero + 11ms);
  both.run(zero + 9'600ms);
  expect(both.starts() == Times{zero + 7s, zero + 9'500ms}, "the same tone 5 ms apart sounds once");
  (void)both.engine.refund("a", zero + 9'700ms);
  both.look(zero + 9'700ms);
  expect(both.stopped.empty(), "a tone somebody still needs keeps sounding");
  both.heard.clear();
  both.run(zero + 60s);
  expect(both.starts() == Times{zero + 10'005ms}, "10 ms is the limit across cooldowns too");

  auto deeper = with(cue_cooldown("b", 10s), {chime});
  deeper.cues[0].shape.pitch_hz = 200.0;
  Rig differ({with(cue_cooldown("a", 10s), {chime}), deeper});
  (void)differ.engine.trigger("a", zero);
  (void)differ.engine.trigger("b", zero);
  differ.look(zero);
  differ.run(zero + 60s);
  expect(differ.heard.size() == 2, "different sounds both play");
}

void cue_tracker_drops_late_cues() {
  const auto late = [](const std::vector<CueDefinition> &cues, const TimePoint seen) {
    Rig rig({with(cue_cooldown("a", 10s), cues)});
    rig.trigger(zero);
    rig.look(seen);
    return rig.starts();
  };
  expect(late({warning}, zero + 8s) == Times{zero + 7s} && late({warning}, zero + 8'001ms).empty(),
         "a warning may be one second late");
  expect(late({chime}, zero + 11s) == Times{zero + 10s} && late({chime}, zero + 11'001ms).empty(),
         "and so may a predicted ready cue");
  expect(late({rising}, zero + 9'900ms) == Times{zero + 9'500ms},
         "a sustained cue joins a little late");
  expect(late({warning, rising, chime}, zero + 3'600s).empty(), "a sleep passes in silence");

  // Unpredictable events: 250 ms.
  for (const auto &[delay, count] : {std::pair{250ms, 1U}, std::pair{251ms, 0U}}) {
    Rig refund({with(cue_cooldown("a", 10s), {chime})});
    refund.trigger(zero);
    (void)refund.engine.refund("a", zero + 1s);
    refund.look(zero + 1s + delay);
    expect(refund.heard.size() == count, "a refund sounds within 250 ms or not at all");
    Rig press({with(cue_cooldown("a", 10s), {cue_at(CueAnchor::triggered, 0ms, 50ms)})});
    (void)press.engine.trigger("a", zero);
    press.look(zero + delay);
    expect(press.heard.size() == count, "a trigger sounds within 250 ms or not at all");
  }
}

void cue_tracker_follows_triggers_and_active_windows() {
  auto cooldown = cue_cooldown("a", 1s, 3, RecoveryMode::sequential);
  cooldown.active_duration = 2s;
  Rig rig({with(cooldown, {cue_at(CueAnchor::triggered, 0ms, 50ms),
                           cue_at(CueAnchor::triggered, 1'500ms, 50ms),
                           cue_at(CueAnchor::active_end, 0ms, 50ms, 300.0)})});
  rig.trigger(zero);
  rig.trigger(zero + 200ms);
  rig.run(zero + 60s);
  expect(rig.starts() == Times{zero, zero + 200ms, zero + 1'500ms, zero + 1'700ms, zero + 2'200ms},
         "every accepted trigger sounds, delayed ones too, and the extended window ends once");

  rig.heard.clear();
  rig.trigger(zero + 100s);
  (void)rig.engine.reset("a");
  rig.look(zero + 101s);
  rig.run(zero + 200s);
  expect(rig.starts() == Times{zero + 100s, zero + 101'500ms},
         "a window cleared by a reset has no end");

  Rig refused({with(cue_cooldown("a", 10s), {cue_at(CueAnchor::triggered, 0ms, 50ms)})});
  refused.trigger(zero);
  refused.trigger(zero + 1s);
  expect(refused.heard.size() == 1, "a refused trigger is silent");
}

void cue_tracker_skips_unchanged_state() {
  Rig rig({with(cue_cooldown("a", 10s), {warning})});
  const auto needs = [&](const TimePoint now) {
    return rig.tracker.needs_update(rig.engine.revision(), now, rig.audible);
  };
  expect(!needs(zero + 1s), "an idle engine needs no update");
  (void)rig.engine.trigger("a", zero + 1s);
  expect(needs(zero + 1s), "a trigger does");
  rig.look(zero + 1s);
  expect(!needs(zero + 7'999ms) && needs(zero + 8s), "then nothing until the deadline");
  rig.audible = false;
  expect(needs(zero + 2s), "a change of audibility does");

  CueTracker other(rig.cooldowns, 1);
  CooldownEngine engine(rig.cooldowns);
  (void)other.update(engine.snapshot(zero), engine.revision(), zero, true);
  (void)engine.trigger("a", zero);
  (void)other.update(engine.snapshot(zero), engine.revision(), zero, true);
  const auto &update = other.update(engine.snapshot(zero + 7s), engine.revision(), zero + 7s, true);
  expect(update.starts.size() == 1 && (update.starts[0].voice >> 32U) == 1,
         "trackers that share a mixer use separate voice IDs");
}

} // namespace layerc::test
