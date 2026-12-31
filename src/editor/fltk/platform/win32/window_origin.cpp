#include "a11y/window_geometry.hpp"
#include "platform/window_frame.hpp"

#include <FL/Fl_Window.H>
#include <FL/platform.H>

namespace layerc::editor::a11y {

bool window_is_local_only(Fl_Window &) { return false; }

bool window_has_system_focus(Fl_Window &window) {
  return window.shown() && GetFocus() == fl_xid(&window);
}

std::optional<std::pair<int, int>> window_screen_origin(Fl_Window &window) {
  if (!window.shown()) return std::nullopt;
  const auto hwnd = fl_xid(&window);
  POINT origin{};
  if (hwnd == nullptr || !ClientToScreen(hwnd, &origin)) return std::nullopt;
  return std::pair{static_cast<int>(origin.x), static_cast<int>(origin.y)};
}

} // namespace layerc::editor::a11y

namespace layerc::editor {

bool window_awaiting_map(Fl_Window &) { return false; }

WindowFrame window_frame(Fl_Window &window) { return decorated_frame(window); }

} // namespace layerc::editor
