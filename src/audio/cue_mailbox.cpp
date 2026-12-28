#include "cue_mailbox.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace layerc::audio {

void CueMailbox::start(const core::CueStart &command, std::shared_ptr<const core::CueClip> clip) {
  const std::scoped_lock lock(mutex_);
  // Silent: the tracker observes silence only on its next update.
  if (stopping_ || volume_ == 0.0) return;
  if (starts_.size() == max_queued_starts) {
    ++dropped_;
    return;
  }
  starts_.push_back({command, std::move(clip)});
}

void CueMailbox::retarget(const core::CueRetarget &command) {
  const std::scoped_lock lock(mutex_);
  for (auto &queued : starts_) {
    if (queued.command.voice != command.voice) continue;
    queued.command.start = command.start;
    queued.command.anchor = command.anchor;
    return;
  }
  const auto same = std::ranges::find(retargets_, command.voice, &core::CueRetarget::voice);
  if (same != retargets_.end()) {
    *same = command;
  } else if (retargets_.size() < max_queued_retargets) {
    retargets_.push_back(command);
  } else {
    // Better silent than sounding past its anchor.
    stop_locked(command.voice);
  }
}

void CueMailbox::stop(const core::CueVoiceId voice) {
  const std::scoped_lock lock(mutex_);
  stop_locked(voice);
}

void CueMailbox::stop_locked(const core::CueVoiceId voice) {
  std::erase_if(retargets_, [&](const auto &item) { return item.voice == voice; });
  if (std::erase_if(starts_, [&](const auto &item) { return item.command.voice == voice; }) != 0)
    return;
  if (release_all_ || std::ranges::find(stops_, voice) != stops_.end()) return;
  if (stops_.size() == max_queued_stops) {
    // Voices already sounding stop together; starts still queued are kept.
    release_all_ = true;
    stops_.clear();
    retargets_.clear();
    return;
  }
  stops_.push_back(voice);
}

void CueMailbox::release_all_locked() {
  release_all_ = true;
  starts_.clear();
  retargets_.clear();
  stops_.clear();
}

void CueMailbox::release_all() {
  const std::scoped_lock lock(mutex_);
  release_all_locked();
}

bool CueMailbox::expect(const std::optional<core::TimePoint> next_cue) {
  const std::scoped_lock lock(mutex_);
  return std::exchange(expected_, next_cue) != next_cue;
}

bool CueMailbox::set_volume(const double volume) {
  const auto usable = std::isfinite(volume) ? std::clamp(volume, 0.0, 1.0) : 0.0;
  const std::scoped_lock lock(mutex_);
  if (usable == 0.0) release_all_locked();
  return std::exchange(volume_, usable) != usable;
}

bool CueMailbox::request_stop() {
  const std::scoped_lock lock(mutex_);
  release_all_locked();
  return !std::exchange(stopping_, true);
}

bool CueMailbox::has_demand() const {
  const std::scoped_lock lock(mutex_);
  return !stopping_ && volume_ > 0.0 && (!starts_.empty() || expected_.has_value());
}

std::uint64_t CueMailbox::dropped() const {
  const std::scoped_lock lock(mutex_);
  return dropped_;
}

void CueMailbox::take(CueCommands &out, const bool streaming, const core::TimePoint now) {
  out.stops.clear();
  out.retargets.clear();
  out.starts.clear();
  const std::scoped_lock lock(mutex_);
  if (streaming) {
    out.release_all = release_all_;
    out.stops.swap(stops_);
    out.retargets.swap(retargets_);
    out.starts.swap(starts_);
  } else {
    out.release_all = false;
    stops_.clear();
    retargets_.clear();
    dropped_ += std::erase_if(
        starts_, [&](const QueuedStart &item) { return item.command.latest_start < now; });
  }
  release_all_ = false;
  out.starts_waiting = !starts_.empty();
  out.expected = expected_;
  out.volume = volume_;
  out.stopping = stopping_;
}

} // namespace layerc::audio
