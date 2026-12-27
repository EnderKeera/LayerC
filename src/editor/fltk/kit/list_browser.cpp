#include "kit/list_browser.hpp"

#include "appearance_floor.hpp"
#include "editor_color.hpp"
#include "editor_style.hpp"
#include "kit/access_keys.hpp"
#include "kit/check_box.hpp"
#include "kit/layout.hpp"
#include "kit/pointer_state.hpp"

#include <FL/Fl_Tooltip.H>
#include <FL/fl_draw.H>
#include <FL/fl_utf8.h>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace layerc::editor::kit {
namespace {

int text_start() { return metric(Metric::accent_rail) + metric(Metric::list_text_inset); }

// In the current font.
int width_of(const std::string_view text) {
  return text.empty()
             ? 0
             : static_cast<int>(std::ceil(fl_width(text.data(), static_cast<int>(text.size()))));
}

// One piece of row text and the room it has.
struct TextRun {
  std::string_view text;
  int start{}, end{};
};

bool is_cut(const TextRun &run) { return width_of(run.text) > run.end - run.start; }

// Row text is authored: never an FLTK format string or an access key.
void draw_run(const TextRun &run, const int clip_left, const EditorBounds &box,
              const int baseline) {
  if (run.text.empty() || clip_left >= run.end) return;
  fl_push_clip(clip_left, box.y, run.end - clip_left, box.height);
  if (is_cut(run)) {
    // Keep the ellipsis clear of a focus ring at the row's edge.
    const auto text = elided_text(run.text, run.end - run.start - metric(Metric::focus_width));
    fl_draw(text.data(), static_cast<int>(text.size()), run.start, baseline);
  } else {
    fl_draw(run.text.data(), static_cast<int>(run.text.size()), run.start, baseline);
  }
  fl_pop_clip();
}

// The cells of a list row, in the current font.
std::vector<TextRun> cell_runs(const EditorBounds &box, ListRowLabel label) {
  std::vector<TextRun> runs;
  const int right = box.x + box.width;
  int left = box.x - label.horizontal_offset;
  const auto cell = [&](const std::string_view value, const int end) {
    runs.push_back({value, left + text_start(), std::min(end, right)});
  };
  for (const int width : label.columns) {
    const auto split = label.text.find(label.separator);
    if (split == std::string_view::npos) break;
    cell(label.text.substr(0, split), left + width);
    label.text.remove_prefix(split + 1);
    left += width;
  }
  cell(label.text, right);
  return runs;
}

struct CheckRuns {
  TextRun name, detail, tag;
};

CheckRuns check_runs(const EditorBounds &box, const CheckRow &row) {
  CheckRuns runs;
  const int gap = metric(Metric::gap_dialog);
  const int name_left = box.x + text_start() + check_label_offset();
  int right = box.x + box.width - gap;
  if (!row.tag.empty()) {
    const int tag_left = std::max(name_left, right - width_of(row.tag));
    runs.tag = {row.tag, tag_left, right};
    right = tag_left - gap / 2;
  }
  runs.name = {row.name, name_left, right};
  const int name_right = name_left + width_of(row.name);
  if (name_right + 3 * gap < right) runs.detail = {row.detail, name_right + gap, right};
  return runs;
}

std::u32string folded(const std::string_view text) {
  std::u32string result;
  const char *at = text.data();
  const char *const end = at + text.size();
  while (at < end) {
    int length = 0;
    const auto character = fl_utf8decode(at, end, &length);
    at += std::max(1, length);
    result += static_cast<char32_t>(fl_tolower(character));
  }
  return result;
}

} // namespace

std::string elided_text(const std::string_view text, const int width) {
  if (width_of(text) <= width) return std::string(text);
  constexpr std::string_view ellipsis = "\xE2\x80\xA6";
  // Every place where the text may be cut.
  std::vector<std::size_t> cuts;
  for (std::size_t at = 0; at < text.size();) {
    cuts.push_back(at);
    int length = 0;
    static_cast<void>(fl_utf8decode(text.data() + at, text.data() + text.size(), &length));
    at += static_cast<std::size_t>(std::max(1, length));
  }
  const auto shown = [&](const std::size_t cut) {
    return std::string(text.substr(0, cut)) += ellipsis;
  };
  const auto first_too_wide =
      std::partition_point(cuts.begin(), cuts.end(),
                           [&](const std::size_t cut) { return width_of(shown(cut)) <= width; });
  return shown(first_too_wide == cuts.begin() ? 0 : *(first_too_wide - 1));
}

bool TypeSearch::type_key() {
  const int key = Fl::event_key();
  // Function and cursor keys lie here; so do the keypad's digits.
  const bool special = key >= 0xff00 && key <= 0xffff && !(key > FL_KP && key <= FL_KP_Last);
  const bool shortcut = Fl::event_state(FL_CTRL | FL_ALT | FL_META) && !altgr_types_text();
  if (special || shortcut || !Fl::event_text() || Fl::event_length() <= 0) return false;
  return type({Fl::event_text(), static_cast<std::size_t>(Fl::event_length())}, Clock::now());
}

bool TypeSearch::type(const std::string_view text, const Clock::time_point now) {
  const auto typed = folded(text);
  if (typed.empty() || std::ranges::any_of(typed, [](const char32_t character) {
        return character < U' ' || character == 0x7f;
      }))
    return false;
  if (now - last_ >= pause) prefix_.clear();
  // Space opens a drop-down and flips a check box until a name is being typed.
  if (prefix_.empty() && typed.front() == U' ') return false;
  prefix_ += typed;
  last_ = now;
  return true;
}

int TypeSearch::find(const int current, const int count,
                     const std::function<std::string(int)> &name) const {
  if (prefix_.empty()) return -1;
  const bool stepping = prefix_.find_first_not_of(prefix_.front()) == std::u32string::npos;
  const auto wanted = stepping ? prefix_.substr(0, 1) : prefix_;
  // The current entry may still match a prefix that has grown.
  const int start = std::max(0, stepping ? current + 1 : current);
  for (int step = 0; step < count; ++step) {
    const int entry = (start + step) % count;
    const auto text = folded(name(entry));
    // Some rows are indented under others.
    const auto begin = text.find_first_not_of(U' ');
    if (begin != std::u32string::npos && text.compare(begin, wanted.size(), wanted) == 0)
      return entry;
  }
  return -1;
}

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
  for (const auto &run : cell_runs(box, label))
    draw_run(run, std::max(run.start, box.x + rail_width), box, baseline);
  if (ring) paint_focus_ring(box, state.selected ? ink.selected_focus : ink.accent);
}

void paint_check_row(const EditorBounds &box, const ListRowInk &ink, ControlInk check,
                     const RowState state, const CheckRow &row, const Fl_Font face,
                     const Fl_Fontsize size) {
  if (box.width <= 0 || box.height <= 0) return;
  paint_list_row(box, ink, state, {{}, face, size});
  const auto ground = state.selected               ? ink.selection
                      : state.enabled && state.hot ? ink.hover_fill
                                                   : ink.fill;
  // An accent selection would swallow an accent check box.
  if (state.selected && ground == check.accent) std::swap(check.accent, check.on_accent);
  const int left = box.x + text_start();
  paint_check_box({left, box.y, std::max(0, box.x + box.width - left), box.height},
                  {.checked = row.checked, .enabled = state.enabled, .hot = state.hot}, check);

  const auto text = !state.enabled ? ink.disabled : state.selected ? ink.selected_text : ink.text;
  // Custom colors may leave the quieter ink unreadable on this row's ground.
  const bool readable =
      rgb_contrast_ratio(check.secondary, ground) >= contrast_floor(ContrastPairKind::text_fill);
  const auto quiet = state.enabled && readable ? check.secondary : text;
  fl_font(face, size);
  const int baseline = box.y + (box.height - fl_height()) / 2 + fl_height() - fl_descent();
  const auto runs = check_runs(box, row);
  fl_color(fl_of(quiet));
  draw_run(runs.tag, runs.tag.start, box, baseline);
  draw_run(runs.detail, runs.detail.start, box, baseline);
  fl_color(fl_of(text));
  draw_run(runs.name, runs.name.start, box, baseline);
}

ListBrowser::ListBrowser(const int x, const int y, const int width, const int height,
                         const char *label)
    : ListBrowser(x, y, width, height, label, EditorRole::list) {}

ListBrowser::ListBrowser(const int x, const int y, const int width, const int height,
                         const char *label, const EditorRole role)
    : Fl_Hold_Browser(x, y, width, height, label), role_(role),
      metrics_changed_(subscribe_metrics_changed([this] { refit_rows(); })) {
  box(FL_DOWN_BOX);
  format_char(0);
  textsize(body());
}

ListBrowser::~ListBrowser() {
  // The toolkit's tooltip points at row_tip_.
  if (Fl_Tooltip::current() == this) Fl_Tooltip::current(nullptr);
  unsubscribe_metrics_changed(metrics_changed_);
}

Metric ListBrowser::row_metric() const noexcept {
  return role_ == EditorRole::sidebar ? Metric::profile_row : Metric::list_row;
}

void ListBrowser::refit_rows() {
  if (textsize() == body()) return;
  const int selected = value(), vertical = vposition(), horizontal = hposition();
  const int old_pitch = metric_at(row_metric(), textsize()) + linespacing();
  // Fl_Browser::textsize rebuilds its height and clears its scroll/focus cache.
  // Deselect first so it does not leave the former line's selected flag set.
  deselect();
  textsize(body());
  value(selected);
  const int pitch = metric_at(row_metric(), textsize()) + linespacing();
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
  return Fl_Browser::item_height(item) > 0 ? metric_at(row_metric(), textsize()) : 0;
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

std::optional<EditorBounds> ListBrowser::row_bounds(const int row,
                                                    const std::vector<int> &tops) const {
  if (!visible_r() || row < 1 || row > size()) return std::nullopt;
  auto box = viewport();
  const auto index = static_cast<std::size_t>(row - 1);
  if (box.width <= 0 || box.height <= 0 || tops.size() <= index + 1) return std::nullopt;
  const int bottom = std::min(box.y + box.height, tops[index + 1]);
  box.y = std::max(box.y, tops[index]);
  box.height = bottom - box.y;
  return box.height > 0 ? std::optional{box} : std::nullopt;
}

std::optional<bool> ListBrowser::row_checked(const int row) const {
  const auto check = check_row(row);
  return check ? std::optional{check->checked} : std::nullopt;
}

int ListBrowser::item_width(void *item) const {
  return Fl_Browser::item_width(item) + text_start();
}

void ListBrowser::select_pointer_row(const int row) {
  // Latch the change before entering a callback (which can run a modal loop
  // or rebuild the list). Do not use the old row or item after that callback.
  selection_changed_ = select_only(row ? item_at(row) : nullptr) != 0;
  if (selection_changed_ && (when() & FL_WHEN_CHANGED)) {
    set_changed();
    do_callback(FL_REASON_CHANGED);
  }
}

void ListBrowser::page(const int direction) {
  const auto box = viewport();
  if (!size() || box.height <= 0) return;
  const auto tops = row_tops();
  if (tops.front() == tops.back()) return;
  const int row = value();
  const int pitch = metric_at(row_metric(), textsize()) + linespacing();
  const int distance = std::max(1, box.height / pitch) * pitch;
  const int y =
      std::clamp(row ? tops[static_cast<std::size_t>(row - 1)] + direction * distance : box.y,
                 tops.front(), tops.back() - 1);
  const int next = static_cast<int>(std::upper_bound(tops.begin(), tops.end(), y) - tops.begin());
  select_key_row(next);
}

void ListBrowser::select_key_row(const int row) {
  auto *const item = item_at(row);
  if (row == value()) {
    Fl_Browser_::display(item);
    return;
  }
  // A Hold Browser has one selection. Unlike select_only with callbacks,
  // select displays the item before the callback can veto or rebuild the rows.
  Fl_Browser_::select(item, 1, when());
}

void ListBrowser::select_edge(const bool at_end) {
  for (int step = 0, count = size(); step < count; ++step) {
    const int row = at_end ? count - step : step + 1;
    if (item_height(item_at(row)) <= 0) continue;
    select_key_row(row);
    return;
  }
}

// Selecting a row can run a callback that rebuilds or deletes the list, so it
// comes last on every path.
bool ListBrowser::handle_key() {
  if (search_.type_key()) {
    const int found = search_.find(value() - 1, size(), [this](const int entry) -> std::string {
      auto *const item = item_at(entry + 1);
      if (item_height(item) <= 0) return {};
      if (const auto check = check_row(entry + 1)) return std::string(check->name);
      return item_text(item);
    });
    if (found >= 0) select_key_row(found + 1);
    return true;
  }
  const int key = Fl::event_key();
  const bool moves = key == FL_Up || key == FL_Down || key == FL_Page_Up || key == FL_Page_Down ||
                     key == FL_Home || key == FL_End;
  if (moves) search_.reset();
  if (Fl::event_state(FL_SHIFT | FL_CTRL | FL_ALT | FL_META)) return false;
  if (key == FL_Page_Up || key == FL_Page_Down) {
    page(key == FL_Page_Down ? 1 : -1);
    return true;
  }
  if (key == FL_Home || key == FL_End) {
    select_edge(key == FL_End);
    return true;
  }
  if (key == ' ' && row_checked(value())) {
    toggle_row(value());
    return true;
  }
  return false;
}

ListRowLabel ListBrowser::row_label(void *item) const {
  const auto *columns = column_widths();
  std::size_t count = 0;
  while (columns[count] > 0) ++count;
  return {item_text(item),           textfont(),    textsize(),
          std::span(columns, count), column_char(), hposition()};
}

// The full text of a row that is painted with an ellipsis, or nothing.
std::string ListBrowser::cut_row_text(const int row) const {
  const auto box = row_bounds(row);
  if (!box) return {};
  const auto label = row_label(item_at(row));
  fl_font(label.face, label.size);
  if (const auto check = check_row(row)) {
    const auto runs = check_runs(*box, *check);
    if (!is_cut(runs.name) && !is_cut(runs.detail)) return {};
  } else if (std::ranges::none_of(cell_runs(*box, label), is_cut)) {
    return {};
  }
  std::string text;
  for (const char character : label.text) {
    if (!label.columns.empty() && character == label.separator) {
      text += " \xC2\xB7 ";
      continue;
    }
    // Tooltips read '@' as symbol syntax; two draw one.
    if (character == '@') text += '@';
    text += character;
  }
  return text;
}

// The row's text goes to the toolkit directly: tooltip() keeps the list's own
// words, which assistive technology reads as its description.
void ListBrowser::update_row_tip(const bool inside) {
  const int row = inside ? row_at(pointer_x_, pointer_y_) : 0;
  auto text = row ? cut_row_text(row) : std::string{};
  if (text == row_tip_) return;
  if (Fl_Tooltip::current() == this) Fl_Tooltip::current(nullptr);
  row_tip_ = std::move(text);
  if (row_tip_.empty()) {
    if (inside) Fl_Tooltip::enter(this);
    return;
  }
  if (const auto box = row_bounds(row))
    Fl_Tooltip::enter_area(this, box->x - x(), box->y - y(), box->width, box->height,
                           row_tip_.c_str());
}

int ListBrowser::handle(const int event) {
  scrollbar_chrome_.observe(event, *this, scrollbar, hscrollbar);
  if (event == FL_ENTER || event == FL_MOVE || event == FL_MOUSEWHEEL) {
    const int x = Fl::event_x(), y = Fl::event_y();
    if (!pointer_inside_ || y != pointer_y_ ||
        viewport().contains(x, y) != viewport().contains(pointer_x_, pointer_y_))
      redraw_lines();
    pointer_inside_ = true;
    pointer_x_ = x;
    pointer_y_ = y;
    if (event != FL_MOUSEWHEEL) update_row_tip(true);
  } else if (event == FL_LEAVE || event == FL_HIDE || event == FL_DEACTIVATE) {
    if (pointer_inside_) redraw_lines();
    pointer_inside_ = false;
    update_row_tip(false);
    if (event != FL_LEAVE) selecting_ = false;
  }
  if (event == FL_UNFOCUS || event == FL_PUSH) search_.reset();
  if (!active_r()) return Fl_Hold_Browser::handle(event);
  if (event == FL_KEYDOWN && Fl::focus() == this && handle_key()) return 1;
  // The rest of a press that flipped a check box must not select a row.
  if (event == FL_PUSH) toggling_ = false;
  if (toggling_ && (event == FL_DRAG || event == FL_RELEASE)) {
    toggling_ = event == FL_DRAG;
    return 1;
  }

  if (event == FL_PUSH && Fl::event_button() == FL_LEFT_MOUSE) {
    const auto box = viewport();
    if (box.contains(Fl::event_x(), Fl::event_y())) {
      selecting_ = true;
      previous_drag_y_ = Fl::event_y();
      if (Fl::visible_focus()) {
        Fl_Widget_Tracker alive(this);
        Fl::focus(this);
        if (alive.deleted()) return 1;
        redraw();
      }
      const int row = row_at(Fl::event_x(), previous_drag_y_);
      // Everything left of the name belongs to the row's check box.
      if (Fl::event_x() < box.x + text_start() + check_label_offset() && row_checked(row)) {
        toggling_ = true;
        selecting_ = false;
        toggle_row(row);
        return 1;
      }
      select_pointer_row(row);
      return 1;
    }
  } else if (event == FL_DRAG && selecting_) {
    const auto box = viewport();
    const int x = Fl::event_x(), y = Fl::event_y();
    const int bottom = box.y + box.height;
    const int delta = y < box.y && y < previous_drag_y_     ? y - box.y
                      : y >= bottom && y > previous_drag_y_ ? y - bottom
                                                            : 0;
    previous_drag_y_ = y;
    if (delta)
      vposition(std::clamp(vposition() + delta, 0, std::max(0, full_height() - box.height)));
    if (box.width > 0 && box.height > 0 && x >= this->x() && x < this->x() + w()) {
      const int row =
          row_at(std::clamp(x, box.x, box.x + box.width - 1), std::clamp(y, box.y, bottom - 1));
      select_pointer_row(row);
    } else {
      selection_changed_ = false;
    }
    return 1;
  } else if (event == FL_RELEASE && selecting_ && Fl::event_button() == FL_LEFT_MOUSE) {
    selecting_ = false;
    Fl_Widget_Tracker alive(this);
    if (selection_changed_) {
      set_changed();
      if (when() & FL_WHEN_RELEASE) do_callback(FL_REASON_CHANGED);
    } else if (when() & FL_WHEN_NOT_CHANGED) {
      do_callback(FL_REASON_RESELECTED);
    }
    if (alive.exists() && Fl::event_clicks() && (when() & FL_WHEN_ENTER_KEY)) {
      set_changed();
      do_callback(FL_REASON_CHANGED);
    }
    return 1;
  }
  const int handled = Fl_Hold_Browser::handle(event);
  // The wheel moves another row under a still pointer.
  if (event == FL_MOUSEWHEEL) update_row_tip(true);
  return handled;
}

void ListBrowser::paint_item(void *item, const EditorBounds &box) const {
  const bool hot = pointer_inside_ && hot_widget() == this &&
                   viewport().contains(pointer_x_, pointer_y_) &&
                   box.contains(pointer_x_, pointer_y_);
  const RowState state{active_r() != 0, hot, item_selected(item) != 0, item == selection(),
                       list_focused_};
  if (const auto check = check_row(lineno(item))) {
    paint_check_row(box, ink_, check_ink_, state, *check, textfont(), textsize());
    return;
  }
  paint_list_row(box, ink_, state, row_label(item));
}

void ListBrowser::item_draw(void *item, const int left, const int top, const int width,
                            const int height) const {
  // FLTK hands over the row in the very same viewport and scroll position
  // as row_tops(). Its extra horizontal space is for text panning only.
  const EditorBounds row{left + hposition(), top, width - hposition(), height};
  if (item == selection() && Fl::focus() == this)
    deferred_focus_ = row;
  else
    paint_item(item, row);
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
  const auto selected_text =
      contrast ? ink.on_accent
      : appearance.theme == EditorTheme::system && !overrides.text && !overrides.selection
          ? rgb_of(fl_contrast(fl_of(ink.text), selection_color()))
          : ink.text;
  ink_ = {.fill = fill,
          .text = ink.text,
          .hover_fill = painted_neutral_hover_fill(ink),
          .selection = selected_fill,
          .selected_text = selected_text,
          .disabled = ink.disabled,
          .accent = ink.accent,
          .selected_focus = selected_fill == ink.accent ? ink.on_accent : ink.accent,
          .outline_hover = ink.state_outline};
  check_ink_ = ink;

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
    paint_rule({x(), y() + h() - edge, w(), edge}, ink.accent, true);
  }
}

} // namespace layerc::editor::kit
