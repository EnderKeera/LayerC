#pragma once

#include <string>

namespace layerc::editor {

// What the environment offers, read before the toolkit opens a display.
struct DisplayEnvironment {
  std::string requested;  // FLTK_BACKEND
  bool x11{};             // DISPLAY names a server
  bool wayland{};         // a compositor socket is named, inherited or present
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

} // namespace layerc::editor
