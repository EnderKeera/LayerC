#pragma once

#include "layerc/platform/native_theme.hpp"

#include <algorithm>
#include <climits>
#include <initializer_list>
#include <string>

#include <windows.h>

namespace layerc::editor {

// The one control height (logical px) of every code-laid-out surface: square
// buttons, edits and drop-down lists sized for the 12 px native body font.
inline constexpr int native_control_height = 26;

inline void apply_suggested_dpi_rect(const HWND window, const LPARAM lparam) {
  const auto *suggested = reinterpret_cast<const RECT *>(lparam);
  if (suggested == nullptr)
    return;
  SetWindowPos(window, nullptr, suggested->left, suggested->top,
               suggested->right - suggested->left,
               suggested->bottom - suggested->top,
               SWP_NOZORDER | SWP_NOACTIVATE);
}

// Window placement: a dialog that changes size keeps its whole visible frame
// on the work area of its monitor. The user's position stays while the frame
// fits; otherwise the frame moves up or left just enough, and a frame larger
// than the work area keeps its top-left corner (caption, first controls) on
// it. `origin` and `size` describe the visible frame.
[[nodiscard]] inline POINT place_in_work_area(POINT origin, const SIZE size,
                                              const RECT &work) noexcept {
  origin.x = std::max(work.left, std::min(origin.x, work.right - size.cx));
  origin.y = std::max(work.top, std::min(origin.y, work.bottom - size.cy));
  return origin;
}

// The usable area (taskbars excluded) of the monitor showing `window`.
[[nodiscard]] inline RECT window_work_area(const HWND window) {
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST),
                      &monitor) == FALSE)
    return {};
  return monitor.rcWork;
}

// The invisible resize borders Windows draws outside a window's visible
// frame; zero while the window has no DWM frame. Defined out of line so this
// header does not pull DWM's headers (and their macros) into every user.
[[nodiscard]] RECT invisible_frame_insets(HWND window);

// Resizes a window's outer frame to `width` by `height` under the placement
// rule above. An unchanged rectangle is left alone, so a layout that runs on
// WM_SIZE can call this without re-entering itself.
inline void resize_window_in_work_area(const HWND window, const int width,
                                       const int height) {
  RECT outer{};
  if (GetWindowRect(window, &outer) == FALSE)
    return;
  POINT origin{outer.left, outer.top};
  if (const RECT work = window_work_area(window);
      work.right > work.left && work.bottom > work.top) {
    const RECT insets = invisible_frame_insets(window);
    const POINT visible = place_in_work_area(
        {outer.left + insets.left, outer.top + insets.top},
        {width - insets.left - insets.right,
         height - insets.top - insets.bottom},
        work);
    origin = {visible.x - insets.left, visible.y - insets.top};
  }
  if (origin.x == outer.left && origin.y == outer.top &&
      width == outer.right - outer.left && height == outer.bottom - outer.top)
    return;
  SetWindowPos(window, nullptr, origin.x, origin.y, width, height,
               SWP_NOZORDER | SWP_NOACTIVATE);
}

// The outer frame size whose client area is `width` by `height`.
[[nodiscard]] inline SIZE window_size_for_client(const HWND window,
                                                 const int width,
                                                 const int height) {
  RECT frame{0, 0, width, height};
  AdjustWindowRectExForDpi(
      &frame, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)),
      GetMenu(window) != nullptr,
      static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)),
      GetDpiForWindow(window));
  return {frame.right - frame.left, frame.bottom - frame.top};
}

// The largest client area a window shows whole on its monitor: the work
// area less the visible frame (invisible resize borders may lie outside).
// Unbounded while the window has no monitor.
[[nodiscard]] inline SIZE work_area_client_size(const HWND window) {
  const RECT work = window_work_area(window);
  if (work.right <= work.left || work.bottom <= work.top)
    return {LONG_MAX, LONG_MAX};
  const SIZE frame = window_size_for_client(window, 0, 0);
  const RECT insets = invisible_frame_insets(window);
  return {std::max(1L, (work.right - work.left) -
                           (frame.cx - insets.left - insets.right)),
          std::max(1L, (work.bottom - work.top) -
                           (frame.cy - insets.top - insets.bottom))};
}

// The 96-DPI baseline of a code layout. It includes the text size (Windows
// setting and Options > Text size), so layouts grow with their text. Fonts take
// the raw window DPI.
[[nodiscard]] inline int window_base_dpi(const HWND window) {
  const UINT dpi = layerc::platform::native_window_dpi(window);
  return MulDiv(static_cast<int>(dpi),
                layerc::platform::native_text_percent(dpi), 100);
}

[[nodiscard]] inline int dpi_scaled(const int logical, const int dpi) {
  return MulDiv(logical, dpi, 96);
}

inline void move_control(const HWND dialog, const int id, const int x,
                         const int y, const int width, const int height) {
  if (const HWND control = GetDlgItem(dialog, id); control != nullptr)
    MoveWindow(control, x, y, std::max(1, width), std::max(1, height), TRUE);
}

// A control's own text measured in its font, in physical pixels: one line,
// or wrapped to `wrap_width` and as tall as its lines. Access-key markers
// don't count. The height is the font's line height even for empty text.
[[nodiscard]] inline SIZE control_text_extent(const HWND control,
                                              const int wrap_width = 0) {
  SIZE size{};
  if (control == nullptr)
    return size;
  const int length = GetWindowTextLengthW(control);
  std::wstring text(static_cast<std::size_t>(std::max(0, length)) + 1, L'\0');
  text.resize(static_cast<std::size_t>(
      GetWindowTextW(control, text.data(), length + 1)));
  const HDC dc = GetDC(control);
  if (dc == nullptr)
    return size;
  const auto font =
      reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0));
  const HGDIOBJ previous = font != nullptr ? SelectObject(dc, font) : nullptr;
  TEXTMETRICW metrics{};
  GetTextMetricsW(dc, &metrics);
  RECT bounds{0, 0, std::max(1, wrap_width), 0};
  if (!text.empty())
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &bounds,
              DT_CALCRECT | DT_NOCLIP |
                  (wrap_width > 0 ? DT_WORDBREAK : DT_SINGLELINE));
  if (previous != nullptr)
    SelectObject(dc, previous);
  ReleaseDC(control, dc);
  size.cx = text.empty() ? 0 : bounds.right - bounds.left;
  size.cy = std::max(static_cast<LONG>(metrics.tmHeight),
                     text.empty() ? 0 : bounds.bottom - bounds.top);
  return size;
}

// Keeps logical units, placement, and repeating rows together for resizable
// native dialogs. Positions remain in physical client pixels.
class DialogLayout final {
public:
  DialogLayout(const HWND dialog, const int dpi) noexcept
      : dialog_(dialog), dpi_(dpi) {}

  [[nodiscard]] int scaled(const int logical) const noexcept {
    return dpi_scaled(logical, dpi_);
  }
  void move(const int id, const int x, const int y, const int width,
            const int height) const {
    move_control(dialog_, id, x, y, width, height);
  }
  // A single-line label sharing a control row: as tall as the row, with its
  // text centered vertically like the text inside the control beside it.
  void row_label(const int id, const int x, const int y, const int width,
                 const int row_height) const {
    if (const HWND control = GetDlgItem(dialog_, id); control != nullptr) {
      const auto style = GetWindowLongPtrW(control, GWL_STYLE);
      if ((style & SS_CENTERIMAGE) == 0)
        SetWindowLongPtrW(control, GWL_STYLE, style | SS_CENTERIMAGE);
    }
    move(id, x, y, width, row_height);
  }
  void field_row(const int label_id, const int control_id, const int x,
                 const int y, const int column_width, const int total_width,
                 const int control_height) const {
    row_label(label_id, x, y, column_width - scaled(5), control_height);
    move(control_id, x + column_width, y,
         std::max(1, total_width - column_width), control_height);
  }

  [[nodiscard]] HWND control(const int id) const noexcept {
    return GetDlgItem(dialog_, id);
  }
  [[nodiscard]] SIZE text_extent(const int id, const int wrap_width = 0) const {
    return control_text_extent(control(id), wrap_width);
  }
  // A dialog button is at least 88 px wide, wider when its label needs it.
  [[nodiscard]] int button_width(const int id) const {
    return std::max(scaled(88),
                    static_cast<int>(text_extent(id).cx) + scaled(24));
  }
  // A drop-down centered in its row: Windows sets its closed height from the
  // font, and its window height also holds the open list.
  void combo(const int id, const int x, const int y, const int width,
             const int row_height) const {
    const int list = scaled(200);
    move(id, x, y, width, list);
    RECT closed{};
    if (const HWND box = control(id);
        box != nullptr && GetWindowRect(box, &closed) != FALSE &&
        closed.bottom - closed.top < row_height)
      move(id, x, y + (row_height - (closed.bottom - closed.top)) / 2, width,
           list);
  }
  // A dialog's button row: the buttons in order, ending at `right`, 8 px
  // apart (OK, Cancel, Apply). Returns the left edge of the first.
  int button_row(const std::initializer_list<int> ids, const int right,
                 const int y, const int height) const {
    int x = right + scaled(8);
    for (const int id : ids)
      x -= button_width(id) + scaled(8);
    const int left = x;
    for (const int id : ids) {
      const int width = button_width(id);
      move(id, x, y, width, height);
      x += width + scaled(8);
    }
    return left;
  }
  // Sizes a fixed dialog so its client area is `width` by `height`, kept on
  // its monitor's work area (an expanding dialog never pushes its buttons
  // below the screen).
  void fit_client(const int width, const int height) const {
    const SIZE frame = window_size_for_client(dialog_, width, height);
    resize_window_in_work_area(dialog_, frame.cx, frame.cy);
  }

private:
  HWND dialog_{};
  int dpi_{};
};

} // namespace layerc::editor
