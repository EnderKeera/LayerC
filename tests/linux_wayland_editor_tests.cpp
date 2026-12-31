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

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace layerc::test::atspi_fixture {
namespace {

std::string layere_path;

// Ends with its owner, so a late callback never sees a dead widget.
class Timeout {
public:
  Timeout(const double seconds, const Fl_Timeout_Handler handler, void *data)
      : handler_(handler), data_(data) {
    Fl::add_timeout(seconds, handler, data);
  }
  ~Timeout() { Fl::remove_timeout(handler_, data_); }
  Timeout(const Timeout &) = delete;
  Timeout &operator=(const Timeout &) = delete;

private:
  Fl_Timeout_Handler handler_;
  void *data_;
};

void cancel_menu(void *data) {
  auto &menu = *static_cast<editor::EditorMenuBar *>(data);
  if (editor::popup_owner() == &menu) editor::clear_editor_menu(menu);
}

void settle(const Fl_Window &window) {
  for (int turn = 0; turn < 100 && !window.visible_r(); ++turn) Fl::wait(0.02);
  for (int turn = 0; turn < 10; ++turn) Fl::wait(0.02);
}

Fl_Window *open_pane(const Fl_Window &document) {
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
    if (editor::popup_document_window(window) == &document) return window;
  return nullptr;
}

// A program with a changed environment; its stderr is readable here.
class Program {
public:
  using Variables = std::vector<std::pair<std::string, std::optional<std::string>>>;
  Program(std::vector<std::string> arguments, const Variables &changes) {
    std::vector<std::string> environment;
    for (char **entry = environ; *entry; ++entry) {
      const std::string_view text(*entry);
      const auto name = text.substr(0, text.find('='));
      if (std::none_of(changes.begin(), changes.end(),
                       [&](const auto &change) { return change.first == name; }))
        environment.emplace_back(text);
    }
    for (const auto &[name, value] : changes)
      if (value) environment.push_back(name + "=" + *value);
    const auto pointers = [](std::vector<std::string> &strings) {
      std::vector<char *> result;
      for (auto &text : strings) result.push_back(text.data());
      result.push_back(nullptr);
      return result;
    };
    auto argv = pointers(arguments);
    auto envp = pointers(environment);
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) return;
    posix_spawn_file_actions_t actions;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_adddup2(&actions, ends[1], STDERR_FILENO);
    if (::posix_spawnp(&pid_, argv[0], &actions, nullptr, argv.data(), envp.data()) != 0) pid_ = -1;
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(ends[1]);
    errors_ = ::fdopen(ends[0], "r");
  }
  ~Program() {
    if (pid_ > 0 && !ended()) {
      ::kill(pid_, SIGKILL);
      (void)wait();
    }
    if (errors_) std::fclose(errors_);
  }
  Program(const Program &) = delete;
  Program &operator=(const Program &) = delete;

  [[nodiscard]] pid_t pid() const { return pid_; }
  [[nodiscard]] std::FILE *errors() const { return errors_; }
  // The exit code, or -1 for a program that did not start or was killed.
  int wait() {
    if (pid_ > 0 && !status_) {
      int status{};
      while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
      }
      status_ = status;
    }
    return code();
  }
  [[nodiscard]] bool ended() {
    int status{};
    if (!status_ && pid_ > 0 && ::waitpid(pid_, &status, WNOHANG) == pid_) status_ = status;
    return pid_ <= 0 || status_.has_value();
  }
  [[nodiscard]] int code() const {
    return status_ && WIFEXITED(*status_) ? WEXITSTATUS(*status_) : -1;
  }

private:
  pid_t pid_{-1};
  std::FILE *errors_{};
  std::optional<int> status_;
};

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
    settle(decorated);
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
              "the toolkit mapped a native Wayland window"))
    return;
  expect(!window_screen_origin(*fixture.window), "a Wayland surface has no global origin");
  atspi::Adaptor adaptor{fixture.tree};
  harness.set_flags(true, false);
  if (!expect(embed(harness, adaptor), "the native tree embeds")) return;
  const auto button = node_path_named(harness, "Apply");
  const auto field = node_path_named(harness, "Name");
  if (!expect(button && field, "the client finds both controls")) return;

  const auto extent = [&](const std::uint32_t coord) {
    return parse_rect(
        harness
            .ask(harness.embed_name(), *button, "org.a11y.atspi.Component", "GetExtents",
                 [coord](sd_bus_message *call) { return sd_bus_message_append(call, "u", coord); })
            .reply,
        "(iiii)");
  };
  const auto global = extent(0);
  const auto local = extent(1);
  const auto parent = extent(2);
  expect(global && global->width == 0 && global->height == 0,
         "the client is not given fabricated screen geometry");
  if (!expect(local && local->width > 0 && local->height > 0 && local->left > 0 && local->top > 0,
              "window-relative bounds stay usable"))
    return;
  expect(parent && parent->left == local->left && parent->top == local->top &&
             parent->width == local->width && parent->height == local->height,
         "the parent of Apply is its window");
  const auto contains = [&](const std::uint32_t coord) {
    return parse_bool(
        harness
            .ask(harness.embed_name(), *button, "org.a11y.atspi.Component", "Contains",
                 [&](sd_bus_message *call) {
                   return sd_bus_message_append(call, "iiu",
                                                static_cast<std::int32_t>(local->left + 1),
                                                static_cast<std::int32_t>(local->top + 1), coord);
                 })
            .reply);
  };
  expect(contains(1) == true && contains(2) == true && contains(0) == false,
         "a window point cannot be mistaken for a screen point");
  const auto glyph = [&](const std::uint32_t coord) {
    return parse_rect(harness
                          .ask(harness.embed_name(), *field, "org.a11y.atspi.Text",
                               "GetCharacterExtents",
                               [coord](sd_bus_message *call) {
                                 return sd_bus_message_append(call, "iu", 0, coord);
                               })
                          .reply,
                      "iiii");
  };
  const auto local_glyph = glyph(1);
  const auto global_glyph = glyph(0);
  expect(local_glyph && local_glyph->width > 0 && local_glyph->height > 0 && global_glyph &&
             global_glyph->width == 0 && global_glyph->height == 0,
         "the text interface distinguishes window and screen coordinates too");

  unsigned calls{};
  fixture.button->callback(
      +[](Fl_Widget *, void *data) { ++*static_cast<unsigned *>(data); }, &calls);
  const auto action =
      harness.ask(harness.embed_name(), *button, "org.a11y.atspi.Action", "DoAction",
                  [](sd_bus_message *call) { return sd_bus_message_append(call, "i", 0); });
  // DoAction acknowledges the request before FLTK dispatches the callback.
  expect(parse_bool(action.reply) == true, "Apply accepts the activation request");
  expect(harness.spin_until([&] { return calls == 1; }, ms(2000)),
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
             !capture.running(),
         "calibration reports its missing display and stays stopped");
  const auto note = editor::visual_capture_note();
  expect(note.starts_with("Unavailable:") && note.find("DISPLAY") != std::string_view::npos &&
             note.find("Composite") == std::string_view::npos && note.ends_with('\n'),
         "the Visual page does not promise X11 capture without a display");
  std::string keyboard, gamepad;
  unsigned records{};
  editor::FocusedBindingEvents listener({[&](const core::InputToken &) { ++records; },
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
  auto *pane = open_pane(*probe.document);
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
  settle(window);
  if (!expect(fl_wl_display() && fl_wl_xid(&window), "the menu host is a Wayland window")) return;
  PopupProbe probe{&bar, &window};
  const Timeout inspect(0.2, inspect_popup, &probe);
  // A pane that never maps would otherwise keep the tracking loop open.
  const Timeout watchdog(5.0, cancel_menu, &bar);
  editor::track_editor_popup(bar, 0);
  expect(probe.mapped, "the pane maps as a popup of its document");
  expect(probe.plain, "the mapped pane is an ordinary menu window to the toolkit");
  expect(probe.bounded, "the open item has usable bounds");
  expect(probe.submenu && picks == 1, "choosing the item runs its command once");
  expect(!editor::popup_owner() && window.shown(), "the menu closes and its document stays");
  // The compositor accepted every request: a protocol error ends the client.
  Fl::check();
  expect(wl_display_get_error(fl_wl_display()) == 0, "no Wayland protocol error was raised");
}

struct PointerProbe {
  editor::EditorMenuBar *bar{};
  Fl_Window *document{}, *other{};
  bool ran{}, other_ignored{}, owner_ignored{}, pane_selects{}, survives_release{};
};

int unrelated_dispatch(const int event, Fl_Window *window) { return Fl::handle_(event, window); }

// Delivers one position as each window would report it. Until the compositor
// says where it put the pane, only the pane's own events name one of its rows.
void route_pointer(void *data) {
  auto &probe = *static_cast<PointerProbe *>(data);
  auto &bar = *probe.bar;
  auto *pane = open_pane(*probe.document);
  const auto row = editor::popup_item_bounds(bar, 1);
  if (!pane || !row) return cancel_menu(&bar);
  probe.ran = true;
  Fl::e_x_root = probe.document->x_root() + row->x + row->width / 2;
  Fl::e_y_root = probe.document->y_root() + row->y + row->height / 2;
  Fl::handle(FL_MOVE, probe.other);
  probe.other_ignored = !editor::popup_current(bar, 1);
  Fl::handle(FL_MOVE, probe.document);
  probe.owner_ignored = !editor::popup_current(bar, 1);
  Fl::handle(FL_MOVE, pane);
  probe.pane_selects = editor::popup_current(bar, 1);
  // The press that opened the menu ends on its owner, after a drag.
  Fl::event_is_click(0);
  Fl::pushed(pane);
  Fl::handle(FL_RELEASE, probe.document);
  Fl::pushed(nullptr);
  probe.survives_release = editor::popup_owner() == &bar;
  // The compositor moves the keyboard to another client.
  Fl::handle(FL_UNFOCUS, probe.document);
}

struct ScrollProbe {
  editor::EditorMenuBar *bar{};
  Fl_Window *document{};
  bool pressed{}, scrolled{}, kept_open{}, follows{};
};

// The wheel moves rows under a still pointer between a press and its release.
void press_scroll_release(void *data) {
  auto &probe = *static_cast<ScrollProbe *>(data);
  auto &bar = *probe.bar;
  auto *pane = open_pane(*probe.document);
  const auto row = editor::popup_item_bounds(bar, 2);
  if (!pane || !row) return cancel_menu(&bar);
  Fl::e_x_root = probe.document->x_root() + row->x + row->width / 2;
  Fl::e_y_root = probe.document->y_root() + row->y + row->height / 2;
  Fl::event_is_click(1);
  Fl::handle(FL_PUSH, pane);
  probe.pressed = editor::popup_current(bar, 2);
  Fl::e_dy = 3;
  pane->handle(FL_MOUSEWHEEL);
  Fl::e_dy = 0;
  const auto under = editor::popup_item_bounds(bar, 5);
  probe.scrolled = under && under->y == row->y;
  Fl::handle(FL_RELEASE, pane);
  probe.kept_open = editor::popup_owner() == &bar;
  Fl::handle(FL_PUSH, pane);
  probe.follows = editor::popup_current(bar, 5);
  Fl::handle(FL_RELEASE, pane);
  cancel_menu(&bar);
}

void scrolled_rows_are_not_chosen() {
  Fl_Double_Window window(480, 320, "Menu host");
  editor::EditorMenuBar bar(0, 0, 480, 28);
  std::vector<int> picks;
  const auto record = +[](Fl_Widget *menu, void *data) {
    static_cast<std::vector<int> *>(data)->push_back(static_cast<Fl_Menu_ *>(menu)->value());
  };
  // Taller than any screen, so the pane scrolls.
  for (int i = 1; i <= 200; ++i)
    bar.add(("File/Entry " + std::to_string(i)).c_str(), 0, record, &picks);
  window.end();
  window.show();
  settle(window);
  ScrollProbe probe{&bar, &window};
  {
    const Timeout press(0.5, press_scroll_release, &probe);
    const Timeout watchdog(5.0, cancel_menu, &bar);
    editor::track_editor_popup(bar, 0);
  }
  expect(probe.pressed && probe.scrolled, "the wheel moves another row under the pressed pointer");
  expect(probe.kept_open, "that release chooses nothing and keeps the menu open");
  expect(probe.follows && picks == std::vector<int>{5}, "the next press chooses the row it shows");
}

void delete_menu(void *data) { delete static_cast<editor::EditorMenuBar *>(data); }

void only_the_pane_picks_its_rows() {
  Fl_Double_Window window(480, 320, "Menu host");
  auto *bar = new editor::EditorMenuBar(0, 0, 480, 28);
  unsigned picks{};
  bar->add(
      "File/Open", 0, +[](Fl_Widget *, void *data) { ++*static_cast<unsigned *>(data); }, &picks);
  window.end();
  window.show();
  Fl_Double_Window other(480, 320, "Other window");
  other.end();
  other.show();
  settle(window);
  settle(other);
  PointerProbe probe{bar, &window, &other};
  const auto dispatch = Fl::event_dispatch();
  Fl::event_dispatch(unrelated_dispatch);
  {
    const Timeout route(0.5, route_pointer, &probe);
    const Timeout watchdog(5.0, cancel_menu, bar);
    editor::track_editor_popup(*bar, 0);
  }
  if (expect(probe.ran, "the menu opened")) {
    expect(probe.other_ignored, "another window's pointer does not steer the menu");
    expect(probe.owner_ignored, "an owner-relative drag does not guess a row");
    expect(probe.pane_selects, "the pane's own pointer selects its row");
    expect(probe.survives_release, "releasing on the owner picks nothing and keeps the menu");
  }
  expect(picks == 0 && !editor::popup_owner() && !Fl::grab(),
         "losing the focus only closes the menu");
  expect(Fl::event_dispatch() == unrelated_dispatch, "an earlier event dispatcher is restored");
  {
    const Timeout destroy(0.5, delete_menu, bar);
    editor::track_editor_popup(*bar, 0);
  }
  expect(!editor::popup_owner() && !Fl::grab() && Fl::event_dispatch() == unrelated_dispatch,
         "a menu whose owner is deleted ends without a pick, grab or dispatcher");
  Fl::event_dispatch(dispatch);
  expect(picks == 0, "no command ran");
}

struct HitProbe {
  Harness *harness{};
  editor::EditorMenuBar *bar{};
  std::string window, other;
  std::optional<std::string> row, nested;
  std::optional<Bounds> row_bounds;
  std::string row_hit, nested_hit, elsewhere;
};

std::string hit(Harness &harness, const std::string &window, const Bounds &target) {
  const auto answer =
      harness.ask(harness.embed_name(), window, "org.a11y.atspi.Component", "GetAccessibleAtPoint",
                  [&](sd_bus_message *call) {
                    return sd_bus_message_append(
                        call, "iiu", static_cast<std::int32_t>(target.left + target.width / 2),
                        static_cast<std::int32_t>(target.top + target.height / 2), 1U);
                  });
  const char *name{}, *path{};
  if (!answer.reply || sd_bus_message_read(answer.reply, "(so)", &name, &path) < 0) return {};
  return path;
}

std::optional<Bounds> window_extents(Harness &harness, const std::string &path) {
  const auto bounds =
      parse_rect(harness
                     .ask(harness.embed_name(), path, "org.a11y.atspi.Component", "GetExtents",
                          [](sd_bus_message *call) { return sd_bus_message_append(call, "u", 1U); })
                     .reply,
                 "(iiii)");
  return bounds && bounds->width > 0 && bounds->height > 0 ? bounds : std::nullopt;
}

void hit_test_open_menu(void *data) {
  auto &probe = *static_cast<HitProbe *>(data);
  auto &harness = *probe.harness;
  harness.spin(ms(300));
  if (probe.row) probe.row_bounds = window_extents(harness, *probe.row);
  if (probe.row_bounds) {
    probe.row_hit = hit(harness, probe.window, *probe.row_bounds);
    probe.elsewhere = hit(harness, probe.other, *probe.row_bounds);
  }
  (void)editor::popup_pick(*probe.bar, probe.bar->find_index("Edit/Group"));
  harness.spin(ms(300));
  if (probe.nested)
    if (const auto bounds = window_extents(harness, *probe.nested))
      probe.nested_hit = hit(harness, probe.window, *bounds);
  cancel_menu(probe.bar);
}

void open_menu_entries_are_found_at_their_position() {
  require_session_bus();
  const ScopedEnvironment bridge{"NO_AT_BRIDGE", std::nullopt};
  const ScopedEnvironment address{"AT_SPI_BUS_ADDRESS", std::nullopt};
  if (!expect(bridge.applied() && address.applied(), "the bridge uses the private bus")) return;
  Harness harness;
  require_private_bus(harness);
  harness.set_registered_events({});
  Fl_Double_Window window(480, 320, "Menu host");
  editor::EditorMenuBar bar(0, 0, 480, 28);
  for (const char *path : {"Edit/First", "Edit/Group/Nested", "Edit/Last"})
    bar.add(path, 0, nullptr);
  Fl_Button covered(0, 28, 480, 292, "Covered");
  window.end();
  window.show();
  Fl_Double_Window other(480, 320, "Other window");
  other.end();
  other.show();
  settle(window);
  settle(other);
  FltkTree tree;
  atspi::Adaptor adaptor{tree};
  harness.set_flags(true, false);
  if (!expect(embed(harness, adaptor), "the menu host embeds")) return;
  const auto host = node_path_named(harness, "Menu host");
  const auto second = node_path_named(harness, "Other window");
  if (!expect(host && second, "the client finds both windows")) return;
  HitProbe probe{&harness,
                 &bar,
                 *host,
                 *second,
                 node_path_named(harness, "First"),
                 node_path_named(harness, "Nested"),
                 {},
                 {},
                 {},
                 {}};
  {
    const Timeout inspect(0.5, hit_test_open_menu, &probe);
    editor::track_editor_popup(bar, 0);
  }
  if (!expect(probe.row && probe.nested && probe.row_bounds, "the open row has bounds")) return;
  expect(probe.row_hit == *probe.row, "the point of an open menu row names that row");
  expect(probe.nested_hit == *probe.nested, "a submenu row is found the same way");
  expect(!probe.elsewhere.empty() && probe.elsewhere != *probe.row,
         "another window does not report this menu's row");
  harness.spin(ms(300));
  const auto closed = hit(harness, *host, *probe.row_bounds);
  expect(!closed.empty() && closed == node_path_named(harness, "Covered"),
         "a closed menu uncovers the control below it");
}

// The child's Wayland requests are traced: the toolkit does not report where
// the compositor placed a popup.
constexpr std::string_view trace_mode = "--trace-submenu";

void open_traced_submenu(void *data) {
  auto &bar = *static_cast<editor::EditorMenuBar *>(data);
  const int group = bar.find_index("Edit/Group");
  if (const auto row = editor::popup_item_bounds(bar, group))
    std::fprintf(stderr, "SUBMENU_ROW %d\n",
                 static_cast<int>(static_cast<float>(row->y - bar.h()) * Fl::screen_scale(0)));
  (void)editor::popup_pick(bar, group);
  Fl::add_timeout(0.5, cancel_menu, &bar);
}

int trace_submenu() {
  Fl_Double_Window window(480, 320, "Menu host");
  editor::EditorMenuBar bar(0, 0, 480, 28);
  for (const char *path : {"Edit/First", "Edit/Group/One", "Edit/Group/Two", "Edit/Last"})
    bar.add(path, 0, nullptr);
  window.end();
  window.show();
  settle(window);
  const Timeout open(0.5, open_traced_submenu, &bar);
  const Timeout watchdog(5.0, cancel_menu, &bar);
  editor::track_editor_popup(bar, 0);
  return 0;
}

struct TracedPopup {
  std::string surface, parent, id;
  int x{}, y{}, width{}, height{};
  bool configured{};
};

void submenus_open_beside_their_row() {
  std::error_code error;
  const auto self = std::filesystem::read_symlink("/proc/self/exe", error);
  if (!expect(!error, "the test finds its own executable")) return;
  Program trace({self.string(), std::string(trace_mode)}, {{"WAYLAND_DEBUG", "1"}});
  if (!expect(trace.pid() > 0 && trace.errors(), "the traced editor menu starts")) return;
  std::vector<TracedPopup> popups;
  std::optional<int> row;
  char buffer[1024];
  while (std::fgets(buffer, sizeof buffer, trace.errors())) {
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
                        line.substr(parent + 2, end - parent - 2), line.substr(id, parent - id)});
      continue;
    }
    for (auto &popup : popups) {
      const auto event = popup.id + ".configure(";
      const auto at = line.find(event);
      if (at == std::string::npos || popup.configured) continue;
      popup.configured = std::sscanf(line.c_str() + at + event.size(), "%d, %d, %d, %d", &popup.x,
                                     &popup.y, &popup.width, &popup.height) == 4;
    }
  }
  expect(trace.wait() == 0, "the traced editor menu exits cleanly");
  if (!expect(popups.size() == 2 && popups[0].configured && popups[1].configured,
              "the menu and its submenu each map one popup"))
    return;
  const auto &menu = popups[0], &submenu = popups[1];
  expect(menu.width > 0 && menu.height > 0 && menu.y > 0, "the menu opens below its title");
  expect(submenu.parent == menu.surface, "the submenu belongs to the menu that opened it");
  // FLTK's driver may shift a popup by up to two pixels from the request.
  expect(submenu.x >= menu.width - 2 && submenu.x <= menu.width + 2,
         "the submenu opens beside the menu, not over it: " + std::to_string(submenu.x) + " for " +
             std::to_string(menu.width));
  expect(row && submenu.y >= *row && submenu.y <= *row + 2, "the submenu opens level with its row");
}

// The installed program's own startup, with a user's bridge settings.
Program::Variables user_session(const std::filesystem::path &home,
                                const std::optional<std::string> &backend) {
  Program::Variables result{{"FLTK_BACKEND", backend},
                            {"NO_AT_BRIDGE", std::nullopt},
                            {"AT_SPI_BUS_ADDRESS", std::nullopt},
                            {"HOME", home.string()}};
  for (const char *name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"})
    result.emplace_back(name, (home / name).string());
  return result;
}

void layere_is_one_accessible_native_application() {
  require_session_bus();
  Harness harness;
  require_private_bus(harness);
  harness.set_registered_events({});
  harness.set_flags(true, false);
  const TempDirectory home("layerc-native-launch");
  Program layere({layere_path}, user_session(home.path(), "wayland"));
  if (!expect(layere.pid() > 0, "layere starts")) return;
  if (!expect(
          harness.spin_until([&] { return harness.embeds() > 0 || layere.ended(); }, ms(15000)) &&
              !layere.ended(),
          "layere registers with the accessibility bus"))
    return;
  harness.spin(ms(2000));
  expect(harness.embeds() == 1, "no second application registers for the same process");
  expect(node_path_named(harness, "Add cooldown").has_value(),
         "a client can read the editor's form");
  // sway knows the window by its process, and has no XWayland here.
  Program close({"swaymsg", "[pid=" + std::to_string(layere.pid()) + "] kill"}, {});
  expect(close.wait() == 0, "the compositor closes layere's native window");
  expect(harness.spin_until([&] { return layere.ended(); }, ms(10000)) && layere.code() == 0,
         "closing its window ends layere cleanly");
}

void layere_does_not_enter_the_preview_by_itself() {
  const TempDirectory home("layerc-native-refusal");
  Program layere({layere_path}, user_session(home.path(), std::nullopt));
  std::string message;
  char buffer[256];
  while (layere.errors() && std::fgets(buffer, sizeof buffer, layere.errors())) message += buffer;
  expect(layere.wait() == 2 && message.find("FLTK_BACKEND=wayland") != std::string::npos,
         "without DISPLAY layere names the option and exits: " + message);
}

} // namespace
} // namespace layerc::test::atspi_fixture

int main(const int argc, char **argv) {
  using namespace layerc::test::atspi_fixture;
  if (argc == 2 && argv[1] == trace_mode) return trace_submenu();
  if (argc != 2) {
    std::fputs("usage: layerc_linux_wayland_editor_tests <layere>\n", stderr);
    return 64;
  }
  layere_path = argv[1];
  return layerc::test::run(
      {LAYERC_TEST_CASE(native_components_keep_window_geometry_and_actions),
       LAYERC_TEST_CASE(open_menu_entries_are_found_at_their_position),
       LAYERC_TEST_CASE(menu_popups_map_on_the_compositor),
       LAYERC_TEST_CASE(only_the_pane_picks_its_rows),
       LAYERC_TEST_CASE(scrolled_rows_are_not_chosen),
       LAYERC_TEST_CASE(submenus_open_beside_their_row),
       LAYERC_TEST_CASE(layere_is_one_accessible_native_application),
       LAYERC_TEST_CASE(layere_does_not_enter_the_preview_by_itself),
       LAYERC_TEST_CASE(x11_services_are_unavailable_without_losing_the_editor)});
}
