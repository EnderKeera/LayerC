#include "kit/menus.hpp"

#include "kit/access_keys.hpp"
#include "kit/check_box.hpp"
#include "kit/layout.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"

#include <FL/fl_draw.H>
#include <algorithm>
#include <cmath>

namespace layerc::editor::kit {
namespace {

// Rows inset their text like ListRow: `margin` before the label, `gap_dialog`
// after the shortcut or arrow and between label and shortcut.
int lead_inset() { return metric(Metric::margin); }
int trail_inset() { return metric(Metric::gap_dialog); }
int mark_width() { return metric(Metric::checkbox); }
// The mark, then the space a check box leaves before its label.
int mark_slot_width() { return check_label_offset(); }

void set_font(const MenuLabel label) { fl_font(label.font, label.size); }

int measure_label(const MenuLabel label, int &height) {
  set_font(label);
  int width = 0;
  height = 0;
  const auto cues = fl_draw_shortcut;
  fl_draw_shortcut = 1;
  fl_measure(label.text, width, height);
  fl_draw_shortcut = cues;
  return width;
}

// The row's trailing text: a shortcut owns the slot; a disabled reason
// shares it only where no shortcut (or submenu arrow) applies. Callers set
// the label font (measure_label / paint_menu_row) before measuring.
const char *trailing_text(const MenuRow &row) {
  if (row.submenu) return nullptr;
  if (row.shortcut) return row.shortcut;
  return row.enabled ? nullptr : row.reason;
}

int trailing_width(const char *text) {
  return text ? static_cast<int>(std::ceil(fl_width(text))) : 0;
}

// The hover fill alone is 1.4:1 on the menu, too little to follow by keyboard,
// so what the keyboard acts on also takes the focus outline.
void paint_highlight(const EditorBounds &box, const MenuHighlight highlight, const MenuInk &ink) {
  const bool hot = highlight != MenuHighlight::none;
  if (highlight == MenuHighlight::current || (hot && ink.state_outline)) {
    paint_control_box(box, ink.hover_fill, ink.accent);
  } else {
    fl_rectf(box.x, box.y, box.width, box.height, fl_of(hot ? ink.hover_fill : ink.fill));
  }
}

void paint_label(const EditorBounds &box, const MenuLabel label, const std::uint32_t color,
                 const Fl_Align align) {
  if (box.width <= 0) return;
  const auto cues = fl_draw_shortcut;
  fl_draw_shortcut = access_key_cues(label.window) == AccessKeyCues::shown ? 1 : 2;
  set_font(label);
  fl_color(fl_of(color));
  fl_draw(label.text, box.x, box.y, box.width, box.height, align | FL_ALIGN_CLIP);
  fl_draw_shortcut = cues;
}

void paint_mark(const int left, const int middle, const MenuMark mark,
                const std::uint32_t text, const std::uint32_t accent) {
  if (mark == MenuMark::check) {
    // The check box's own tick, in the row's text ink.
    const int square = mark_width();
    paint_tick({left, middle - square / 2, square, square}, text);
  } else if (mark == MenuMark::radio) {
    const int size = metric(Metric::gap_dialog);
    fl_color(fl_of(accent));
    fl_pie(left + (mark_width() - size) / 2, middle - size / 2, size, size, 0, 360);
  }
}

} // namespace

MenuInk menu_ink(const EditorRole role) {
  const auto ink = control_ink(role);
  return {ink.fill, ink.text, painted_neutral_hover_fill(ink), ink.disabled, ink.border, ink.divider,
          ink.secondary, ink.accent, ink.state_outline};
}

int menu_item_pitch(const int label_height) noexcept {
  return std::max(metric(Metric::menu_item), label_height + 4);
}

int menu_title_width(const MenuLabel label) {
  int height{};
  return measure_label(label, height) + 2 * metric(Metric::gap_dialog);
}

int menu_row_width(const MenuLabel label, const MenuRow &row, int &label_height) {
  const int width = measure_label(label, label_height) + lead_inset() + trail_inset() +
                    (row.mark_slot ? mark_slot_width() : 0);
  if (row.submenu) return width + mark_width();
  if (const auto *trailing = trailing_text(row))
    return width + trail_inset() + trailing_width(trailing);
  return width;
}

void paint_menu_strip(const EditorBounds &box, const MenuInk &ink) {
  const int edge = metric(Metric::outline);
  fl_rectf(box.x, box.y, box.width, box.height, fl_of(ink.fill));
  paint_menu_divider({box.x, box.y + box.height - edge, box.width, edge}, ink);
}

void paint_menu_title(const EditorBounds &box, const MenuInk &ink, const MenuLabel label,
                      const bool enabled, const MenuHighlight highlight) {
  paint_highlight(box, enabled ? highlight : MenuHighlight::none, ink);
  paint_label(box, label, enabled ? ink.text : ink.disabled, FL_ALIGN_CENTER);
}

void paint_menu_frame(const EditorBounds &box, const MenuInk &ink) {
  paint_control_box(box, ink.fill, ink.border);
}

void paint_menu_row(const EditorBounds &box, const MenuInk &ink, const MenuLabel label,
                    const MenuRow &row) {
  // An open menu has one row for the pointer and the arrow keys alike.
  paint_highlight(box, row.enabled && row.highlighted ? MenuHighlight::current : MenuHighlight::none,
                  ink);
  const auto text = row.enabled ? ink.text : ink.disabled;
  const int middle = box.y + box.height / 2;
  int left = box.x + lead_inset(), right = box.x + box.width - trail_inset();
  if (row.mark_slot) {
    paint_mark(left, middle, row.mark, text, ink.accent);
    left += mark_slot_width();
  }
  set_font(label);
  if (row.submenu) {
    const int size = metric(Metric::gap_dialog);
    fl_draw_arrow(Fl_Rect(right - size, middle - size / 2, size, size),
                  FL_ARROW_SINGLE, FL_ORIENT_RIGHT, fl_of(text));
    right -= mark_width();
  } else if (const auto *trailing = trailing_text(row)) {
    const int width = std::min(trailing_width(trailing), right - left);
    if (width > 0) {
      const auto cues = fl_draw_shortcut;
      fl_draw_shortcut = 0;
      fl_color(fl_of(row.enabled ? ink.secondary : ink.disabled));
      fl_draw(trailing, right - width, box.y, width, box.height, FL_ALIGN_RIGHT | FL_ALIGN_CLIP);
      fl_draw_shortcut = cues;
    }
    right -= width + trail_inset();
  }
  paint_label({left, box.y, right - left, box.height}, label, text, FL_ALIGN_LEFT);
}

void paint_menu_divider(const EditorBounds &box, const MenuInk &ink) {
  fl_rectf(box.x, box.y, box.width, box.height, fl_of(ink.divider));
}

} // namespace layerc::editor::kit
