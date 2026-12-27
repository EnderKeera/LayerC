#include "platform/linux/display_backend.hpp"

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace layerc::editor {
namespace {

std::string_view variable(const char *name) {
  const char *value = std::getenv(name);
  return value ? std::string_view{value} : std::string_view{};
}

class ScopedVariable {
public:
  ScopedVariable(const char *name, const char *value) : name_(name) {
    if (const char *current = std::getenv(name)) previous_ = current;
    applied_ = ::setenv(name, value, 1) == 0;
  }
  ~ScopedVariable() {
    if (!applied_) return;
    if (previous_)
      ::setenv(name_, previous_->c_str(), 1);
    else
      ::unsetenv(name_);
  }
  ScopedVariable(const ScopedVariable &) = delete;
  ScopedVariable &operator=(const ScopedVariable &) = delete;

private:
  const char *name_;
  std::optional<std::string> previous_;
  bool applied_{};
};

} // namespace

DisplayEnvironment display_environment() {
  DisplayEnvironment result;
  result.requested = variable("FLTK_BACKEND");
  result.x11 = !variable("DISPLAY").empty();
  const auto runtime = variable("XDG_RUNTIME_DIR");
  result.wayland_named =
      !variable("WAYLAND_SOCKET").empty() || !variable("WAYLAND_DISPLAY").empty();
  result.wayland = result.wayland_named;
  if (!result.wayland && !runtime.empty()) {
    // libwayland's default when WAYLAND_DISPLAY is unset.
    std::error_code error;
    result.wayland =
        std::filesystem::is_socket(std::filesystem::path{runtime} / "wayland-0", error);
  }
  return result;
}

DisplayBackendChoice choose_display_backend(const DisplayEnvironment &environment,
                                            const bool native_wayland) {
  const auto &requested = environment.requested;
  if (!requested.empty() && requested != "x11" && requested != "wayland")
    return {{}, "LayerE does not know FLTK_BACKEND='" + requested + "'; use x11 or wayland."};
  if (requested == "wayland" && !native_wayland)
    return {{}, "This LayerE build supports X11 only; unset FLTK_BACKEND to use X11 or XWayland."};
  if (requested == "wayland") {
    if (!environment.wayland)
      return {{}, "FLTK_BACKEND=wayland was requested, but no Wayland display is available."};
    return {"wayland", {}};
  }
  if (environment.x11) return {"x11", {}};
  // Native Wayland is opt-in, so name the option instead of switching to it.
  if (requested.empty() && native_wayland && environment.wayland)
    return {{},
            "LayerE uses X11 or XWayland, but DISPLAY is not set. Set FLTK_BACKEND=wayland "
            "to try the native Wayland preview."};
  return {{}, "LayerE requires an X11 or XWayland display, but DISPLAY is not set."};
}

void without_gtk_accessibility_bridge(const std::function<void()> &open_display) {
  const ScopedVariable opt_out("NO_AT_BRIDGE", "1");
  open_display();
}

bool wayland_desktop(const DisplayEnvironment &environment, const std::string_view session_type) {
  // main() records the chosen backend in FLTK_BACKEND, and libwayland consumes
  // WAYLAND_SOCKET when it connects.
  if (environment.requested == "wayland" || environment.wayland_named || session_type == "wayland")
    return true;
  return session_type != "x11" && environment.wayland;
}

} // namespace layerc::editor
