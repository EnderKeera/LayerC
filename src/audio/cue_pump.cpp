#include "cue_pump.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace layerc::audio {

bool CuePump::step(const AudioEvent event, const core::TimePoint now) {
  if (event == AudioEvent::resumed) {
    // The device may have changed or lost its clock. Not a fault, and an old
    // one says nothing about the system as it is now.
    close();
    retry_at_ = core::TimePoint::min();
    retry_delay_ = audio_first_retry;
  } else if (stream_ != Stream::closed && event == AudioEvent::lost) {
    fail(output_.fault(), false, now);
  } else if (stream_ == Stream::opening && event == AudioEvent::ready) {
    begin_stream(now);
  }

  mailbox_.take(commands_, stream_ == Stream::open, now);
  if (stream_ == Stream::open) apply_commands();
  if (commands_.stopping) return finish_stopping(event, now);

  const auto demand = wanted(now);
  if (stream_ == Stream::closed) {
    if (demand && !unavailable_ && now >= retry_at_) open(now);
    return true;
  }
  if (stream_ == Stream::opening) {
    if (now - since_ >= audio_stream_timeout) fail("audio_not_streaming", false, now);
    return true;
  }

  if (event == AudioEvent::ready) write_frames(now);
  if (stream_ == Stream::closed) return true;
  if (now - last_ready_ >= audio_stream_timeout) {
    fail("audio_stalled", false, now);
    return true;
  }
  if (now - since_ >= audio_healthy_after) retry_delay_ = audio_first_retry;
  if (demand || !mixer_->idle()) last_needed_ = now;
  if (now - last_needed_ >= audio_close_delay) {
    retry_delay_ = audio_first_retry;
    close();
  }
  return true;
}

core::Milliseconds CuePump::wait_time(const core::TimePoint now) const noexcept {
  if (stream_ != Stream::closed) return audio_open_wait;
  if (unavailable_ || commands_.volume == 0.0) return audio_closed_wait;
  auto until = now + audio_closed_wait;
  if (wanted(now)) {
    until = std::min(until, retry_at_);
  } else if (commands_.expected && *commands_.expected - audio_open_lead > now) {
    until = std::min(until, std::max(retry_at_, *commands_.expected - audio_open_lead));
  }
  // Rounded up, or the last millisecond would spin.
  if (until <= now) return core::Milliseconds{1};
  return std::chrono::ceil<core::Milliseconds>(until - now);
}

PumpStatus CuePump::status() const noexcept {
  if (unavailable_) return {AudioState::unavailable, fault_};
  if (stream_ == Stream::open) return {AudioState::open, {}};
  // A retry keeps the old fault in view until a device really streams.
  if (!fault_.empty()) return {AudioState::fault, fault_};
  return {stream_ == Stream::opening ? AudioState::opening : AudioState::closed, {}};
}

bool CuePump::wanted(const core::TimePoint now) const noexcept {
  if (commands_.volume == 0.0) return false;
  if (commands_.starts_waiting) return true;
  return commands_.expected && now >= *commands_.expected - audio_open_lead &&
         now <= *commands_.expected + audio_open_grace;
}

void CuePump::open(const core::TimePoint now) {
  if (const auto fault = output_.open()) {
    fail(fault->reason, fault->permanent, now);
    return;
  }
  stream_ = Stream::opening;
  since_ = now;
}

void CuePump::begin_stream(const core::TimePoint now) {
  stream_ = Stream::open;
  since_ = last_ready_ = last_needed_ = now;
  fault_ = {};
  mixer_.emplace(output_.sample_rate());
}

void CuePump::close() noexcept {
  if (stream_ != Stream::closed) output_.close();
  stream_ = Stream::closed;
  mixer_.reset();
  clips_.clear();
}

void CuePump::fail(const std::string_view reason, const bool permanent, const core::TimePoint now) {
  // An open() that failed may have got part of the way.
  output_.close();
  stream_ = Stream::closed;
  mixer_.reset();
  clips_.clear();
  fault_ = reason.empty() ? std::string_view("audio_device_lost") : reason;
  unavailable_ = permanent;
  retry_at_ = now + retry_delay_;
  retry_delay_ = std::min(retry_delay_ * 2, audio_last_retry);
}

void CuePump::apply_commands() {
  auto &mixer = *mixer_;
  mixer.set_volume(commands_.volume);
  if (commands_.release_all) mixer.release_all();
  for (const auto voice : commands_.stops) mixer.stop(voice);
  for (const auto &retarget : commands_.retargets) mixer.retarget(retarget);
  for (auto &queued : commands_.starts) {
    const auto samples = queued.clip ? queued.clip->samples() : core::CueSamples{};
    if (mixer.start(queued.command, samples) && queued.clip)
      clips_.push_back(std::move(queued.clip));
  }
  commands_.starts.clear();
}

void CuePump::write_frames(const core::TimePoint now) {
  last_ready_ = now;
  const auto space = output_.space(now);
  if (!space) return fail(output_.fault(), false, now);
  if (space->frames.empty()) return;
  mixer_->render(space->frames, space->first);
  if (!output_.submit()) return fail(output_.fault(), false, now);
  std::erase_if(clips_, [&](const auto &clip) { return !mixer_->uses(clip->samples()); });
}

bool CuePump::finish_stopping(const AudioEvent event, const core::TimePoint now) {
  if (stream_ == Stream::open) {
    if (!stop_by_ && !mixer_->idle()) stop_by_ = now + audio_stop_fade;
    if (stop_by_ && now < *stop_by_) {
      // Quicker than a long release. Runs to the end so that the device plays
      // what is already in its buffer.
      mixer_->set_volume(0.0);
      if (event == AudioEvent::ready) write_frames(now);
      if (stream_ == Stream::open) return true;
    }
  }
  close();
  return false;
}

} // namespace layerc::audio
