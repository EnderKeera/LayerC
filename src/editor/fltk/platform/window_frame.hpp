#pragma once

#include <FL/Fl_Window.H>

#include <algorithm>

namespace layerc::editor {

// What the desktop draws around a window's client area, in FLTK's units.
struct WindowFrame {
  int left{}, right{}, top{}, bottom{};
};

// FLTK's own answer. On X11 it is the size the window manager last drew less the
// size FLTK last asked for, so it is wrong until a resize has been answered.
[[nodiscard]] inline WindowFrame decorated_frame(const Fl_Window &window) {
  const int across = std::max(0, window.decorated_w() - window.w());
  const int down = std::max(0, window.decorated_h() - window.h());
  const int side = across / 2;
  const int top = std::max(0, down - side);
  return {.left = side, .right = across - side, .top = top, .bottom = down - top};
}

// An X11 window can be shown in FLTK before its manager places and frames it.
[[nodiscard]] bool window_awaiting_map(Fl_Window &window);

// Holds right after a resize too, where the desktop says how large its frame is.
[[nodiscard]] WindowFrame window_frame(Fl_Window &window);

} // namespace layerc::editor
