#include "cue_service.hpp"

#include <algorithm>
#include <iterator>

namespace layerc::daemon {

void CueSource::configure(const core::GameProfile &profile) {
  identity.reset();
  if (std::ranges::any_of(profile.cooldowns, [](const auto &cd) { return !cd.cues.empty(); }))
    identity = std::make_shared<Identity>();
}

runtime::ServiceReconcileResult CueService::reconcile(const runtime::CapabilityDemand &) {
  if (!player_) {
    player_ = std::make_unique<audio::CuePlayer>();
    reload_settings();
  }
  if (auto reason = fault(); !reason.empty())
    return runtime::ServiceReconcileResult::degraded(std::move(reason));
  return {};
}

void CueService::reload_settings() {
  if (!player_) return;
  settings_ = platform::read_cue_audio_settings();
  player_->set_volume(settings_.value.volume_percent, settings_.value.muted);
}

void CueService::quiesce() noexcept {
  player_.reset();
  tracks_.clear();
  next_.reset();
}

runtime::RuntimeResourceStats CueService::resources() const noexcept {
  runtime::RuntimeResourceStats stats;
  if (player_ && player_->has_thread()) stats.threads = 1;
  return stats;
}

std::string CueService::fault() const {
  if (!player_) return {};
  const auto status = player_->status();
  if (!status.reason.empty()) return status.reason;
  if (!settings_.fault.empty()) return settings_.fault;
  for (const auto &track : tracks_) {
    if (!track.sounds.faults.empty()) return track.sounds.faults.front().message;
  }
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
  if (!player_) return;
  next_.reset();
  for (auto &track : tracks_) {
    if (!track.seen) {
      player_->apply(track.tracker.update({}, 0, now, false));
      continue;
    }
    next_ = core::earliest_deadline(next_, track.tracker.next_deadline());
    return false;
  }
  std::erase_if(tracks_, [](const Track &track) { return !track.seen; });
  for (auto &track : tracks_) track.seen = false;
  player_->expect(next_);
}

} // namespace layerc::daemon
