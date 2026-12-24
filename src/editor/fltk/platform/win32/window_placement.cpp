#include "window_placement.hpp"

#include "layerc/platform/settings_store.hpp"

#include <cstddef>
#include <cstring>
#include <span>
#include <string_view>

namespace layerc::editor {
namespace {

constexpr std::wstring_view placement_value = L"EditorWindowPlacement";

} // namespace

void save_window_placement(const HWND window) {
  WINDOWPLACEMENT placement{};
  placement.length = sizeof(placement);
  if (window == nullptr || GetWindowPlacement(window, &placement) == FALSE) return;
  // Losing the place is harmless, so a failed write stays silent.
  (void)platform::write_layerc_registry_binary(
      placement_value, std::as_bytes(std::span(&placement, 1)));
}

bool restore_window_placement(const HWND window) {
  const auto stored =
      platform::read_layerc_registry_binary(placement_value, sizeof(WINDOWPLACEMENT));
  if (!stored.value || stored.value->size() != sizeof(WINDOWPLACEMENT)) return false;
  WINDOWPLACEMENT placement{};
  std::memcpy(&placement, stored.value->data(), sizeof(placement));
  if (placement.length != sizeof(placement) ||
      MonitorFromRect(&placement.rcNormalPosition, MONITOR_DEFAULTTONULL) == nullptr)
    return false;
  const bool maximized = placement.showCmd == SW_SHOWMAXIMIZED;
  const bool minimized = IsIconic(window) != FALSE;
  placement.flags = minimized && maximized ? WPF_RESTORETOMAXIMIZED : 0;
  placement.showCmd = minimized   ? SW_SHOWMINIMIZED
                      : maximized ? SW_SHOWMAXIMIZED
                                  : SW_SHOWNORMAL;
  return SetWindowPlacement(window, &placement) != FALSE;
}

} // namespace layerc::editor
