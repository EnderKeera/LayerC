#include "platform/services.hpp"

#include "layerc/core/utf8.hpp"

#include <windows.h>

#include <string>

namespace layerc::editor {

namespace {
std::optional<bool> preview_motion_override;
}

bool preview_motion_enabled() noexcept {
  if (preview_motion_override) return *preview_motion_override;
  BOOL enabled = FALSE;
  return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) &&
         enabled;
}

void set_preview_motion_override_for_testing(
    const std::optional<bool> value) noexcept {
  preview_motion_override = value;
}

std::optional<DesktopFont> desktop_font() {
  const DesktopFont fallback{"Segoe UI", 12};
  const UINT dpi = GetDpiForSystem();
  if (dpi == 0) return fallback;

  NONCLIENTMETRICSW metrics{};
  metrics.cbSize = static_cast<UINT>(sizeof(metrics));
  if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, metrics.cbSize,
                                  &metrics, 0, dpi)) {
    return fallback;
  }

  const LOGFONTW &font = metrics.lfMessageFont;
  const long long pixel_height = font.lfHeight < 0
      ? -static_cast<long long>(font.lfHeight)
      : static_cast<long long>(font.lfHeight);
  if (pixel_height == 0 || pixel_height > 32'767 || dpi > 32'767)
    return fallback;
  const int point_size = MulDiv(static_cast<int>(pixel_height), 72,
                                static_cast<int>(dpi));
  if (point_size <= 0 || point_size > 200) return fallback;

  const auto family = core::try_wide_to_utf8(font.lfFaceName);
  if (!family || family->empty()) return fallback;
  // Full native family, pixels normalized to 96 dpi like parse_desktop_font.
  return DesktopFont{*family, MulDiv(point_size, 96, 72)};
}

} // namespace layerc::editor
