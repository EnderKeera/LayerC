#include "calibration_window.hpp"
#include "calibration_mode.hpp"
#include "calibration_resource.h"
#include "test_support.hpp"

#include <commctrl.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace layerc::calibration {

// Styled-test access only: the real dialog proc in the anonymous namespace
// below forwards to CalibrationWindow::handle_message, and the palette,
// preview and font are the product-owned ones. No live settings are read:
// the palette is default-constructed and the model is the fixture below.
struct CalibrationLayoutTestAccess {
  static const layerc::core::GameProfile &fixture_profile() {
    static const auto profile = [] {
      layerc::core::GameProfile value;
      value.id = "calibration-fixture";
      value.name = "Calibration Fixture";
      value.game.executable_name = "calibration-fixture.exe";
      value.cooldowns.push_back(
          {.id = "dash", .name = "Dash", .duration = std::chrono::seconds{5}});
      return value;
    }();
    return profile;
  }
  // Minimal valid model, seeded like the reference fixture's fresh attach.
  static void open(CalibrationWindow &window) {
    window.profile_ = fixture_profile();
    window.model_ = layerc::editor::CalibrationModel::open(
        window.profile_, "dash", std::nullopt);
    if (window.model_)
      window.model_->set_selection({0.0, 0.0, 1.0, 1.0});
  }
  static void set_dialog(CalibrationWindow &window, const HWND dialog) {
    window.dialog_ = dialog;
  }
  static bool start_timer(CalibrationWindow &window,
                          decltype(&::SetTimer) set_timer) {
    window.set_timer_ = set_timer;
    return window.start_capture_timer();
  }
  static void apply_default_palette(CalibrationWindow &window) {
    window.apply_palette(layerc::platform::EditorAppearanceSettings{});
  }
  static void attach_preview(CalibrationWindow &window) {
    window.preview_.attach(GetDlgItem(window.body(), IDC_CAL_PREVIEW));
  }
  static void initialize_controls(CalibrationWindow &window) {
    window.initializing_ = true;
    window.initialize_controls();
    window.initializing_ = false;
  }
  static INT_PTR forward(CalibrationWindow &window, const HWND dialog,
                         const UINT message, const WPARAM wparam,
                         const LPARAM lparam) {
    return window.handle_message(dialog, message, wparam, lparam);
  }
  static HWND body(const CalibrationWindow &window) { return window.body(); }
  static HWND viewport(const CalibrationWindow &window) {
    return window.viewport_;
  }
  static HWND inner(const CalibrationWindow &window) { return window.inner_; }
  static void layout(CalibrationWindow &window,
                     const std::optional<SIZE> cap) {
    window.layout_dialog(cap);
  }
  static std::pair<int, int> scroll(const CalibrationWindow &window) {
    return {window.scroll_x_, window.scroll_y_};
  }
  static void set_scroll(CalibrationWindow &window, const int x, const int y) {
    window.set_scroll(x, y);
  }
  static int content_w(const CalibrationWindow &window) {
    return window.content_w_;
  }
  static int content_h(const CalibrationWindow &window) {
    return window.content_h_;
  }
  static layerc::editor::CalibrationControls read_controls(
      const CalibrationWindow &window) {
    return window.controls();
  }
  static HBRUSH background_brush(const CalibrationWindow &window) {
    return window.background_brush_;
  }
  static int font_height(const CalibrationWindow &window) {
    if (window.font_ == nullptr) return 0;
    LOGFONTW info{};
    return GetObjectW(window.font_, sizeof(info), &info) == 0
               ? 0
               : std::abs(static_cast<int>(info.lfHeight));
  }
  static void refresh_font(CalibrationWindow &window, const int dpi) {
    window.refresh_native_font(dpi);
  }
};

} // namespace layerc::calibration

namespace {

using layerc::calibration::CalibrationWindow;
using LayoutAccess = layerc::calibration::CalibrationLayoutTestAccess;
using layerc::test::expect;

struct TextScaleScope final {
  int previous = layerc::platform::native_text_scale();
  explicit TextScaleScope(const int value) {
    layerc::platform::set_native_text_scale(value);
  }
  ~TextScaleScope() { layerc::platform::set_native_text_scale(previous); }
};

// Real dialog proc (no window subclass, no global): production stores the
// owner in DWLP_USER on WM_INITDIALOG and forwards every later message to
// CalibrationWindow::handle_message through the layout access struct.
INT_PTR CALLBACK layout_dialog_proc(HWND handle, UINT message, WPARAM wparam,
                                    LPARAM lparam) {
  auto *owner = reinterpret_cast<CalibrationWindow *>(
      GetWindowLongPtrW(handle, DWLP_USER));
  if (message == WM_INITDIALOG) {
    owner = reinterpret_cast<CalibrationWindow *>(lparam);
    SetWindowLongPtrW(handle, DWLP_USER, reinterpret_cast<LONG_PTR>(owner));
    return TRUE;
  }
  return owner == nullptr
             ? FALSE
             : LayoutAccess::forward(*owner, handle, message, wparam, lparam);
}

// The owner CalibrationWindow must be declared before this guard so the
// guard's DestroyWindow (WM_DESTROY) runs while the owner is still alive.
struct StyledDialog final {
  explicit StyledDialog(CalibrationWindow &owner)
      : handle(CreateDialogParamW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CALIBRATION),
            nullptr, layout_dialog_proc,
            reinterpret_cast<LPARAM>(&owner))) {}
  ~StyledDialog() {
    if (handle != nullptr) DestroyWindow(handle);
  }
  StyledDialog(const StyledDialog &) = delete;
  StyledDialog &operator=(const StyledDialog &) = delete;
  HWND handle = nullptr;
};

void save_dialog_bmp(const HWND dialog, const std::string_view name) {
  char *directory = nullptr;
  size_t length = 0;
  if (_dupenv_s(&directory, &length, "LAYERC_CAL_SAMPLE_DIR") != 0 ||
      directory == nullptr)
    return;
  const std::string dir(directory);
  free(directory);
  RECT client{};
  GetClientRect(dialog, &client);
  const int w = client.right, h = client.bottom;
  if (w <= 0 || h <= 0) return;
  HDC screen = GetDC(dialog);
  HDC memory = CreateCompatibleDC(screen);
  HBITMAP bitmap = CreateCompatibleBitmap(screen, w, h);
  HGDIOBJ previous = SelectObject(memory, bitmap);
  RedrawWindow(dialog, nullptr, nullptr,
               RDW_ALLCHILDREN | RDW_INVALIDATE | RDW_UPDATENOW);
  UpdateWindow(dialog);
  // Let the desktop composition settle, then repaint once more so the
  // capture never blends two frames of a just-moved window.
  MSG message{};
  const auto pump_until = GetTickCount64() + 60;
  while (GetTickCount64() < pump_until) {
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    Sleep(5);
  }
  RedrawWindow(dialog, nullptr, nullptr,
               RDW_ALLCHILDREN | RDW_INVALIDATE | RDW_UPDATENOW);
  UpdateWindow(dialog);
  BitBlt(memory, 0, 0, w, h, screen, 0, 0, SRCCOPY);
  SelectObject(memory, previous);
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(info.bmiHeader);
  info.bmiHeader.biWidth = w;
  info.bmiHeader.biHeight = -h;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  std::vector<std::uint8_t> pixels(static_cast<size_t>(w) * h * 4);
  GetDIBits(memory, bitmap, 0, static_cast<UINT>(h), pixels.data(), &info,
            DIB_RGB_COLORS);
  DeleteObject(bitmap);
  DeleteDC(memory);
  ReleaseDC(dialog, screen);
  const std::filesystem::path path = std::filesystem::path(dir) / name;
  // Clear any stale copy first so a failed capture never leaves one behind.
  std::error_code remove_error;
  std::filesystem::remove(path, remove_error);
  std::ofstream out(path, std::ios::binary);
  const std::uint32_t image_size = static_cast<std::uint32_t>(pixels.size());
  BITMAPFILEHEADER header{static_cast<WORD>(0x4D42), 54 + image_size, 0, 0,
                          54};
  out.write(reinterpret_cast<const char *>(&header), sizeof(header));
  out.write(reinterpret_cast<const char *>(&info.bmiHeader),
            sizeof(info.bmiHeader));
  out.write(reinterpret_cast<const char *>(pixels.data()), image_size);
}

LRESULT CALLBACK count_apply(const HWND window, const UINT message, const WPARAM wparam,
                             const LPARAM lparam, UINT_PTR, const DWORD_PTR count) {
  if (message == WM_COMMAND && LOWORD(wparam) == IDC_CAL_APPLY) {
    ++*reinterpret_cast<int *>(count);
    return 0;
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

// What the shared painters may change on a control, and what they must keep.
void expect_styled_controls(const HWND dialog, const HWND inner) {
  const auto button_type = [](const HWND button) {
    return GetWindowLongPtrW(button, GWL_STYLE) & static_cast<LONG_PTR>(BS_TYPEMASK);
  };
  const HWND apply = GetDlgItem(dialog, IDC_CAL_APPLY);
  const HWND keep = GetDlgItem(inner, IDC_CAL_KEEP_INPUT);
  bool owner_drawn = button_type(apply) == BS_OWNERDRAW &&
                     button_type(GetDlgItem(dialog, IDCANCEL)) == BS_OWNERDRAW;
  for (const int id : {IDC_CAL_SAMPLE_COLOR, IDC_CAL_CAPTURE_TEMPLATE, IDC_CAL_IMPORT_TEMPLATE,
                       IDC_CAL_EDIT_TEMPLATE_MASK, IDC_CAL_CLEAR_TEMPLATES})
    owner_drawn &= button_type(GetDlgItem(inner, id)) == BS_OWNERDRAW;
  expect(owner_drawn, "every push button is painted by the shared painter");

  int three_d_edges = 0, statics = 0;
  for (const HWND parent : {dialog, inner})
    for (HWND child = GetWindow(parent, GW_CHILD); child != nullptr;
         child = GetWindow(child, GW_HWNDNEXT)) {
      wchar_t name[32]{};
      GetClassNameW(child, name, 32);
      if (std::wstring_view(name) != L"Static") continue;
      ++statics;
      if ((GetWindowLongPtrW(child, GWL_EXSTYLE) & (WS_EX_CLIENTEDGE | WS_EX_STATICEDGE)) != 0)
        ++three_d_edges;
    }
  expect(statics > 0 && three_d_edges == 0, "no static keeps a 3D edge");

  const BOOL keep_was_disabled = EnableWindow(keep, TRUE);
  const LRESULT checked = SendMessageW(keep, BM_GETCHECK, 0, 0);
  SendMessageW(keep, BM_CLICK, 0, 0);
  const LRESULT clicked = SendMessageW(keep, BM_GETCHECK, 0, 0);
  expect(button_type(keep) == BS_AUTOCHECKBOX && clicked != checked,
         "the check box keeps its own toggle");
  if (clicked != checked) SendMessageW(keep, BM_CLICK, 0, 0);
  if (keep_was_disabled != FALSE) EnableWindow(keep, FALSE);

  const LRESULT default_id = SendMessageW(dialog, DM_GETDEFID, 0, 0);
  expect(HIWORD(default_id) == DC_HASDEFID && LOWORD(default_id) == IDC_CAL_APPLY,
         "Apply stays the dialog's default button");
  int applied = 0;
  const BOOL apply_was_disabled = EnableWindow(apply, TRUE); // disabled until sampled
  SetWindowSubclass(dialog, &count_apply, 1, reinterpret_cast<DWORD_PTR>(&applied));
  MSG enter{};
  enter.hwnd = GetDlgItem(inner, IDC_CAL_TOLERANCE);
  enter.message = WM_KEYDOWN;
  enter.wParam = VK_RETURN;
  enter.lParam = 1;
  (void)IsDialogMessageW(dialog, &enter);
  RemoveWindowSubclass(dialog, &count_apply, 1);
  if (apply_was_disabled != FALSE) EnableWindow(apply, FALSE);
  expect(applied == 1, "Enter in a field presses Apply");
}

} // namespace

void calibration_layout_viewport_contracts() {
  // The window object is declared before the dialog guard: at scope exit
  // the guard destroys the dialog (WM_DESTROY reaches the product through
  // DWLP_USER) while the owner is still alive, then the owner destructs.
  CalibrationWindow window({});
  StyledDialog dialog{window};
  if (!expect(dialog.handle != nullptr, "the layout resource must load"))
    return;
  LayoutAccess::set_dialog(window, dialog.handle);
  const auto refuse = [](HWND, UINT_PTR, UINT, TIMERPROC) -> UINT_PTR {
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return 0;
  };
  expect(!LayoutAccess::start_timer(window, refuse) &&
             window.response().error.starts_with(
                 "calibration preview timer could not start: "),
         "a calibration without its preview timer is refused with the reason");
  expect(LayoutAccess::start_timer(window, &::SetTimer),
         "the preview timer starts once Windows grants it");
  KillTimer(dialog.handle, 1);
  LayoutAccess::open(window);
  TextScaleScope scale100{100};
  LayoutAccess::apply_default_palette(window);
  LayoutAccess::attach_preview(window);
  LayoutAccess::initialize_controls(window);
  SetDlgItemTextW(dialog.handle, IDC_CAL_TARGET,
                  L"fixture.exe \u2014 Research & notes");
  LayoutAccess::layout(window, std::nullopt);
  ShowWindow(dialog.handle, SW_SHOWNOACTIVATE);
  const HWND body = LayoutAccess::body(window);
  const HWND viewport = LayoutAccess::viewport(window);
  const HWND inner = LayoutAccess::inner(window);
  const HWND preview = GetDlgItem(body, IDC_CAL_PREVIEW);
  if (!viewport || !inner || !preview) {
    expect(false, "the calibration viewport, inner content and preview must exist");
    return;
  }
  expect(IsWindowVisible(viewport) && GetParent(viewport) == dialog.handle &&
             GetParent(inner) == viewport && GetParent(preview) == inner,
         "content lives in a visible inner content viewport");
  expect((GetWindowLongPtrW(viewport, GWL_EXSTYLE) &
          static_cast<LONG_PTR>(WS_EX_CONTROLPARENT)) != 0,
         "the viewport is a control parent");
  save_dialog_bmp(dialog.handle, "calibration-default.bmp");
  const auto content_rect = [&](const HWND control) {
    RECT rect{};
    GetWindowRect(control, &rect);
    MapWindowPoints(nullptr, inner, reinterpret_cast<POINT *>(&rect), 2);
    return rect;
  };
  const HWND apply = GetDlgItem(dialog.handle, IDC_CAL_APPLY);
  const HWND cancel = GetDlgItem(dialog.handle, IDCANCEL);
  RECT apply_rect{}, cancel_rect{};
  GetWindowRect(apply, &apply_rect);
  GetWindowRect(cancel, &cancel_rect);
  expect(apply_rect.bottom == cancel_rect.bottom &&
             GetParent(apply) == dialog.handle &&
             GetParent(cancel) == dialog.handle,
         "Apply and Cancel stay fixed on the dialog's bottom row");
  expect_styled_controls(dialog.handle, inner);
  const auto visible_siblings = [&] {
    std::vector<HWND> siblings;
    for (HWND child = GetWindow(inner, GW_CHILD); child != nullptr;
         child = GetWindow(child, GW_HWNDNEXT))
      if (IsWindowVisible(child)) siblings.push_back(child);
    return siblings;
  };
  const auto expect_visible_layout = [&](const std::string_view label) {
    const std::vector<HWND> siblings = visible_siblings();
    RECT inner_client{};
    GetClientRect(inner, &inner_client);
    bool overlaps = false;
    bool contained = true;
    int bad_id = 0;
    RECT bad_rect{};
    for (std::size_t i = 0; i < siblings.size(); ++i) {
      const RECT rect = content_rect(siblings[i]);
      if (rect.left < inner_client.left || rect.top < inner_client.top ||
          rect.right > inner_client.right ||
          rect.bottom > inner_client.bottom) {
        contained = false;
        bad_id = GetDlgCtrlID(siblings[i]);
        bad_rect = rect;
      }
      for (std::size_t j = i + 1; j < siblings.size(); ++j) {
        RECT both{};
        const RECT other = content_rect(siblings[j]);
        if (IntersectRect(&both, &rect, &other))
          overlaps = true;
      }
    }
    expect(!overlaps,
           "visible content controls do not overlap in " + std::string(label));
    expect(contained,
           "visible content controls stay margin-contained in " +
               std::string(label) + " (control " + std::to_string(bad_id) +
               " at " + std::to_string(bad_rect.left) + "," +
               std::to_string(bad_rect.top) + " to " +
               std::to_string(bad_rect.right) + "," +
               std::to_string(bad_rect.bottom) + " in content " +
               std::to_string(LayoutAccess::content_w(window)) + "x" +
               std::to_string(LayoutAccess::content_h(window)) + ")");
  };
  expect_visible_layout("the initial mode");
  const RECT preview_before = content_rect(preview);
  const HWND predicate = GetDlgItem(body, IDC_CAL_PREDICATE);
  SendMessageW(predicate, CB_SETCURSEL,
               layerc::calibration::calibration_mode_index(
                   layerc::calibration::CalibrationMode::average_color),
               0);
  SendMessageW(inner, WM_COMMAND,
               MAKEWPARAM(IDC_CAL_PREDICATE, CBN_SELCHANGE),
               reinterpret_cast<LPARAM>(predicate));
  expect_visible_layout("average-color mode");
  SendMessageW(predicate, CB_SETCURSEL,
               layerc::calibration::calibration_mode_index(
                   layerc::calibration::CalibrationMode::template_match),
               0);
  SendMessageW(inner, WM_COMMAND,
               MAKEWPARAM(IDC_CAL_PREDICATE, CBN_SELCHANGE),
               reinterpret_cast<LPARAM>(predicate));
  const HWND group = GetDlgItem(body, IDC_CAL_TEMPLATE_GROUP);
  const RECT preview_after = content_rect(preview);
  expect(group != nullptr && IsWindowVisible(group),
         "template mode shows the template heading");
  {
    // IDC_CAL_TEMPLATE_GROUP is now a static heading (same ID), not a
    // frame around the template controls: it sits above the buttons,
    // intersects none of them, and every template control stays inside
    // the left margin column spanned by the preview.
    const RECT heading_rect = content_rect(group);
    const RECT column = content_rect(preview);
    const auto within_column = [&](const HWND control) {
      const RECT rect = content_rect(control);
      return rect.left >= column.left && rect.right <= column.right;
    };
    bool above_buttons = true;
    bool intersects = false;
    bool column_contained = within_column(group);
    for (const int id : {IDC_CAL_CAPTURE_TEMPLATE, IDC_CAL_IMPORT_TEMPLATE,
                         IDC_CAL_EDIT_TEMPLATE_MASK, IDC_CAL_CLEAR_TEMPLATES}) {
      const HWND button = GetDlgItem(body, id);
      const RECT button_rect = content_rect(button);
      above_buttons &= heading_rect.bottom <= button_rect.top;
      RECT both{};
      intersects |= IntersectRect(&both, &heading_rect, &button_rect) != FALSE;
      column_contained &= within_column(button);
    }
    for (const int id : {IDC_CAL_TEMPLATE_REFERENCES, IDC_CAL_CONFIDENCE_LABEL,
                         IDC_CAL_CONFIDENCE, IDC_CAL_SCALE_LABEL,
                         IDC_CAL_SCALE_TOLERANCE, IDC_CAL_TEMPLATE_HELP})
      column_contained &= within_column(GetDlgItem(body, id));
    expect(above_buttons && !intersects,
           "template heading sits above the template buttons without "
           "intersecting them (heading bottom=" +
               std::to_string(heading_rect.bottom) + ")");
    expect(column_contained,
           "template heading and controls stay margin-contained in the "
           "left column");
  }
  expect_visible_layout("template mode");
  expect(preview_after.bottom - preview_after.top <
             preview_before.bottom - preview_before.top,
         "template mode shrinks the preview " +
             std::to_string(preview_after.bottom - preview_after.top) + " < " +
             std::to_string(preview_before.bottom - preview_before.top));
  {
    const HWND references = GetDlgItem(body, IDC_CAL_TEMPLATE_REFERENCES);
    HDC const_dc = GetDC(dialog.handle);
    const LRESULT brush = SendMessageW(inner, WM_CTLCOLORSTATIC,
                                       reinterpret_cast<WPARAM>(const_dc),
                                       reinterpret_cast<LPARAM>(references));
    ReleaseDC(dialog.handle, const_dc);
    expect(references != nullptr &&
               brush == reinterpret_cast<LRESULT>(LayoutAccess::background_brush(window)),
           "template label colors route through the inner viewport to the product");
  }
  {
    const HWND keep = GetDlgItem(body, IDC_CAL_KEEP_INPUT);
    const HWND timeout_label = GetDlgItem(body, IDC_CAL_TIMEOUT_LABEL);
    RECT keep_rect{};
    RECT timeout_rect{};
    GetWindowRect(keep, &keep_rect);
    GetWindowRect(timeout_label, &timeout_rect);
    expect(keep_rect.right <= timeout_rect.left,
           "keep-input caption clears the Confirm label (keep right=" +
               std::to_string(keep_rect.right) +
               " timeout left=" + std::to_string(timeout_rect.left) + ")");
    {
      HDC const_dc = GetDC(keep);
      const HFONT font =
          reinterpret_cast<HFONT>(SendMessageW(keep, WM_GETFONT, 0, 0));
      const HGDIOBJ previous = font != nullptr ? SelectObject(const_dc, font) : nullptr;
      wchar_t caption[64]{};
      const int length = GetWindowTextW(keep, caption, 64);
      SIZE extent{};
      if (length > 0) GetTextExtentPoint32W(const_dc, caption, length, &extent);
      if (previous != nullptr) SelectObject(const_dc, previous);
      ReleaseDC(keep, const_dc);
      expect(font != nullptr && timeout_rect.left >= keep_rect.left + extent.cx + 20,
             "keep caption paint fits before Confirm (keep_w=" +
                 std::to_string(keep_rect.right - keep_rect.left) +
                 " extent=" + std::to_string(extent.cx) +
                 " font=" + std::to_string(font != nullptr) + ")");
    }
  }
  {
    // Side labels and combos are measured, not just placed: each label
    // is wide enough for its caption, clears its combo, and each combo
    // stays inside the right margin column (the Target row's span).
    const RECT target_rect = content_rect(GetDlgItem(body, IDC_CAL_TARGET));
    const auto measured_width = [&](const HWND control) {
      HDC dc = GetDC(control);
      const HFONT font =
          reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0));
      const HGDIOBJ previous = font != nullptr ? SelectObject(dc, font) : nullptr;
      wchar_t caption[128]{};
      const int length = GetWindowTextW(control, caption, 128);
      SIZE extent{};
      if (length > 0) GetTextExtentPoint32W(dc, caption, length, &extent);
      if (previous != nullptr) SelectObject(dc, previous);
      ReleaseDC(control, dc);
      return static_cast<int>(extent.cx);
    };
    bool labels_clear = true;
    bool combos_contained = true;
    bool labels_measured = true;
    for (const auto [label_id, combo_id] :
         std::array<std::pair<int, int>, 5>{
             {{IDC_CAL_PREDICATE_LABEL, IDC_CAL_PREDICATE},
              {IDC_CAL_TRIGGER_LABEL, IDC_CAL_TRIGGER_MODE},
              {IDC_CAL_UNAVAILABLE_LABEL, IDC_CAL_UNAVAILABLE},
              {IDC_CAL_REPEAT_LABEL, IDC_CAL_REPEAT},
              {IDC_CAL_QUALITY_LABEL, IDC_CAL_QUALITY}}}) {
      const HWND label = GetDlgItem(body, label_id);
      const HWND combo = GetDlgItem(body, combo_id);
      const RECT label_rect = content_rect(label);
      const RECT combo_rect = content_rect(combo);
      labels_clear &= label_rect.right <= combo_rect.left;
      combos_contained &= combo_rect.left >= target_rect.left &&
                          combo_rect.right <= target_rect.right;
      labels_measured &= label_rect.right - label_rect.left + 2 >=
                         measured_width(label);
    }
    expect(labels_clear, "side labels clear their combos");
    expect(combos_contained,
           "side combos stay inside the right margin column");
    expect(labels_measured,
           "side label widths measure their caption text");
  }
  save_dialog_bmp(dialog.handle, "calibration-template.bmp");
  SetDlgItemTextW(body, IDC_CAL_CONFIDENCE, L"77");
  const auto edited = LayoutAccess::read_controls(window);
  {
    TextScaleScope scale130{130};
    const int font_before = LayoutAccess::font_height(window);
    LayoutAccess::refresh_font(
        window, static_cast<int>(GetDpiForWindow(dialog.handle)));
    const int font_after = LayoutAccess::font_height(window);
    expect(font_after > font_before,
           "refreshing the native font at 130 percent grows it (" +
               std::to_string(font_before) + " -> " +
               std::to_string(font_after) + ")");
    LayoutAccess::layout(window, SIZE{420, 320});
    LayoutAccess::set_scroll(window, 0, 40);
    const auto after = LayoutAccess::read_controls(window);
    expect(after == edited && after.confidence_percent == edited.confidence_percent &&
               after.scale_percent == edited.scale_percent &&
               after.predicate == edited.predicate,
           "capped layout and scrolling preserve control values");
    const HWND quality = GetDlgItem(body, IDC_CAL_QUALITY);
    EnableWindow(quality, TRUE);  // disabled for this mode; focus needs it
    SetFocus(quality);
    expect(GetFocus() == quality || IsChild(quality, GetFocus()),
           "the quality combo takes focus for the reveal check");
    // No direct reveal here: the SetFocus path itself must reveal the
    // control on both axes. Map the combo into viewport client
    // coordinates, where the visible band starts at the origin.
    RECT quality_rect{};
    GetWindowRect(quality, &quality_rect);
    MapWindowPoints(nullptr, viewport,
                    reinterpret_cast<POINT *>(&quality_rect), 2);
    RECT viewport_client{};
    GetClientRect(viewport, &viewport_client);
    const auto [scroll_x, scroll_y] = LayoutAccess::scroll(window);
    expect(scroll_y != 40,
           "focus reveal adjusted vertical scroll from 40 to " +
               std::to_string(scroll_y));
    expect(quality_rect.left >= viewport_client.left &&
               quality_rect.top >= viewport_client.top &&
               quality_rect.right <= viewport_client.right &&
               quality_rect.bottom <= viewport_client.bottom,
           "keyboard focus reveals the quality combo on both axes in the "
           "viewport (mapped " +
               std::to_string(quality_rect.left) + "," +
               std::to_string(quality_rect.top) + " to " +
               std::to_string(quality_rect.right) + "," +
               std::to_string(quality_rect.bottom) + " in " +
               std::to_string(viewport_client.right) + "x" +
               std::to_string(viewport_client.bottom) + " at scroll " +
               std::to_string(scroll_x) + "," + std::to_string(scroll_y) + ")");
    save_dialog_bmp(dialog.handle, "calibration-capped-right.bmp");
    const auto list_height = [&] {
      SendMessageW(quality, CB_SHOWDROPDOWN, TRUE, 0);
      // ComboLBox is a popup, not a child: ask the combo for its list box.
      COMBOBOXINFO info{};
      info.cbSize = sizeof(info);
      RECT list_rect{};
      const int height =
          GetComboBoxInfo(quality, &info) != FALSE && info.hwndList != nullptr &&
                  GetWindowRect(info.hwndList, &list_rect) != FALSE
              ? list_rect.bottom - list_rect.top
              : 0;
      SendMessageW(quality, CB_SHOWDROPDOWN, FALSE, 0);
      return height;
    };
    const int before_list = list_height();
    LayoutAccess::set_scroll(window, 0, 0);
    LayoutAccess::layout(window, SIZE{420, 320});
    const int after_list = list_height();
    expect(before_list > 0, "the dropdown list has height before scroll and refit");
    expect(after_list == before_list,
           "the full dropdown list height survives scroll and refit");
    expect(edited.confidence_percent == 77,
           "the edited confidence value reads back as integer 77 percent");
    {
      EnableWindow(apply, TRUE);  // disabled until sampled; enable for the walk
      std::vector<HWND> tab_order;
      for (HWND next = GetNextDlgTabItem(dialog.handle, nullptr, FALSE);
           next != nullptr &&
           std::find(tab_order.begin(), tab_order.end(), next) ==
               tab_order.end();
           next = GetNextDlgTabItem(dialog.handle, next, FALSE))
        tab_order.push_back(next);
      const auto tab_index = [&](const HWND target) {
        return static_cast<int>(
            std::find(tab_order.begin(), tab_order.end(), target) -
            tab_order.begin());
      };
      expect(tab_index(cancel) >= 0 &&
                 tab_index(cancel) < static_cast<int>(tab_order.size()),
             "Cancel is in the tab order before its end");
      expect(tab_index(preview) >= 0 && tab_index(preview) < tab_index(predicate) &&
                 tab_index(predicate) < tab_index(apply) &&
                 tab_index(apply) < tab_index(cancel),
             "tab order walks preview, fields, then the fixed button row");
    }
    {
      const LONG_PTR capped = GetWindowLongPtrW(viewport, GWL_STYLE);
      expect((capped & WS_VSCROLL) != 0 && (capped & WS_HSCROLL) != 0,
             "the capped layout shows both scrollbar directions");
      LayoutAccess::layout(window, SIZE{4000, 3000});
      const LONG_PTR grown = GetWindowLongPtrW(viewport, GWL_STYLE);
      expect((grown & WS_VSCROLL) == 0 && (grown & WS_HSCROLL) == 0,
             "refitting to a fitting size removes both scrollbars");
      LayoutAccess::layout(window, SIZE{420, 320});
    }
    LayoutAccess::set_scroll(window, 0, 1 << 20);
    save_dialog_bmp(dialog.handle, "calibration-capped.bmp");
  }
}
