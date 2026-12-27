#include "layerc/platform/native_theme.hpp"

#include "layerc/platform/window_query.hpp"

#include <algorithm>
#include <array>
#include <string>

#include <commctrl.h>
#include <uxtheme.h>

namespace layerc::platform {
namespace {

constexpr UINT_PTR hover_subclass_id = 0x4C43'0001;
constexpr UINT_PTR frame_subclass_id = 0x4C43'0003;
constexpr UINT_PTR flat_combo_subclass_id = 0x4C43'0006;

// The colors of the field subclasses below, which paint outside WM_DRAWITEM and
// WM_CTLCOLOR* and so cannot ask their dialog.
struct FieldPalette {
  NativeThemeColors field;
  COLORREF disabled_fill;
};
const FieldPalette field_palette = [] {
  const EditorAppearanceOverrides none{};
  return FieldPalette{
      .field = native_theme_colors(EditorTheme::copper, 0,
                                   EditorControlRole::edit, none),
      .disabled_fill = native_theme_colors(EditorTheme::copper, 0,
                                           EditorControlRole::toolbar, none)
                           .fill,
  };
}();

LRESULT CALLBACK hover_subclass(const HWND window, const UINT message,
                                const WPARAM wparam, const LPARAM lparam,
                                const UINT_PTR id, const DWORD_PTR hot) {
  switch (message) {
  case WM_MOUSEMOVE:
    if (hot == 0) {
      SetWindowSubclass(window, &hover_subclass, id, 1);
      TRACKMOUSEEVENT track{.cbSize = sizeof(TRACKMOUSEEVENT),
                            .dwFlags = TME_LEAVE,
                            .hwndTrack = window,
                            .dwHoverTime = 0};
      TrackMouseEvent(&track);
      InvalidateRect(window, nullptr, FALSE);
    }
    break;
  case WM_MOUSELEAVE:
    SetWindowSubclass(window, &hover_subclass, id, 0);
    InvalidateRect(window, nullptr, FALSE);
    break;
  case WM_NCDESTROY:
    RemoveWindowSubclass(window, &hover_subclass, id);
    break;
  default:
    break;
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

void paint_flat_frame(const HWND window) {
  RECT bounds{};
  GetWindowRect(window, &bounds);
  OffsetRect(&bounds, -bounds.left, -bounds.top);
  const LONG_PTR ex_style = GetWindowLongPtrW(window, GWL_EXSTYLE);
  const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
  int thickness = 0;
  if ((ex_style & WS_EX_CLIENTEDGE) != 0)
    thickness += GetSystemMetrics(SM_CXEDGE);
  if ((style & WS_BORDER) != 0)
    thickness += GetSystemMetrics(SM_CXBORDER);
  if (thickness == 0)
    return;
  const auto &palette = field_palette.field;
  const bool focused = GetFocus() == window;
  const bool enabled = IsWindowEnabled(window) != FALSE;
  const HDC dc = GetWindowDC(window);
  if (dc == nullptr)
    return;
  // The whole non-client band (the edge, plus a centered edit's padding) in
  // the control's own background, then the outer 1 px role border.
  RECT client{};
  GetClientRect(window, &client);
  MapWindowPoints(window, nullptr, reinterpret_cast<POINT *>(&client), 2);
  RECT window_rect{};
  GetWindowRect(window, &window_rect);
  OffsetRect(&client, -window_rect.left, -window_rect.top);
  const int saved = SaveDC(dc);
  ExcludeClipRect(dc, client.left, client.top, client.right, client.bottom);
  // Scroll bars live in the same band and keep their own drawing.
  for (const LONG bar : {static_cast<LONG>(OBJID_VSCROLL),
                         static_cast<LONG>(OBJID_HSCROLL)}) {
    SCROLLBARINFO info{};
    info.cbSize = sizeof(info);
    if (GetScrollBarInfo(window, bar, &info) == FALSE ||
        (info.rgstate[0] & (STATE_SYSTEM_INVISIBLE | STATE_SYSTEM_OFFSCREEN)) != 0)
      continue;
    OffsetRect(&info.rcScrollBar, -window_rect.left, -window_rect.top);
    ExcludeClipRect(dc, info.rcScrollBar.left, info.rcScrollBar.top,
                    info.rcScrollBar.right, info.rcScrollBar.bottom);
  }
  HBRUSH background = nullptr;
  if (window_class(window) == L"Edit") {
    const bool read_only = (style & ES_READONLY) != 0;
    background = reinterpret_cast<HBRUSH>(SendMessageW(
        GetParent(window),
        enabled && !read_only ? WM_CTLCOLOREDIT : WM_CTLCOLORSTATIC,
        reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(window)));
  }
  if (background != nullptr)
    FillRect(dc, &bounds, background);
  else
    fill_solid_rect(dc, bounds, palette.fill);
  RestoreDC(dc, saved);
  const UINT dpi = native_window_dpi(window);
  if (focused && enabled)
    // A focused field's 1 px outline becomes the 2 px accent ring.
    paint_focus_ring(dc, bounds, palette.accent, dpi);
  else
    frame_solid_rect(dc, bounds, enabled ? palette.border : palette.divider);
  ReleaseDC(window, dc);
}

bool single_line_edit(const HWND window) {
  return window_class(window) == L"Edit" &&
         (GetWindowLongPtrW(window, GWL_STYLE) & ES_MULTILINE) == 0;
}

// A single-line edit draws its text at the top of its client area; shrink
// the client to one text line so the text sits centered in the taller
// control, like the buttons and drop-down lists beside it.
void center_edit_client(const HWND window, RECT &client) {
  const auto font =
      reinterpret_cast<HFONT>(SendMessageW(window, WM_GETFONT, 0, 0));
  const HDC dc = GetDC(window);
  if (dc == nullptr)
    return;
  const HGDIOBJ previous =
      SelectObject(dc, font != nullptr ? font : GetStockObject(DEFAULT_GUI_FONT));
  TEXTMETRICW metrics{};
  const bool measured = GetTextMetricsW(dc, &metrics) != FALSE;
  SelectObject(dc, previous);
  ReleaseDC(window, dc);
  const int available = client.bottom - client.top;
  if (!measured || available <= metrics.tmHeight)
    return;
  client.top += (available - metrics.tmHeight) / 2;
  client.bottom = client.top + metrics.tmHeight;
}

LRESULT CALLBACK frame_subclass(const HWND window, const UINT message,
                                const WPARAM wparam, const LPARAM lparam,
                                const UINT_PTR id, DWORD_PTR) {
  switch (message) {
  case WM_NCCALCSIZE: {
    const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
    if (single_line_edit(window))
      center_edit_client(window, *reinterpret_cast<RECT *>(lparam));
    return result;
  }
  case WM_NCHITTEST: {
    // Clicks in the centering band still place the caret.
    const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
    return result == HTBORDER && single_line_edit(window) ? HTCLIENT : result;
  }
  case WM_SETFONT: {
    const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
    if (single_line_edit(window))
      SetWindowPos(window, nullptr, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                       SWP_FRAMECHANGED);
    return result;
  }
  case WM_NCPAINT: {
    const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
    paint_flat_frame(window);
    return result;
  }
  case WM_SETFOCUS:
  case WM_KILLFOCUS:
  case WM_ENABLE: {
    const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
    RedrawWindow(window, nullptr, nullptr,
                 RDW_FRAME | RDW_INVALIDATE | RDW_NOCHILDREN);
    return result;
  }
  case WM_NCDESTROY:
    RemoveWindowSubclass(window, &frame_subclass, id);
    break;
  default:
    break;
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

// A drop-down list painted like the flat edits: square input fill, 1 px
// border that becomes the 2 px accent ring while focused or open, and a
// chevron. The Windows 11 themed combo box would otherwise draw rounded
// corners.
void paint_flat_combo(const HWND combo, const HDC dc, const bool hot) {
  RECT client{};
  GetClientRect(combo, &client);
  const auto &palette = field_palette.field;
  const int dpi = static_cast<int>(native_window_dpi(combo));
  const bool enabled = IsWindowEnabled(combo) != FALSE;
  const bool open = SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0) != FALSE;
  const bool focused = GetFocus() == combo || open;
  const COLORREF fill = !enabled      ? field_palette.disabled_fill
                        : hot || open ? palette.hover
                                      : palette.input;
  fill_solid_rect(dc, client, fill);
  if (focused && enabled)
    paint_focus_ring(dc, client, palette.accent, static_cast<UINT>(dpi));
  else
    // A contrast theme keeps the hover fill and outlines it instead.
    frame_solid_rect(dc, client,
                     !enabled ? palette.divider
                     : palette.high_contrast && hot ? palette.accent
                                                    : palette.border);
  const COLORREF ink = enabled ? palette.text : palette.disabled;
  const int chevron_width = MulDiv(26, dpi, 96);
  const int center_x = client.right - chevron_width / 2;
  const int center_y = (client.top + client.bottom) / 2;
  const int half = std::max(3, MulDiv(4, dpi, 96));
  const HPEN pen = CreatePen(PS_SOLID, std::max(1, MulDiv(1, dpi, 96)), ink);
  const HGDIOBJ previous_pen = SelectObject(dc, pen);
  const std::array<POINT, 3> chevron{{{center_x - half, center_y - half / 2},
                                      {center_x, center_y + half / 2},
                                      {center_x + half, center_y - half / 2}}};
  Polyline(dc, chevron.data(), static_cast<int>(chevron.size()));
  SetPixel(dc, chevron[2].x, chevron[2].y, ink);
  SelectObject(dc, previous_pen);
  DeleteObject(pen);

  const LRESULT selected = SendMessageW(combo, CB_GETCURSEL, 0, 0);
  if (selected == CB_ERR)
    return;
  const LRESULT length = SendMessageW(combo, CB_GETLBTEXTLEN,
                                      static_cast<WPARAM>(selected), 0);
  if (length == CB_ERR || length <= 0)
    return;
  std::wstring text(static_cast<std::size_t>(length) + 1U, L'\0');
  SendMessageW(combo, CB_GETLBTEXT, static_cast<WPARAM>(selected),
               reinterpret_cast<LPARAM>(text.data()));
  text.resize(static_cast<std::size_t>(length));
  RECT text_rect{client.left + MulDiv(8, dpi, 96), client.top,
                 client.right - chevron_width, client.bottom};
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, ink);
  const auto font =
      reinterpret_cast<HFONT>(SendMessageW(combo, WM_GETFONT, 0, 0));
  const HGDIOBJ previous_font =
      font != nullptr ? SelectObject(dc, font) : nullptr;
  DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &text_rect,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS |
                DT_NOPREFIX);
  if (previous_font != nullptr)
    SelectObject(dc, previous_font);
}

// Reference data is 1 while the pointer is over the combo box.
LRESULT CALLBACK flat_combo_subclass(const HWND window, const UINT message,
                                     const WPARAM wparam, const LPARAM lparam,
                                     const UINT_PTR id, const DWORD_PTR hot) {
  switch (message) {
  case WM_PAINT: {
    PAINTSTRUCT paint{};
    const HDC dc = BeginPaint(window, &paint);
    if (dc != nullptr)
      paint_flat_combo(window, dc, hot != 0);
    EndPaint(window, &paint);
    return 0;
  }
  case WM_ERASEBKGND:
    return 1;
  case WM_MOUSEMOVE:
    if (hot == 0) {
      SetWindowSubclass(window, &flat_combo_subclass, id, 1);
      TRACKMOUSEEVENT track{.cbSize = sizeof(TRACKMOUSEEVENT),
                            .dwFlags = TME_LEAVE,
                            .hwndTrack = window,
                            .dwHoverTime = 0};
      TrackMouseEvent(&track);
      InvalidateRect(window, nullptr, FALSE);
    }
    break;
  case WM_MOUSELEAVE:
    SetWindowSubclass(window, &flat_combo_subclass, id, 0);
    InvalidateRect(window, nullptr, FALSE);
    break;
  case WM_SETFOCUS:
  case WM_KILLFOCUS:
  case WM_ENABLE:
  case CB_SETCURSEL: {
    const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
    InvalidateRect(window, nullptr, FALSE);
    return result;
  }
  case WM_NCDESTROY:
    RemoveWindowSubclass(window, &flat_combo_subclass, id);
    break;
  default:
    break;
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

void style_button_child(const HWND child) {
  const auto style = GetWindowLongPtrW(child, GWL_STYLE);
  const auto button_type = style & static_cast<LONG_PTR>(BS_TYPEMASK);
  if (button_type == BS_OWNERDRAW) {
    track_native_button_hover(child);
    return;
  }
  if (button_type != BS_PUSHBUTTON && button_type != BS_DEFPUSHBUTTON) {
    SetWindowTheme(child, L"DarkMode_Explorer", nullptr);
    return;
  }
  SetWindowLongPtrW(child, GWL_STYLE,
                    (style & ~static_cast<LONG_PTR>(BS_TYPEMASK)) |
                        BS_OWNERDRAW);
  SetWindowPos(child, nullptr, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                   SWP_FRAMECHANGED);
  track_native_button_hover(child);
}

void style_combo_child(const HWND child) {
  // The theme still styles the drop-down list and its scroll bar.
  SetWindowTheme(child, L"DarkMode_CFD", nullptr);
  const auto type = GetWindowLongPtrW(child, GWL_STYLE) & 0x3;
  DWORD_PTR existing{};
  if (type == CBS_DROPDOWNLIST &&
      GetWindowSubclass(child, &flat_combo_subclass, flat_combo_subclass_id,
                        &existing) == FALSE)
    SetWindowSubclass(child, &flat_combo_subclass, flat_combo_subclass_id, 0);
}

// A bordered static (a preview or a color sample) keeps one flat 1 px frame;
// the dialog's 3D look would otherwise turn WS_BORDER into a sunken edge.
void style_static_child(const HWND child) {
  const auto ex_style = GetWindowLongPtrW(child, GWL_EXSTYLE);
  const auto style = GetWindowLongPtrW(child, GWL_STYLE);
  constexpr LONG_PTR edges = WS_EX_CLIENTEDGE | WS_EX_STATICEDGE;
  if ((ex_style & edges) == 0 && (style & WS_BORDER) == 0)
    return;
  SetWindowLongPtrW(child, GWL_EXSTYLE, ex_style & ~edges);
  SetWindowLongPtrW(child, GWL_STYLE, style | WS_BORDER);
  SetWindowPos(child, nullptr, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                   SWP_FRAMECHANGED);
  install_flat_frame(child);
}

} // namespace

void track_native_button_hover(const HWND button) {
  DWORD_PTR existing{};
  if (GetWindowSubclass(button, &hover_subclass, hover_subclass_id,
                        &existing) == FALSE)
    SetWindowSubclass(button, &hover_subclass, hover_subclass_id, 0);
}

bool native_button_hot(const HWND button) {
  DWORD_PTR hot{};
  return GetWindowSubclass(button, &hover_subclass, hover_subclass_id, &hot) !=
             FALSE &&
         hot != 0;
}

void install_flat_frame(const HWND control) {
  DWORD_PTR existing{};
  if (GetWindowSubclass(control, &frame_subclass, frame_subclass_id,
                        &existing) != FALSE)
    return;
  SetWindowSubclass(control, &frame_subclass, frame_subclass_id, 0);
  if (single_line_edit(control))
    SetWindowPos(control, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED);
  RedrawWindow(control, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE);
}

void style_native_dialog_children(const HWND dialog, const HFONT font) {
  for (HWND child = GetWindow(dialog, GW_CHILD); child != nullptr;
       child = GetWindow(child, GW_HWNDNEXT)) {
    SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    const auto class_name = window_class(child);
    if (class_name == L"Button") {
      style_button_child(child);
    } else if (class_name == L"ComboBox") {
      style_combo_child(child);
    } else if (class_name == L"Edit") {
      SetWindowTheme(child, L"DarkMode_Explorer", nullptr);
      install_flat_frame(child);
    } else if (class_name == L"Static") {
      style_static_child(child);
    } else if (class_name == L"ScrollBar" || class_name == TOOLTIPS_CLASSW) {
      SetWindowTheme(child, L"DarkMode_Explorer", nullptr);
    }
  }
}

int native_check_box_size(const UINT dpi) {
  return MulDiv(16, static_cast<int>(dpi == 0 ? 96U : dpi), 96);
}

int native_check_box_label_offset(const UINT dpi) {
  return native_check_box_size(dpi) +
         MulDiv(8, static_cast<int>(dpi == 0 ? 96U : dpi), 96);
}

int native_check_box_ring_margin(const UINT dpi) {
  return MulDiv(4, static_cast<int>(dpi == 0 ? 96U : dpi), 96);
}

RECT paint_native_check_box(const HDC dc, const RECT &bounds,
                            const NativeCheckState &state,
                            const NativeThemeColors &colors, const UINT dpi) {
  const int height = std::max(1L, bounds.bottom - bounds.top);
  const int size = std::min(native_check_box_size(dpi), height);
  const int top = bounds.top + (height - size) / 2;
  const RECT box{bounds.left, top, bounds.left + size, top + size};
  const bool filled = state.checked && !state.radio;
  COLORREF fill = colors.input;
  COLORREF frame = colors.border;
  if (state.disabled) {
    fill = filled ? colors.divider : colors.fill;
    frame = colors.divider;
  } else if (filled) {
    // A contrast theme keeps COLOR_HIGHLIGHT under hover and press.
    fill = colors.high_contrast ? colors.accent
           : state.pressed      ? blend_color(colors.accent, colors.fill, 60)
           : state.hot ? blend_color(colors.accent, colors.text, 40)
                       : colors.accent;
    frame = fill;
  } else if (state.pressed) {
    fill = colors.pressed;
    if (colors.high_contrast)
      frame = colors.accent;
  } else if (state.hot) {
    fill = colors.hover;
    frame = colors.high_contrast ? colors.accent : colors.text;
  }
  const int scale = static_cast<int>(dpi == 0 ? 96U : dpi);
  const HBRUSH brush = CreateSolidBrush(fill);
  const HPEN pen = CreatePen(PS_SOLID, 1, frame);
  const HGDIOBJ previous_brush = SelectObject(dc, brush);
  const HGDIOBJ previous_pen = SelectObject(dc, pen);
  // Check boxes are square like every other control; radio buttons stay round.
  if (state.radio)
    Ellipse(dc, box.left, box.top, box.right, box.bottom);
  else
    Rectangle(dc, box.left, box.top, box.right, box.bottom);
  SelectObject(dc, previous_pen);
  SelectObject(dc, previous_brush);
  DeleteObject(pen);
  DeleteObject(brush);
  if (state.checked && state.radio) {
    RECT dot = box;
    InflateRect(&dot, -size / 4, -size / 4);
    const COLORREF dot_color = state.disabled ? colors.disabled : colors.accent;
    const HBRUSH dot_brush = CreateSolidBrush(dot_color);
    const HPEN dot_pen = CreatePen(PS_SOLID, 1, dot_color);
    const HGDIOBJ old_brush = SelectObject(dc, dot_brush);
    const HGDIOBJ old_pen = SelectObject(dc, dot_pen);
    Ellipse(dc, dot.left, dot.top, dot.right, dot.bottom);
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
    DeleteObject(dot_pen);
    DeleteObject(dot_brush);
  } else if (filled) {
    const int pen_width = std::max(2, MulDiv(2, scale, 96));
    const LOGBRUSH ink{.lbStyle = BS_SOLID,
                       .lbColor = state.disabled ? colors.disabled
                                                 : colors.on_accent,
                       .lbHatch = 0};
    const HPEN tick = ExtCreatePen(
        PS_SOLID | PS_ENDCAP_FLAT | PS_JOIN_MITER | PS_GEOMETRIC, pen_width,
        &ink, 0, nullptr);
    const HGDIOBJ old_pen = SelectObject(dc, tick);
    MoveToEx(dc, box.left + size * 4 / 16, box.top + size * 9 / 16, nullptr);
    LineTo(dc, box.left + size * 7 / 16, box.top + size * 12 / 16);
    LineTo(dc, box.left + size * 12 / 16, box.top + size * 5 / 16);
    SelectObject(dc, old_pen);
    DeleteObject(tick);
  }
  return box;
}

std::optional<LRESULT>
native_button_custom_draw(const NMHDR &header, const NativeThemeColors &colors,
                          const HFONT font) {
  if (header.code != NM_CUSTOMDRAW || window_class(header.hwndFrom) != L"Button")
    return std::nullopt;
  const auto type = GetWindowLongPtrW(header.hwndFrom, GWL_STYLE) &
                    static_cast<LONG_PTR>(BS_TYPEMASK);
  const bool checkbox = type == BS_CHECKBOX || type == BS_AUTOCHECKBOX ||
                        type == BS_3STATE || type == BS_AUTO3STATE;
  const bool radio = type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON;
  if (!checkbox && !radio)
    return std::nullopt;
  const auto &draw = reinterpret_cast<const NMCUSTOMDRAW &>(header);
  if (draw.dwDrawStage != CDDS_PREPAINT)
    return CDRF_DODEFAULT;
  const HWND control = header.hwndFrom;
  const UINT dpi = native_window_dpi(control);
  RECT client{};
  GetClientRect(control, &client);
  fill_solid_rect(draw.hdc, client, colors.fill);
  const LRESULT check = SendMessageW(control, BM_GETCHECK, 0, 0);
  const NativeCheckState state{
      .checked = check != BST_UNCHECKED,
      .disabled = IsWindowEnabled(control) == FALSE,
      .hot = (draw.uItemState & CDIS_HOT) != 0,
      .pressed = (draw.uItemState & CDIS_SELECTED) != 0,
      .radio = radio,
  };
  std::array<wchar_t, 256> label{};
  GetWindowTextW(control, label.data(), static_cast<int>(label.size()));
  RECT text = client;
  text.left = client.left + native_check_box_label_offset(dpi);
  SetBkMode(draw.hdc, TRANSPARENT);
  SetTextColor(draw.hdc, state.disabled ? colors.disabled : colors.text);
  const HGDIOBJ previous_font = SelectObject(draw.hdc, font);
  // A label too long for one line wraps when its layout asked for it
  // (BS_MULTILINE); the lines center as one block and the box sits beside
  // the first, as a status glyph does.
  const bool wrap = (GetWindowLongPtrW(control, GWL_STYLE) & BS_MULTILINE) != 0;
  UINT format = wrap ? DT_LEFT | DT_WORDBREAK
                     : DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
  const LRESULT ui_state = SendMessageW(control, WM_QUERYUISTATE, 0, 0);
  if ((ui_state & UISF_HIDEACCEL) != 0)
    format |= DT_HIDEPREFIX;
  RECT measured = text;
  DrawTextW(draw.hdc, label.data(), -1, &measured, format | DT_CALCRECT);
  RECT box_row = client;
  if (wrap) {
    const LONG block = measured.bottom - measured.top;
    text.top = client.top + std::max(0L, (client.bottom - client.top - block) / 2);
    text.bottom = std::min(client.bottom, text.top + block);
    measured.right = std::min(measured.right, text.right);
    TEXTMETRICW metrics{};
    GetTextMetricsW(draw.hdc, &metrics);
    box_row.top = text.top;
    box_row.bottom = std::min(client.bottom, text.top + metrics.tmHeight);
  }
  const RECT box =
      paint_native_check_box(draw.hdc, box_row, state, colors, dpi);
  DrawTextW(draw.hdc, label.data(), -1, &text, format);
  SelectObject(draw.hdc, previous_font);
  if ((draw.uItemState & CDIS_FOCUS) != 0 && (ui_state & UISF_HIDEFOCUS) == 0) {
    RECT focus{box.left, client.top,
               std::min(client.right,
                        measured.right + native_check_box_ring_margin(dpi)),
               client.bottom};
    paint_focus_ring(draw.hdc, focus, colors.accent, dpi);
  }
  return CDRF_SKIPDEFAULT;
}

void paint_native_button(const DRAWITEMSTRUCT &draw,
                         const NativeThemeColors &colors, const HFONT font) {
  const bool disabled = (draw.itemState & ODS_DISABLED) != 0;
  const bool pressed = (draw.itemState & ODS_SELECTED) != 0;
  const bool hot = native_button_hot(draw.hwndItem) ||
                   (draw.itemState & ODS_HOTLIGHT) != 0;
  const UINT dpi = native_window_dpi(draw.hwndItem);
  // The one primary action per surface (the dialog's default id) carries
  // the accent; every other button is neutral.
  const HWND parent = GetParent(draw.hwndItem);
  const LRESULT default_id =
      parent != nullptr ? SendMessageW(parent, DM_GETDEFID, 0, 0) : 0;
  const bool primary = HIWORD(default_id) == DC_HASDEFID &&
                       LOWORD(default_id) == draw.CtlID;
  COLORREF fill = colors.fill;
  COLORREF text_color = colors.text;
  COLORREF outline = colors.border;
  if (disabled) {
    outline = colors.divider;
    text_color = colors.disabled;
  } else if (primary) {
    fill = native_primary_button_fill(colors, pressed, hot);
    outline = fill;
    text_color = colors.on_accent;
  } else if (pressed || hot) {
    fill = pressed ? colors.pressed : colors.hover;
    if (colors.high_contrast)
      outline = colors.accent;
  }
  // Square, flat: a 1 px outline around the fill.
  fill_solid_rect(draw.hDC, draw.rcItem, fill);
  frame_solid_rect(draw.hDC, draw.rcItem, outline);

  RECT text_rect = draw.rcItem;
  UINT text_format = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
  if ((draw.itemState & ODS_NOACCEL) != 0)
    text_format |= DT_HIDEPREFIX;

  std::array<wchar_t, 160> label{};
  GetWindowTextW(draw.hwndItem, label.data(), static_cast<int>(label.size()));
  SetBkMode(draw.hDC, TRANSPARENT);
  SetTextColor(draw.hDC, text_color);
  const HGDIOBJ previous_font = SelectObject(draw.hDC, font);
  DrawTextW(draw.hDC, label.data(), -1, &text_rect, text_format);
  SelectObject(draw.hDC, previous_font);
  if ((draw.itemState & ODS_FOCUS) != 0 &&
      (draw.itemState & ODS_NOFOCUSRECT) == 0) {
    // The ring on an accent fill is `text`, or COLOR_HIGHLIGHTTEXT on a
    // contrast theme's COLOR_HIGHLIGHT.
    paint_focus_ring(draw.hDC, draw.rcItem,
                     !primary               ? colors.accent
                     : colors.high_contrast ? colors.on_accent
                                            : colors.text,
                     dpi);
  }
}

} // namespace layerc::platform
