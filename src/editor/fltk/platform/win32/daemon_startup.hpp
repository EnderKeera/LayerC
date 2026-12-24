#pragma once

#include "steady_timeout.hpp"

#include <chrono>
#include <functional>
#include <utility>

namespace layerc::editor {

// Opening the editor starts LayerD when it is not running. The watch for its
// first answer is bounded: nothing stays armed once LayerD answers or the time
// is up, and later requests find it as usual.
class DaemonStartup final {
public:
  static constexpr auto interval = std::chrono::milliseconds(250);
  // Time, not attempts: a LayerD that accepts the connection but never answers
  // blocks each question until its own timeout.
  static constexpr auto limit = std::chrono::seconds(10);

  // `answered` asks LayerD, shows the outcome and returns whether it runs.
  DaemonStartup(std::function<bool()> start, std::function<bool()> answered,
                const SteadyTimeout::Now now = &SteadyTimeout::Clock::now,
                const SteadyTimeout::Scheduler scheduler = {steady_wake_add, steady_wake_remove})
      : start_(std::move(start)), answered_(std::move(answered)),
        now_(now), timer_([this] { check(); }, now, scheduler) {}

  void begin() {
    if (answered_() || !start_()) return;
    deadline_ = now_() + limit;
    timer_.start(interval);
  }
  [[nodiscard]] bool waiting() const noexcept { return timer_.owed(); }

private:
  void check() {
    if (!answered_() && now_() < deadline_) timer_.start(interval);
  }

  std::function<bool()> start_, answered_;
  SteadyTimeout::Now now_;
  SteadyTimeout::Clock::time_point deadline_{};
  SteadyTimeout timer_;
};

} // namespace layerc::editor
