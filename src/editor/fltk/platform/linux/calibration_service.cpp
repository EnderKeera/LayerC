#include "platform/calibration_service.hpp"

#include "calibration_window.hpp"
#include "profile_document.hpp"

#include <cstdlib>
#include <utility>

namespace layerc::editor {

CalibrationRunResult
run_platform_calibration(const CalibrationHost &host, const ProfileDocument &document,
                         const std::string &, CalibrationModel seed,
                         const CalibrationAccept &accept,
                         const std::span<const platform::EncodedTemplateAsset> owned) {
  if (auto accepted = run_x11_calibration(document.path(), std::move(seed), accept, owned,
                                          host.owner, host.accessibility))
    return std::move(*accepted);
  return CalibrationEnd::cancelled;
}

std::string_view visual_capture_note() noexcept {
  // This explains Calibrate only: LayerD chooses its own capture and may have a
  // Wayland route where the editor has none.
  const char *display = std::getenv("DISPLAY");
  if (!display || !*display)
    return "Unavailable: live calibration capture needs X11 or XWayland, and DISPLAY is not set. "
           "LayerD reports its own capture separately.\n";
  return "X11 capture uses Composite/Damage, with a bounded full-frame fallback.\n";
}

std::string_view isolated_runtime_note() noexcept {
  return "Unavailable: the isolated visual worker is Windows-only; this setting is retained, never "
         "silently weakened.\n";
}

} // namespace layerc::editor
