// logind's lock and sleep reports, from a fake login1 on the private test bus.
// The user's system bus is never contacted.
#include "session_watch.hpp"

#include "linux_dbus_test_support.hpp"

#include <cstdlib>
#include <string>
#include <vector>

namespace {
using namespace layerc::platform;
using layerc::test::expect;
namespace fixture = layerc::test::dbus;

constexpr const char *own_session = "/org/freedesktop/login1/session/own";
constexpr const char *other_session = "/org/freedesktop/login1/session/other";

struct FakeLogin {
  fixture::Peer peer{fixture::peer(login1_bus_name)};
  int locked{};
  bool knows_session{true};
  std::vector<BusSlot> slots;

  static int get_session(sd_bus_message *call, void *data, sd_bus_error *error) {
    const auto &self = *static_cast<FakeLogin *>(data);
    const char *id{};
    if (sd_bus_message_read(call, "s", &id) < 0) return -EINVAL;
    if (!self.knows_session || std::string{id} != "own")
      return sd_bus_error_set(error, "org.freedesktop.login1.NoSuchSession", "none");
    return sd_bus_reply_method_return(call, "o", own_session);
  }
  static int display(sd_bus *, const char *, const char *, const char *, sd_bus_message *reply,
                     void *, sd_bus_error *) {
    return sd_bus_message_append(reply, "(so)", "own", own_session);
  }
  static int hint(sd_bus *, const char *, const char *, const char *, sd_bus_message *reply,
                  void *data, sd_bus_error *) {
    return sd_bus_message_append(reply, "b", static_cast<FakeLogin *>(data)->locked);
  }

  FakeLogin() {
    static const sd_bus_vtable manager[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_METHOD("GetSession", "s", "o", get_session, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_VTABLE_END};
    static const sd_bus_vtable user[] = {SD_BUS_VTABLE_START(0),
                                         SD_BUS_PROPERTY("Display", "(so)", display, 0, 0),
                                         SD_BUS_VTABLE_END};
    static const sd_bus_vtable session[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_PROPERTY("LockedHint", "b", hint, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
        SD_BUS_VTABLE_END};
    slots.push_back(
        fixture::method(peer.get(), login1_path, login1_manager_interface, manager, this));
    slots.push_back(
        fixture::method(peer.get(), login1_user_path, login1_user_interface, user, this));
    for (const auto *path : {own_session, other_session})
      slots.push_back(fixture::method(peer.get(), path, login1_session_interface, session, this));
  }
  void signal(const char *path, const char *member) {
    expect(sd_bus_emit_signal(peer.get(), path, login1_session_interface, member, "") >= 0,
           "the fake login1 emits a session signal");
  }
  void set_hint(const char *path, const bool value) {
    locked = value;
    expect(sd_bus_emit_properties_changed(peer.get(), path, login1_session_interface, "LockedHint",
                                          nullptr) >= 0,
           "the fake login1 reports its hint");
  }
  void sleep(const bool starting) {
    expect(sd_bus_emit_signal(peer.get(), login1_path, login1_manager_interface, "PrepareForSleep",
                              "b", static_cast<int>(starting)) >= 0,
           "the fake login1 reports a sleep");
  }
};

// Both ends run on the private session bus that stands in for the system bus.
bool use_private_bus() {
  const char *address = std::getenv("DBUS_SESSION_BUS_ADDRESS");
  return expect(address != nullptr && ::setenv("DBUS_SYSTEM_BUS_ADDRESS", address, 1) == 0,
                "the private bus stands in for the system bus");
}

void lock_and_sleep_interrupt() {
  if (!use_private_bus()) return;
  EventLoop loop;
  FakeLogin login;
  SessionWatch watch{loop};
  const auto pump = [&](const auto &done) {
    return fixture::pump(watch.bus(), {login.peer.get()}, done);
  };
  expect(!watch.locked() && !watch.bus().connected(), "nothing is asked without a shown key");
  watch.want(true, "own");
  expect(watch.locked(), "until logind answers, the session counts as locked");
  expect(pump([&] { return !watch.locked(); }) && !watch.take_interrupted(),
         "an unlocked session is confirmed without an interruption");

  login.signal(other_session, "Lock");
  login.set_hint(other_session, true);
  login.locked = 0;
  login.signal(own_session, "Lock");
  expect(pump([&] { return watch.locked(); }) && watch.take_interrupted() &&
             !watch.take_interrupted(),
         "this session's Lock interrupts once");
  login.signal(own_session, "Unlock");
  expect(pump([&] { return !watch.locked(); }) && watch.take_interrupted(),
         "Unlock ends it and interrupts too");
  login.signal(other_session, "Lock");
  (void)pump([] { return false; });
  expect(!watch.locked() && !watch.take_interrupted(), "another session's lock does not count");

  login.set_hint(own_session, true);
  expect(pump([&] { return watch.locked(); }) && watch.take_interrupted(),
         "a locker that only sets the hint is noticed");
  login.set_hint(own_session, false);
  expect(pump([&] { return !watch.locked(); }) && watch.take_interrupted(), "and its unlock too");

  login.sleep(true);
  bool interrupted{};
  expect(pump([&] { return interrupted = watch.take_interrupted() || interrupted; }) &&
             !watch.locked(),
         "a sleep interrupts without locking");
  watch.want(false, {});
  expect(!watch.bus().connected() && !watch.locked(), "without a shown key the bus is let go");
}

void a_lock_that_never_ends_can_be_asked_about() {
  if (!use_private_bus()) return;
  EventLoop loop;
  FakeLogin login;
  login.knows_session = false; // a user service: only the user's Display is known
  login.locked = 1;
  SessionWatch watch{loop};
  const auto pump = [&](const auto &done) {
    return fixture::pump(watch.bus(), {login.peer.get()}, done);
  };
  watch.want(true, {});
  expect(pump([&] { return watch.take_interrupted(); }) && watch.locked(),
         "a session that is already locked is found through the user's display session");
  login.locked = 0;
  watch.ask_again();
  expect(watch.locked() && pump([&] { return !watch.locked(); }),
         "asking again ends a lock whose unlock was never reported");
}

void a_missing_login_service_is_no_lock() {
  if (!use_private_bus()) return;
  EventLoop loop;
  SessionWatch watch{loop};
  watch.want(true, "own");
  expect(fixture::pump(watch.bus(), {}, [&] { return !watch.locked(); }) &&
             !watch.take_interrupted(),
         "without logind the display works, and a lock goes unnoticed");
  watch.want(false, {});
  const layerc::test::ScopedEnvironment nowhere("DBUS_SYSTEM_BUS_ADDRESS",
                                                "unix:path=/nonexistent/layerc-bus");
  watch.want(true, "own");
  expect(!watch.bus().connected() && !watch.locked(), "nor does an unreachable bus block it");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(lock_and_sleep_interrupt),
                 LAYERC_TEST_CASE(a_lock_that_never_ends_can_be_asked_about),
                 LAYERC_TEST_CASE(a_missing_login_service_is_no_lock))
