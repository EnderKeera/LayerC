#include "cue_service.hpp"

#include <algorithm>
#include <iterator>
#include <string>

namespace layerc::daemon {
namespace {

constexpr core::Milliseconds stop_check{50};
constexpr core::Milliseconds late_stop_check{1'000};

} // namespace

void CueSource::configure(const core::GameProfile &profile) {
  identity.reset();
  if (std::ranges::any_of(profile.cooldowns, [](const auto &cd) { return !cd.cues.empty(); }))
    identity = std::make_shared<Identity>();
}

runtime::ServiceReconcileResult CueService::reconcile(const runtime::CapabilityDemand &) {
  wanted_ = true;
  (void)start_player(core::MonotonicClock::now());
  if (auto reason = fault(); !reason.empty())
    return runtime::ServiceReconcileResult::degraded(std::move(reason));
  return {};
}

bool CueService::start_player(const core::TimePoint now) {
  if (player_) return true;
  if (!finish_stopping(now)) return false;
  player_ = std::make_unique<audio::CuePlayer>(output_());
  reload_settings();
  return true;
}

bool CueService::finish_stopping(const core::TimePoint now) {
  if (!stopping_) return true;
  if (now < check_at_) return false;
  if (stopping_->shutdown(core::Milliseconds::zero())) {
    stopping_.reset();
    return true;
  }
  check_at_ = now + (now < stop_by_ ? stop_check : late_stop_check);
  return false;
}

void CueService::reload_settings() {
  if (!player_) return;
  settings_ = platform::read_cue_audio_settings();
  player_->set_volume(settings_.value.volume_percent, settings_.value.muted);
}

void CueService::quiesce() noexcept {
  wanted_ = false;
  tracks_.clear();
  if (player_) {
    const auto now = core::MonotonicClock::now();
    player_->begin_stop();
    stopping_ = std::move(player_);
    stop_by_ = now + audio::audio_shutdown_bound;
    check_at_ = now;
    (void)finish_stopping(now);
  }
  next_.reset();
  if (stopping_) next_ = check_at_;
}

runtime::RuntimeResourceStats CueService::resources() const noexcept {
  runtime::RuntimeResourceStats stats;
  if (player_ && player_->has_thread()) ++stats.threads;
  if (stopping_ && stopping_->has_thread()) ++stats.threads;
  return stats;
}

std::string CueService::fault() const {
  if (stopping_ && core::MonotonicClock::now() >= stop_by_)
    return "the audio device did not stop in time";
  if (!player_) return {};
  const auto status = player_->status();
  if (!status.reason.empty()) return status.reason;
  if (!settings_.fault.empty()) return settings_.fault;
  for (const auto &track : tracks_) {
    if (!track.sounds.faults.empty()) return track.sounds.faults.front().message;
  }
  if (status.dropped != 0)
    return "sound cues skipped because the audio device was late or too many played at once: " +
           std::to_string(status.dropped);
  return {};
}

void CueService::visit(const CueSource &source, core::AutomationSession &session,
                       const std::filesystem::path &path, const core::TimePoint now) {
  if (!player_ || !source.identity) return;
  const auto &profile = session.profile();
  auto it = std::ranges::find(tracks_, source.identity, &Track::identity);
  if (it == tracks_.end()) {
    tracks_.push_back({source.identity, core::CueTracker(profile.cooldowns, ++voice_space_),
                       platform::load_profile_cue_sounds(path, profile), false});
    it = std::prev(tracks_.end());
  }
  it->seen = true;
  auto &engine = session.cooldowns();
  const bool audible = !settings_.value.muted && settings_.value.volume_percent != 0;
  if (!it->tracker.needs_update(engine.revision(), now, audible)) return;
  const auto states = engine.snapshot(now);
  const auto &update = it->tracker.update(states, engine.revision(), now, audible);
  if (!update.empty()) {
    player_->apply(update, [&](const core::CueStart &start) {
      const auto &cue = profile.cooldowns.at(start.cooldown).cues.at(start.cue);
      return it->sounds.find(core::cue_asset(cue));
    });
  }
}

void CueService::finish(const core::TimePoint now) {
  next_.reset();
  if (!player_) {
    // Once the old player is gone, the next pass visits the sessions.
    if (!(wanted_ ? start_player(now) : finish_stopping(now)))
      next_ = check_at_;
    else if (wanted_)
      next_ = now;
    return;
  }
  for (auto &track : tracks_) {
    if (!track.seen) {
      player_->apply(track.tracker.update({}, 0, now, false));
      continue;
    }
    next_ = core::earliest_deadline(next_, track.tracker.next_deadline());
  }
  std::erase_if(tracks_, [](const Track &track) { return !track.seen; });
  for (auto &track : tracks_) track.seen = false;
  player_->expect(next_);
}

} // namespace layerc::daemon
