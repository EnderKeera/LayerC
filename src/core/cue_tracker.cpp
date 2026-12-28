#include "layerc/core/cue_tracker.hpp"

#include "layerc/core/cooldown_engine.hpp"

#include <algorithm>
#include <utility>

namespace layerc::core {
namespace {

// A delayed triggered cue remembers at most this many triggers.
constexpr std::size_t max_delayed_starts = 16;

// Saturates instead of leaving the clock's range.
[[nodiscard]] TimePoint shifted(const TimePoint time, const Milliseconds by) noexcept {
  if (by > Milliseconds::zero() && time > TimePoint::max() - by) return TimePoint::max();
  if (by < Milliseconds::zero() && time < TimePoint::min() - by) return TimePoint::min();
  return time + by;
}

[[nodiscard]] bool close(const TimePoint left, const TimePoint right) noexcept {
  return (left < right ? right - left : left - right) <= same_cue_window;
}

[[nodiscard]] bool close(const std::optional<TimePoint> left,
                         const std::optional<TimePoint> right) noexcept {
  return left.has_value() == right.has_value() && (!left || close(*left, *right));
}

} // namespace

CueTracker::CueTracker(const std::span<const CooldownDefinition> cooldowns,
                       const std::uint32_t voice_space)
    : voice_space_(static_cast<CueVoiceId>(voice_space) << 32U) {
  load(cooldowns);
}

void CueTracker::load(const std::span<const CooldownDefinition> cooldowns) {
  cues_.clear();
  for (std::size_t index{}; index < cooldowns.size(); ++index) {
    const auto &cooldown = cooldowns[index];
    for (std::size_t item{}; item < cooldown.cues.size(); ++item) {
      if (cooldown.cues[item].unsupported) continue;
      Cue cue;
      cue.definition = cooldown.cues[item];
      cue.cooldown_id = cooldown.id;
      cue.cooldown = index;
      cue.index = item;
      cues_.push_back(std::move(cue));
    }
  }
}

void CueTracker::reconfigure(const std::span<const CooldownDefinition> cooldowns) {
  load(cooldowns);
  seeded_ = false;
  next_deadline_.reset();
}

bool CueTracker::needs_update(const std::uint64_t revision, const TimePoint now,
                              const bool audible) const noexcept {
  if (!voices_.empty() && !seeded_) return true;
  if (cues_.empty()) return false;
  return !seeded_ || revision != revision_ || audible != audible_ ||
         (next_deadline_ && *next_deadline_ <= now);
}

const CueUpdate &CueTracker::update(const std::span<const CooldownState> states,
                                    const std::uint64_t revision, const TimePoint now,
                                    const bool audible) {
  update_.stops.clear();
  update_.retargets.clear();
  update_.starts.clear();
  next_deadline_.reset();

  const bool silent = !seeded_ || !audible || !audible_;
  if (silent) {
    // Whatever still sounds belongs to a replaced engine or a silenced game.
    for (const auto &voice : voices_) update_.stops.push_back(voice.command.voice);
    voices_.clear();
    for (auto &cue : cues_) cue.voice = 0;
  }
  std::erase_if(voices_, [&](const Voice &voice) { return voice.gone <= now; });

  for (auto &cue : cues_) {
    const auto *state = cooldown_state_at(states, cue.cooldown, cue.cooldown_id);
    if (state == nullptr) continue;
    if (cue.definition.anchor != CueAnchor::triggered &&
        cue.definition.offset < Milliseconds::zero())
      follow_wait(cue, *state, now, silent);
    else
      follow_events(cue, *state, now, silent);
  }
  apply_retargets(now);

  seeded_ = true;
  audible_ = audible;
  revision_ = revision;
  if (!audible) next_deadline_.reset();
  return update_;
}

void CueTracker::wake_at(const TimePoint time) {
  next_deadline_ = earliest_deadline(next_deadline_, std::optional(time));
}

const CooldownEvents &CueTracker::events_for(const Cue &cue, const CooldownState &state) noexcept {
  switch (cue.definition.anchor) {
  case CueAnchor::triggered:
    return state.triggers;
  case CueAnchor::active_end:
    return state.active_ends;
  case CueAnchor::ready:
    break;
  }
  return cue.definition.each_charge ? state.recoveries : state.readies;
}

std::optional<CueTracker::Wait> CueTracker::wait_for(const Cue &cue, const CooldownState &state) {
  if (cue.definition.anchor == CueAnchor::active_end) {
    if (!state.active_until) return std::nullopt;
    // A reset ends the window without an active end, so it counts as well.
    return Wait{.id = state.active_ends.count + state.resets,
                .began = state.triggers.last_at.value_or(TimePoint::min()),
                .anchor = *state.active_until};
  }
  if (!state.next_charge_at) return std::nullopt;
  auto began = state.charging_since.value_or(TimePoint::min());
  if (cue.definition.each_charge)
    return Wait{.id = state.recoveries.count, .began = began, .anchor = *state.next_charge_at};
  // A charge still recharging behind a usable one makes nothing ready.
  if (state.usable) return std::nullopt;
  if (state.unusable_since) began = std::max(began, *state.unusable_since);
  return Wait{.id = state.readies.count, .began = began, .anchor = *state.next_charge_at};
}

// Cues that start before their anchor.
void CueTracker::follow_wait(Cue &cue, const CooldownState &state, const TimePoint now,
                             const bool silent) {
  const auto wait = wait_for(cue, state);
  const auto previous =
      std::exchange(cue.anchor, wait ? std::optional(wait->anchor) : std::nullopt);
  // A voice ends at its own anchor; one that has not got there yet has to
  // follow whatever happened to the wait.
  const bool ahead = cue.voice != 0 && previous && *previous > now;
  if (!ahead) cue.voice = 0;
  if (!wait) {
    if (ahead) release(cue);
    return;
  }

  const bool sustains = cue_sustains(cue.definition);
  const auto nominal = shifted(wait->anchor, cue.definition.offset);
  // An offset longer than the wait: a sustained cue starts with it, a fixed
  // one has no honest place in it.
  const bool too_long = nominal < wait->began;
  const auto begins = too_long && sustains ? wait->began : nominal;

  // A partial refund can end one wait and leave its deadline standing: nothing
  // about the countdown changed, so nothing sounds again.
  const bool same_wait = previous && (cue.wait == wait->id || *previous == wait->anchor);
  const bool moved = same_wait && *previous != wait->anchor;
  cue.wait = wait->id;
  if (!same_wait) {
    if (ahead) release(cue);
    cue.spent = false;
  } else if (moved && *previous < wait->anchor && begins > now) {
    // The remaining time will pass the offset once more.
    if (ahead) release(cue);
    cue.spent = false;
  } else if (moved && sustains && ahead) {
    cue.retarget = CueRetarget{.voice = cue.voice, .start = begins, .anchor = wait->anchor};
  }

  if (cue.spent) return;
  if (begins > now) {
    wake_at(begins);
    return;
  }
  cue.spent = true;
  if (silent || (too_long && !sustains)) return;
  const auto late = now - begins;
  if (moved ? !sustains && late > max_jumped_cue : late > max_timed_cue_lateness) return;
  const auto latest = std::min(wait->anchor, shifted(moved ? now : begins, max_timed_cue_lateness));
  start(cue, begins, sustains ? cue.anchor : std::nullopt, latest, now);
}

// Cues at their anchor, or after a trigger.
void CueTracker::follow_events(Cue &cue, const CooldownState &state, const TimePoint now,
                               const bool silent) {
  const auto &events = events_for(cue, state);
  const bool happened = events.count > std::exchange(cue.seen, events.count);
  if (cue.definition.anchor == CueAnchor::triggered) {
    if (happened && events.last_at) {
      const auto begins = shifted(*events.last_at, cue.definition.offset);
      if (cue.definition.offset == Milliseconds::zero()) {
        if (!silent && now - begins <= max_untimed_cue_lateness)
          start(cue, begins, std::nullopt, shifted(begins, max_untimed_cue_lateness), now);
      } else if (cue.delayed.size() < max_delayed_starts) {
        cue.delayed.push_back(begins);
      }
    }
    follow_delayed(cue, now, silent);
    return;
  }

  if (happened && !silent) {
    // A reset has no time of its own; it was just handled.
    const auto begins = std::min(events.last_at.value_or(now), now);
    const auto allowed = events.timed ? max_timed_cue_lateness : max_untimed_cue_lateness;
    if (now - begins <= allowed) start(cue, begins, std::nullopt, shifted(begins, allowed), now);
  }
  if (cue.definition.anchor == CueAnchor::active_end) {
    if (state.active_until) wake_at(*state.active_until);
  } else if (state.next_charge_at && (cue.definition.each_charge || !state.usable)) {
    wake_at(*state.next_charge_at);
  }
}

void CueTracker::follow_delayed(Cue &cue, const TimePoint now, const bool silent) {
  // Those already due sound once, from the latest that still may.
  std::optional<TimePoint> due;
  std::erase_if(cue.delayed, [&](const TimePoint begins) {
    if (begins > now) return false;
    if (now - begins <= max_timed_cue_lateness) due = begins;
    return true;
  });
  if (due && !silent) start(cue, *due, std::nullopt, shifted(*due, max_timed_cue_lateness), now);
  for (const auto begins : cue.delayed) wake_at(begins);
}

void CueTracker::start(Cue &cue, const TimePoint begins, const std::optional<TimePoint> anchor,
                       const TimePoint latest, const TimePoint now) {
  const auto asset = cue_asset(cue.definition);
  const auto same = std::ranges::find_if(voices_, [&](const Voice &voice) {
    return voice.command.shape == cue.definition.shape && voice.asset == asset &&
           voice.command.length == cue.definition.length && close(voice.command.start, begins) &&
           close(voice.command.anchor, anchor);
  });
  if (same != voices_.end()) {
    cue.voice = same->command.voice;
    return;
  }
  if (++last_voice_ == 0) ++last_voice_;
  cue.voice = voice_space_ | last_voice_;
  const CueStart command{.voice = cue.voice,
                         .shape = cue.definition.shape,
                         .start = begins,
                         .latest_start = latest,
                         .anchor = anchor,
                         .length = cue.definition.length,
                         .cooldown = cue.cooldown,
                         .cue = cue.index};
  const auto ends = anchor.value_or(
      shifted(std::max(latest, now), cue.definition.length.value_or(max_cue_length)));
  voices_.push_back({.command = command,
                     .asset = std::string(asset),
                     .gone = shifted(ends, cue.definition.shape.release + same_cue_window)});
  update_.starts.push_back(command);
}

void CueTracker::release(Cue &cue) {
  const auto voice = std::exchange(cue.voice, 0);
  if (voice == 0 || std::ranges::find(cues_, voice, &Cue::voice) != cues_.end()) return;
  // One already gone needs no stop.
  if (std::erase_if(voices_, [&](const Voice &item) { return item.command.voice == voice; }) != 0)
    update_.stops.push_back(voice);
}

// Cues sharing one voice usually move together, through a shared pool. One
// that moves alone gets a voice of its own.
void CueTracker::apply_retargets(const TimePoint now) {
  for (auto &cue : cues_) {
    if (!cue.retarget) continue;
    const auto target = *cue.retarget;
    const bool together = std::ranges::all_of(cues_, [&](const Cue &other) {
      return other.voice != target.voice ||
             (other.retarget && other.retarget->start == target.start &&
              other.retarget->anchor == target.anchor);
    });
    const auto voice = std::ranges::find_if(
        voices_, [&](const Voice &item) { return item.command.voice == target.voice; });
    if (together && voice != voices_.end()) {
      for (auto &other : cues_)
        if (other.voice == target.voice) other.retarget.reset();
      voice->command.start = target.start;
      voice->command.anchor = target.anchor;
      voice->gone = shifted(target.anchor, cue.definition.shape.release + same_cue_window);
      update_.retargets.push_back(target);
      continue;
    }
    cue.retarget.reset();
    release(cue);
    start(cue, target.start, target.anchor,
          std::min(target.anchor, shifted(now, max_timed_cue_lateness)), now);
  }
}

} // namespace layerc::core
