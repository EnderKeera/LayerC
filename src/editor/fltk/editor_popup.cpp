#include "editor_popup.hpp"
#include "a11y/fltk_hooks.hpp"
#include "a11y/window_geometry.hpp"
#include "editor_style.hpp"
#include "kit/access_keys.hpp"
#include "kit/list_browser.hpp"
#include "kit/menus.hpp"
#include "kit/metrics.hpp"
#include <FL/Fl.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Menu_Item.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Tooltip.H>
#include <FL/fl_draw.H>
#include <FL/fl_utf8.h>
#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace layerc::editor {
namespace {
std::vector<int> level_items(const Fl_Menu_Item *array, const int first, const int count) {
  std::vector<int> result;
  if (!array || first < 0 || first >= count - 1) return result;
  for (auto *item = array + first; item->label(); item = item->next())
    if (item->visible()) result.push_back(static_cast<int>(item - array));
  return result;
}
std::vector<int> level_items(const Fl_Menu_ &owner, int first) {
  return level_items(owner.menu(), first, owner.size());
}
kit::MenuLabel menu_label(const Fl_Menu_ &owner, const Fl_Menu_Item &item) {
  return {item.label(), item.labelsize() || item.labelfont() ? item.labelfont() : owner.textfont(),
          item.labelsize() ? item.labelsize() : owner.textsize(), owner.top_window()};
}
kit::MenuRow menu_row(const Fl_Menu_Item &item, const bool highlighted, const bool mark_slot,
                      const char *reason) {
  const auto mark = !item.value()     ? kit::MenuMark::none
                    : item.radio()    ? kit::MenuMark::radio
                    : item.checkbox() ? kit::MenuMark::check
                                      : kit::MenuMark::none;
  return {.shortcut = item.shortcut() ? fl_shortcut_label(item.shortcut()) : nullptr,
          .mark = mark,
          .enabled = item.active() != 0,
          .highlighted = highlighted,
          .submenu = item.submenu() != 0,
          .mark_slot = mark_slot,
          .reason = reason};
}
std::optional<EditorBounds> title_bounds(const Fl_Menu_ &owner, int index) {
  if (!dynamic_cast<const Fl_Menu_Bar *>(&owner) || !owner.visible_r()) return {};
  int x = owner.x() + kit::scaled(6);
  for (const int item : level_items(owner, 0)) {
    const int width = kit::menu_title_width(menu_label(owner, owner.menu()[item]));
    if (item == index)
      return EditorBounds{x, owner.y(), width, owner.h() - kit::metric(kit::Metric::outline)};
    x += width;
  }
  return {};
}
bool contains_point(const EditorBounds &b, int x, int y) {
  return x >= b.x && y >= b.y && x < b.x + b.width && y < b.y + b.height;
}
int title_at(const Fl_Menu_ &owner, const int x, const int y) {
  for (const int index : level_items(owner, 0))
    if (const auto bounds = title_bounds(owner, index); bounds && contains_point(*bounds, x, y))
      return index;
  return -1;
}
int adjacent_title(const Fl_Menu_ &owner, int current, int direction) {
  const auto titles = level_items(owner, 0);
  if (titles.empty()) return -1;
  const auto count = static_cast<int>(titles.size());
  const auto found = std::find(titles.begin(), titles.end(), current);
  int row = found != titles.end() ? static_cast<int>(found - titles.begin())
            : direction > 0       ? count - 1
                                  : 0;
  for (int i = 0; i < count; ++i) {
    row = (row + direction + count) % count;
    const int index = titles[static_cast<std::size_t>(row)];
    if (owner.menu()[index].activevisible()) return index;
  }
  return -1;
}
// A typed character as a native menu bar reads it: case-folded, or 0 for
// keys that produce no printable text.
int typed_character() {
  const char *text = Fl::event_text();
  const int length = Fl::event_length();
  if (!text || length <= 0) return 0;
  const auto character = fl_utf8decode(text, text + length, nullptr);
  return character > 0x20 && character != 0x7f ? fl_tolower(character) : 0;
}
// Native bars match a title's access key regardless of case, so a plain 'h'
// opens "&Help" (FLTK's own label test compares the exact case).
int mnemonic_title(const Fl_Menu_ &owner, int character) {
  if (!character) return -1;
  for (const int index : level_items(owner, 0)) {
    const auto &item = owner.menu()[index];
    if (item.activevisible() && item.submenu() &&
        fl_tolower(Fl_Widget::label_shortcut(item.label())) == character)
      return index;
  }
  return -1;
}
class PopupSession;
PopupSession *tracking{}; // FLTK's single UI thread; lifetime is one tracking loop.
std::uint64_t next_revision{};
class PopupWindow final : public Fl_Double_Window {
public:
  PopupWindow(PopupSession &session, int opener_index, int x, int y, int minimum_width);
  std::optional<EditorBounds> bounds(int index) const;
  int row_at(int x, int y) const;
  void reveal(int index);
  void scroll(int lines);
  void map(PopupWindow *parent);
  int handle(int event) override;
  const int opener;
  const std::vector<int> items;
  int selected{-1};

private:
  PopupSession &session_;
  // One mark gutter for the whole level: any visible toggle/radio reserves it
  // for every row, so labels align; unmarked levels have no gutter.
  const bool mark_slot_;
  const int edge_ = kit::metric(kit::Metric::outline);
  std::vector<int> row_tops_;
  int pitch_{}, offset_{}, content_height_{};
  bool divider_after(std::size_t row) const;
  EditorBounds row_rect(std::size_t row) const;
  std::optional<EditorBounds> visible_row_rect(std::size_t row) const;
  void draw() override;
};
class PopupSession final {
public:
  PopupSession(Fl_Menu_ &menu, EditorRole paint_role);
  Fl_Menu_ &owner;
  mutable Fl_Widget_Tracker tracker; // FLTK's liveness accessors are not const.
  const Fl_Menu_Item *const live_array;
  const EditorRole role;
  // The document has no desktop position: panes use its client coordinates
  // and the compositor keeps them on screen.
  const bool local;
  // Where the current event arrived; compared only, never dereferenced.
  const Fl_Window *source{};
  bool pressing{}; // a press is being dispatched
  const std::uint64_t revision = ++next_revision;
  const bool bar;
  // Present only the owned copy; picked() always receives the live item.
  std::vector<Fl_Menu_Item> items;
  std::vector<std::string> labels;
  std::vector<std::string> descriptions;
  bool done{}, pushed{};
  int current{-1}, picked{-1};
  std::vector<std::unique_ptr<PopupWindow>> windows;
  // Hiding may happen inside handle() or a request nested in Fl::wait().
  // Keep the pane alive until that dispatch returns.
  std::vector<std::unique_ptr<PopupWindow>> retired;
  [[nodiscard]] bool live() const;
  [[nodiscard]] bool unchanged() const;
  // A compositor may dismiss a pane by itself.
  [[nodiscard]] bool mapped() const {
    return std::all_of(windows.begin(), windows.end(),
                       [](const auto &pane) { return pane->shown() != 0; });
  }
  // A slid pane is not where it was requested, so only its own events can be
  // matched to its rows; elsewhere every pane shares desktop coordinates.
  [[nodiscard]] bool reaches(const PopupWindow &pane) const { return !local || source == &pane; }
  [[nodiscard]] bool over() const { return done || windows.empty() || !mapped() || !unchanged(); }
  [[nodiscard]] bool enabled(int index) const;
  [[nodiscard]] int title() const { return bar && !windows.empty() ? windows.front()->opener : -1; }
  [[nodiscard]] std::optional<std::size_t> level_of(int index) const;
  [[nodiscard]] std::optional<std::size_t> opened_by(int index) const;
  struct Row {
    std::size_t level;
    int index;
  };
  // The visible row at a desktop position, the innermost pane first.
  [[nodiscard]] std::optional<Row> row_at(int x, int y) const;
  [[nodiscard]] bool open(int index, bool focus_first = false);
  [[nodiscard]] bool close(int index);
  void select(std::size_t level, int index);
  void move(int direction, bool edge = false);
  void switch_title(int direction);
  [[nodiscard]] bool choose(int index);
  [[nodiscard]] bool highlight(int index);
  void cancel() {
    picked = -1;
    finish();
  }
  // Call for every focus event: whether another window took the focus.
  [[nodiscard]] bool lost_focus(int event);
  int handle(int event);
  void start(int initial_title, std::optional<EditorBounds> anchor);

private:
  bool had_focus_{};
  [[nodiscard]] bool holds_focus() const;
  [[nodiscard]] bool focus_stayed(int x, int y) const;
  void finish(int index = -1);
  void retire_from(std::size_t first);
  void add_window(int opener, int x, int y, int minimum_width = 0);
};

bool text_item(const Fl_Menu_Item &item) {
  return !(item.flags & FL_SUBMENU_POINTER) && item.labeltype() < _FL_MULTI_LABEL;
}

PopupSession::PopupSession(Fl_Menu_ &menu, EditorRole paint_role)
    : owner(menu), tracker(&menu), live_array(menu.menu()), role(paint_role),
      local(a11y::window_is_local_only(*menu.top_window())),
      bar(dynamic_cast<Fl_Menu_Bar *>(&menu) != nullptr),
      items(live_array, live_array + menu.size()), labels(items.size()),
      descriptions(items.size()) {
  const auto *described = dynamic_cast<const a11y::MenuItemDescriptions *>(&menu);
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (!items[i].label()) continue;
    labels[i] = items[i].label();
    items[i].label(labels[i].c_str());
    if (described) descriptions[i] = described->menu_item_description(static_cast<int>(i));
  }
}

bool PopupSession::live() const {
  if (tracker.deleted() || owner.menu() != live_array || !owner.active_r() || !owner.visible_r())
    return false;
  auto *document = owner.top_window();
  return document && document->shown();
}

bool PopupSession::unchanged() const {
  if (!live() || static_cast<std::size_t>(owner.size()) != items.size()) return false;
  const auto *described = dynamic_cast<const a11y::MenuItemDescriptions *>(&owner);
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto &before = items[i], &now = owner.menu()[i];
    if (!before.label() || !now.label()) {
      if (before.label() != now.label()) return false;
      continue;
    }
    if (!text_item(now) || now.labeltype() != before.labeltype() || labels[i] != now.label() ||
        now.flags != before.flags || now.shortcut() != before.shortcut() ||
        now.labelfont() != before.labelfont() || now.labelsize() != before.labelsize() ||
        now.callback() != before.callback() || now.user_data() != before.user_data())
      return false;
    if (descriptions[i] !=
        (described ? described->menu_item_description(static_cast<int>(i)) : std::string_view{}))
      return false;
  }
  return true;
}

bool PopupSession::enabled(int index) const {
  return index >= 0 && static_cast<std::size_t>(index) < items.size() && items[index].label() &&
         items[index].activevisible();
}

PopupWindow::PopupWindow(PopupSession &session, int opener_index, int x, int y, int minimum_width)
    : Fl_Double_Window(x, y, 1, 1), opener(opener_index),
      items(level_items(session.items.data(), opener + 1, static_cast<int>(session.items.size()))),
      session_(session),
      mark_slot_(std::any_of(items.begin(), items.end(), [&session](const int index) {
        const auto &item = session.items[index];
        return item.checkbox() || item.radio();
      })) {
  end();
  set_menu_window();
  set_modal();
  clear_border();
  int width = minimum_width, label_height = 0;
  for (const int index : items) {
    const auto &item = session.items[index];
    int height{};
    const auto &reason = session.descriptions[index];
    const auto measured = kit::menu_row_width(
        menu_label(session.owner, item),
        menu_row(item, false, mark_slot_, reason.empty() ? nullptr : reason.c_str()), height);
    label_height = std::max(label_height, height);
    width = std::max(width, measured + 2 * edge_);
  }
  pitch_ = kit::menu_item_pitch(label_height);
  row_tops_.reserve(items.size());
  for (std::size_t row = 0; row < items.size(); ++row) {
    row_tops_.push_back(content_height_);
    content_height_ += pitch_ + (divider_after(row) ? edge_ : 0);
  }
  int sx{}, sy{}, sw{}, sh{};
  if (session.local)
    Fl::screen_work_area(sx, sy, sw, sh, session.owner.top_window()->screen_num());
  else
    Fl::screen_work_area(sx, sy, sw, sh, x, y);
  width = std::min(width, sw);
  const int height = std::min(content_height_ + 2 * edge_, sh);
  if (session.local)
    resize(x, y, width, height);
  else
    resize(std::clamp(x, sx, sx + sw - width), std::clamp(y, sy, sy + sh - height), width, height);
}
void PopupWindow::map(PopupWindow *parent) {
  if (!session_.local) {
    show();
    return;
  }
  // FLTK's Wayland driver casts every POPUP menu window to its private menu
  // class, so the pane maps as a tooltip instead. A submenu belongs to the
  // pane that opened it: the compositor may have slid
  // that pane, and only the compositor knows where it is.
  Fl_Window &surface = parent ? static_cast<Fl_Window &>(*parent) : *session_.owner.top_window();
  const bool bare = surface.tooltip() == nullptr;
  if (bare) surface.tooltip("");
  // show() leaves the current tooltip before the driver reads it, which would
  // make the parent whatever window is below the mouse.
  auto *const leave = Fl_Tooltip::exit;
  Fl_Tooltip::exit = [](Fl_Widget *) {};
  Fl_Tooltip::current(&surface);
  if (bare) surface.tooltip(nullptr);
  set_tooltip_window();
  set_flag(POPUP);
  // The driver reads the position as an offset from the parent surface.
  const int left = x(), top = y();
  if (parent) {
    x(left - parent->x());
    y(top - parent->y());
  }
  show();
  x(left);
  y(top);
  clear_flag(TOOLTIP_WINDOW | POPUP);
  set_menu_window();
  Fl_Tooltip::exit = leave;
  Fl_Tooltip::current(nullptr);
}
bool PopupWindow::divider_after(const std::size_t row) const {
  return row + 1 < items.size() && (session_.items[items[row]].flags & FL_MENU_DIVIDER);
}
EditorBounds PopupWindow::row_rect(const std::size_t row) const {
  return {edge_, edge_ + row_tops_[row] - offset_, w() - 2 * edge_, pitch_};
}
std::optional<EditorBounds> PopupWindow::visible_row_rect(const std::size_t row) const {
  const auto rect = row_rect(row);
  const int top = std::max(edge_, rect.y);
  const int bottom = std::min(h() - edge_, rect.y + rect.height);
  if (bottom <= top || rect.width <= 0) return {};
  return EditorBounds{x() + rect.x, y() + top, rect.width, bottom - top};
}
std::optional<EditorBounds> PopupWindow::bounds(int index) const {
  const auto found = std::find(items.begin(), items.end(), index);
  if (found == items.end()) return {};
  return visible_row_rect(static_cast<std::size_t>(found - items.begin()));
}
int PopupWindow::row_at(const int x, const int y) const {
  for (std::size_t row = 0; row < items.size(); ++row)
    if (const auto rect = visible_row_rect(row); rect && contains_point(*rect, x, y))
      return items[row];
  return -1;
}
void PopupWindow::reveal(int index) {
  const auto found = std::find(items.begin(), items.end(), index);
  if (found == items.end()) return;
  const auto rect = row_rect(static_cast<std::size_t>(found - items.begin()));
  if (rect.y < edge_)
    offset_ += rect.y - edge_;
  else if (rect.y + rect.height > h() - edge_)
    offset_ += rect.y + rect.height - h() + edge_;
}
void PopupWindow::scroll(const int lines) {
  const int maximum = std::max(0, content_height_ - h() + 2 * edge_);
  offset_ = std::clamp(offset_ + lines * pitch_, 0, maximum);
  redraw();
}
void PopupWindow::draw() {
  if (session_.done || !session_.unchanged()) return;
  const auto ink = kit::menu_ink(session_.role);
  kit::paint_menu_frame({0, 0, w(), h()}, ink);
  if (w() <= 2 * edge_ || h() <= 2 * edge_) return;
  fl_push_clip(edge_, edge_, w() - 2 * edge_, h() - 2 * edge_);
  for (std::size_t row = 0; row < items.size(); ++row) {
    const auto rect = row_rect(row);
    if (rect.y >= h() - edge_) break;
    const auto &item = session_.items[items[row]];
    const int bottom = rect.y + rect.height;
    if (bottom > edge_) {
      const auto &reason = session_.descriptions[items[row]];
      kit::paint_menu_row(rect, ink, menu_label(session_.owner, item),
                          menu_row(item, items[row] == selected, mark_slot_,
                                   reason.empty() ? nullptr : reason.c_str()));
    }
    if (bottom >= edge_ && divider_after(row))
      kit::paint_menu_divider({rect.x, bottom, rect.width, edge_}, ink);
  }
  fl_pop_clip();
}
int PopupWindow::handle(int event) { return session_.handle(event); }
std::optional<std::size_t> PopupSession::level_of(int index) const {
  for (std::size_t level = 0; level < windows.size(); ++level) {
    const auto &rows = windows[level]->items;
    if (std::find(rows.begin(), rows.end(), index) != rows.end()) return level;
  }
  return {};
}

std::optional<std::size_t> PopupSession::opened_by(int index) const {
  for (std::size_t level = 0; level < windows.size(); ++level)
    if (windows[level]->opener == index) return level;
  return {};
}

std::optional<PopupSession::Row> PopupSession::row_at(const int x, const int y) const {
  for (std::size_t level = windows.size(); level-- > 0;) {
    if (!reaches(*windows[level])) continue;
    if (const int index = windows[level]->row_at(x, y); index >= 0) return Row{level, index};
  }
  return {};
}

void PopupSession::retire_from(std::size_t first) {
  while (windows.size() > first) {
    auto pane = std::move(windows.back());
    windows.pop_back();
    pane->hide();
    retired.push_back(std::move(pane));
  }
  if (first == 0 && Fl::grab() && std::any_of(retired.begin(), retired.end(), [](const auto &pane) {
        return pane.get() == Fl::grab();
      }))
    Fl::grab(nullptr);
}

void PopupSession::add_window(int opener, int x, int y, int minimum_width) {
  auto *group = Fl_Group::current();
  Fl_Group::current(nullptr);
  windows.push_back(std::make_unique<PopupWindow>(*this, opener, x, y, minimum_width));
  Fl_Group::current(group);
  if (windows.size() == 1) Fl::grab(windows.front().get());
  if (done) { // the focus moved and ended the session, before FLTK kept the grab
    Fl::grab(nullptr);
    return;
  }
  windows.back()->map(windows.size() > 1 ? windows[windows.size() - 2].get() : nullptr);
}

void PopupSession::finish(int index) {
  if (done) return;
  picked = index;
  done = true;
  retire_from(0);
}

void PopupSession::select(std::size_t level, int index) {
  auto &pane = *windows[level];
  const int next = enabled(index) ? index : -1;
  if (pane.selected == next && current == next) return;
  current = pane.selected = next;
  if (windows.size() > level + 1 && windows[level + 1]->opener != current) retire_from(level + 1);
  pane.reveal(current);
  pane.redraw();
}

bool PopupSession::open(int index, bool focus_first) {
  if (done || !unchanged() || !enabled(index) || !(items[index].flags & FL_SUBMENU)) return false;
  std::size_t child_level{};
  if (const auto bounds = title_bounds(owner, index)) {
    if (title() != index) {
      retire_from(0);
      if (done) return false;
      current = index;
      const auto *document = owner.top_window();
      add_window(index, document->x_root() + bounds->x, document->y_root() + owner.y() + owner.h());
      owner.redraw();
    }
  } else if (const auto level = level_of(index)) {
    child_level = *level + 1;
    select(*level, index);
    if (done) return false;
    auto &pane = *windows[*level];
    if (!opened_by(index)) {
      const auto row = pane.bounds(index);
      if (!row) return false;
      add_window(index, pane.x() + pane.w(), row->y);
    }
  } else {
    return false;
  }
  if (focus_first && !done) {
    retire_from(child_level + 1);
    if (!done) move(1, true);
  }
  return !done;
}

bool PopupSession::close(int index) {
  if (done || !unchanged()) return false;
  const auto level = opened_by(index);
  if (!level) return false;
  if (*level == 0)
    finish();
  else {
    retire_from(*level);
    if (!done) select(*level - 1, index);
  }
  return true;
}

void PopupSession::move(int direction, bool edge) {
  if (windows.empty()) return;
  const auto level = windows.size() - 1;
  auto &pane = *windows[level];
  const auto found = std::find(pane.items.begin(), pane.items.end(), current);
  const auto count = static_cast<int>(pane.items.size());
  int row = edge || found == pane.items.end() ? (direction > 0 ? -1 : count)
                                              : static_cast<int>(found - pane.items.begin());
  for (int i = 0; i < count; ++i) {
    row = (row + direction + count) % count;
    const int index = pane.items[static_cast<std::size_t>(row)];
    if (enabled(index)) {
      select(level, index);
      return;
    }
  }
}

void PopupSession::switch_title(int direction) {
  if (const int index = adjacent_title(owner, title(), direction); index >= 0) (void)open(index);
}

bool PopupSession::highlight(int index) {
  if (done || !unchanged() || !enabled(index)) return false;
  const auto level = level_of(index);
  if (!level) return false;
  select(*level, index);
  return true;
}

bool PopupSession::choose(int index) {
  if (done || !unchanged() || !enabled(index)) return false;
  if (items[index].submenu()) return open(index, true);
  if (!level_of(index)) return false;
  finish(index);
  return true;
}

// Whether the system's keyboard focus is in the menu or the window behind it.
// Always false where the platform does not say.
bool PopupSession::holds_focus() const {
  auto *document = owner.top_window();
  return (document && a11y::window_has_system_focus(*document)) ||
         std::any_of(windows.begin(), windows.end(),
                     [](const auto &pane) { return a11y::window_has_system_focus(*pane); });
}

bool PopupSession::lost_focus(const int event) {
  if (done || !live()) return false;
  // Clicks in other clients never arrive without a pointer grab, so any loss
  // ends the menu there.
  if (local) return event == FL_UNFOCUS;
  const bool had = std::exchange(had_focus_, holds_focus());
  return had && !had_focus_;
}

// On Windows, FLTK reports a window's lost focus as a press far off every screen,
// to close the menu when another window takes over. It skips the first pane, which
// lost_focus() covers. The focus also moves when something, such as UI Automation,
// focuses the document and FLTK passes the focus on to the menu. That menu stays.
// A press sent straight to the menu, without a dispatch, closes it: FLTK does that
// when the window moves to a screen with another scale.
bool PopupSession::focus_stayed(const int x, const int y) const {
  if (!pressing) return false;
  for (int screen = 0; screen < Fl::screen_count(); ++screen) {
    int left{}, top{}, width{}, height{};
    Fl::screen_xywh(left, top, width, height, screen);
    if (x >= left && x < left + width && y >= top && y < top + height) return false;
  }
  return holds_focus();
}

int PopupSession::handle(int event) {
  if (event == FL_FOCUS || event == FL_UNFOCUS) return 1;
  if (done) return 0;
  if (!unchanged()) {
    finish();
    return 1;
  }
  switch (event) {
  case FL_KEYBOARD:
    switch (Fl::event_key()) {
    case FL_Escape:
      finish();
      return 1;
    case FL_Alt_L:
    case FL_Alt_R:
      if (bar) {
        finish();
        return 1;
      }
      break;
    case FL_Up:
      move(-1);
      return 1;
    case FL_Down:
      move(1);
      return 1;
    case FL_Home:
      move(1, true);
      return 1;
    case FL_End:
      move(-1, true);
      return 1;
    case FL_Tab:
      move(Fl::event_shift() ? -1 : 1);
      return 1;
    case FL_Right:
      if (level_of(current) && open(current, true)) return 1;
      if (bar && windows.size() == 1) switch_title(1);
      return 1;
    case FL_Left:
      if (windows.size() > 1)
        (void)close(windows.back()->opener);
      else if (bar)
        switch_title(-1);
      return 1;
    case FL_Enter:
    case FL_KP_Enter:
    case ' ':
      (void)choose(current);
      return 1;
    default:
      break;
    }
    break;
  case FL_SHORTCUT:
    for (auto it = windows.rbegin(); it != windows.rend(); ++it)
      for (const int index : (*it)->items) {
        const auto &item = items[index];
        if (enabled(index) && ((item.shortcut() && Fl::test_shortcut(item.shortcut())) ||
                               Fl_Widget::test_shortcut(item.label(), false))) {
          (void)choose(index);
          return 1;
        }
      }
    break;
  case FL_MOUSEWHEEL:
    if (!windows.empty()) windows.back()->scroll(Fl::event_dy());
    return 1;
  case FL_ENTER:
  case FL_MOVE:
  case FL_DRAG:
  case FL_PUSH: {
    const int x = Fl::event_x_root(), y = Fl::event_y_root();
    if (event == FL_PUSH && focus_stayed(x, y)) {
      Fl::pushed(nullptr); // no release follows
      return 1;
    }
    const auto *window = owner.top_window();
    if (bar && (!local || source == window)) {
      const int index = title_at(owner, x - window->x_root(), y - window->y_root());
      if (index >= 0) {
        (void)open(index);
        return 1;
      }
    }
    if (const auto row = row_at(x, y)) {
      select(row->level, row->index);
      if (enabled(row->index) && items[row->index].submenu() && !opened_by(row->index))
        (void)open(row->index);
      if (event == FL_PUSH) pushed = true;
      return 1;
    }
    const bool in_pane = std::any_of(windows.begin(), windows.end(),
                                     [this](const auto &pane) { return reaches(*pane); });
    if (event == FL_PUSH)
      finish();
    else if (in_pane)
      select(windows.size() - 1, -1);
    return 1;
  }
  case FL_RELEASE:
    // The press that opened the menu is released on its owner: keep it open.
    if (std::none_of(windows.begin(), windows.end(),
                     [this](const auto &pane) { return reaches(*pane); }))
      return 1;
    // The wheel or a key can move another row under a still pointer: only the
    // row that is both selected and pointed at is chosen.
    if (pushed || !Fl::event_is_click())
      if (const auto row = row_at(Fl::event_x_root(), Fl::event_y_root());
          row && row->index == current)
        (void)choose(current);
    return 1;
  default:
    break;
  }
  return 0;
}
void PopupSession::start(int initial_title, const std::optional<EditorBounds> anchor) {
  if (bar) {
    (void)open(initial_title);
    return;
  }
  auto *window = owner.top_window();
  const bool choice = dynamic_cast<Fl_Choice *>(&owner) != nullptr;
  const int x = anchor   ? window->x_root() + anchor->x
                : choice ? window->x_root() + owner.x()
                         : Fl::event_x_root();
  const int y = anchor   ? window->y_root() + anchor->y
                : choice ? window->y_root() + owner.y()
                         : Fl::event_y_root();
  add_window(-1, x, y, choice ? owner.w() : 0);
  if (!done && choice && owner.mvalue()) select(0, owner.find_index(owner.mvalue()));
}

bool tracks(const Fl_Menu_ &owner) { return tracking && tracking->tracker.widget() == &owner; }

Fl_Event_Dispatch previous_dispatch{};
int dispatch_tracked(const int event, Fl_Window *window) {
  if (tracking) {
    tracking->source = window;
    tracking->pressing = event == FL_PUSH;
    if ((event == FL_FOCUS || event == FL_UNFOCUS) && tracking->lost_focus(event))
      tracking->cancel();
  }
  const int handled =
      previous_dispatch ? previous_dispatch(event, window) : Fl::handle_(event, window);
  if (tracking) tracking->pressing = false;
  return handled;
}

// Fl::wait() runs timers and then sleeps in the same call. A timer that ends
// the menu, or deletes its owner, must not leave it open until the next event.
void wake_when_over(void *) {
  if (tracking && tracking->over()) Fl::add_timeout(0.0, [](void *) {});
}

bool can_track(const Fl_Menu_ &owner) {
  if (!owner.menu() || !owner.menu()->label() || !owner.active_r() || !owner.visible_r() ||
      !owner.top_window() || !owner.top_window()->shown())
    return false;
  // These painters support LayerE's inline text menu representation only.
  for (int i = 0, count = owner.size(); i < count; ++i)
    if (owner.menu()[i].label() && !text_item(owner.menu()[i])) return false;
  return true;
}
} // namespace

void track_editor_popup(Fl_Menu_ &owner, int title, const std::optional<EditorBounds> anchor,
                        const std::optional<EditorRole> role) {
  if (tracking || !can_track(owner)) return;
  PopupSession session(owner, role.value_or(dynamic_cast<const Fl_Choice *>(&owner)
                                                ? EditorRole::edit
                                                : EditorRole::toolbar));
  Fl_Widget_Tracker focus(Fl::focus());
  tracking = &session;
  previous_dispatch = Fl::event_dispatch();
  Fl::event_dispatch(dispatch_tracked);
  session.start(title, anchor);
  (void)session.lost_focus(FL_FOCUS); // where the focus is now
  Fl::add_check(wake_when_over);
  while (!session.over()) {
    Fl::wait();
    session.retired.clear();
  }
  Fl::remove_check(wake_when_over);
  if (!session.done) session.cancel();
  if (Fl::event_dispatch() == dispatch_tracked) Fl::event_dispatch(previous_dispatch);
  if (auto *previous = focus.widget(); previous && previous->visible_r() && previous->active_r() &&
                                       (!Fl::modal() || previous->top_window() == Fl::modal()))
    previous->take_focus();
  tracking = nullptr;
  if (session.tracker.deleted()) return;
  owner.redraw();
  if (session.picked >= 0 && session.unchanged()) (void)owner.picked(owner.menu() + session.picked);
}

void EditorMenuReasons::set_item_description(const void *const action,
                                             const std::string_view reason) {
  if (!action)
    reasons_.clear();
  else if (reason.empty())
    reasons_.erase(action);
  else
    reasons_[action] = reason;
}

std::string_view EditorMenuReasons::menu_item_description(const int index) const {
  const auto *owner = dynamic_cast<const Fl_Menu_ *>(this);
  if (!owner || !owner->menu() || index < 0 || index >= owner->size()) return {};
  const auto &item = owner->menu()[index];
  if (!item.label() || item.active()) return {};
  const auto found = reasons_.find(item.user_data());
  return found == reasons_.end() ? std::string_view{} : std::string_view{found->second};
}

void clear_editor_menu(Fl_Menu_ &owner) {
  if (tracks(owner)) tracking->cancel();
  if (auto *menu = dynamic_cast<EditorMenuReasons *>(&owner))
    menu->set_item_description(nullptr, {});
  owner.clear();
}

Fl_Menu_ *popup_owner() {
  return tracking && !tracking->done && tracking->unchanged() ? &tracking->owner : nullptr;
}
bool popup_current(const Fl_Menu_ &owner, int index) {
  if (auto *open = popup_owner())
    return open == &owner && tracking->current == index && tracking->enabled(index);
  const auto *bar = dynamic_cast<const EditorMenuBar *>(&owner);
  return bar && Fl::focus() == bar && index >= 0 && bar->keyboard_title() == index &&
         bar->active_r() && bar->visible_r();
}
std::optional<EditorBounds> popup_item_bounds(const Fl_Menu_ &owner, int index) {
  if (auto bounds = title_bounds(owner, index)) return bounds;
  if (popup_owner() != &owner) return {};
  for (const auto &window : tracking->windows)
    if (auto bounds = window->bounds(index)) {
      bounds->x -= owner.top_window()->x_root();
      bounds->y -= owner.top_window()->y_root();
      return bounds;
    }
  return {};
}
Fl_Window *popup_document_window(const Fl_Window *transient) {
  if (popup_owner())
    for (const auto &window : tracking->windows)
      if (window.get() == transient) return tracking->owner.top_window();
  return nullptr;
}
bool popup_pick(Fl_Menu_ &owner, int index) { return tracks(owner) && tracking->choose(index); }
bool EditorMenuBar::enter_keyboard_mode() {
  if (!visible_r() || !active_r() || !visible_focus() || !top_window()) return false;
  const int index = adjacent_title(*this, -1, 1);
  if (index < 0) return false;
  previous_focus_.emplace(Fl::focus());
  keyboard_title_ = index;
  Fl::focus(this);
  kit::show_access_key_cues(*top_window());
  redraw();
  return true;
}

void EditorMenuBar::leave_keyboard_mode(bool restore_focus) {
  if (keyboard_title_ < 0) return;
  auto *previous = previous_focus_ ? previous_focus_->widget() : nullptr;
  previous_focus_.reset();
  keyboard_title_ = -1;
  redraw();
  if (!restore_focus || Fl::focus() != this) return;
  if (!previous || !previous->active_r() || !previous->visible_r() ||
      previous->top_window() != top_window() || !previous->take_focus())
    Fl::focus(nullptr);
}

bool EditorMenuBar::handle_keyboard_mode(int key, int modifiers) {
  if (key == FL_Escape || key == FL_Alt_L || key == FL_Alt_R) {
    leave_keyboard_mode(true);
    return true;
  }
  if (modifiers & (FL_CTRL | FL_ALT | FL_META)) return false;
  if (key == FL_Left || key == FL_Right) {
    if (const int next = adjacent_title(*this, keyboard_title_, key == FL_Right ? 1 : -1);
        next >= 0)
      keyboard_title_ = next;
    redraw();
    return true;
  }
  const int character = typed_character();
  const int open = key == FL_Down || key == FL_Enter || key == FL_KP_Enter || key == ' '
                       ? keyboard_title_
                       : mnemonic_title(*this, character);
  // An unmatched character stays in the bar, as on a native bar, rather than
  // reaching an &x label shortcut behind it; other keys keep their meaning.
  if (open < 0) return character != 0;
  leave_keyboard_mode(true);
  track_editor_popup(*this, open);
  return true;
}

int EditorMenuBar::handle(int event) {
  if (event == FL_ENTER || event == FL_MOVE) {
    const int hot = title_at(*this, Fl::event_x(), Fl::event_y());
    if (hot != hot_title_) {
      hot_title_ = hot;
      redraw();
    }
    return 1;
  }
  if (event == FL_LEAVE || event == FL_HIDE || event == FL_DEACTIVATE) {
    if (event != FL_LEAVE) leave_keyboard_mode(false);
    if (hot_title_ != -1) {
      hot_title_ = -1;
      redraw();
    }
    return event == FL_LEAVE;
  }
  if (event == FL_UNFOCUS) leave_keyboard_mode(false);
  if (event == FL_PUSH) {
    const int index = title_at(*this, Fl::event_x(), Fl::event_y());
    hot_title_ = -1;
    if (index >= 0)
      track_editor_popup(*this, index);
    else
      redraw();
    return 1;
  }
  if (event == FL_SHORTCUT && visible_r() && menu()) {
    if (const auto *item = menu()->find_shortcut(nullptr, true); item && item->submenu()) {
      if (auto *window = top_window()) kit::show_access_key_cues(*window);
      track_editor_popup(*this, static_cast<int>(item - menu()));
      return 1;
    }
    return test_shortcut() != nullptr;
  }
  return 0;
}
void EditorMenuBar::draw() {
  draw_box();
  const auto ink = kit::menu_ink(EditorRole::toolbar);
  const int current = popup_owner() == this ? tracking->title() : keyboard_title_;
  const auto highlight = [&](const int index) {
    if (index == current) return kit::MenuHighlight::current;
    return current < 0 && index == hot_title_ ? kit::MenuHighlight::hover
                                              : kit::MenuHighlight::none;
  };
  for (const int index : level_items(*this, 0))
    if (const auto bounds = title_bounds(*this, index))
      kit::paint_menu_title(*bounds, ink, menu_label(*this, menu()[index]),
                            active_r() && menu()[index].active(), highlight(index));
}
namespace {
// Only the focused drop-down is typed into, so they share one search. The owner
// is compared, never dereferenced.
struct ChoiceSearch {
  const Fl_Widget *owner{};
  kit::TypeSearch keys;
};
ChoiceSearch &choice_search() {
  static ChoiceSearch search;
  return search;
}
// An entry's name as the list shows it: without FLTK's label syntax or the
// ordinal that add_choice() puts before authored names.
std::string choice_name(const Fl_Menu_Item &item) {
  std::string name;
  for (const char *at = item.label(); *at; ++at) {
    if ((*at == '&' || (*at == '@' && at[1] == '@')) && at[1]) ++at;
    name += *at;
  }
  if (name.starts_with('[')) {
    const auto digits = name.find_first_not_of("0123456789", 1);
    if (digits != std::string::npos && digits > 1 && name.compare(digits, 2, "] ") == 0)
      name.erase(0, digits + 2);
  }
  return name;
}
// The entry a key moves a closed drop-down to: the present one where the key
// leads nowhere, or nothing where the key means something else.
std::optional<int> closed_choice_target(const Fl_Choice &owner) {
  auto &search = choice_search();
  if (std::exchange(search.owner, &owner) != &owner) search.keys.reset();
  auto entries = level_items(owner, 0);
  std::erase_if(entries, [&](const int index) {
    return !owner.menu()[index].active() || owner.menu()[index].submenu();
  });
  const int current = owner.value();
  if (search.keys.type_key()) {
    // A disabled present entry is not in the list; start before the next one.
    const auto after = std::upper_bound(entries.begin(), entries.end(), current);
    const int found = search.keys.find(
        static_cast<int>(after - entries.begin()) - 1, static_cast<int>(entries.size()),
        [&](const int entry) {
          return choice_name(owner.menu()[entries[static_cast<std::size_t>(entry)]]);
        });
    return found < 0 ? current : entries[static_cast<std::size_t>(found)];
  }
  const int key = Fl::event_key();
  if ((key != FL_Up && key != FL_Down && key != FL_Home && key != FL_End) ||
      Fl::event_state(FL_SHIFT | FL_CTRL | FL_ALT | FL_META))
    return {};
  search.keys.reset();
  if (entries.empty()) return current;
  if (key == FL_Home) return entries.front();
  if (key == FL_End) return entries.back();
  if (key == FL_Down) {
    const auto next = std::upper_bound(entries.begin(), entries.end(), current);
    return next == entries.end() ? current : *next;
  }
  const auto next = std::lower_bound(entries.begin(), entries.end(), current);
  return next == entries.begin() ? current : *(next - 1);
}
bool opens_choice() {
  const int modifiers = Fl::event_state() & (FL_CTRL | FL_SHIFT | FL_ALT | FL_META);
  const int key = Fl::event_key();
  return modifiers ? modifiers == FL_ALT && key == FL_Down : key == ' ' || key == FL_F + 4;
}
} // namespace
int EditorChoice::handle(int event) {
  if (event == FL_UNFOCUS) choice_search().keys.reset();
  if (menu() && menu()->label()) {
    // Typing comes first: a Space inside a name must not open the list.
    if (event == FL_KEYBOARD && active_r())
      if (const auto target = closed_choice_target(*this)) {
        if (*target != value()) {
          redraw();
          (void)picked(menu() + *target); // may delete this drop-down
        }
        return 1;
      }
    if (event == FL_PUSH || (event == FL_KEYBOARD && opens_choice()) ||
        (event == FL_SHORTCUT && Fl_Widget::test_shortcut())) {
      choice_search().keys.reset();
      take_focus();
      track_editor_popup(*this);
      return 1;
    }
  }
  return Fl_Choice::handle(event);
}
namespace {
bool open_session(Fl_Menu_ &owner, int index) {
  if (tracking) return tracks(owner) && tracking->open(index, true);
  if (!can_track(owner)) return false;
  if (dynamic_cast<const Fl_Menu_Bar *>(&owner)) {
    if (index < 0 || index >= owner.size() - 1 || !title_bounds(owner, index) ||
        !owner.menu()[index].activevisible() || !(owner.menu()[index].flags & FL_SUBMENU))
      return false;
  } else if (index != -1) {
    return false;
  }
  track_editor_popup(owner, index);
  return true;
}
bool dismiss_session(Fl_Menu_ &owner, int index) { return tracks(owner) && tracking->close(index); }
bool highlight_in_session(Fl_Menu_ &owner, int index) {
  return tracks(owner) && tracking->highlight(index);
}
void cancel_session() {
  if (tracking) tracking->cancel();
}
bool session_expanded(const Fl_Menu_ &owner, int index) {
  return popup_owner() == &owner && tracking->opened_by(index).has_value();
}
std::uint64_t session_revision(const Fl_Menu_ &owner) {
  return tracks(owner) ? tracking->revision : 0;
}
std::optional<EditorBounds> session_context_bounds(const Fl_Menu_ &owner) {
  // Only a transient context owner: zero-sized, with its own live popup.
  // Windowed owners (bar, choice, real menu buttons) keep their rectangles.
  if (popup_owner() != &owner || !dynamic_cast<const Fl_Menu_Button *>(&owner) || owner.w() > 0 ||
      owner.h() > 0 || tracking->windows.empty())
    return {};
  auto *root = tracking->windows.front().get();
  const auto *document = owner.top_window();
  if (!root || !root->shown() || !document) return {};
  return EditorBounds{root->x_root() - document->x_root(), root->y_root() - document->y_root(),
                      root->w(), root->h()};
}

// Every executable that can open an editor popup links this file, so the
// accessibility layer knows the popups before the first one opens.
[[maybe_unused]] const bool popup_menus_installed = [] {
  a11y::set_popup_menus({&layerc::editor::popup_owner, &layerc::editor::popup_current,
                         &layerc::editor::popup_item_bounds, &layerc::editor::popup_document_window,
                         &layerc::editor::popup_pick, &open_session, &dismiss_session,
                         &session_expanded, &session_revision, &session_context_bounds,
                         &highlight_in_session, &cancel_session});
  return true;
}();
} // namespace
} // namespace layerc::editor
