// X11 connection, extension probes and EWMH tracking (V2.6.1). Runs against
// Xvfb: the test publishes its own EWMH window-manager fixture, so the tracker
// is verified without a real WM. Returns 77 (ctest skip) when no $DISPLAY or no
// server is reachable.
#include "x11_display.hpp"
#include "x11_error.hpp"
#include "x11_window.hpp"

#include "test_support.hpp"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

using layerc::platform::X11Display;
using layerc::platform::X11WindowScan;
using layerc::platform::X11WindowSnapshot;
using layerc::platform::X11WindowTracker;

[[nodiscard]] std::string self_executable() {
  return layerc::platform::process_executable_path(::getpid());
}

[[nodiscard]] std::string basename_of(const std::string &path) {
  const auto slash = path.find_last_of('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

void set_window_property(Display *display, ::Window window, const char *atom_name, Atom type,
                         int format, const void *data, int count) {
  const Atom atom = XInternAtom(display, atom_name, False);
  XChangeProperty(display, window, atom, type, format, PropModeReplace,
                  static_cast<const unsigned char *>(data), count);
}

[[nodiscard]] X11Display open_display() {
  layerc::test::require_x11();
  std::string error;
  auto display = X11Display::open(error);
  if (!display) {
    std::fprintf(stderr, "skip: %s\n", error.c_str());
    layerc::test::skip();
  }
  return std::move(*display);
}

struct EwmhFixture {
  Display *raw;
  ::Window root;
  ::Window wm_window;
  ::Window client;

  explicit EwmhFixture(X11Display &display)
      : raw(reinterpret_cast<Display *>(display.raw())), root(DefaultRootWindow(raw)),
        wm_window(XCreateSimpleWindow(raw, root, 0, 0, 1, 1, 0, 0, 0)),
        client(XCreateSimpleWindow(raw, root, 10, 20, 300, 200, 0, 0, 0)) {
    XMapWindow(raw, client);
    XSync(raw, False);
    const unsigned long pid = static_cast<unsigned long>(::getpid());
    const char title[] = "Alpha Window";
    XClassHint hint{};
    hint.res_name = const_cast<char *>("alpha");
    hint.res_class = const_cast<char *>("AlphaApp");
    XSetClassHint(raw, client, &hint);
    const Atom utf8 = XInternAtom(raw, "UTF8_STRING", False);
    set_window_property(raw, client, "_NET_WM_NAME", utf8, 8, title,
                        static_cast<int>(std::strlen(title)));
    set_window_property(raw, client, "_NET_WM_PID", XA_CARDINAL, 32, &pid, 1);
    set_window_property(raw, root, "_NET_SUPPORTING_WM_CHECK", XA_WINDOW, 32, &wm_window, 1);
    set_window_property(raw, wm_window, "_NET_SUPPORTING_WM_CHECK", XA_WINDOW, 32, &wm_window, 1);
    set_window_property(raw, root, "_NET_CLIENT_LIST", XA_WINDOW, 32, &client, 1);
    set_window_property(raw, root, "_NET_ACTIVE_WINDOW", XA_WINDOW, 32, &client, 1);
    XFlush(raw);
  }

  ~EwmhFixture() {
    XDestroyWindow(raw, client);
    XDestroyWindow(raw, wm_window);
    for (const char *name : {"_NET_SUPPORTING_WM_CHECK", "_NET_CLIENT_LIST", "_NET_ACTIVE_WINDOW"})
      XDeleteProperty(raw, root, XInternAtom(raw, name, False));
    XSync(raw, False);
  }
};

void probe_extensions() {
  using layerc::test::expect;
  auto display = open_display();
  const auto &probe = display.probe();
  expect(probe.connected, "probe reports the connection");
  expect(display.fd() >= 0, "connection exposes a pollable fd");
  expect(display.root() != 0, "root window id is published");
  expect(probe.xi2.present && probe.xi2.major >= 2, "XI2 >= 2.0 present");
  expect(probe.shape.present, "Shape present");
  expect(probe.randr.present, "RandR present");
  expect(display.pending_events() >= 0, "pending query does not fault");
}

void error_traps() {
  using layerc::test::expect;
  auto display = open_display();
  auto *raw = reinterpret_cast<Display *>(display.raw());
  const ::Window root = DefaultRootWindow(raw);
  // Traps synchronize the guarded serial range, and a late BadWindow cannot
  // leak into the next operation.
  const ::Window destroyed = XCreateSimpleWindow(raw, root, 0, 0, 1, 1, 0, 0, 0);
  XDestroyWindow(raw, destroyed);
  XSync(raw, False);
  {
    layerc::platform::X11ErrorTrap trap{raw};
    XMapWindow(raw, destroyed);
    expect(!trap.ok(), "trap observes an asynchronous BadWindow");
  }
  {
    layerc::platform::X11ErrorTrap trap{raw};
    expect(trap.ok(), "next trap is not poisoned by a late error");
  }
}

void ewmh_scan_and_fallback() {
  using layerc::test::expect;
  auto display = open_display();
  EwmhFixture fixture(display);
  std::string reopen_error;
  auto tracker_display = X11Display::open(reopen_error);
  if (!expect(tracker_display.has_value(), "reopen after publishing EWMH")) return;
  expect(tracker_display->probe().ewmh, "EWMH advertised once _NET_SUPPORTING_WM_CHECK is set");

  X11WindowTracker tracker(*tracker_display);
  const X11WindowScan scan = tracker.scan();
  expect(scan.authoritative, "scan uses the EWMH client list");
  expect(scan.warning.empty(), "no warning on the EWMH path");
  expect(scan.truncated == 0, "small scans are not truncated");

  const X11WindowSnapshot *found = nullptr;
  for (const auto &snapshot : scan.windows)
    if (snapshot.window == static_cast<std::uint64_t>(fixture.client)) found = &snapshot;
  expect(found != nullptr, "fixture window appears in the EWMH scan");
  if (found != nullptr) {
    expect(found->title == "Alpha Window", "title comes from _NET_WM_NAME");
    expect(found->class_name == "AlphaApp", "class comes from WM_CLASS res_class");
    expect(found->instance_name == "alpha", "instance comes from WM_CLASS res_name");
    expect(found->pid.has_value() && *found->pid == static_cast<std::uint32_t>(::getpid()),
           "pid comes from _NET_WM_PID");
    expect(found->executable_name == basename_of(self_executable()),
           "executable name resolves for a same-UID pid");
    expect(!found->executable_path.empty() && found->executable_path.front() == '/',
           "executable path is absolute when resolvable");
    expect(found->x == 10 && found->y == 20, "root-relative position");
    expect(found->width == 300 && found->height == 200, "geometry");
    expect(found->active, "active window flagged");
    expect(!found->fullscreen && !found->hidden, "no _NET_WM_STATE flags on the fixture");
  }
  expect(scan.active.has_value() && *scan.active == static_cast<std::uint64_t>(fixture.client),
         "_NET_ACTIVE_WINDOW published");

  // A minimized window is unmapped but stays in the client list.
  XUnmapWindow(fixture.raw, fixture.client);
  XSync(fixture.raw, False);
  const X11WindowScan minimized = tracker.scan();
  expect(minimized.authoritative && minimized.windows.empty() &&
             minimized.unmapped ==
                 std::vector<std::uint64_t>{static_cast<std::uint64_t>(fixture.client)},
         "a listed window that is unmapped is reported apart from the candidates");
  XMapWindow(fixture.raw, fixture.client);
  XSync(fixture.raw, False);
  expect(tracker.scan().unmapped.empty(), "a restored window is an ordinary candidate again");

  // --- bounded fallback: drop the client list, keep the root children ------
  XDeleteProperty(fixture.raw, fixture.root, XInternAtom(fixture.raw, "_NET_CLIENT_LIST", False));
  XFlush(fixture.raw);
  const X11WindowScan fallback = tracker.scan();
  expect(!fallback.authoritative, "empty client list falls back");
  expect(!fallback.warning.empty(), "fallback reports a reason");
  bool fallback_found = false;
  for (const auto &snapshot : fallback.windows)
    if (snapshot.window == static_cast<std::uint64_t>(fixture.client)) fallback_found = true;
  expect(fallback_found, "root-child fallback still finds the mapped window");
}

void one_window_can_be_asked_about() {
  using layerc::test::expect;
  auto publisher = open_display();
  auto *raw = reinterpret_cast<Display *>(publisher.raw());
  auto display = open_display();
  const X11WindowTracker tracker(display);
  const ::Window window = XCreateSimpleWindow(raw, DefaultRootWindow(raw), 0, 0, 40, 40, 0, 0, 0);
  const auto id = static_cast<std::uint64_t>(window);
  XMapWindow(raw, window);
  XSync(raw, False);
  expect(!tracker.closed(id), "an open window is not closed");
  XUnmapWindow(raw, window);
  XSync(raw, False);
  expect(!tracker.closed(id), "neither is an unmapped one");
  XDestroyWindow(raw, window);
  XSync(raw, False);
  // This server has no client list, so a scan alone cannot settle it.
  expect(!tracker.scan().authoritative && tracker.closed(id),
         "a destroyed window is closed although no authoritative list says so");
  expect(!tracker.closed(0) && !tracker.closed(id | (std::uint64_t{1} << 40U)),
         "an id that is no XID is never asked about");
}

void window_change_notifications() {
  using layerc::test::expect;
  auto publisher = open_display();
  EwmhFixture fixture(publisher);
  auto display = open_display();
  X11WindowTracker tracker(display);
  (void)tracker.scan();
  (void)tracker.poll_changes();
  auto sync = [&] {
    XSync(fixture.raw, False);
    XSync(display.raw(), False);
  };

  const char renamed[] = "Now Matchable";
  set_window_property(fixture.raw, fixture.client, "_NET_WM_NAME",
                      XInternAtom(fixture.raw, "UTF8_STRING", False), 8, renamed,
                      static_cast<int>(std::strlen(renamed)));
  sync();
  expect(tracker.poll_changes(), "client-only title mutation wakes discovery");
  const auto renamed_scan = tracker.scan();
  layerc::core::GameMatch match;
  match.window_title = renamed;
  expect(layerc::platform::match_window(renamed_scan, match) != nullptr,
         "the awakened scan admits a newly matching title");

  XMoveResizeWindow(fixture.raw, fixture.client, 45, 65, 220, 160);
  sync();
  expect(tracker.poll_changes(), "client-only geometry mutation wakes discovery");
  const auto moved = tracker.find(fixture.client);
  expect(moved && moved->x == 45 && moved->y == 65 && moved->width == 220 && moved->height == 160,
         "the awakened scan updates overlay anchoring geometry");

  XClassHint hint{const_cast<char *>("changed"), const_cast<char *>("ChangedClass")};
  XSetClassHint(fixture.raw, fixture.client, &hint);
  sync();
  expect(tracker.poll_changes(), "client-only WM_CLASS mutation wakes discovery");
  const unsigned long missing_pid = 4000000;
  set_window_property(fixture.raw, fixture.client, "_NET_WM_PID", XA_CARDINAL, 32, &missing_pid, 1);
  sync();
  expect(tracker.poll_changes(), "client-only PID mutation wakes discovery");

  XDeleteProperty(fixture.raw, fixture.root, XInternAtom(fixture.raw, "_NET_CLIENT_LIST", False));
  sync();
  (void)tracker.poll_changes();
  (void)tracker.scan();
  const auto child = XCreateSimpleWindow(fixture.raw, fixture.root, 5, 5, 40, 40, 0, 0, 0);
  XMapWindow(fixture.raw, child);
  sync();
  expect(tracker.poll_changes(), "fallback creation/map wakes discovery without root properties");
  expect(tracker.find(child).has_value(), "fallback admits the new mapped child");
  (void)tracker.poll_changes();
  XUnmapWindow(fixture.raw, child);
  sync();
  expect(tracker.poll_changes(), "fallback unmap wakes discovery");
  expect(!tracker.find(child), "unmapped fallback child is no longer admitted");
  (void)tracker.poll_changes();
  XDestroyWindow(fixture.raw, child);
  sync();
  expect(tracker.poll_changes(), "fallback destruction wakes discovery");
  expect(!tracker.poll_changes(), "an unchanged tracker has no periodic rescan hint");
}

void ignored_overlay_notifications() {
  using layerc::test::expect;
  auto publisher = open_display();
  auto display = open_display();
  auto *raw = reinterpret_cast<Display *>(publisher.raw());
  const auto root = static_cast<::Window>(publisher.root());
  X11WindowTracker tracker(display);
  XSetWindowAttributes attributes{};
  attributes.override_redirect = True;
  const auto ignored = XCreateWindow(raw, root, 10, 10, 40, 40, 0, CopyFromParent, InputOutput,
                                     CopyFromParent, CWOverrideRedirect, &attributes);
  tracker.ignore_windows({ignored});
  const auto sync = [&] {
    XSync(raw, False);
    XSync(display.raw(), False);
  };
  sync();
  expect(!tracker.poll_changes(), "ignored overlay creation does not wake discovery");
  XMapWindow(raw, ignored);
  XMoveResizeWindow(raw, ignored, 20, 20, 50, 50);
  sync();
  expect(!tracker.poll_changes(), "ignored overlay map/configure do not wake discovery");
  const auto foreign = XCreateWindow(raw, root, 0, 0, 60, 60, 0, CopyFromParent, InputOutput,
                                     CopyFromParent, CWOverrideRedirect, &attributes);
  XMapRaised(raw, foreign);
  sync();
  expect(tracker.poll_changes(), "non-ignored window creation/map wake discovery");
  XRaiseWindow(raw, ignored);
  sync();
  expect(!tracker.poll_changes(), "ignored overlay raise does not wake discovery");
  XMoveWindow(raw, foreign, 30, 30);
  XRaiseWindow(raw, foreign);
  sync();
  expect(tracker.poll_changes(), "non-ignored window configure/raise wake discovery");
  XUnmapWindow(raw, ignored);
  XReparentWindow(raw, ignored, foreign, 0, 0);
  XDestroyWindow(raw, ignored);
  sync();
  expect(!tracker.poll_changes(), "ignored overlay unmap/reparent/destroy do not wake discovery");
  XEvent root_event{};
  root_event.type = ConfigureNotify;
  root_event.xconfigure.event = root;
  root_event.xconfigure.window = root;
  expect(tracker.observe(root_event), "root configure notifications remain visible");
  root_event.type = PropertyNotify;
  root_event.xproperty.window = root;
  expect(tracker.observe(root_event), "root property notifications remain visible");
  tracker.ignore_windows({});
  XDestroyWindow(raw, foreign);
  sync();
  expect(tracker.poll_changes(), "non-ignored destruction remains visible");
}

void proc_resolution() {
  using layerc::test::expect;
  // --- /proc resolution ---------------------------------------------------
  expect(layerc::platform::process_executable_path(static_cast<std::uint32_t>(::getpid())) ==
             self_executable(),
         "same-UID pid resolves its executable");
  expect(layerc::platform::process_executable_path(4000000).empty(),
         "unknown pid resolves to nothing");
  const auto init_path = layerc::platform::process_executable_path(1);
  expect(init_path.empty() || init_path.front() == '/',
         "another user's pid resolves to nothing or an absolute path");
}

void windows_program_resolution() {
  using layerc::test::expect;
  using namespace std::string_view_literals;
  const auto is = [](std::string_view executable, std::string_view command_line,
                     std::string_view expected, const char *what) {
    expect(layerc::platform::windows_program_argument(executable, command_line) == expected, what);
  };
  constexpr auto loader = "/proton/files/bin/wine64-preloader"sv;
  is(loader, "Z:\\games\\Foo\\Foo.exe\0-windowed\0"sv, "Z:\\games\\Foo\\Foo.exe",
     "a Proton process names its program first");
  is(loader, "/proton/wine64-preloader\0/proton/wine64\0Z:\\Foo.EXE\0"sv, "Z:\\Foo.EXE",
     "the loader and preloader are skipped");
  is(loader, "wine64\0explorer\0/desktop\0Z:\\Foo.exe\0"sv, "",
     "a later argument is not the program");
  is(loader, "Z:\\Foo.exe"sv, "Z:\\Foo.exe", "the final terminator may be missing");
  is(loader, "\xFF.exe\0"sv, "", "an undecodable program is not reported");
  is(loader, ""sv, "", "an empty command line has no program");
  is("/usr/bin/python3"sv, "python3\0Foo.exe\0"sv, "", "only a Wine loader runs a Windows program");
  expect(layerc::platform::process_windows_program(static_cast<std::uint32_t>(::getpid()),
                                                   self_executable())
             .empty(),
         "a native process has no Windows program");
}

void window_matching() {
  using layerc::test::expect;
  // --- matching (pure: needs no server) -----------------------------------
  X11WindowScan fake;
  X11WindowSnapshot first;
  first.window = 1;
  first.executable_name = "game.exe";
  first.executable_path = "/usr/bin/game.exe";
  first.class_name = "steam_app";
  first.title = "Some Game";
  X11WindowSnapshot second;
  second.window = 2;
  second.executable_name = "game.exe";
  second.class_name = "Unrelated";
  second.title = "Idle";
  second.active = true;
  fake.windows = {first, second};
  fake.active = 2;

  layerc::core::GameMatch by_name;
  by_name.executable_name = "GAME.EXE";
  expect(layerc::platform::match_window(fake, by_name) == &fake.windows[1],
         "executable-name matching prefers the active window");

  layerc::core::GameMatch by_path;
  by_path.executable_path = "/usr/bin/other.bin";
  expect(layerc::platform::match_window(fake, by_path) == nullptr,
         "exact path opt-in does not match a different binary");

  layerc::core::GameMatch by_class;
  by_class.window_class = "Steam";
  expect(layerc::platform::match_window(fake, by_class) == &fake.windows[0],
         "class match is a substring fold");

  layerc::core::GameMatch by_title;
  by_title.window_title = "some game";
  expect(layerc::platform::match_window(fake, by_title) == &fake.windows[0],
         "title match is a case-folded substring");

  layerc::core::GameMatch global_only;
  global_only.global = true;
  expect(layerc::platform::match_window(fake, global_only) == &fake.windows[1],
         "global profiles follow the active window");

  layerc::core::GameMatch no_identity;
  expect(layerc::platform::match_window(fake, no_identity) == nullptr,
         "a profile without identity fields never matches");
  X11WindowScan empty_scan;
  expect(layerc::platform::match_window(empty_scan, by_name) == nullptr,
         "no windows means no match");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(probe_extensions), LAYERC_TEST_CASE(error_traps),
                 LAYERC_TEST_CASE(ewmh_scan_and_fallback),
                 LAYERC_TEST_CASE(one_window_can_be_asked_about),
                 LAYERC_TEST_CASE(window_change_notifications),
                 LAYERC_TEST_CASE(ignored_overlay_notifications), LAYERC_TEST_CASE(proc_resolution),
                 LAYERC_TEST_CASE(windows_program_resolution), LAYERC_TEST_CASE(window_matching))
