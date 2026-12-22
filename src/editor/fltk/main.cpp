#include "editor_app.hpp"
#include "editor_style.hpp"
#include "layerc/core/version.hpp"
#include "platform/linux/display_backend.hpp"
#include "platform/linux/editor_settings.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/platform.H>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace {
// Whether this build's toolkit can open a native Wayland window. An X11-only
// build stays on X11 even when the system FLTK could do more.
#if defined(FLTK_USE_WAYLAND) && !defined(LAYERC_EDITOR_X11_ONLY)
constexpr bool native_wayland_build = true;
#else
constexpr bool native_wayland_build = false;
#endif
} // namespace

int main(const int argc, char **argv) {
  if (argc == 2 && std::string_view(argv[1]) == "--help") {
    std::puts("layere — Linux profile editor\n"
              "Uses the normal XDG profile store. --help, --version.");
    if (native_wayland_build)
      std::puts("Runs on X11 or XWayland. FLTK_BACKEND=wayland opens native Wayland windows (preview).");
    return 0;
  }
  if (argc == 2 && std::string_view(argv[1]) == "--version") {
    std::puts(layerc::core::product_version.data());
    return 0;
  }
  if (argc != 1) {
    std::fputs("Unknown option; use layere --help.\n", stderr);
    return 64;
  }
  // Settle the display backend before the toolkit opens a display.
  const auto backend = layerc::editor::choose_display_backend(
      layerc::editor::display_environment(), native_wayland_build);
  if (!backend.error.empty()) {
    std::fprintf(stderr, "%s\n", backend.error.c_str());
    return 2;
  }
  if (::setenv("FLTK_BACKEND", backend.backend.c_str(), 1) != 0) {
    std::fputs("LayerE could not select its display backend.\n", stderr);
    return 2;
  }
  // The window class names the installed desktop entry, so desktops pair the
  // window with its launcher and icon.
  Fl_Window::default_xclass("io.github.EnderKeera.LayerC");
  // FLTK 1.4.5 loads the decoration plugin while it opens the display.
  if (backend.backend == "wayland")
    layerc::editor::without_gtk_accessibility_bridge([] { fl_open_display(); });
  layerc::editor::install_editor_style();
  layerc::editor::EditorApp app;
  app.build();
  const auto text_shortcuts = layerc::editor::start_editor_text_scale(
      [&app](layerc::editor::StatusKind kind, std::string text) { app.report(kind, std::move(text)); });
  app.show();
  return Fl::run();
}
