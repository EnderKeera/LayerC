// The daemon's opted-in evdev route: demand-driven open/close on the shared
// EventLoop, synthetic FIFO streams feeding the session registry, hotplug
// re-registration and the permission fallback reason.
// No display is needed. The FIFO writers are test-only; product sources never
// write a device (tools/tests/test_evdev_boundary.cmake).
#include "display_selection.hpp"
#include "display_route.hpp"
#include "evdev_route.hpp"
#include "input_service.hpp"
#include "daemon_host.hpp"

#include "layerc/core/profile.hpp"
#include "layerc/platform/profile_store_linux.hpp"
#include "layerc/runtime/daemon_kernel.hpp"

#include "storable_profile.hpp"
#include "test_support.hpp"

#include <linux/input.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using layerc::test::expect;
using namespace layerc::platform;
using layerc::daemon::InputOptions;
using layerc::daemon::InputSelection;

EvdevDeviceBits keyboard_bits() {
  EvdevDeviceBits bits;
  bits.name = "Synthetic keyboard";
  for (const unsigned key :
       {KEY_A, KEY_B, KEY_C,     KEY_D,     KEY_E, KEY_F,         KEY_G,         KEY_H,
        KEY_I, KEY_J, KEY_K,     KEY_L,     KEY_M, KEY_N,         KEY_O,         KEY_P,
        KEY_Q, KEY_R, KEY_S,     KEY_T,     KEY_U, KEY_V,         KEY_W,         KEY_X,
        KEY_Y, KEY_Z, KEY_SPACE, KEY_ENTER, KEY_0, KEY_LEFTSHIFT, KEY_RIGHTSHIFT})
    bits.keys.set(key);
  return bits;
}
EvdevDeviceBits mouse_bits() {
  EvdevDeviceBits bits;
  bits.name = "Synthetic mouse";
  bits.keys.set(BTN_LEFT).set(BTN_RIGHT).set(BTN_MIDDLE).set(BTN_SIDE).set(BTN_EXTRA);
  bits.relative_axes.set(REL_X).set(REL_Y).set(REL_WHEEL);
  return bits;
}

struct FakeDevice {
  EvdevDeviceBits bits;
  int probe_error{};
};
class FakeBackend final : public EvdevDeviceBackend {
public:
  std::map<std::string, FakeDevice> entries;
  bool passive_flags{true};
  int probe(const int fd, const std::filesystem::path &path, EvdevDeviceBits &bits) override {
    const int flags = ::fcntl(fd, F_GETFL);
    passive_flags = passive_flags && (flags & O_ACCMODE) == O_RDONLY && (flags & O_NONBLOCK) != 0 &&
                    (::fcntl(fd, F_GETFD) & FD_CLOEXEC) != 0;
    const auto found = entries.find(path.filename().string());
    if (found == entries.end()) return ENOTTY;
    bits = found->second.bits;
    return found->second.probe_error;
  }
  int key_state(int, std::bitset<KEY_CNT> &down) override {
    down.reset();
    return 0;
  }
  int absolute_value(int, std::uint16_t, int &value) override {
    value = 0;
    return 0;
  }
};

bool ok(const layerc::runtime::ServiceReconcileResult &result) {
  return result.status == layerc::runtime::ServiceReconcileStatus::ok;
}

std::optional<layerc::core::GameProfile> fixture_profile() {
  // Q's physical scan code is 16.
  const std::string json =
      R"json({"schemaVersion":1,"id":"evdev-fixture","name":"Fixture","game":{"global":true},)json"
      R"json("cooldowns":[{"id":"dash","name":"Dash","durationMs":60000}],)json"
      R"json("panels":[{"id":"main","name":"Main","cooldowns":["dash"]}],)json"
      R"json("bindings":[{"cooldownId":"dash","chord":[{"device":"keyboard","code":16}]}]})json";
  auto parsed = layerc::core::parse_profile_json(json);
  if (auto *profile = std::get_if<layerc::core::GameProfile>(&parsed)) return std::move(*profile);
  std::fprintf(stderr, "profile parse failed: %s\n",
               std::get<layerc::core::ProfileError>(parsed).message.c_str());
  return std::nullopt;
}

WindowScan active_scan() {
  WindowScan scan;
  WindowSnapshot window;
  window.window = 0x1234;
  window.active = true;
  scan.windows.push_back(window);
  scan.active = window.window;
  return scan;
}

struct Fixture {
  layerc::test::TempDirectory temp{"layerc-evdev-daemon"};
  layerc::test::ScopedEnvironment config{"XDG_CONFIG_HOME", temp.path() / "config"};
  layerc::test::ScopedEnvironment data{"XDG_DATA_HOME", temp.path() / "data"};
  std::filesystem::path devices{temp.path() / "input"};
  std::shared_ptr<FakeBackend> backend{std::make_shared<FakeBackend>()};
  layerc::platform::EventLoop loop;
  std::map<std::string, int> writers;

  Fixture() { std::filesystem::create_directories(devices); }
  ~Fixture() {
    for (const auto &[name, fd] : writers) {
      (void)name;
      ::close(fd);
    }
  }
  [[nodiscard]] InputOptions options(InputSelection selection = InputSelection::evdev) const {
    return {.selection = selection, .device_dir = devices, .backend = backend};
  }
  void add(const std::string &name, EvdevDeviceBits bits, const int probe_error = 0) {
    backend->entries[name] = {std::move(bits), probe_error};
    expect(::mkfifo((devices / name).c_str(), 0600) == 0, "create event FIFO");
  }
  void connect(const std::string &name) {
    const int fd = ::open((devices / name).c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (expect(fd >= 0, "connect test-only FIFO writer")) writers[name] = fd;
  }
  void send(const std::string &name, const unsigned short type, const unsigned short code,
            const int value) {
    input_event record{};
    record.type = type;
    record.code = code;
    record.value = value;
    if (!expect(writers.contains(name), "FIFO writer exists")) return;
    expect(::write(writers.at(name), &record, sizeof(record)) == sizeof(record),
           "send test-only synthetic input record");
  }
  void key(const std::string &name, const unsigned short code, const bool down) {
    send(name, EV_KEY, code, down ? 1 : 0);
    send(name, EV_SYN, SYN_REPORT, 0);
  }
  // One loop iteration: the route's descriptors must be the ones that wake.
  std::vector<int> wake(const int timeout_ms = 1000) {
    const auto woke = loop.poll_once(timeout_ms);
    return woke.fd ? loop.ready_fds() : std::vector<int>{};
  }
};

struct Engine {
  layerc::daemon::SessionRegistry registry;
  // Owned like DisplayAdapters owns it; the service only borrows it.
  layerc::daemon::EvdevInputRoute route;
  layerc::daemon::InputService service{registry};
  layerc::platform::StoredProfile stored;
  layerc::runtime::CapabilityDemand demand;
  std::vector<layerc::daemon::PassiveInputSource *> sources;

  // The fixture profile, or one that a test stored itself.
  [[nodiscard]] bool start(Fixture &fixture, const InputOptions &options,
                           std::optional<layerc::platform::StoredProfile> saved = std::nullopt) {
    const auto roots = layerc::platform::profile_store_roots();
    if (!expect(layerc::platform::ensure_profile_store_roots(roots), "isolated store"))
      return false;
    if (saved) {
      stored = std::move(*saved);
    } else {
      auto profile = fixture_profile();
      if (!expect(profile.has_value(), "fixture profile parses")) return false;
      stored = {roots.config_profiles / "evdev.json", std::move(*profile)};
    }
    registry.configure(std::span{&stored, 1});
    registry.refresh(active_scan());
    demand = layerc::runtime::calculate_capability_demand(registry.session_requests(), false);
    route.attach(fixture.loop);
    route.configure(options);
    // No X display in this fixture: the route boundary supplies evdev only when opted in.
    sources =
        layerc::daemon::select_input_sources(route.enabled() ? &route : nullptr, nullptr, false);
    service.use_sources(sources);
    return expect(registry.session_count() == 1 &&
                      demand.required(layerc::runtime::Capability::input),
                  "a global binding session demands input");
  }

  [[nodiscard]] bool selected() const { return !sources.empty() && sources.front() == &route; }
  [[nodiscard]] std::vector<std::string> tokens() const {
    return layerc::daemon::input_route_status(route, nullptr, false,
                                              layerc::daemon::needed_devices(registry.sessions()))
        .evdev_reasons;
  }
};

void test_opt_out_never_opens() {
  Fixture fixture;
  fixture.add("event0", keyboard_bits());
  Engine engine;
  if (!engine.start(fixture, fixture.options(InputSelection::automatic))) return;
  const auto result = engine.service.reconcile(engine.demand);
  expect(!ok(result), "without the opt-in and without X there is no input source");
  expect(!engine.selected() && !engine.route.attached() && engine.service.resources().handles == 0,
         "no device is opened without the opt-in");
  expect(!fixture.loop.poll_once(0).fd, "no descriptor was registered");
  expect(engine.sources.empty() && !engine.route.enabled(), "the route reports no opt-in");
}

void test_opted_in_stream_and_hotplug() {
  Fixture fixture;
  fixture.add("event0", keyboard_bits());
  Engine engine;
  if (!engine.start(fixture, fixture.options())) return;
  expect(engine.selected(), "without X the opted-in evdev route is selected");
  expect(engine.service.resources().handles == 0, "nothing opens before demand reconciles");
  if (!expect(ok(engine.service.reconcile(engine.demand)), "evdev serves the demand")) return;
  expect(fixture.backend->passive_flags, "devices open read-only, nonblocking, close-on-exec");
  expect(engine.route.attached() && engine.service.attached() == &engine.route &&
             engine.service.resources().handles == 2,
         "one device plus the hotplug watch are held");
  expect(engine.service.unavailable().empty(), "the keyboard the binding needs is present");
  expect(engine.route.attached() && engine.tokens().empty(), "the evdev row is active");

  fixture.connect("event0");
  fixture.key("event0", KEY_Q, true);
  auto ready = fixture.wake();
  expect(!ready.empty(), "the device descriptor wakes the shared loop");
  auto dispatch = engine.service.poll(ready);
  expect(dispatch.events == 1 &&
             std::ranges::find(dispatch.triggered, "dash") != dispatch.triggered.end(),
         "a passive evdev press triggers the bound cooldown");
  fixture.key("event0", KEY_Q, false);
  dispatch = engine.service.poll(fixture.wake());
  expect(dispatch.events == 1 && dispatch.triggered.empty(), "the release triggers nothing");
  expect(engine.registry.sessions().front().last_input_match.starts_with("keyboard:16:"),
         "the session records the evdev match like XI2");

  // Hotplug: a new device is registered on the loop, a removed one leaves.
  fixture.add("event1", mouse_bits());
  dispatch = engine.service.poll(fixture.wake());
  expect(dispatch.devices_changed && engine.service.resources().handles == 3,
         "a hotplugged device is opened and registered");
  std::filesystem::remove(fixture.devices / "event1");
  dispatch = engine.service.poll(fixture.wake());
  expect(dispatch.devices_changed && engine.service.resources().handles == 2,
         "a removed device is closed and unregistered");
  expect(!fixture.loop.poll_once(0).fd, "no stale descriptor stays in the poll set");

  // Zero demand releases every device and registration.
  engine.service.quiesce();
  expect(!engine.route.attached() && engine.service.resources().handles == 0,
         "quiesce closes the evdev source");
  expect(!fixture.loop.poll_once(0).fd, "quiesce unregisters every descriptor");
  expect(engine.service.poll(ready).events == 0, "a closed route reads nothing");
}

void test_permission_denied_reason() {
  Fixture fixture;
  fixture.add("event0", keyboard_bits(), EACCES);
  Engine engine;
  if (!engine.start(fixture, fixture.options())) return;
  const auto result = engine.service.reconcile(engine.demand);
  expect(!ok(result) && !engine.route.attached() && engine.service.resources().handles == 0,
         "a route that can read no device is released, not kept open");
  expect(engine.selected() && !engine.route.attached() &&
             engine.tokens() == std::vector<std::string>{"evdev_permission_denied"},
         "the stable token is evdev_permission_denied");
  const auto unavailable = engine.service.unavailable();
  expect(unavailable.size() == 1 && unavailable.front().find("'input' group") != std::string::npos,
         "the diagnostic carries the input group hint");
  expect(!fixture.loop.poll_once(0).fd, "nothing stays registered after the failure");
}

void test_missing_class_reasons() {
  Fixture fixture;
  fixture.add("event0", mouse_bits());
  Engine engine;
  if (!engine.start(fixture, fixture.options())) return;
  if (!expect(ok(engine.service.reconcile(engine.demand)), "a mouse alone still opens")) return;
  expect(engine.tokens() == std::vector<std::string>{"evdev_no_keyboard"},
         "only the class a profile needs is reported missing");
  engine.service.quiesce();
}

// Saved with the store calls LayerE uses and read back as LayerD reads it.
void test_saved_profile_fires_on_its_physical_inputs() {
  namespace core = layerc::core;
  using core::InputDevice;
  Fixture fixture;
  const auto roots = layerc::platform::profile_store_roots();
  if (!expect(layerc::platform::ensure_profile_store_roots(roots), "isolated store")) return;
  core::GameProfile profile;
  profile.id = "saved";
  profile.name = "Saved";
  profile.game.global = true;
  const auto bind = [&](const std::string &id, core::InputChord chord) {
    profile.cooldowns.push_back({.id = id, .name = id, .duration = core::Milliseconds{60000}});
    profile.bindings.push_back({.cooldown_id = id, .chord = std::move(chord)});
  };
  bind("b", {{{InputDevice::keyboard, 0x30, 0}}});
  bind("shift-e", {{{InputDevice::keyboard, 0x2A, 0}, {InputDevice::keyboard, 0x12, 0}}});
  bind("right", {{{InputDevice::mouse, 2, 0}}});
  bind("middle", {{{InputDevice::mouse, 3, 0}}});
  bind("back", {{{InputDevice::mouse, 4, 0}}});
  bind("forward", {{{InputDevice::mouse, 5, 0}}});
  profile = layerc::test::storable_profile(std::move(profile));
  std::string warning;
  if (!expect(layerc::platform::write_profile_bundle(roots.config_profiles / "saved.json", profile,
                                                     std::nullopt, std::nullopt)
                  .ok(),
              "the profile is saved"))
    return;
  auto store = layerc::daemon::load_profiles(warning);
  if (!expect(store.profiles.size() == 1 &&
                  store.profiles.front().profile.bindings == profile.bindings && warning.empty(),
              "the saved bindings read back unchanged"))
    return;

  fixture.add("event0", keyboard_bits());
  fixture.add("event1", mouse_bits());
  Engine engine;
  if (!engine.start(fixture, fixture.options(), std::move(store.profiles.front()))) return;
  if (!expect(ok(engine.service.reconcile(engine.demand)), "evdev serves the demand")) return;
  fixture.connect("event0");
  fixture.connect("event1");
  using Triggered = std::vector<std::string>;
  const auto press = [&](const std::string &device, const unsigned short code,
                         const Triggered &expected, const std::string &what) {
    fixture.key(device, code, true);
    const auto dispatch = engine.service.poll(fixture.wake());
    expect(dispatch.events == 1 && dispatch.triggered == expected, what);
  };
  const auto release = [&](const std::string &device, const unsigned short code) {
    fixture.key(device, code, false);
    expect(engine.service.poll(fixture.wake()).events == 1, "the release is read");
  };
  press("event0", KEY_0, {}, "0 is read but does not fire the B binding");
  release("event0", KEY_0);
  press("event0", KEY_B, {"b"}, "B fires the B binding");
  release("event0", KEY_B);
  press("event0", KEY_RIGHTSHIFT, {}, "right Shift alone fires nothing");
  press("event0", KEY_E, {}, "right Shift+E is not the saved left Shift+E");
  release("event0", KEY_E);
  release("event0", KEY_RIGHTSHIFT);
  press("event0", KEY_LEFTSHIFT, {}, "left Shift alone fires nothing");
  press("event0", KEY_E, {"shift-e"}, "left Shift+E fires its chord");
  release("event0", KEY_E);
  release("event0", KEY_LEFTSHIFT);
  press("event1", BTN_LEFT, {}, "the unbound left button fires nothing");
  release("event1", BTN_LEFT);
  press("event1", BTN_RIGHT, {"right"}, "the right button fires the right-button binding");
  release("event1", BTN_RIGHT);
  press("event1", BTN_MIDDLE, {"middle"}, "the middle button fires the middle-button binding");
  release("event1", BTN_MIDDLE);
  press("event1", BTN_SIDE, {"back"}, "the back side button fires X1");
  release("event1", BTN_SIDE);
  press("event1", BTN_EXTRA, {"forward"}, "the forward side button fires X2");
  release("event1", BTN_EXTRA);
  engine.service.quiesce();
}

void test_reason_tokens() {
  const std::vector<std::string> reasons{
      "evdev_permission_denied: add the user to the 'input' group; /dev/input/event3: denied",
      "evdev_no_keyboard", "evdev_permission_denied: /dev/input/event4: denied"};
  expect(layerc::daemon::evdev_reason_tokens(reasons) ==
             std::vector<std::string>{"evdev_permission_denied", "evdev_no_keyboard"},
         "status tokens drop paths and repeat reasons");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(test_opt_out_never_opens),
                 LAYERC_TEST_CASE(test_opted_in_stream_and_hotplug),
                 LAYERC_TEST_CASE(test_permission_denied_reason),
                 LAYERC_TEST_CASE(test_missing_class_reasons),
                 LAYERC_TEST_CASE(test_saved_profile_fires_on_its_physical_inputs),
                 LAYERC_TEST_CASE(test_reason_tokens))