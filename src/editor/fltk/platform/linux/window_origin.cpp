#include "a11y/window_geometry.hpp"
#include "platform/window_frame.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/platform.H>

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <cmath>
#include <cstdint>
#include <limits>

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
  if (!xid || !XTranslateCoordinates(display, xid, DefaultRootWindow(display), 0, 0, &origin_x,
                                     &origin_y, &child))
    return std::nullopt;
  return std::pair{origin_x, origin_y};
}

} // namespace layerc::editor::a11y

namespace layerc::editor {
namespace {

// EWMH: the window manager says how wide its frame is, whatever the size.
std::optional<WindowFrame> published_frame(Fl_Window &window) {
  auto *display = window.shown() ? fl_x11_display() : nullptr;
  if (!display) return std::nullopt;
  const auto xid = fl_x11_xid(&window);
  const Atom extents = XInternAtom(display, "_NET_FRAME_EXTENTS", True);
  if (!xid || extents == None) return std::nullopt;
  Atom type{};
  int format{};
  unsigned long count{}, remaining{};
  unsigned char *data{};
  const int status = XGetWindowProperty(display, xid, extents, 0, 4, False, XA_CARDINAL, &type,
                                        &format, &count, &remaining, &data);
  std::optional<WindowFrame> frame;
  if (status == Success && data != nullptr && type == XA_CARDINAL && format == 32 && count == 4 &&
      remaining == 0) {
    // Xlib hands 32-bit items over as longs. Round up: the frame has to fit.
    const auto *sides = reinterpret_cast<const unsigned long *>(data);
    const double scale = Fl::screen_scale(window.screen_num());
    // A border cannot exceed the X11 protocol's maximum window dimension.
    constexpr auto maximum = std::numeric_limits<std::uint16_t>::max();
    const auto largest = static_cast<double>(*std::max_element(sides, sides + 4));
    if (scale > 0 && largest <= maximum * std::min(scale, 1.0)) {
      const auto units = [scale](const unsigned long pixels) {
        return static_cast<int>(std::ceil(static_cast<double>(pixels) / scale));
      };
      frame = WindowFrame{.left = units(sides[0]),
                          .right = units(sides[1]),
                          .top = units(sides[2]),
                          .bottom = units(sides[3])};
    }
  }
  if (data != nullptr) XFree(data);
  return frame;
}

} // namespace

bool window_awaiting_map(Fl_Window &window) {
  auto *display = fl_x11_display();
  if (!display) return false;
  const auto xid = fl_x11_xid(&window);
  XWindowAttributes attributes{};
  return xid && XGetWindowAttributes(display, xid, &attributes) &&
         attributes.map_state == IsUnmapped;
}

WindowFrame window_frame(Fl_Window &window) {
  const auto published = published_frame(window);
  return published ? *published : decorated_frame(window);
}

} // namespace layerc::editor
