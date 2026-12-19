#include "calibration_window.hpp"

#include "calibration_resource.h"

#include "../editor/dialog_layout.hpp"

#include <algorithm>
#include <vector>

namespace layerc::calibration {
namespace {

void set_bar(HWND viewport, const UINT bar, const bool needed) {
  const LONG_PTR style = GetWindowLongPtrW(viewport, GWL_STYLE);
  const LONG_PTR updated =
      needed ? style | static_cast<LONG_PTR>(bar)
             : style & ~static_cast<LONG_PTR>(bar);
  if (updated != style) {
    SetWindowLongPtrW(viewport, GWL_STYLE, updated);
    SetWindowPos(viewport, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED |
                     SWP_NOACTIVATE);
  }
}

void set_scroll_info(HWND viewport, const int bar, const int size,
                     const int page, const int position) {
  SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS, 0,
                  std::max(0, size - 1),
                  static_cast<UINT>(std::max(0, page)), position, 0};
  SetScrollInfo(viewport, bar, &info, TRUE);
}

} // namespace

bool CalibrationWindow::ensure_viewport() {
  if (inner_ != nullptr) return true;
  if (dialog_ == nullptr) return false;
  // Resource tab/z order, captured before anything is reparented.
  std::vector<HWND> order;
  for (HWND child = GetWindow(dialog_, GW_CHILD); child != nullptr;
       child = GetWindow(child, GW_HWNDNEXT))
    if (GetDlgCtrlID(child) != IDC_CAL_APPLY && GetDlgCtrlID(child) != IDCANCEL)
      order.push_back(child);
  viewport_ = CreateWindowExW(WS_EX_CONTROLPARENT, L"STATIC", L"",
                              WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN |
                                  WS_VSCROLL | WS_HSCROLL,
                              0, 0, 100, 100, dialog_, nullptr,
                              GetModuleHandleW(nullptr), nullptr);
  if (viewport_ == nullptr) return false;
  inner_ = CreateWindowExW(WS_EX_CONTROLPARENT, L"STATIC", L"",
                           WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 100,
                           100, viewport_, nullptr, GetModuleHandleW(nullptr),
                           nullptr);
  if (inner_ == nullptr) {
    DestroyWindow(viewport_);
    viewport_ = nullptr;
    return false;
  }
  const auto rollback = [&] {
    for (const HWND child : order) {
      RemoveWindowSubclass(child, &CalibrationWindow::control_subclass_proc,
                           static_cast<UINT_PTR>(GetDlgCtrlID(child)));
      SetParent(child, dialog_);
    }
    DestroyWindow(inner_);
    inner_ = nullptr;
    DestroyWindow(viewport_);
    viewport_ = nullptr;
    return false;
  };
  for (const HWND child : order)
    if (SetParent(child, inner_) == nullptr)
      return rollback();
  // Explicit z-order so tab order matches the resource order: inserting
  // in reverse at HWND_TOP leaves the first resource control on top.
  for (std::size_t i = order.size(); i-- > 0;)
    SetWindowPos(order[i], HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  SetWindowPos(viewport_, HWND_TOP, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  if (SetWindowSubclass(viewport_, &CalibrationWindow::viewport_proc, 1,
                        reinterpret_cast<DWORD_PTR>(this)) == FALSE ||
      SetWindowSubclass(inner_, &CalibrationWindow::viewport_proc, 2,
                        reinterpret_cast<DWORD_PTR>(this)) == FALSE)
    return rollback();
  for (const HWND child : order) {
    if (!SetWindowSubclass(child, &CalibrationWindow::control_subclass_proc,
                           static_cast<UINT_PTR>(GetDlgCtrlID(child)),
                           reinterpret_cast<DWORD_PTR>(this)))
      return rollback();
  }
  return true;
}

void CalibrationWindow::update_scrollbars() {
  if (viewport_ == nullptr || inner_ == nullptr) return;
  const UINT dpi = GetDpiForWindow(viewport_);
  const int sb_w = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
  const int sb_h = GetSystemMetricsForDpi(SM_CYHSCROLL, dpi);
  // Derive from the full outer size (bar presence shrinks the client, so
  // reading the client here would chase its own tail): usable space is
  // outer minus frame minus any bar currently required.
  RECT outer{};
  GetWindowRect(viewport_, &outer);
  const int outer_w = outer.right - outer.left;
  const int outer_h = outer.bottom - outer.top;
  bool vbar = false;
  bool hbar = false;
  for (int pass = 0; pass < 2; ++pass) {
    const int usable_w = outer_w - (vbar ? sb_w : 0);
    const int usable_h = outer_h - (hbar ? sb_h : 0);
    const bool want_v = content_h_ > usable_h;
    const bool want_h = content_w_ > usable_w;
    if (want_v == vbar && want_h == hbar) break;
    vbar = want_v;
    hbar = want_h;
  }
  set_bar(viewport_, WS_VSCROLL, vbar);
  set_bar(viewport_, WS_HSCROLL, hbar);
  set_scroll(scroll_x_, scroll_y_);
}

void CalibrationWindow::set_scroll(const int x, const int y) {
  if (viewport_ == nullptr || inner_ == nullptr) return;
  RECT client{};
  GetClientRect(viewport_, &client);
  const int max_x = std::max(0, content_w_ - static_cast<int>(client.right));
  const int max_y = std::max(0, content_h_ - static_cast<int>(client.bottom));
  scroll_x_ = std::clamp(x, 0, max_x);
  scroll_y_ = std::clamp(y, 0, max_y);
  SetWindowPos(inner_, nullptr, -scroll_x_, -scroll_y_, std::max(1, content_w_),
               std::max(1, content_h_), SWP_NOZORDER | SWP_NOACTIVATE |
                                            SWP_NOCOPYBITS);
  // Moving the inner window exposes viewport area the dialog manager does
  // not erase for us; repaint the viewport subtree with erase so no stale
  // child copies ghost in the newly exposed strip.
  RedrawWindow(viewport_, nullptr, nullptr,
               RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
  set_scroll_info(viewport_, SB_VERT, content_h_,
                  static_cast<int>(client.bottom), scroll_y_);
  set_scroll_info(viewport_, SB_HORZ, content_w_,
                  static_cast<int>(client.right), scroll_x_);
}

void CalibrationWindow::reveal_control(HWND control) {
  if (control == nullptr || inner_ == nullptr || viewport_ == nullptr) return;
  RECT rect{}, client{};
  if (!GetWindowRect(control, &rect) || !GetClientRect(viewport_, &client)) return;
  MapWindowPoints(nullptr, inner_, reinterpret_cast<POINT *>(&rect), 2);
  const auto reveal = [](int offset, int start, int end, int extent) {
    // Align an oversized control (e.g. the preview) at its leading edge.
    return std::clamp(offset, std::min(start, end - extent), start);
  };
  const int x = reveal(scroll_x_, rect.left, rect.right, client.right);
  const int y = reveal(scroll_y_, rect.top, rect.bottom, client.bottom);
  if (x != scroll_x_ || y != scroll_y_) set_scroll(x, y);
}

LRESULT CALLBACK CalibrationWindow::viewport_proc(HWND window, UINT message,
                                                  WPARAM wparam, LPARAM lparam,
                                                  UINT_PTR, DWORD_PTR data) {
  auto *owner = reinterpret_cast<CalibrationWindow *>(data);
  if (owner == nullptr || owner->dialog_ == nullptr)
    return DefSubclassProc(window, message, wparam, lparam);
  switch (message) {
  case WM_MOUSEWHEEL:
  case WM_HSCROLL:
  case WM_VSCROLL: {
    const int dpi = layerc::editor::window_base_dpi(owner->dialog_);
    const int step = MulDiv(layerc::editor::native_control_height + 8, dpi, 96);
    const bool horizontal = message == WM_HSCROLL;
    const int bar = horizontal ? SB_HORZ : SB_VERT;
    SCROLLINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = SIF_ALL;
    if (!GetScrollInfo(owner->viewport_, bar, &info)) return 0;
    int offset = info.nPos;
    if (message == WM_MOUSEWHEEL) {
      owner->wheel_remainder_ += GET_WHEEL_DELTA_WPARAM(wparam);
      const int ticks = owner->wheel_remainder_ / WHEEL_DELTA;
      owner->wheel_remainder_ %= WHEEL_DELTA;
      if (!ticks) return 0;
      offset -= ticks * step * 3;
    } else {
      switch (LOWORD(wparam)) {
      case SB_LINEUP: offset -= step; break;
      case SB_LINEDOWN: offset += step; break;
      case SB_PAGEUP: offset -= static_cast<int>(info.nPage); break;
      case SB_PAGEDOWN: offset += static_cast<int>(info.nPage); break;
      case SB_TOP: offset = info.nMin; break;
      case SB_BOTTOM: offset = info.nMax; break;
      case SB_THUMBPOSITION:
      case SB_THUMBTRACK: offset = info.nTrackPos; break;
      default: return 0;
      }
    }
    owner->set_scroll(horizontal ? offset : owner->scroll_x_,
                      horizontal ? owner->scroll_y_ : offset);
    return 0;
  }
  case WM_ERASEBKGND: {
    if (owner->background_brush_ == nullptr)
      return DefSubclassProc(window, message, wparam, lparam);
    RECT rc{};
    GetClientRect(window, &rc);
    FillRect(reinterpret_cast<HDC>(wparam), &rc, owner->background_brush_);
    return 1;
  }
  case WM_CTLCOLORSTATIC:
  case WM_CTLCOLORBTN:
  case WM_CTLCOLOREDIT:
  case WM_CTLCOLORLISTBOX:
  case WM_DRAWITEM:
  case WM_NOTIFY:
  case WM_COMMAND:
    return SendMessageW(owner->dialog_, message, wparam, lparam);
  default:
    break;
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

LRESULT CALLBACK CalibrationWindow::control_subclass_proc(HWND window,
                                                          UINT message,
                                                          WPARAM wparam,
                                                          LPARAM lparam,
                                                          UINT_PTR, DWORD_PTR data) {
  auto *owner = reinterpret_cast<CalibrationWindow *>(data);
  if (owner == nullptr) return DefSubclassProc(window, message, wparam, lparam);
  if (message == WM_SETFOCUS) owner->reveal_control(window);
  if (message == WM_MOUSEWHEEL) {
    wchar_t name[64]{};
    const bool is_combo =
        GetClassNameW(window, name, static_cast<int>(std::size(name))) > 0 &&
        std::wstring(name) == L"ComboBox";
    if (is_combo) return DefSubclassProc(window, message, wparam, lparam);
    SendMessageW(owner->viewport_, message, wparam, lparam);
    return 0;
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

void CalibrationWindow::refresh_native_font(const int dpi) {
  HFONT replacement = layerc::platform::create_native_dialog_font(dpi);
  if (replacement == nullptr) return;
  const HFONT previous = font_;
  font_ = replacement;
  // Style each parent once per replacement (direct children only), then
  // delete the previous font every control has stopped using.
  if (dialog_ != nullptr)
    layerc::platform::style_native_dialog_children(dialog_, font_);
  if (inner_ != nullptr)
    layerc::platform::style_native_dialog_children(inner_, font_);
  if (previous != nullptr) DeleteObject(previous);
}

} // namespace layerc::calibration
