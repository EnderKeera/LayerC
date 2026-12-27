#include "dialog_layout.hpp"

#include <dwmapi.h>

namespace layerc::editor {

RECT invisible_frame_insets(const HWND window) {
  RECT outer{};
  RECT visible{};
  if (GetWindowRect(window, &outer) == FALSE ||
      FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS,
                                   &visible, sizeof(visible))))
    return {};
  return {std::max(0L, visible.left - outer.left),
          std::max(0L, visible.top - outer.top),
          std::max(0L, outer.right - visible.right),
          std::max(0L, outer.bottom - visible.bottom)};
}

} // namespace layerc::editor
