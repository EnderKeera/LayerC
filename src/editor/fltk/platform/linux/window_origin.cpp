#include "a11y/window_geometry.hpp"

#include <FL/Fl_Window.H>
#include <FL/platform.H>

#include <X11/Xlib.h>

namespace layerc::editor::a11y {

bool window_is_local_only(Fl_Window &window) {
#if defined(LAYERC_EDITOR_NATIVE_WAYLAND)
  return window.shown() && fl_wl_display() && fl_wl_xid(&window);
#else
  (void)window;
  return false;
#endif
}

bool window_has_system_focus(Fl_Window &) { return false; }

std::optional<std::pair<int, int>> window_screen_origin(Fl_Window &window) {
  if (!window.shown()) return std::nullopt;
  auto *display = fl_x11_display();
  if (!display) return std::nullopt;
  const auto xid = fl_x11_xid(&window);
  int origin_x{}, origin_y{};
  Window child{};
  if (!xid ||
      !XTranslateCoordinates(display, xid, DefaultRootWindow(display), 0, 0, &origin_x,
                             &origin_y, &child))
    return std::nullopt;
  return std::pair{origin_x, origin_y};
}

} // namespace layerc::editor::a11y
