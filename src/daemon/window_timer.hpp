#pragma once

#include "layerc/core/live_edit.hpp"
#include "layerc/core/types.hpp"

#include <algorithm>
#include <chrono>
#include <optional>

#include <windows.h>

namespace layerc::daemon {

using SetTimerFunction = decltype(&::SetTimer);

// A periodic window timer that knows whether Windows granted it. While it is
// refused, the daemon loop runs the same work on a monotonic deadline and asks
// again each period.
class WindowTimer {
public:
  WindowTimer(const UINT_PTR id, const layerc::core::Milliseconds period,
              const SetTimerFunction set_timer = &::SetTimer) noexcept
      : id_(id), period_(period), set_timer_(set_timer) {}

  void start(const HWND window, const layerc::core::TimePoint now) noexcept {
    if (wanted_)
      return;
    wanted_ = true;
    window_ = window;
    next_ = now + period_;
    acquire();
  }
  void stop() noexcept {
    if (running_ && window_ != nullptr)
      KillTimer(window_, id_);
    wanted_ = running_ = false;
    error_ = ERROR_SUCCESS;
  }

  [[nodiscard]] bool wanted() const noexcept { return wanted_; }
  [[nodiscard]] bool running() const noexcept { return running_; }
  // Why Windows refused the timer; ERROR_SUCCESS while nothing is wrong.
  [[nodiscard]] DWORD error() const noexcept { return error_; }

  // How long the loop may block before the fallback is due; empty while the
  // window timer does the work.
  [[nodiscard]] std::optional<layerc::core::Milliseconds>
  fallback_wait(const layerc::core::TimePoint now) const noexcept {
    if (!wanted_ || running_)
      return std::nullopt;
    return std::max(layerc::core::Milliseconds{0},
                    std::chrono::ceil<layerc::core::Milliseconds>(next_ - now));
  }
  // True when the caller must do the period's work itself.
  [[nodiscard]] bool
  take_fallback(const layerc::core::TimePoint now) noexcept {
    if (!wanted_ || running_ || now < next_)
      return false;
    next_ = now + period_;
    acquire();
    return true;
  }

private:
  void acquire() noexcept {
    SetLastError(ERROR_SUCCESS);
    running_ = window_ != nullptr &&
               set_timer_(window_, id_, static_cast<UINT>(period_.count()),
                          nullptr) != 0;
    const DWORD error = running_ ? ERROR_SUCCESS : GetLastError();
    error_ = running_ || error != ERROR_SUCCESS ? error : ERROR_NO_SYSTEM_RESOURCES;
  }

  UINT_PTR id_;
  layerc::core::Milliseconds period_;
  SetTimerFunction set_timer_;
  HWND window_{};
  layerc::core::TimePoint next_{};
  DWORD error_{};
  bool wanted_{};
  bool running_{};
};

// A native modal loop (the tray menu) dispatches window messages but never
// returns to the daemon loop's deadlines. While one is open, this timer posts
// the same maintenance check to the window.
class ModalMaintenance {
public:
  ModalMaintenance(const HWND window, const UINT_PTR id) noexcept
      : window_(window), id_(id) {
    (void)SetTimer(window_, id_,
                   static_cast<UINT>(layerc::core::live_edit_lease_check.count()),
                   nullptr);
  }
  ~ModalMaintenance() { KillTimer(window_, id_); }
  ModalMaintenance(const ModalMaintenance &) = delete;
  ModalMaintenance &operator=(const ModalMaintenance &) = delete;

private:
  HWND window_;
  UINT_PTR id_;
};

// Shows a popup menu and returns once it closes; `open` is set meanwhile. A
// call from inside the open menu does nothing: one right-click can request the
// menu twice, and the second request must not end the first one's maintenance.
inline void track_menu(const HMENU menu, const UINT flags, const POINT at,
                       const HWND owner, const UINT_PTR maintenance_timer,
                       bool &open) noexcept {
  if (open) return;
  const ModalMaintenance maintenance(owner, maintenance_timer);
  open = true;
  TrackPopupMenu(menu, flags, at.x, at.y, 0, owner, nullptr);
  open = false;
}

} // namespace layerc::daemon
