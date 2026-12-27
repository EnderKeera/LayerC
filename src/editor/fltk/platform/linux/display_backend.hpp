#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace layerc::editor {

// What the environment offers, read before the toolkit opens a display.
struct DisplayEnvironment {
  std::string requested;  // FLTK_BACKEND
  bool x11{};             // DISPLAY names a server
  bool wayland{};         // a compositor socket is named, inherited or present
  bool wayland_named{};   // the environment names it: this process is its client
};

struct DisplayBackendChoice {
  // FLTK_BACKEND to set. X11 (or XWayland) is the default and native Wayland is
  // opt-in, so it is always named: the toolkit itself would try Wayland first.
  std::string backend;
  std::string error; // non-empty: LayerE cannot start
};

[[nodiscard]] DisplayEnvironment display_environment();
[[nodiscard]] DisplayBackendChoice choose_display_backend(const DisplayEnvironment &environment,
                                                          bool native_wayland);

// Whether the desktop itself is a Wayland session, unlike a nested compositor
// that merely listens beside an X11 one.
[[nodiscard]] bool wayland_desktop(const DisplayEnvironment &environment,
                                   std::string_view session_type);

// GTK, loaded by a libdecor plugin, would register a second accessible
// application that never answers. LayerE's own bridge and started programs
// still need the user's NO_AT_BRIDGE. Call before any thread starts.
void without_gtk_accessibility_bridge(const std::function<void()> &open_display);

} // namespace layerc::editor
