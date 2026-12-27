#include "kit/access_keys.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>

#ifdef _WIN32
#include "platform/win32/window_chrome.hpp"

#include <optional>
#include <windows.h>
#endif

namespace layerc::editor::kit {
#ifdef _WIN32
namespace {
std::optional<Fl_Widget_Tracker> cue_window;
AccessKeyCueQuery cue_query = windows_access_key_cues;

Fl_Window *cued_window() {
  return cue_window ? static_cast<Fl_Window *>(cue_window->widget()) : nullptr;
}

// UISF_HIDEACCEL is per top-level window: a label in a subwindow follows its
// root. A popup has no cue state of its own; it follows the window it serves.
Fl_Window *cue_root(const Fl_Window *window) noexcept {
  return window && !window->menu_window() ? window->top_window() : nullptr;
}
} // namespace
#endif

AccessKeyCues access_key_cues([[maybe_unused]] const Fl_Window *window) noexcept {
#ifdef _WIN32
  const auto *cued = cued_window();
  const auto *root = cue_root(window);
  if (!cue_query() && !(cued && (!root || root == cued)))
    return AccessKeyCues::hidden;
#endif
  return AccessKeyCues::shown;
}

void show_access_key_cues([[maybe_unused]] Fl_Window &window) {
#ifdef _WIN32
  auto *root = cue_root(&window);
  if (!root) return;
  if (auto *previous = cued_window()) {
    if (previous == root) return;
    previous->redraw();
  }
  cue_window.emplace(root);
  root->redraw();
#endif
}

void reset_access_key_cues([[maybe_unused]] const Fl_Window &window) {
#ifdef _WIN32
  if (auto *previous = cued_window(); previous && previous == cue_root(&window)) {
    cue_window.reset();
    previous->redraw();
  }
#endif
}

bool text_composition_active([[maybe_unused]] const Fl_Window &window) noexcept {
#ifdef _WIN32
  if (windows_text_composition_active(window)) return true;
#endif
  return Fl::compose_state != 0;
}

bool altgr_types_text() noexcept {
#ifdef _WIN32
  if (!Fl::event_state(FL_CTRL) || Fl::event_length() <= 0) return false;
  const auto first = static_cast<unsigned char>(Fl::event_text()[0]);
  // FLTK also gives Ctrl with the plus key a text, but there Alt is up.
  return first > 0x20 && first != 0x7f && GetKeyState(VK_MENU) < 0;
#else
  return false;
#endif
}

void set_access_key_cue_query_for_test([[maybe_unused]] AccessKeyCueQuery query) noexcept {
#ifdef _WIN32
  cue_query = query ? query : windows_access_key_cues;
#endif
}

} // namespace layerc::editor::kit
