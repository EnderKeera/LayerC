#include "test_support.hpp"
#include "wayland_connection.hpp"
#include "wayland_monitors.hpp"
#include "wayland_toplevels.hpp"
#include "wlr-foreign-toplevel-management-unstable-v1-server-protocol.h"

#include <wayland-server.h>

#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <memory>
#include <thread>

namespace layerc::test {
namespace {
struct Output {
  int x, y, width, height;
  wl_resource *resource{};
};

// Version 2 has geometry, current mode and done, but no release request.
void bind_output(wl_client *client, void *data, std::uint32_t version, std::uint32_t id) {
  auto &output = *static_cast<Output *>(data);
  output.resource = wl_resource_create(client, &wl_output_interface, static_cast<int>(version), id);
  if (!output.resource) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_output_send_geometry(output.resource, output.x, output.y, 0, 0, WL_OUTPUT_SUBPIXEL_UNKNOWN,
                          "fixture", "monitor", WL_OUTPUT_TRANSFORM_NORMAL);
  wl_output_send_mode(output.resource, WL_OUTPUT_MODE_CURRENT, output.width, output.height, 60000);
  wl_output_send_done(output.resource);
}

void bind_manager(wl_client *client, void *data, std::uint32_t version, std::uint32_t id) {
  const auto v = static_cast<int>(version);
  auto *manager = wl_resource_create(client, &zwlr_foreign_toplevel_manager_v1_interface, v, id);
  auto &handle = *static_cast<wl_resource **>(data);
  handle = wl_resource_create(client, &zwlr_foreign_toplevel_handle_v1_interface, v, 0);
  if (!manager || !handle) {
    wl_client_post_no_memory(client);
    return;
  }
  static const struct zwlr_foreign_toplevel_manager_v1_interface requests{
      [](wl_client *, wl_resource *resource) {
        zwlr_foreign_toplevel_manager_v1_send_finished(resource);
        wl_resource_destroy(resource);
      }};
  wl_resource_set_implementation(manager, &requests, nullptr, nullptr);
  static const auto handle_requests = [] {
    struct zwlr_foreign_toplevel_handle_v1_interface impl{};
    impl.destroy = [](wl_client *, wl_resource *resource) { wl_resource_destroy(resource); };
    return impl;
  }();
  wl_resource_set_implementation(handle, &handle_requests, nullptr, nullptr);
  zwlr_foreign_toplevel_manager_v1_send_toplevel(manager, handle);
  zwlr_foreign_toplevel_handle_v1_send_done(handle);
}
} // namespace

void toplevel_outputs_apply_on_done() {
  Output left{0, 0, 800, 600}, right{800, 24, 1280, 720};
  wl_resource *handle{};
  const auto cleanup = [](wl_display *display) {
    wl_display_destroy_clients(display);
    wl_display_destroy(display);
  };
  const std::unique_ptr<wl_display, decltype(cleanup)> server(wl_display_create(), cleanup);
  if (!expect(server != nullptr, "create private toplevel display")) return;
  auto *left_global = wl_global_create(server.get(), &wl_output_interface, 2, &left, bind_output);
  auto *right_global = wl_global_create(server.get(), &wl_output_interface, 2, &right, bind_output);
  auto *manager = wl_global_create(server.get(), &zwlr_foreign_toplevel_manager_v1_interface, 3,
                                   &handle, bind_manager);
  if (!expect(left_global && right_global && manager, "advertise two outputs and toplevel manager"))
    return;
  int sockets[2];
  if (!expect(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) == 0,
              "create socketpair"))
    return;
  if (!expect(wl_client_create(server.get(), sockets[0]) != nullptr, "create fixture client")) {
    ::close(sockets[0]);
    ::close(sockets[1]);
    return;
  }
  ScopedEnvironment socket("WAYLAND_SOCKET", std::to_string(sockets[1]));
  platform::WaylandConnection connection;
  auto *loop = wl_display_get_event_loop(server.get());
  {
    // Only open() blocks for a round trip. After the handshake, deliver each
    // batch synchronously so a pre-done scan cannot just outrun its event.
    std::jthread handshake([&](std::stop_token stop) {
      while (!stop.stop_requested()) {
        (void)wl_event_loop_dispatch(loop, 5);
        wl_display_flush_clients(server.get());
      }
    });
    if (!expect(connection.open(core::Milliseconds{2000}), "open the private display")) return;
  }
  platform::WaylandMonitors monitors;
  platform::WaylandToplevels toplevels;
  monitors.sync(connection);
  toplevels.sync(connection);
  connection.flush();
  const auto deliver = [&] {
    wl_display_flush_clients(server.get());
    (void)connection.dispatch();
  };
  if (!expect(wl_event_loop_dispatch(loop, 0) >= 0, "dispatch provider bind requests")) return;
  deliver();
  if (!expect(handle && left.resource && right.resource && monitors.scan().monitors.size() == 2,
              "both output geometries and the handle are ready"))
    return;
  const auto placed = [&](const Output &output) {
    const auto scan = toplevels.scan(monitors);
    if (!scan.authoritative || scan.windows.size() != 1) return false;
    const auto &w = scan.windows.front();
    return w.x == output.x && w.y == output.y && w.width == output.width &&
           w.height == output.height;
  };
  const auto done = [&] {
    zwlr_foreign_toplevel_handle_v1_send_done(handle);
    deliver();
  };
  const Output nowhere{};
  expect(toplevels.take_changed() && placed(nowhere), "ready window has no entered output");

  zwlr_foreign_toplevel_handle_v1_send_output_enter(handle, left.resource);
  deliver();
  expect(placed(nowhere), "output_enter preserves geometry before done");
  expect(!toplevels.take_changed(), "output_enter is silent before done");
  done();
  expect(toplevels.take_changed() && placed(left), "done publishes the entered output");
  zwlr_foreign_toplevel_handle_v1_send_output_enter(handle, left.resource);
  done();
  expect(!toplevels.take_changed() && placed(left), "repeated enter without leave is idempotent");
  zwlr_foreign_toplevel_handle_v1_send_output_enter(handle, right.resource);
  done();
  expect(toplevels.take_changed() && placed(left),
         "the first of two entered outputs still places the window");
  zwlr_foreign_toplevel_handle_v1_send_output_leave(handle, left.resource);
  deliver();
  expect(placed(left), "output_leave preserves geometry before done");
  expect(!toplevels.take_changed(), "output_leave is silent before done");
  done();
  expect(toplevels.take_changed() && placed(right),
         "done moves the window to the remaining entered output");

  // Current is [right, left]; reorder pending to [left, right]. After unplug,
  // done must see equal lists: retaining right in either buffer is observable.
  zwlr_foreign_toplevel_handle_v1_send_output_enter(handle, left.resource);
  done();
  expect(toplevels.take_changed() && placed(right), "right is the first committed output");
  zwlr_foreign_toplevel_handle_v1_send_output_leave(handle, right.resource);
  zwlr_foreign_toplevel_handle_v1_send_output_enter(handle, right.resource);
  deliver();
  expect(!toplevels.take_changed() && placed(right), "the pending reorder is not published");
  wl_global_destroy(right_global);
  deliver();
  monitors.sync(connection);
  const auto removed = monitors.take_removed();
  if (!expect(removed.size() == 1, "unplug destroys one output proxy")) return;
  toplevels.forget_outputs(removed);
  expect(toplevels.take_changed() && placed(left),
         "unplug immediately places the window on the surviving output");
  done();
  expect(!toplevels.take_changed() && placed(left),
         "done does not restore or reannounce the destroyed output");
}
} // namespace layerc::test
