#include "platform/services.hpp"
#include "x11_display.hpp"

#include <FL/Fl.H>
#include <FL/platform.H>
#include <X11/Xlib.h>

#include <optional>
#include <span>
#include <string>

namespace layerc::editor {

// Gtk/FontName from the XSETTINGS manager of FLTK's screen, if one runs. A
// native Wayland window asks XWayland's, when there is one.
namespace {
std::optional<bool> preview_motion_override;
}

bool preview_motion_enabled() noexcept {
  // Linux starts still: the preview never animates on this platform.
  if (preview_motion_override) return *preview_motion_override;
  return false;
}

void set_preview_motion_override_for_testing(
    const std::optional<bool> value) noexcept {
  preview_motion_override = value;
}

std::optional<DesktopFont> desktop_font() {
  fl_open_display();
  Display *display = fl_x11_display();
  std::optional<layerc::platform::X11Display> owned;
  if (display == nullptr) {
    std::string error;
    owned = layerc::platform::X11Display::open(error);
    if (!owned) return std::nullopt;
    display = owned->raw();
  }
  const auto selection = "_XSETTINGS_S" + std::to_string(DefaultScreen(display));
  const Atom selection_atom = XInternAtom(display, selection.c_str(), True);
  const Atom settings_atom = XInternAtom(display, "_XSETTINGS_SETTINGS", True);
  if (selection_atom == None || settings_atom == None) return std::nullopt;
  const Window owner = XGetSelectionOwner(display, selection_atom);
  if (owner == None) return std::nullopt;
  Atom type{};
  int format{};
  unsigned long count{}, remaining{};
  unsigned char *data{};
  const int status = XGetWindowProperty(display, owner, settings_atom, 0, 64 * 1024 / 4, False,
                                        AnyPropertyType, &type, &format, &count, &remaining,
                                        &data);
  std::optional<std::string> font;
  if (status == Success && data != nullptr && format == 8)
    font = xsettings_string(std::span<const unsigned char>(data, count), "Gtk/FontName");
  if (data != nullptr) XFree(data);
  return font ? parse_desktop_font(*font) : std::nullopt;
}

} // namespace layerc::editor
