// Runs only on a private compositor without XWayland and a private session bus.
#include "linux_atspi_interfaces_fixture.hpp"
#include "a11y/window_geometry.hpp"
#include "editor_popup.hpp"
#include "platform/calibration.hpp"
#include "platform/calibration_service.hpp"
#include "platform/services.hpp"

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Item.H>
#include <FL/platform.H>
#include <wayland-client-core.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace layerc::test::atspi_fixture {
namespace {

void native_components_keep_window_geometry_and_actions() {
  require_session_bus();
  // libdecor's GTK plugin and the settings portal it starts both ask for the
  // accessibility bus, and wait 25 s each once this blocked process serves it.
  // CTest therefore opts GTK out with NO_AT_BRIDGE. Map a decorated window so
  // the plugin has read that, then lift it: LayerE's own bridge honors it too.
  {
    Fl_Window decorated(160, 80, "Decoration");
    decorated.end();
    decorated.show();
    for (int turn = 0; turn < 100 && !decorated.visible_r(); ++turn) Fl::wait(0.02);
    for (int turn = 0; turn < 10; ++turn) Fl::wait(0.02);
  }
  const ScopedEnvironment bridge{"NO_AT_BRIDGE", std::nullopt};
  if (!expect(bridge.applied(), "LayerE's own bridge is enabled")) return;
  Harness harness;
  require_private_bus(harness);
  harness.set_registered_events({});
  const ScopedEnvironment address{"AT_SPI_BUS_ADDRESS", std::nullopt};
  if (!expect(address.applied(), "the accessibility bus is private")) return;
  RichFixture fixture;
  if (!expect(fl_wl_display() && !fl_x11_display() && fl_wl_xid(fixture.window),
              "the toolkit mapped a native Wayland window")) return;
  expect(!window_screen_origin(*fixture.window), "a Wayland surface has no global origin");
  atspi::Adaptor adaptor{fixture.tree};
  harness.set_flags(true, false);
  if (!expect(embed(harness, adaptor), "the native tree embeds")) return;
  const auto button = node_path_named(harness, "Apply");
  const auto field = node_path_named(harness, "Name");
  if (!expect(button && field, "the client finds both controls")) return;

  const auto extent = [&](const std::uint32_t coord) {
    return parse_rect(harness.ask(harness.embed_name(), *button, "org.a11y.atspi.Component",
                                  "GetExtents", [coord](sd_bus_message *call) {
                                    return sd_bus_message_append(call, "u", coord);
                                  }).reply, "(iiii)");
  };
  const auto global = extent(0);
  const auto local = extent(1);
  const auto parent = extent(2);
  expect(global && global->width == 0 && global->height == 0,
         "the client is not given fabricated screen geometry");
  if (!expect(local && local->width > 0 && local->height > 0 && local->left > 0 && local->top > 0,
              "window-relative bounds stay usable")) return;
  expect(parent && parent->left == local->left && parent->top == local->top &&
             parent->width == local->width && parent->height == local->height,
         "the parent of Apply is its window");
  const auto contains = [&](const std::uint32_t coord) {
    return parse_bool(harness.ask(harness.embed_name(), *button, "org.a11y.atspi.Component",
                                  "Contains", [&](sd_bus_message *call) {
                                    return sd_bus_message_append(call, "iiu",
                                        static_cast<std::int32_t>(local->left + 1),
                                        static_cast<std::int32_t>(local->top + 1), coord);
                                  }).reply);
  };
  expect(contains(1) == true && contains(2) == true && contains(0) == false,
         "a window point cannot be mistaken for a screen point");
  const auto glyph = [&](const std::uint32_t coord) {
    return parse_rect(harness.ask(harness.embed_name(), *field, "org.a11y.atspi.Text",
                                  "GetCharacterExtents", [coord](sd_bus_message *call) {
                                    return sd_bus_message_append(call, "iu", 0, coord);
                                  }).reply, "iiii");
  };
  const auto local_glyph = glyph(1);
  const auto global_glyph = glyph(0);
  expect(local_glyph && local_glyph->width > 0 && local_glyph->height > 0 &&
             global_glyph && global_glyph->width == 0 && global_glyph->height == 0,
         "the text interface distinguishes window and screen coordinates too");

  unsigned calls{};
  fixture.button->callback(+[](Fl_Widget *, void *data) {
    ++*static_cast<unsigned *>(data);
  }, &calls);
  const auto action = harness.ask(harness.embed_name(), *button, "org.a11y.atspi.Action",
                                  "DoAction", [](sd_bus_message *call) {
                                    return sd_bus_message_append(call, "i", 0);
                                  });
  expect(parse_bool(action.reply) == true && calls == 1,
         "a client can activate Apply once without global coordinates");
}

void x11_services_are_unavailable_without_losing_the_editor() {
  if (!expect(std::getenv("DISPLAY") == nullptr, "no X display was inherited")) return;
  Fl_Window dialog(320, 180, "Binding capture");
  dialog.end();
  dialog.set_modal();
  dialog.show();
  Fl::wait(0.01);
  if (!expect(fl_wl_display() && !fl_x11_display(), "the modal uses Wayland")) return;
  std::string error;
  const auto tasks = editor::scan_tasks(error);
  expect(tasks.empty() && error.find("DISPLAY") != std::string::npos,
         "an unavailable display is not an empty successful task scan");
  editor::CalibrationSource capture;
  const auto scan = capture.scan(core::GameMatch{});
  expect(scan.windows.empty() && scan.fault && scan.fault->find("DISPLAY") != std::string::npos &&
             !capture.running(), "calibration reports its missing display and stays stopped");
  const auto note = editor::visual_capture_note();
  expect(note.starts_with("Unavailable:") && note.find("DISPLAY") != std::string_view::npos &&
             note.find("Composite") == std::string_view::npos && note.ends_with('\n'),
         "the Visual page does not promise X11 capture without a display");
  std::string keyboard, gamepad;
  unsigned records{};
  editor::FocusedBindingEvents listener({
      [&](const core::InputToken &) { ++records; },
      [&](const std::string &text) { keyboard = text; },
      [&](const std::string &text) { gamepad = text; },
      [&] { return dialog.shown(); }});
  listener.start();
  expect(keyboard.find("Wayland") != std::string::npos &&
             gamepad.find("Wayland") != std::string::npos,
         "both X focus-dependent recorders give a native-session reason");
  expect(!listener.keyboard_token().token && !listener.mouse_button_token(),
         "no native X event is assumed or guessed");
  listener.stop();
  listener.stop();
  expect(records == 0 && dialog.shown(), "unavailable services leave the native modal usable");
  dialog.hide();
}

struct PopupProbe {
  editor::EditorMenuBar *bar{};
  Fl_Window *document{};
  bool mapped{}, bounded{}, submenu{}, plain{};
  int polls{};
};

// Runs inside the tracking loop, after the compositor has configured the pane.
void inspect_popup(void *data) {
  auto &probe = *static_cast<PopupProbe *>(data);
  if (editor::popup_owner() != probe.bar) return;
  auto *pane = Fl::first_window();
  while (pane && editor::popup_document_window(pane) != probe.document) pane = Fl::next_window(pane);
  if ((!pane || !pane->shown() || !fl_wl_xid(pane)) && ++probe.polls < 40) {
    Fl::repeat_timeout(0.05, inspect_popup, data);
    return;
  }
  probe.mapped = pane && pane->shown() && fl_wl_xid(pane);
  probe.plain = pane && pane->menu_window() && !pane->tooltip_window();
  const auto item = editor::popup_item_bounds(*probe.bar, 1);
  probe.bounded = item && item->width > 0 && item->height > 0;
  probe.submenu = editor::popup_pick(*probe.bar, 1);
}

void menu_popups_map_on_the_compositor() {
  Fl_Double_Window window(480, 320, "Menu host");
  editor::EditorMenuBar bar(0, 0, 480, 28);
  unsigned picks{};
  const auto count = +[](Fl_Widget *, void *data) { ++*static_cast<unsigned *>(data); };
  bar.add("File/Open", 0, count, &picks);
  bar.add("File/Save", 0, count, &picks);
  window.end();
  window.show();
  for (int turn = 0; turn < 100 && !window.visible_r(); ++turn) Fl::wait(0.02);
  for (int turn = 0; turn < 10; ++turn) Fl::wait(0.02);
  if (!expect(fl_wl_display() && fl_wl_xid(&window), "the menu host is a Wayland window")) return;
  PopupProbe probe{&bar, &window};
  Fl::add_timeout(0.2, inspect_popup, &probe);
  // A pane that never maps would otherwise keep the tracking loop open.
  Fl::add_timeout(5.0, [](void *data) {
    auto &menu = *static_cast<editor::EditorMenuBar *>(data);
    if (editor::popup_owner() == &menu) editor::clear_editor_menu(menu);
  }, &bar);
  editor::track_editor_popup(bar, 0);
  Fl::remove_timeout(inspect_popup, &probe);
  expect(probe.mapped, "the pane maps as a popup of its document");
  expect(probe.plain, "the mapped pane is an ordinary menu window to the toolkit");
  expect(probe.bounded, "the open item has usable bounds");
  expect(probe.submenu && picks == 1, "choosing the item runs its command once");
  expect(!editor::popup_owner() && window.shown(), "the menu closes and its document stays");
  // The compositor accepted every request: a protocol error ends the client.
  Fl::check();
  expect(wl_display_get_error(fl_wl_display()) == 0, "no Wayland protocol error was raised");
}

// Runs in a child process whose Wayland requests are traced to stderr: the
// toolkit does not report where the compositor placed a popup.
constexpr auto submenu_trace = "LAYERC_TEST_SUBMENU_TRACE";

void close_traced_menu(void *data) {
  auto &menu = *static_cast<editor::EditorMenuBar *>(data);
  if (editor::popup_owner() == &menu) editor::clear_editor_menu(menu);
}

void open_traced_submenu(void *data) {
  auto &bar = *static_cast<editor::EditorMenuBar *>(data);
  const int group = bar.find_index("Edit/Group");
  if (const auto row = editor::popup_item_bounds(bar, group))
    std::fprintf(stderr, "SUBMENU_ROW %d\n",
                 static_cast<int>(static_cast<float>(row->y - bar.h()) * Fl::screen_scale(0)));
  (void)editor::popup_pick(bar, group);
  Fl::add_timeout(0.5, close_traced_menu, &bar);
}

int trace_submenu() {
  Fl_Double_Window window(480, 320, "Menu host");
  editor::EditorMenuBar bar(0, 0, 480, 28);
  for (const char *path : {"Edit/First", "Edit/Group/One", "Edit/Group/Two", "Edit/Last"})
    bar.add(path, 0, nullptr);
  window.end();
  window.show();
  for (int turn = 0; turn < 100 && !window.visible_r(); ++turn) Fl::wait(0.02);
  for (int turn = 0; turn < 10; ++turn) Fl::wait(0.02);
  Fl::add_timeout(0.5, open_traced_submenu, &bar);
  Fl::add_timeout(5.0, close_traced_menu, &bar);
  editor::track_editor_popup(bar, 0);
  return 0;
}

struct TracedPopup {
  std::string surface, parent, id;
  std::optional<int> y;
};

void submenus_open_beside_their_row() {
  std::error_code error;
  const auto self = std::filesystem::read_symlink("/proc/self/exe", error);
  if (!expect(!error, "the test finds its own executable")) return;
  const auto command = std::string(submenu_trace) + "=1 WAYLAND_DEBUG=1 '" + self.string() + "' 2>&1";
  auto *trace = ::popen(command.c_str(), "r");
  if (!expect(trace != nullptr, "the traced editor menu starts")) return;
  std::vector<TracedPopup> popups;
  std::optional<int> row;
  char buffer[1024];
  while (std::fgets(buffer, sizeof buffer, trace)) {
    const std::string line(buffer);
    if (line.starts_with("SUBMENU_ROW ")) row = std::atoi(line.c_str() + 12);
    // [time] -> xdg_surface#9.get_popup(new id xdg_popup#11, xdg_surface#7, xdg_positioner#10)
    constexpr std::string_view request = ".get_popup(new id ";
    if (const auto at = line.find(request); at != std::string::npos) {
      const auto surface = line.rfind(' ', at) + 1;
      const auto id = at + request.size();
      const auto parent = line.find(", ", id);
      const auto end = parent == std::string::npos ? parent : line.find(',', parent + 2);
      if (!expect(end != std::string::npos, "the popup request is readable")) continue;
      popups.push_back({line.substr(surface, at - surface),
                        line.substr(parent + 2, end - parent - 2), line.substr(id, parent - id), {}});
      continue;
    }
    for (auto &popup : popups) {
      const auto event = popup.id + ".configure(";
      const auto at = line.find(event);
      const auto y = at == std::string::npos ? at : line.find(", ", at);
      if (y != std::string::npos && !popup.y) popup.y = std::atoi(line.c_str() + y + 2);
    }
  }
  expect(::pclose(trace) == 0, "the traced editor menu exits cleanly");
  if (!expect(popups.size() == 2, "the menu and its submenu each map one popup")) return;
  expect(popups[1].parent == popups[0].surface, "the submenu belongs to the menu that opened it");
  // FLTK's driver places every popup up to two pixels below the requested row.
  expect(row && popups[1].y && *popups[1].y >= *row && *popups[1].y <= *row + 2,
         "the submenu opens level with its row");
}

} // namespace
} // namespace layerc::test::atspi_fixture

int main() {
  using namespace layerc::test::atspi_fixture;
  if (std::getenv(submenu_trace)) return trace_submenu();
  return layerc::test::run(
      {LAYERC_TEST_CASE(native_components_keep_window_geometry_and_actions),
       LAYERC_TEST_CASE(menu_popups_map_on_the_compositor),
       LAYERC_TEST_CASE(submenus_open_beside_their_row),
       LAYERC_TEST_CASE(x11_services_are_unavailable_without_losing_the_editor)});
}
