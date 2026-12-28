#include "layerc/audio/cue_player.hpp"

#include "cue_mailbox.hpp"
#include "cue_pump.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace layerc::audio {

// Shared with the thread, so a thread that misses the shutdown bound still has
// everything it uses.
struct CuePlayer::Shared {
  std::unique_ptr<AudioOutput> output;
  CueMailbox mailbox;

  mutable std::mutex mutex;
  PumpStatus status;
  std::condition_variable finished;
  bool done{};

  // Held during the call, so that clearing it also waits for a running one.
  std::mutex changed_mutex;
  std::function<void()> changed;

  void publish(const PumpStatus &next) {
    {
      const std::scoped_lock lock(mutex);
      if (status == next) return;
      status = next;
    }
    const std::scoped_lock lock(changed_mutex);
    if (changed) changed();
  }

  void run() noexcept {
    try {
      CuePump pump(*output, mailbox);
      auto event = AudioEvent::none;
      while (pump.step(event, core::MonotonicClock::now())) {
        publish(pump.status());
        event = output->wait(pump.wait_time(core::MonotonicClock::now()));
      }
      publish(pump.status());
    } catch (...) {
      output->close();
      try {
        publish({AudioState::unavailable, "audio_thread_failed"});
      } catch (...) {
      }
    }
    const std::scoped_lock lock(mutex);
    done = true;
    finished.notify_all();
  }
};

struct CuePlayer::Thread {
  std::thread thread;
};

CuePlayer::CuePlayer(std::unique_ptr<AudioOutput> output, std::function<void()> changed)
    : shared_(std::make_shared<Shared>()) {
  shared_->output = std::move(output);
  shared_->changed = std::move(changed);
  if (shared_->output) return;
  const auto reason = audio_unavailable_reason();
  shared_->status = {AudioState::unavailable,
                     reason.empty() ? std::string_view("audio_output_missing") : reason};
}

CuePlayer::~CuePlayer() {
  // A join without a bound could freeze the owner's loop, or its exit, for as
  // long as an audio driver hangs. The thread shares ownership of its state.
  if (!shutdown()) thread_->thread.detach();
}

void CuePlayer::apply(const core::CueUpdate &update, const ClipLookup &clip) {
  if (!shared_->output || update.empty()) return;
  auto &mailbox = shared_->mailbox;
  for (const auto voice : update.stops) mailbox.stop(voice);
  for (const auto &retarget : update.retargets) mailbox.retarget(retarget);
  for (const auto &start : update.starts)
    mailbox.start(start, clip && start.shape.sound == core::CueSound::file ? clip(start) : nullptr);
  ensure_thread();
  shared_->output->wake();
}

void CuePlayer::expect(const std::optional<core::TimePoint> next_cue) {
  if (!shared_->output || !shared_->mailbox.expect(next_cue)) return;
  ensure_thread();
  shared_->output->wake();
}

void CuePlayer::set_volume(const std::uint32_t percent, const bool muted) {
  const auto volume = muted ? 0.0 : std::min(percent, 100U) / 100.0;
  if (!shared_->output || !shared_->mailbox.set_volume(volume)) return;
  ensure_thread();
  shared_->output->wake();
}

void CuePlayer::release_all() {
  if (!shared_->output) return;
  shared_->mailbox.release_all();
  shared_->output->wake();
}

AudioStatus CuePlayer::status() const {
  const auto dropped = shared_->mailbox.dropped();
  const std::scoped_lock lock(shared_->mutex);
  return {shared_->status.state, std::string(shared_->status.reason), dropped};
}

void CuePlayer::ensure_thread() {
  if (thread_ || !shared_->mailbox.has_demand()) return;
  try {
    thread_ = std::make_unique<Thread>();
    thread_->thread = std::thread([shared = shared_] { shared->run(); });
  } catch (const std::system_error &) {
    // Out of threads. The next cue tries again.
    thread_.reset();
    shared_->publish({AudioState::fault, "audio_thread_failed"});
  }
}

void CuePlayer::begin_stop() {
  {
    const std::scoped_lock lock(shared_->changed_mutex);
    shared_->changed = nullptr;
  }
  shared_->mailbox.request_stop();
  if (thread_) shared_->output->wake();
}

bool CuePlayer::shutdown(const core::Milliseconds bound) {
  begin_stop();
  if (!thread_) return true;
  bool in_time{};
  {
    std::unique_lock lock(shared_->mutex);
    in_time = shared_->finished.wait_for(lock, bound, [&] { return shared_->done; });
  }
  if (!in_time) return false;
  thread_->thread.join();
  thread_.reset();
  return true;
}

} // namespace layerc::audio
