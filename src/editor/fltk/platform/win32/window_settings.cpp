#include "window_settings.hpp"

#include "settings_store.hpp"
#include "layerc/platform/settings_store.hpp"

#include <FL/Fl.H>
#include <windows.h>

#include <cmath>

namespace layerc::editor {

void restore_windows_screen_text_scale(const int screen) {
  float dpi{}, dpi_y{};
  Fl::screen_dpi(dpi, dpi_y, screen);
  const float raw = dpi / static_cast<float>(USER_DEFAULT_SCREEN_DPI);
  // FLTK writes DPI/96 on a same-screen change; a cross-screen move keeps
  // the destination scale. Only restore a DPI-only scale, never compound it.
  if (dpi > 0 && kit::text_zoom() != 1.0F && std::abs(Fl::screen_scale(screen) - raw) < 1e-4F)
    kit::zoom_reset_screen(screen);
}

void load_startup_text_scale() { kit::apply_text_scale(load_editor_text_scale()); }

bool save_platform_text_scale(const int percent) {
  return static_cast<bool>(platform::write_editor_text_scale(static_cast<std::uint32_t>(percent)));
}

bool load_editor_advanced_view() {
  return platform::read_bool_setting(platform::BoolSetting::editor_advanced_view)
      .value.value_or(false);
}

bool save_editor_advanced_view(const bool shown) {
  return static_cast<bool>(
      platform::write_bool_setting(platform::BoolSetting::editor_advanced_view, shown));
}

void apply_editor_options_live(const EditorOptions &options) {
  set_editor_capture_exclusion(options.editor_capture_exclusion);
}

} // namespace layerc::editor
