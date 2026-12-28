#include "session_watch.hpp"

#include <string_view>
#include <utility>

namespace layerc::platform {
namespace {

std::string signal_rule(const char *interface, const char *member) {
  return std::string{"type='signal',sender='"} + login1_bus_name + "',interface='" + interface +
         "',member='" + member + "'";
}

// A variant holding a boolean, as Properties.Get and PropertiesChanged give it.
std::optional<bool> boolean_variant(sd_bus_message *message) {
  int value{};
  if (sd_bus_message_read(message, "v", "b", &value) < 0) return std::nullopt;
  return value != 0;
}

// LockedHint from PropertiesChanged(interface, changed, invalidated).
std::optional<bool> changed_lock_hint(sd_bus_message *signal) {
  const char *interface{};
  if (sd_bus_message_read(signal, "s", &interface) < 0 || interface == nullptr ||
      std::string_view{interface} != login1_session_interface ||
      sd_bus_message_enter_container(signal, 'a', "{sv}") <= 0)
    return std::nullopt;
  while (sd_bus_message_enter_container(signal, 'e', "sv") > 0) {
    const char *name{};
    if (sd_bus_message_read(signal, "s", &name) < 0 || name == nullptr) return std::nullopt;
    if (std::string_view{name} == "LockedHint") return boolean_variant(signal);
    if (sd_bus_message_skip(signal, "v") < 0 || sd_bus_message_exit_container(signal) < 0)
      return std::nullopt;
  }
  return std::nullopt;
}

} // namespace

void SessionWatch::want(const bool wanted, const std::string &session_id) {
  if (wanted == wanted_) return;
  wanted_ = wanted;
  session_id_ = session_id;
  session_path_.clear();
  asking_ = locked_ = interrupted_ = false;
  if (!wanted) {
    sleep_.reset();
    lock_.reset();
    unlock_.reset();
    properties_.reset();
    bus_.release(guard_);
    bus_.close();
    return;
  }
  if (!bus_.open_system(*loop_)) return;
  guard_ = make_bus_guard();
  sleep_ = bus_.add_match(
      signal_rule(login1_manager_interface, "PrepareForSleep"),
      [this](sd_bus_message *) { interrupted_ = true; }, guard_);
  lock_ = bus_.add_match(
      signal_rule(login1_session_interface, "Lock"),
      [this](sd_bus_message *signal) {
        if (!other_session(signal)) set_locked(true);
      },
      guard_);
  unlock_ = bus_.add_match(
      signal_rule(login1_session_interface, "Unlock"),
      [this](sd_bus_message *signal) {
        if (!other_session(signal)) set_locked(false);
      },
      guard_);
  // GNOME and KDE lock by themselves and only set the hint.
  properties_ = bus_.add_match(
      signal_rule("org.freedesktop.DBus.Properties", "PropertiesChanged"),
      [this](sd_bus_message *signal) {
        if (other_session(signal)) return;
        if (const auto hint = changed_lock_hint(signal)) set_locked(*hint);
      },
      guard_);
  find_session();
}

void SessionWatch::ask_again() {
  if (!wanted_) return;
  locked_ = false;
  if (!bus_.connected()) return;
  if (session_path_.empty())
    find_session();
  else
    read_lock_state(session_path_);
}

bool SessionWatch::take_interrupted() noexcept { return std::exchange(interrupted_, false); }

// Until this login session is known, any session's lock counts.
bool SessionWatch::other_session(sd_bus_message *signal) const {
  const char *path = sd_bus_message_get_path(signal);
  return !session_path_.empty() && (path == nullptr || session_path_ != path);
}

void SessionWatch::set_locked(const bool locked) {
  if (locked_ != locked) interrupted_ = true;
  locked_ = locked;
}

void SessionWatch::find_session() {
  if (session_id_.empty()) return ask_user();
  asking_ = bus_.call(
      login1_bus_name, login1_path, login1_manager_interface, "GetSession",
      [&](sd_bus_message *message) {
        return sd_bus_message_append(message, "s", session_id_.c_str());
      },
      [this](sd_bus_message *reply, const sd_bus_error *error) {
        const char *path{};
        if (error != nullptr || sd_bus_message_read(reply, "o", &path) < 0 || path == nullptr)
          return ask_user();
        read_lock_state(path);
      },
      guard_);
}

// A user service has no session of its own; Display is the graphical one.
void SessionWatch::ask_user() {
  asking_ = bus_.get_property(
      login1_bus_name, login1_user_path, login1_user_interface, "Display",
      [this](sd_bus_message *reply, const sd_bus_error *error) {
        const char *id{};
        const char *path{};
        if (error != nullptr || sd_bus_message_read(reply, "v", "(so)", &id, &path) < 0 ||
            id == nullptr || *id == '\0' || path == nullptr) {
          asking_ = false;
          return;
        }
        read_lock_state(path);
      },
      guard_);
}

void SessionWatch::read_lock_state(std::string path) {
  session_path_ = std::move(path);
  asking_ = bus_.get_property(
      login1_bus_name, session_path_.c_str(), login1_session_interface, "LockedHint",
      [this](sd_bus_message *reply, const sd_bus_error *error) {
        asking_ = false;
        if (error != nullptr) return;
        // A Lock signal that came first stands; not every locker sets the hint.
        if (const auto hint = boolean_variant(reply); hint && *hint) set_locked(true);
      },
      guard_);
}

} // namespace layerc::platform
