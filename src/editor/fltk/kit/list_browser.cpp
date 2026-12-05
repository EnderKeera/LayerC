#include "kit/list_browser.hpp"

#include "editor_style.hpp"
#include "kit/pointer_state.hpp"

#include <FL/fl_draw.H>
#include <algorithm>

namespace layerc::editor::kit {
namespace {

int text_start() {
  return metric(Metric::accent_rail) + metric(Metric::list_text_inset);
}

} // namespace

void paint_list_row(const EditorBounds &box, const ListRowInk &ink, const RowState state,
                    ListRowLabel label) {
  if (box.width <= 0 || box.height <= 0) return;
  const bool hot = state.enabled && state.hot && !state.selected;
  const bool ring = state.enabled && state.list_focused && state.focused_row;
  const auto fill = state.selected ? ink.selection : hot ? ink.hover_fill : ink.fill;
  fl_rectf(box.x, box.y, box.width, box.height, fl_of(fill));

  const int rail_width = metric(Metric::accent_rail);
  if (state.selected && !ring)
    fl_rectf(box.x, box.y, std::min(rail_width, box.width), box.height, fl_of(ink.accent));
  else if (hot && ink.outline_hover && !ring)
    paint_control_outline(box, ink.accent);

  const auto text = !state.enabled ? ink.disabled : state.selected ? ink.selected_text : ink.text;
  fl_font(label.face, label.size);
  fl_color(fl_of(text));
  const int baseline = box.y + (box.height - fl_height()) / 2 + fl_height() - fl_descent();
  const int right = box.x + box.width;
  int left = box.x - label.horizontal_offset;
  const auto cell = [&](const std::string_view value, const int end) {
    const int start = left + text_start();
    const int clip_left = std::max(start, box.x + rail_width);
    const int clip_right = std::min(end, right);
    if (value.empty() || clip_left >= clip_right) return;
    fl_push_clip(clip_left, box.y, clip_right - clip_left, box.height);
    // This is authored list text, never an FLTK format string or an access key.
    fl_draw(value.data(), static_cast<int>(value.size()), start, baseline);
    fl_pop_clip();
  };
  for (const int width : label.columns) {
    const auto split = label.text.find(label.separator);
    if (split == std::string_view::npos) break;
    cell(label.text.substr(0, split), left + width);
    label.text.remove_prefix(split + 1);
    left += width;
  }
  cell(label.text, right);
  if (ring) paint_focus_ring(box, state.selected ? ink.selected_focus : ink.accent);
}

ListBrowser::ListBrowser(const int x, const int y, const int width, const int height, const char *label)
    : ListBrowser(x, y, width, height, label, EditorRole::list) {}

ListBrowser::ListBrowser(const int x, const int y, const int width, const int height,
                         const char *label, const EditorRole role)
    : Fl_Hold_Browser(x, y, width, height, label), role_(role),
      metrics_changed_(subscribe_metrics_changed([this] { refit_rows(); })) {
  box(FL_DOWN_BOX);
  format_char(0);
  textsize(body());
}

ListBrowser::~ListBrowser() { unsubscribe_metrics_changed(metrics_changed_); }

void ListBrowser::refit_rows() {
  if (textsize() == body()) return;
  const int selected = value(), vertical = vposition(), horizontal = hposition();
  const int old_pitch = metric_at(Metric::list_row, textsize()) + linespacing();
  // Fl_Browser::textsize rebuilds its height and clears its scroll/focus cache.
  // Deselect first so it does not leave the former line's selected flag set.
  deselect();
  textsize(body());
  value(selected);
  const int pitch = metric_at(Metric::list_row, textsize()) + linespacing();
  vposition(static_cast<int>(static_cast<long long>(vertical) * pitch / old_pitch));
  hposition(horizontal);
  redraw();
}

EditorBounds ListBrowser::viewport() const {
  EditorBounds box;
  bbox(box.x, box.y, box.width, box.height);
  return box;
}

int ListBrowser::item_height(void *item) const {
  return Fl_Browser::item_height(item) > 0 ? metric_at(Metric::list_row, textsize()) : 0;
}

std::vector<int> ListBrowser::row_tops() const {
  std::vector<int> tops;
  tops.reserve(static_cast<std::size_t>(size()) + 1);
  int y = viewport().y - std::min(vposition(), std::max(0, full_height() - 1));
  for (auto *item = item_first(); item; item = item_next(item)) {
    tops.push_back(y);
    y += item_height(item) + linespacing();
  }
  tops.push_back(y);
  return tops;
}

int ListBrowser::row_at(const int x, const int y) const {
  if (!visible_r() || !viewport().contains(x, y)) return 0;
  const auto tops = row_tops();
  if (y >= tops.back()) return 0;
  return static_cast<int>(std::upper_bound(tops.begin(), tops.end(), y) - tops.begin());
}

std::optional<EditorBounds> ListBrowser::row_bounds(const int row) const {
  return row_bounds(row, row_tops());
}

std::optional<EditorBounds> ListBrowser::row_bounds(const int row, const std::vector<int> &tops) const {
  if (!visible_r() || row < 1 || row > size()) return std::nullopt;
  auto box = viewport();
  const auto index = static_cast<std::size_t>(row - 1);
  if (box.width <= 0 || box.height <= 0 || tops.size() <= index + 1) return std::nullopt;
  const int bottom = std::min(box.y + box.height, tops[index + 1]);
  box.y = std::max(box.y, tops[index]);
  box.height = bottom - box.y;
  return box.height > 0 ? std::optional{box} : std::nullopt;
}

int ListBrowser::item_width(void *item) const {
  return Fl_Browser::item_width(item) + text_start();
}

int ListBrowser::handle(const int event) {
  scrollbar_chrome_.observe(event, *this, scrollbar, hscrollbar);
  if (event == FL_ENTER || event == FL_MOVE || event == FL_MOUSEWHEEL) {
    const int x = Fl::event_x(), y = Fl::event_y();
    if (!pointer_inside_ || y != pointer_y_ || viewport().contains(x, y) !=
                                              viewport().contains(pointer_x_, pointer_y_))
      redraw_lines();
    pointer_inside_ = true;
    pointer_x_ = x;
    pointer_y_ = y;
  } else if (event == FL_LEAVE || event == FL_HIDE || event == FL_DEACTIVATE) {
    if (pointer_inside_) redraw_lines();
    pointer_inside_ = false;
  }
  return Fl_Hold_Browser::handle(event);
}

void ListBrowser::paint_item(void *item, const EditorBounds &box) const {
  const auto *columns = column_widths();
  std::size_t count = 0;
  while (columns[count] > 0) ++count;
  const bool hot = pointer_inside_ && hot_widget() == this &&
                   viewport().contains(pointer_x_, pointer_y_) && box.contains(pointer_x_, pointer_y_);
  paint_list_row(box, ink_,
      {active_r() != 0, hot, item_selected(item) != 0, item == selection(), list_focused_},
      {item_text(item), textfont(), textsize(), std::span(columns, count), column_char(), hposition()});
}

void ListBrowser::item_draw(void *item, const int left, const int top,
                            const int width, const int height) const {
  // FLTK hands over the row in the very same viewport and scroll position
  // as row_tops(). Its extra horizontal space is for text panning only.
  const EditorBounds row{left + hposition(), top, width - hposition(), height};
  if (item == selection() && Fl::focus() == this) deferred_focus_ = row;
  else paint_item(item, row);
}

void ListBrowser::draw() {
  const bool enabled = active_r() != 0, show_focus = visible_focus() != 0;
  list_focused_ = enabled && show_focus && Fl::visible_focus() && Fl::focus() == this;
  const auto ink = control_ink(role_, rgb_of(color()));
  const auto fill = enabled ? ink.fill : rgb_of(fl_inactive(color()));
  const auto selected_fill = rgb_of(enabled ? selection_color() : fl_inactive(selection_color()));
  const bool contrast = editor_style_contrast_palette().has_value();
  const auto &appearance = current_editor_style_appearance();
  const auto &overrides = appearance.overrides[static_cast<std::size_t>(role_)];
  // Keep FLTK's native selected-text ink for an untouched System pair.
  const auto selected_text = contrast ? ink.on_accent
      : appearance.theme == EditorTheme::system && !overrides.text && !overrides.selection
          ? rgb_of(fl_contrast(fl_of(ink.text), selection_color())) : ink.text;
  ink_ = {.fill = fill, .text = ink.text, .hover_fill = painted_neutral_hover_fill(ink),
          .selection = selected_fill, .selected_text = selected_text, .disabled = ink.disabled,
          .accent = ink.accent, .selected_focus = selected_fill == ink.accent ? ink.on_accent : ink.accent,
          .outline_hover = ink.state_outline};

  deferred_focus_.reset();
  clear_visible_focus();
  Fl_Hold_Browser::draw();
  if (show_focus) set_visible_focus();
  if (deferred_focus_) {
    const auto box = viewport();
    fl_push_clip(box.x, box.y, box.width, box.height);
    paint_item(selection(), *deferred_focus_);
    fl_pop_clip();
  }
  scrollbar_chrome_.paint(scrollbar, hscrollbar);
  paint_control_outline({x(), y(), w(), h()}, enabled ? ink.border : ink.divider);
  if (list_focused_) {
    const int edge = std::min(h(), metric(Metric::focus_width));
    fl_rectf(x(), y() + h() - edge, w(), edge, fl_of(ink.accent));
  }
}

} // namespace layerc::editor::kit
