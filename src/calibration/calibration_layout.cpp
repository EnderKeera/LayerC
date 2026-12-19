#include "calibration_window.hpp"

#include "calibration_resource.h"

#include "../editor/dialog_layout.hpp"

#include <algorithm>
#include <string>

namespace layerc::calibration {

HWND CalibrationWindow::body() const {
  return inner_ != nullptr ? inner_ : dialog_;
}

void CalibrationWindow::layout_dialog(
    const std::optional<SIZE> work_area_cap) {
  if (dialog_ == nullptr) return;
  const int base_dpi = layerc::editor::window_base_dpi(dialog_);
  if (!ensure_viewport()) return;
  layerc::editor::DialogLayout ui(body(), base_dpi);
  const int margin = ui.scaled(12);
  const int gap = ui.scaled(8);
  const int group_gap = ui.scaled(16);
  const int ch = ui.scaled(layerc::editor::native_control_height);
  const int line =
      std::max(1, static_cast<int>(ui.text_extent(IDC_CAL_TARGET_LABEL).cy));
  const int left_w = ui.scaled(480);
  const int right_w = ui.scaled(300);
  const int right_x = margin + left_w + group_gap;
  const int total_w = right_x + right_w + margin;
  const auto label_column = [&](const int id) {
    return ui.text_extent(id).cx + ui.scaled(5);
  };
  const auto wrapped = [&](const int id, const int width) {
    return std::max(line, static_cast<int>(ui.text_extent(id, width).cy));
  };
  // Widest dropped-list item plus the drop arrow, so closed combos sized by
  // their row never truncate the longest choice ("When ready", "Balanced").
  const auto combo_min_width = [&](const int id, const int minimum) {
    int best = minimum;
    const HWND box = ui.control(id);
    if (box == nullptr) return best;
    const int count = static_cast<int>(SendMessageW(box, CB_GETCOUNT, 0, 0));
    HDC dc = GetDC(box);
    if (dc == nullptr) return best;
    const HFONT font =
        reinterpret_cast<HFONT>(SendMessageW(box, WM_GETFONT, 0, 0));
    const HGDIOBJ previous = font != nullptr ? SelectObject(dc, font) : nullptr;
    for (int i = 0; i < count; ++i) {
      const int length =
          static_cast<int>(SendMessageW(box, CB_GETLBTEXTLEN, i, 0));
      if (length <= 0) continue;
      std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
      SendMessageW(box, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(text.data()));
      SIZE extent{};
      GetTextExtentPoint32W(dc, text.c_str(), length, &extent);
      const int arrow = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(box));
      best = std::max(best, static_cast<int>(extent.cx) + ui.scaled(24) + arrow);
    }
    if (previous != nullptr) SelectObject(dc, previous);
    ReleaseDC(box, dc);
    return best;
  };
  // Right column, in reading/tab order. Labels sit beside their fields.
  int ry = margin;
  ui.row_label(IDC_CAL_TARGET_LABEL, right_x, ry, right_w, line);
  ry += line + gap;
  const int target_h =
      std::min(wrapped(IDC_CAL_TARGET, right_w), ui.scaled(80));
  ui.move(IDC_CAL_TARGET, right_x, ry, right_w, std::max(2 * line, target_h));
  ry += std::max(2 * line, target_h) + gap;
  ui.row_label(IDC_CAL_CAPTURE_LABEL, right_x, ry, right_w, line);
  ry += line + gap;
  const int backend_h = std::max(2 * line, wrapped(IDC_CAL_BACKEND, right_w));
  ui.move(IDC_CAL_BACKEND, right_x, ry, right_w, backend_h);
  ry += backend_h + gap;
  const int predicate_column = label_column(IDC_CAL_PREDICATE_LABEL);
  ui.combo(IDC_CAL_PREDICATE, right_x + predicate_column, ry,
           combo_min_width(IDC_CAL_PREDICATE, ui.scaled(120)), ch);
  ui.row_label(IDC_CAL_PREDICATE_LABEL, right_x, ry, predicate_column, ch);
  ry += ch + gap;
  const int sample_w = ui.button_width(IDC_CAL_SAMPLE_COLOR);
  ui.move(IDC_CAL_SAMPLE_COLOR, right_x, ry, sample_w, ch);
  const int hex_x = right_x + sample_w + gap;
  ui.move(IDC_CAL_COLOR_VALUE, hex_x, ry + (ch - line) / 2,
          std::max(1, right_x + right_w - hex_x), line);
  ry += ch + gap;
  const int tolerance_column = label_column(IDC_CAL_TOLERANCE_LABEL);
  const int comparison_w = combo_min_width(IDC_CAL_COMPARISON, ui.scaled(67));
  const int tolerance_edit_w =
      std::max(ui.scaled(32), right_w - tolerance_column - gap - comparison_w);
  ui.field_row(IDC_CAL_TOLERANCE_LABEL, IDC_CAL_TOLERANCE, right_x, ry,
               tolerance_column, tolerance_column + tolerance_edit_w, ch);
  const int comparison_x = right_x + tolerance_column + tolerance_edit_w + gap;
  ui.combo(IDC_CAL_COMPARISON, comparison_x, ry,
           right_x + right_w - comparison_x, ch);
  ry += ch + gap;
  const int threshold_column = label_column(IDC_CAL_THRESHOLD_LABEL);
  const int minimum_column = label_column(IDC_CAL_MINIMUM_LABEL);
  const int minimum_edit_w = ui.scaled(48);
  const int threshold_edit_w =
      std::max(ui.scaled(32), right_w - threshold_column - gap -
                                  minimum_column - minimum_edit_w);
  ui.field_row(IDC_CAL_THRESHOLD_LABEL, IDC_CAL_THRESHOLD, right_x, ry,
               threshold_column, threshold_column + threshold_edit_w, ch);
  const int minimum_x =
      right_x + threshold_column + threshold_edit_w + gap;
  ui.field_row(IDC_CAL_MINIMUM_LABEL, IDC_CAL_MINIMUM_PERCENT, minimum_x, ry,
               minimum_column, std::max(1, right_x + right_w - minimum_x), ch);
  ry += ch + gap;
  const int stable_column = label_column(IDC_CAL_STABLE_LABEL);
  const int repeat_w = combo_min_width(IDC_CAL_REPEAT, ui.scaled(68));
  const int repeat_column = label_column(IDC_CAL_REPEAT_LABEL);
  const int stable_edit_w =
      std::max(ui.scaled(32), right_w - stable_column - gap - repeat_column -
                                  repeat_w);
  ui.field_row(IDC_CAL_STABLE_LABEL, IDC_CAL_STABLE_SAMPLES, right_x, ry,
               stable_column, stable_column + stable_edit_w, ch);
  const int repeat_x = right_x + stable_column + stable_edit_w + gap;
  ui.combo(IDC_CAL_REPEAT, repeat_x + repeat_column, ry,
           right_x + right_w - repeat_x - repeat_column, ch);
  ui.row_label(IDC_CAL_REPEAT_LABEL, repeat_x, ry, repeat_column, ch);
  ry += ch + gap;
  const int trigger_column = label_column(IDC_CAL_TRIGGER_LABEL);
  ui.combo(IDC_CAL_TRIGGER_MODE, right_x + trigger_column, ry,
           combo_min_width(IDC_CAL_TRIGGER_MODE, ui.scaled(120)), ch);
  ui.row_label(IDC_CAL_TRIGGER_LABEL, right_x, ry, trigger_column, ch);
  ry += ch + gap;
  const int keep_w = static_cast<int>(ui.text_extent(IDC_CAL_KEEP_INPUT).cx) +
                     layerc::platform::native_check_box_label_offset(
                         GetDpiForWindow(dialog_)) + gap;
  ui.move(IDC_CAL_KEEP_INPUT, right_x, ry, keep_w, ch);
  const int timeout_x = right_x + keep_w + gap;
  const int timeout_column = label_column(IDC_CAL_TIMEOUT_LABEL);
  ui.field_row(IDC_CAL_TIMEOUT_LABEL, IDC_CAL_TIMEOUT, timeout_x, ry,
               timeout_column, std::max(1, right_x + right_w - timeout_x), ch);
  ry += ch + gap;
  const int unavailable_column = label_column(IDC_CAL_UNAVAILABLE_LABEL);
  ui.combo(IDC_CAL_UNAVAILABLE, right_x + unavailable_column, ry,
           combo_min_width(IDC_CAL_UNAVAILABLE, ui.scaled(120)), ch);
  ui.row_label(IDC_CAL_UNAVAILABLE_LABEL, right_x, ry, unavailable_column,
               ch);
  ry += ch + gap;
  const int rate_column = label_column(IDC_CAL_SAMPLE_RATE_LABEL);
  const int quality_w = combo_min_width(IDC_CAL_QUALITY, ui.scaled(48));
  const int quality_column = label_column(IDC_CAL_QUALITY_LABEL);
  const int rate_w =
      std::min(combo_min_width(IDC_CAL_SAMPLE_RATE, ui.scaled(75)),
               std::max(ui.scaled(32), right_w - rate_column - gap -
                                            quality_column - quality_w));
  ui.combo(IDC_CAL_SAMPLE_RATE, right_x + rate_column, ry, rate_w, ch);
  ui.row_label(IDC_CAL_SAMPLE_RATE_LABEL, right_x, ry, rate_column, ch);
  const int quality_x = right_x + rate_column + rate_w + gap;
  ui.combo(IDC_CAL_QUALITY, quality_x + quality_column, ry,
           right_x + right_w - quality_x - quality_column, ch);
  ui.row_label(IDC_CAL_QUALITY_LABEL, quality_x, ry, quality_column, ch);
  ry += ch + gap;
  const int warning_h = wrapped(IDC_CAL_WARNING, right_w);
  ui.move(IDC_CAL_WARNING, right_x, ry, right_w, warning_h);
  ry += warning_h + gap;
  const int match_h = std::max(3 * line, wrapped(IDC_CAL_MATCH, right_w));
  ui.move(IDC_CAL_MATCH, right_x, ry, right_w, match_h);
  ry += match_h;
  // Left column: guide, preview, then the template group in template mode.
  const int guide_h = wrapped(IDC_CAL_GUIDE, left_w);
  ui.move(IDC_CAL_GUIDE, margin, margin, left_w, guide_h);
  int ly = margin + guide_h + gap;
  const int help_h = wrapped(IDC_CAL_TEMPLATE_HELP, left_w);
  const int template_h = 2 * line + 2 * ch + 4 * gap + help_h;
  const int content_bottom =
      std::max(ry, ly + ui.scaled(120) +
                       (template_visible_ ? gap + template_h : 0));
  const int preview_h =
      content_bottom - ly - (template_visible_ ? gap + template_h : 0);
  ui.move(IDC_CAL_PREVIEW, margin, ly, left_w, preview_h);
  if (template_visible_) {
    const int group_y = ly + preview_h + gap;
    ui.move(IDC_CAL_TEMPLATE_GROUP, margin, group_y, left_w, line);
    int ty = group_y + line + gap;
    int bx = margin;
    for (const int id : {IDC_CAL_CAPTURE_TEMPLATE, IDC_CAL_IMPORT_TEMPLATE,
                         IDC_CAL_EDIT_TEMPLATE_MASK, IDC_CAL_CLEAR_TEMPLATES}) {
      const int width = ui.button_width(id);
      ui.move(id, bx, ty, width, ch);
      bx += width + gap;
    }
    ty += ch + gap;
    ui.move(IDC_CAL_TEMPLATE_REFERENCES, margin, ty, left_w, line);
    ty += line + gap;
    const int confidence_column = label_column(IDC_CAL_CONFIDENCE_LABEL);
    ui.field_row(IDC_CAL_CONFIDENCE_LABEL, IDC_CAL_CONFIDENCE, margin, ty,
                 confidence_column, confidence_column + ui.scaled(42), ch);
    const int scale_x = margin + confidence_column + ui.scaled(42) + gap;
    const int scale_column = label_column(IDC_CAL_SCALE_LABEL);
    ui.field_row(IDC_CAL_SCALE_LABEL, IDC_CAL_SCALE_TOLERANCE, scale_x, ty,
                 scale_column, margin + left_w - scale_x, ch);
    ty += ch + gap;
    ui.move(IDC_CAL_TEMPLATE_HELP, margin, ty, left_w, help_h);
  }

  content_w_ = total_w;
  content_h_ = content_bottom + margin;
  const int buttons_strip = gap + ch + margin;
  const SIZE desired{total_w, content_h_ + buttons_strip};
  const SIZE cap = work_area_cap.value_or(
      layerc::editor::work_area_client_size(dialog_));
  const int view_w = std::min(static_cast<int>(desired.cx),
                              std::max(1, static_cast<int>(cap.cx)));
  const int view_h = std::min(static_cast<int>(desired.cy),
                              std::max(1, static_cast<int>(cap.cy)));
  layerc::editor::DialogLayout dialog_ui(dialog_, base_dpi);
  dialog_ui.fit_client(view_w, view_h);
  RECT client{};
  GetClientRect(dialog_, &client);
  const int buttons_y = static_cast<int>(client.bottom) - margin - ch;
  MoveWindow(viewport_, 0, 0, static_cast<int>(client.right),
             std::max(1, buttons_y - gap), TRUE);
  dialog_ui.button_row({IDC_CAL_APPLY, IDCANCEL},
                       static_cast<int>(client.right) - margin, buttons_y, ch);
  update_scrollbars();
  if (const HWND focus = GetFocus(); IsChild(inner_, focus))
    reveal_control(focus);
}

} // namespace layerc::calibration
