// The cooldown engine's event history, which sound cues are decided from.

#include "cue_test_cases.hpp"
#include "cue_test_support.hpp"

#include "layerc/core/cooldown_engine.hpp"

namespace layerc::test {
using namespace layerc::core;
using namespace std::chrono_literals;

void cue_engine_counts_recoveries_that_a_trigger_hides() {
  const std::vector definitions{cue_cooldown("dash", 10s)};
  CooldownEngine engine(definitions);
  const TimePoint start{};
  auto state = engine.snapshot(start).front();
  expect(state.usable && state.recoveries.count == 0 && state.readies.count == 0 &&
             state.triggers.count == 0 && state.resets == 0,
         "a new engine has no history");

  (void)engine.trigger("dash", start);
  state = engine.snapshot(start + 1s).front();
  expect(!state.usable && state.triggers.count == 1 && state.triggers.last_at == start &&
             state.charging_since == start && state.unusable_since == start,
         "a trigger is counted with its time");
  expect(!engine.trigger("dash", start + 2s) &&
             engine.snapshot(start + 2s).front().triggers.count == 1,
         "a refused trigger is not counted");

  // Used again before anyone looked: the ready moment must not be lost.
  (void)engine.trigger("dash", start + 10s + 5ms);
  state = engine.snapshot(start + 10s + 5ms).front();
  expect(state.readies.count == 1 && state.readies.last_at == start + 10s && state.readies.timed &&
             state.recoveries.count == 1 && state.triggers.count == 2 && !state.usable,
         "a recovery inside a trigger call is counted at its deadline");
}

void cue_engine_usable_follows_the_recovery_mode() {
  const TimePoint start{};
  const std::vector single{cue_cooldown("a", 10s, 3, RecoveryMode::single)};
  CooldownEngine one(single);
  (void)one.trigger("a", start);
  auto state = one.snapshot(start).front();
  expect(state.available_charges == 2 && !state.usable,
         "single recovery is unusable while anything is pending");
  state = one.snapshot(start + 10s).front();
  expect(state.usable && state.readies.count == 1 && state.recoveries.count == 1,
         "single recovery becomes ready once");

  const std::vector sequential{cue_cooldown("a", 10s, 2, RecoveryMode::sequential)};
  CooldownEngine two(sequential);
  (void)two.trigger("a", start);
  expect(two.snapshot(start).front().usable, "a second charge keeps a sequential cooldown usable");
  (void)two.trigger("a", start + 1s);
  state = two.snapshot(start + 1s).front();
  expect(!state.usable && state.unusable_since == start + 1s && state.charging_since == start,
         "the last charge makes it unusable without restarting the recharge");
  state = two.snapshot(start + 10s).front();
  expect(state.usable && state.readies.count == 1 && state.recoveries.count == 1 &&
             state.next_charge_at == start + 20s && state.charging_since == start + 10s,
         "the first charge back makes it ready");
  state = two.snapshot(start + 20s).front();
  expect(state.readies.count == 1 && state.recoveries.count == 2,
         "the second charge back is a recovery only");

  const std::vector parallel{cue_cooldown("a", 10s, 2, RecoveryMode::parallel)};
  CooldownEngine three(parallel);
  (void)three.trigger("a", start);
  (void)three.trigger("a", start + 1s);
  state = three.snapshot(start + 12s).front();
  expect(state.readies.count == 1 && state.readies.last_at == start + 10s &&
             state.recoveries.count == 1 && state.recoveries.last_at == start + 11s,
         "charges back in one step count once, ready at the first and recovered at the last");
}

void cue_engine_tells_forced_recoveries_from_timed_ones() {
  const TimePoint start{};
  const std::vector definitions{cue_cooldown("a", 10s, 2, RecoveryMode::sequential)};
  CooldownEngine engine(definitions);
  (void)engine.reset("a");
  auto state = engine.snapshot(start).front();
  expect(state.resets == 1 && state.recoveries.count == 0 && state.readies.count == 0,
         "a reset that gives nothing back is no recovery");

  (void)engine.trigger("a", start);
  (void)engine.trigger("a", start);
  (void)engine.refund("a", start + 1s);
  state = engine.snapshot(start + 1s).front();
  expect(state.readies.count == 1 && !state.readies.timed && state.readies.last_at == start + 1s &&
             state.next_charge_at == start + 10s,
         "a refund to usable is an untimed ready");
  (void)engine.trigger("a", start + 1s);
  (void)engine.reset("a");
  state = engine.snapshot(start + 2s).front();
  expect(state.readies.count == 2 && state.recoveries.count == 2 && !state.readies.last_at &&
             !state.readies.timed && state.resets == 2,
         "a reset gives several charges back as one untimed recovery");

  (void)engine.trigger("a", start + 3s);
  (void)engine.trigger("a", start + 3s);
  (void)engine.reduce("a", 4s, false, start + 4s);
  state = engine.snapshot(start + 4s).front();
  expect(state.readies.count == 2 && state.next_charge_at == start + 9s &&
             state.charging_since == start + 3s,
         "a reduction moves the deadline of the same recharge");
  (void)engine.reduce("a", 6s, false, start + 5s);
  state = engine.snapshot(start + 5s).front();
  expect(state.readies.count == 3 && !state.readies.timed && state.readies.last_at == start + 5s,
         "a reduction past the deadline is ready now, not then");
}

void cue_engine_counts_active_windows_and_keeps_history() {
  const TimePoint start{};
  auto dash = cue_cooldown("dash", 10s, 5, RecoveryMode::sequential);
  dash.active_duration = 2s;
  auto other = cue_cooldown("other", 5s);
  std::vector definitions{dash, other};
  CooldownEngine engine(definitions);
  (void)engine.trigger("dash", start);
  (void)engine.trigger("dash", start + 1s);
  expect(engine.snapshot(start + 2s).front().active_ends.count == 0,
         "an extended window did not run out");
  // Ends at 3 s and is armed again before anyone looked.
  (void)engine.trigger("dash", start + 4s);
  auto state = engine.snapshot(start + 4s).front();
  expect(state.active_ends.count == 1 && state.active_ends.last_at == start + 3s &&
             state.active_ends.timed && state.active_until == start + 6s,
         "a window that ran out before the next trigger is counted");
  (void)engine.reset("dash");
  state = engine.snapshot(start + 8s).front();
  expect(state.active_ends.count == 1 && !state.active_until, "a reset window did not run out");

  const auto revision = engine.revision();
  (void)engine.snapshot(start + 8s);
  expect(engine.revision() == revision, "an unchanged engine keeps its revision");
  (void)engine.trigger("dash", start + 9s);
  expect(engine.revision() > revision, "a trigger changes the revision");
  const auto before = engine.revision();
  (void)engine.snapshot(start + 11s);
  expect(engine.revision() > before, "a passing deadline changes the revision once seen");

  (void)engine.trigger("other", start + 11s);
  const auto running = engine.revision();
  definitions[1].duration = 6s;
  const std::vector<std::string> reset{"other"};
  engine.reconfigure(definitions, reset, start + 12s);
  const auto states = engine.snapshot(start + 12s);
  expect(engine.revision() > running, "reconfigure never lowers the revision");
  expect(states[0].triggers.count == 4 && states[0].charging_since == start + 9s &&
             states[1].triggers.count == 0 && states[1].readies.count == 0,
         "history follows an unchanged cooldown and restarts with a changed one");
}

void cue_engine_shares_recovery_history_in_a_pool() {
  const TimePoint start{};
  const std::vector definitions{cue_cooldown("a", 10s), cue_cooldown("b", 10s)};
  const std::vector groups{cue_pool({"a", "b"}, 10s)};
  CooldownEngine engine(definitions, groups);
  (void)engine.trigger("b", start);
  const auto states = engine.snapshot(start + 10s);
  expect(states[0].triggers.count == 0 && states[1].triggers.count == 1,
         "a pool member counts only its own triggers");
  expect(states[0].readies.count == 1 && states[1].readies.count == 1,
         "pool members share one recovery history");
}

} // namespace layerc::test
