#pragma once

// What logind says about this login session: locked, unlocked, or the machine
// about to sleep. LayerD listens only while an overlay shows key presses, and
// only reads: it never locks, inhibits or changes anything. A screen locker that
// tells logind nothing is not noticed.

#include "dbus_connection.hpp"

#include <optional>
#include <string>

namespace layerc::platform {

inline constexpr const char *login1_bus_name = "org.freedesktop.login1";
inline constexpr const char *login1_path = "/org/freedesktop/login1";
inline constexpr const char *login1_user_path = "/org/freedesktop/login1/user/self";
inline constexpr const char *login1_manager_interface = "org.freedesktop.login1.Manager";
inline constexpr const char *login1_session_interface = "org.freedesktop.login1.Session";
inline constexpr const char *login1_user_interface = "org.freedesktop.login1.User";

class SessionWatch {
public:
  explicit SessionWatch(EventLoop &loop) noexcept : loop_(&loop) {}
  SessionWatch(const SessionWatch &) = delete;
  SessionWatch &operator=(const SessionWatch &) = delete;

  // Connects to the system bus, or lets it go. `session_id` is the user's
  // XDG_SESSION_ID; without one, logind names the user's graphical session. A
  // failed connection is not retried until the next change.
  void want(bool wanted, const std::string &session_id);
  bool dispatch() { return bus_.dispatch(); }
  [[nodiscard]] std::optional<core::TimePoint> next_deadline() const noexcept {
    return bus_.next_deadline();
  }

  // The session is locked, or logind has not yet said that it is not. A locker
  // may never report the unlock; ask_again() is the way out.
  [[nodiscard]] bool locked() const noexcept {
    return locked_ || (asking_ && bus_.connected());
  }
  // The user acted, so the session is not locked now; logind is asked again.
  void ask_again();
  // True once after a lock, an unlock, or either end of a sleep.
  [[nodiscard]] bool take_interrupted() noexcept;

  [[nodiscard]] BusConnection &bus() noexcept { return bus_; }

private:
  void find_session();
  void ask_user();
  void read_lock_state(std::string path);
  void set_locked(bool locked);
  [[nodiscard]] bool other_session(sd_bus_message *signal) const;

  EventLoop *loop_;
  BusConnection bus_;
  BusGuard guard_;
  BusSlot sleep_, lock_, unlock_, properties_;
  std::string session_id_;
  std::string session_path_;
  bool wanted_{};
  bool asking_{};
  bool locked_{};
  bool interrupted_{};
};

} // namespace layerc::platform
