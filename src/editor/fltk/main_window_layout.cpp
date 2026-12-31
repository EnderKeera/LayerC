#include "main_layout.hpp"

#include "editor_layout_rules.hpp"
#include "editor_app.hpp"
#include "editor_pages.hpp"
#include "editor_scroll.hpp"
#include "kit/metrics.hpp"
#include "platform/window_frame.hpp"
#include "visual_editor.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Widget.H>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <utility>

namespace layerc::editor {

using kit::Metric;
using kit::metric;

namespace {

bool shown(const Fl_Widget *widget) noexcept { return widget != nullptr && widget->visible() != 0; }

void resize_group(Fl_Group *group, const int x, const int y, const int w, const int h) {
  if (group == nullptr) return;
  group->resize(x, y, w, h);
  group->copy_label("");
}

// Where the preview frame starts: under its heading and Position on window.
int preview_top() {
  return metric(Metric::margin) + metric(Metric::control_height) + kit::scaled(10);
}

int shortest_profile_list() { return kit::scaled(80); }

// The height the sidebar's lists, headings and buttons need, given its items list's.
int sidebar_height(const int items_min) {
  const int gap = metric(Metric::gap_dialog);
  return metric(Metric::margin) * 2 + metric(Metric::heading_pitch) + shortest_profile_list() +
         gap * 2 + metric(Metric::row_pitch) + items_min;
}

// FLTK keeps a stale (possibly negative) scroll offset when the window grows
// after scrolling; clamp it to the laid-out range so no blank band appears
// above the content.
void clamp_scroll(Fl_Scroll &content) {
  int laid_w = 0, laid_h = 0;
  for (int i = 0; i < content.children(); ++i) {
    const Fl_Widget *child = content.child(i);
    if (child == &content.scrollbar || child == &content.hscrollbar || !child->visible()) continue;
    laid_w = std::max(laid_w, child->x() + child->w() - content.x() + content.xposition());
    laid_h = std::max(laid_h, child->y() + child->h() - content.y() + content.yposition());
  }
  const int bar = Fl::scrollbar_size();
  // As FLTK decides: the vertical bar takes its width first.
  const bool across = laid_w > content.w() - (laid_h > content.h() ? bar : 0);
  const int view_h = content.h() - (across ? bar : 0);
  const int view_w = content.w() - (laid_h > view_h ? bar : 0);
  content.scroll_to(std::clamp(content.xposition(), 0, std::max(0, laid_w - view_w)),
                    std::clamp(content.yposition(), 0, std::max(0, laid_h - view_h)));
}

} // namespace

// The main window's rows measured at one client width, moving nothing.
struct MainMeasure {
  int sidebar_w{}, detail_left{}, row_w{}, detail_w{}, column_w{};
  bool wide{}, two_columns{};
  int top_h{}, timing_h{}, visual_h{}, bindings_h{}, look_h{}, settings_h{};
  int list_top{}, min_list{}, needed_h{};

  // Without `messages`, the height that no passing error or warning changes.
  // `bar` is the width a vertical scroll bar takes off the right side.
  [[nodiscard]] static MainMeasure at(EditorApp &app, int width, int bar = 0, bool messages = true);
  // The client height that shows all the content at one client width.
  [[nodiscard]] static int window_height(EditorApp &app, int width);
};

MainMeasure MainMeasure::at(EditorApp &app, const int width, const int bar, const bool messages) {
  const int margin = metric(Metric::margin);
  const int gap_main = metric(Metric::gap_main);
  const int section_gap = metric(Metric::section_gap);
  MainMeasure m;
  m.sidebar_w = std::clamp(width / 5, metric(Metric::sidebar_min), metric(Metric::sidebar_max));
  m.detail_left = margin + m.sidebar_w + gap_main;
  m.row_w = width - bar - m.detail_left - margin;
  if (m.row_w <= 0) return m;

  const int slot = main_slot_width(width - bar, margin, m.detail_left, gap_main);
  m.wide = main_layout_wide(width, slot, metric(Metric::preview_from), metric(Metric::slot_min));
  m.two_columns = !m.wide && m.row_w - gap_main >= kit::scaled(480);
  m.column_w = m.wide ? slot : m.two_columns ? (m.row_w - gap_main) / 2 : m.row_w;
  // The preview corner is slot 3's width and sits right over it.
  m.detail_w = m.wide ? slot * 2 + gap_main : m.row_w;

  const auto measure = [messages](const int w, auto &&place_into) {
    RowFlow flow(0, 0, w, false);
    if (!messages) flow.leave_out_messages();
    place_into(flow);
    return flow.y();
  };
  m.top_h = measure(m.detail_w, [&](RowFlow &f) { app.profile_page_->place(f); });
  // A hidden slot group (a non-cooldown panel item is selected) takes no
  // room in either pass; its widgets keep their values untouched.
  if (shown(app.cooldown_page_->fields_group()))
    m.timing_h = measure(m.column_w, [&](RowFlow &f) { app.cooldown_page_->place_fields(f); });
  if (shown(app.visual->group()))
    m.visual_h = measure(m.column_w, [&](RowFlow &f) { app.visual->place(f); });
  if (shown(app.binding_page_->group()))
    m.bindings_h =
        section_gap + measure(m.column_w, [&](RowFlow &f) { app.binding_page_->place(f); });
  // The look slot takes the division remainder. Even one pixel can decide
  // whether the colour pairs or the check boxes share a row.
  const int look_w = m.row_w - (m.wide ? 2 : m.two_columns ? 1 : 0) * (m.column_w + gap_main);
  m.look_h = measure(look_w, [&](RowFlow &f) { app.panel_page_->place(f, !m.wide); });

  const int seen_h = m.visual_h + m.bindings_h;
  if (m.wide)
    m.settings_h = std::max({m.timing_h, seen_h, m.look_h});
  else if (m.two_columns)
    m.settings_h = std::max(m.timing_h + section_gap + seen_h, m.look_h);
  else
    m.settings_h = m.timing_h + section_gap + seen_h + section_gap + m.look_h;

  m.list_top = margin + m.top_h + kit::scaled(4) + metric(Metric::heading_pitch);
  m.min_list = app.cooldown_page_->list_minimum(messages);
  if (m.wide) {
    // The preview shows the target over the default Actual size strip, so it
    // keeps at least twice that strip's height. Only the default bar counts:
    // an enlarged one shortens the target instead. Both overlay paddings
    // belong to the strip (panel_geometry adds them; spelled out here to avoid
    // allocation).
    const int strip_h = static_cast<int>(core::BarAppearance{}.height) +
                        2 * core::overlay_metrics.padding + metric(Metric::profile_row) +
                        metric(Metric::gap_dialog);
    m.min_list = std::max(m.min_list, preview_top() + 2 * strip_h - m.list_top);
  }
  m.needed_h = m.list_top + m.min_list + gap_main + m.settings_h + margin;
  return m;
}

int MainMeasure::window_height(EditorApp &app, const int width) {
  if (!app.status_pane_) return 0;
  const int narrow_w = kit::scaled(main_client_min_width);
  const auto size = at(app, std::max(width, narrow_w));
  const int sidebar_h = sidebar_height(app.panel_page_->items().minimum_height(size.sidebar_w));
  return EditorMenus::bar_height() + app.status_pane_->height_for(width) +
         (width < narrow_w ? Fl::scrollbar_size() : 0) + std::max(size.needed_h, sidebar_h);
}

int layout_main_window(EditorApp &app) {
  Fl_Scroll *content = app.content;
  if (content == nullptr || !app.status_pane_) return 0;
  // The menu strip and the scroll viewport share one body-scaled height, so
  // a body or Text size change keeps the strip and viewport consistent.
  const int window_w = app.window.w();
  const int bar_h = EditorMenus::bar_height();
  if (app.menus != nullptr) app.menus->bar().resize(0, 0, window_w, bar_h);
  StatusPane &status = *app.status_pane_;
  const int status_h = status.height_for(window_w);
  status.place(window_w, app.window.h());
  content->resize(0, bar_h, window_w, std::max(0, app.window.h() - bar_h - status_h));
  const int ox = content->x() - content->xposition();
  const int oy = content->y() - content->yposition();
  const int margin = metric(Metric::margin);
  const int gap = metric(Metric::gap_dialog);
  const int gap_main = metric(Metric::gap_main);
  const int section_gap = metric(Metric::section_gap);
  const int control_h = metric(Metric::control_height);
  const int row_pitch = metric(Metric::row_pitch);
  const int heading_h = kit::scaled(20);
  const int heading_pitch = metric(Metric::heading_pitch);

  const int narrow_w = kit::scaled(main_client_min_width);
  const int vw = std::max(content->w(), narrow_w);
  const int vh = content->h() - (content->w() < narrow_w ? Fl::scrollbar_size() : 0);
  const int track = Fl::scrollbar_size();
  auto size = MainMeasure::at(app, vw);
  if (size.row_w <= 0) return vh;
  // The minimum width follows this height, so no passing message may change it.
  app.window.set_stacked_height(bar_h + metric(Metric::status_strip) +
                                MainMeasure::at(app, narrow_w, 0, false).needed_h);

  ProfilePage &profile = *app.profile_page_;
  CooldownPage &cooldown = *app.cooldown_page_;
  BindingPage &binding = *app.binding_page_;
  PanelPage &panel = *app.panel_page_;
  LinuxVisualEditor &visual = *app.visual;

  // The sidebar's two lists share what its headings and buttons leave of the
  // visible height. Selecting another kind of item changes the height of taller,
  // scrolling content, and must not move the list under the pointer.
  const int profile_min = shortest_profile_list();
  const int items_min = panel.items().minimum_height(size.sidebar_w);
  const int sidebar_needed = sidebar_height(items_min);
  // A vertical scroll bar covers the right side of the view. Keep the margin
  // beside it, as beside the window's edge, unless the content no longer fits.
  if (std::max(size.needed_h, sidebar_needed) > vh)
    if (const auto beside = MainMeasure::at(app, vw, track);
        beside.wide == size.wide && beside.two_columns == size.two_columns)
      size = beside;
  const int sidebar_h = std::max(vh, sidebar_needed);
  // A reason under the buttons takes its room from the items list alone, unless
  // that would leave the list too short.
  const int reason_h = items_min - panel.items().minimum_height(size.sidebar_w, false);
  const int spare = sidebar_h - sidebar_needed;
  const int profiles_h = profile_min + std::min((spare + reason_h) / 2, spare);
  const int needed_h = std::max(size.needed_h, sidebar_needed);
  const int content_h = std::max(vh, needed_h);
  const int bottom = content_h - margin;
  const int settings_top =
      main_groups_top(size.list_top, size.min_list, gap_main, bottom, size.settings_h);
  const int list_bottom = settings_top - gap_main;

  // As tall as the content, so that scrolling reaches the margin at its end.
  if (app.scroll_origin_ != nullptr) app.scroll_origin_->resize(ox, oy, 1, content_h);

  {
    const int x = margin + ox;
    int y = margin + oy;
    app.profiles_heading_->resize(x, y, size.sidebar_w, heading_h);
    y += heading_pitch;
    app.profiles->resize(x, y, size.sidebar_w, profiles_h);
    y += profiles_h + gap;
    const int button_w = kit::scaled(36);
    int left = x;
    for (Fl_Button *button :
         {app.new_profile_button_, app.delete_profile_button_, app.more_profile_button_}) {
      button->resize(left, y, button_w, control_h);
      left += button_w + kit::scaled(4);
    }
    y += row_pitch + gap;
    panel.items().place(x, y, size.sidebar_w, sidebar_h - margin + oy - y);
  }

  const int detail_x = size.detail_left + ox;
  resize_group(profile.group(), detail_x, margin + oy, size.detail_w, size.top_h);
  {
    RowFlow flow(detail_x, margin + oy, size.detail_w, true);
    profile.place(flow);
  }

  const int list_heading = size.list_top - heading_pitch;
  resize_group(cooldown.group(), detail_x, list_heading + oy, size.detail_w,
               list_bottom - list_heading);
  cooldown.place_list(detail_x, list_heading + oy, size.detail_w, list_bottom - list_heading);

  // The preview corner, over slot 3 and down to the list's bottom line.
  const int third_x = detail_x + (size.column_w + gap_main) * 2;
  const int third_w = detail_x + size.row_w - third_x;
  if (app.preview != nullptr) {
    panel.host_position(*content, size.wide ? app.preview : nullptr);
    for (Fl_Widget *widget :
         std::initializer_list<Fl_Widget *>{app.preview_heading_, app.preview}) {
      if (size.wide)
        widget->show();
      else
        widget->hide();
    }
    if (size.wide) {
      const int half = third_w / 2;
      app.preview_heading_->resize(third_x, margin + oy, third_w - half - gap, heading_h);
      panel.place_position(third_x + third_w - half, margin + oy, half);
      app.preview->resize(third_x, preview_top() + oy, third_w,
                          std::max(1, list_bottom - preview_top()));
    }
  }

  // The settings row: what drives the item, how LayerC sees it start, its look.
  int seen_x = detail_x, seen_top = settings_top;
  int look_x = detail_x, look_top = settings_top, look_w = size.column_w;
  int seen_bottom = settings_top + size.settings_h;
  if (size.wide) {
    seen_x = detail_x + size.column_w + gap_main;
    look_x = third_x;
    look_w = third_w;
  } else {
    seen_top = settings_top + size.timing_h + section_gap;
    if (size.two_columns) {
      look_x = detail_x + size.column_w + gap_main;
      look_w = detail_x + size.row_w - look_x;
    } else {
      seen_bottom = seen_top + size.visual_h + size.bindings_h;
      look_top = seen_bottom + section_gap;
    }
  }

  resize_group(cooldown.fields_group(), detail_x, settings_top + oy, size.column_w, size.timing_h);
  if (shown(cooldown.fields_group())) {
    RowFlow flow(detail_x, settings_top + oy, size.column_w, true);
    cooldown.place_fields(flow);
  }

  resize_group(visual.group(), seen_x, seen_top + oy, size.column_w, size.visual_h);
  if (shown(visual.group())) {
    RowFlow flow(seen_x, seen_top + oy, size.column_w, true);
    visual.place(flow);
  }

  const int bindings_top = seen_top + size.visual_h + section_gap;
  const bool bindings_shown = shown(binding.group());
  resize_group(binding.group(), seen_x, bindings_top + oy, size.column_w,
               bindings_shown ? seen_bottom - bindings_top : 0);
  if (bindings_shown) {
    RowFlow flow(seen_x, bindings_top + oy, size.column_w, true);
    flow.set_bottom(seen_bottom + oy);
    binding.place(flow);
  }

  const int look_bottom = settings_top + size.settings_h;
  resize_group(panel.group(), look_x, look_top + oy, look_w, look_bottom - look_top);
  {
    RowFlow flow(look_x, look_top + oy, look_w, true);
    flow.set_bottom(look_bottom + oy);
    panel.place(flow, !size.wide);
  }

  clamp_scroll(*content);
  app.content_fits_ = needed_h <= content->h();
  return needed_h;
}

void EditorWindow::resize(int x, int y, const int w, const int h) {
  bool converted = false;
  if (Fl_Window::is_a_rescale()) {
    const int screen = screen_num();
    const float scale = Fl::screen_scale(screen);
    if (unit_screen_ == screen && unit_scale_ == scale) {
      // Placed at the new scale while FLTK still waited for another window, so
      // converting the place again would move it.
      x = this->x();
      y = this->y();
    } else {
      converted = in_place();
      if (converted) remember();
      unit_screen_ = screen;
      unit_scale_ = scale;
    }
  }
  Fl_Double_Window::resize(x, y, w, h);
  if (converted) record_placed();
  // A window-manager resize sets the viewport. Only explicit changes such as
  // showing advanced settings should grow the window to fit its contents.
  (void)layout_main_window(app_);
}

bool EditorWindow::in_place() {
  return !shown() || (visible() && !maximize_active() && !fullscreen_active());
}

void EditorWindow::record_placed() {
  placed_ = {x(), y(), w(), h()};
  placed_scale_ = unit_scale_;
}

void EditorWindow::remember() {
  const auto pixels = [](const int units, const float scale) {
    return static_cast<int>(std::lround(static_cast<float>(units) * scale));
  };
  // Window systems round to whole pixels and FLTK to whole units.
  const int slack = static_cast<int>(std::ceil(unit_scale_));
  const auto moved = [&](const int now, const int placed) {
    return std::abs(pixels(now, unit_scale_) - pixels(placed, placed_scale_)) > slack;
  };
  // A text size change keeps the units. A window that was maximized or
  // minimized meanwhile comes back with its old pixels.
  const auto resized = [&](const int now, const int placed) {
    return std::abs(now - placed) > 1 && moved(now, placed);
  };
  const bool wider = resized(w(), placed_.w);
  const bool taller = resized(h(), placed_.h);
  if (!wider && !taller && !moved(x(), placed_.x) && !moved(y(), placed_.y)) return;
  if (wider) chosen_.w = w();
  if (taller) chosen_.h = wanted_h_ = h();
  // Who drags one edge has accepted where the others are.
  chosen_.x = pixels(x(), unit_scale_);
  chosen_.y = pixels(y(), unit_scale_);
  record_placed();
}

EditorWindow::Room EditorWindow::measure_room() {
  // Measure decorations after mapping, outside the resize callback.
  int left{}, top{}, width{}, height{};
  Fl::screen_work_area(left, top, width, height, screen_num());
  // One action can fit the window twice before the desktop has answered.
  const WindowFrame frame = window_frame(*this);
  Room room;
  room.x = left + frame.left;
  room.y = top + frame.top;
  room.w = std::max(1, width - frame.left - frame.right);
  room.h = std::max(1, height - frame.top - frame.bottom);
  // Room for three slots even beside the widest sidebar.
  const int wide_w =
      std::max(metric(Metric::preview_from),
               main_three_slot_width(metric(Metric::margin), metric(Metric::sidebar_max),
                                     metric(Metric::gap_main), metric(Metric::slot_min)));
  room.min_w = main_minimum_width(kit::scaled(main_client_min_width), stacked_height_, wide_w,
                                  room.w, room.h);
  room.min_h = std::min(room.h, kit::scaled(main_client_min_height));
  fitted_stacked_height_ = stacked_height_;
  fitted_min_width_ = room.min_w;
  size_range(room.min_w, room.min_h);
  return room;
}

void EditorWindow::place(const Room &room, const int wanted_w, bool on_screen) {
  const int screen = screen_num();
  const float scale = Fl::screen_scale(screen);
  // A place still in the units of another scale has to be converted anyway.
  on_screen = on_screen || scale != unit_scale_;
  // The user may have spread the window over two screens. Only a new screen or
  // text size brings such a window back.
  const int most_w = on_screen ? room.w : std::max(room.w, w());
  const int most_h = on_screen ? room.h : std::max(room.h, h());
  const int new_w = std::clamp(wanted_w, room.min_w, most_w);
  const int new_h = std::clamp(wanted_h_, room.min_h, most_h);
  const auto units = [scale](const int pixels) {
    return static_cast<int>(std::lround(static_cast<float>(pixels) / scale));
  };
  int new_x = x(), new_y = y();
  if (on_screen || new_w != w())
    new_x = std::clamp(units(chosen_.x), room.x, std::max(room.x, room.x + room.w - new_w));
  if (on_screen || new_h != h())
    new_y = std::clamp(units(chosen_.y), room.y, std::max(room.y, room.y + room.h - new_h));
  unit_screen_ = screen;
  unit_scale_ = scale;
  if (new_w != w() || new_h != h() || new_x != x() || new_y != y())
    resize(new_x, new_y, new_w, new_h);
  record_placed();
}

void EditorWindow::fit_content(const bool afresh) {
  if (!in_place()) {
    // Used once the window has its own bounds again. A maximized one that is
    // too short says nothing about them.
    const int needed = MainMeasure::window_height(app_, chosen_.w);
    if (afresh)
      wanted_h_ = std::max(chosen_.h, needed);
    else if (!visible())
      wanted_h_ = std::max(wanted_h_, needed);
    fit_restored_ = fit_restored_ || afresh || !visible();
    fitted_screen_ = -1;
    return;
  }
  if (const int screen = screen_num(); screen != unit_screen_) {
    unit_screen_ = screen;
    unit_scale_ = Fl::screen_scale(screen);
  }
  remember();
  const Room room = measure_room();
  if (!afresh && h() >= room.h && w() >= room.min_w) return;
  const int wanted_w = std::max(afresh ? chosen_.w : w(), room.min_w);
  wanted_h_ = std::max(afresh ? chosen_.h : wanted_h_, MainMeasure::window_height(app_, wanted_w));
  place(room, wanted_w, false);
}

void EditorWindow::check_viewport(void *data) {
  auto &win = *static_cast<EditorWindow *>(data);
  // A minimized window has no place on a screen; fit it once it is restored.
  if (win.shown() && !win.visible()) return;
  if (!win.shown() || !win.in_place()) {
    win.fitted_screen_ = -1;
    return;
  }
  // A pre-map idle check would cache the bare client size for the whole
  // screen. MapNotify wakes FLTK for another check with the frame in place.
  if (win.fitted_screen_ < 0 && window_awaiting_map(win)) return;
  const int screen = win.screen_num();
  const float scale = Fl::screen_scale(screen);
  if (screen != win.unit_screen_) {
    win.unit_screen_ = screen;
    win.unit_scale_ = scale;
  }
  const bool kept = std::exchange(win.keep_place_, false);
  const bool moved = !kept && (screen != win.fitted_screen_ || scale != win.fitted_scale_);
  if (!moved && !kept && win.stacked_height_ == win.fitted_stacked_height_) return;
  win.fitted_screen_ = screen;
  win.fitted_scale_ = scale;
  win.remember();
  const int fitted_min_w = win.fitted_min_width_;
  const Room room = win.measure_room();
  // remember() may just have taken over a height the user chose before the
  // window was maximized or minimized. The content still has to fit.
  const bool changed = std::exchange(win.fit_restored_, false);
  if (changed)
    win.wanted_h_ = std::max(
        win.wanted_h_, MainMeasure::window_height(win.app_, std::max(win.chosen_.w, room.min_w)));
  if (!moved && !kept && room.min_w == fitted_min_w) return;
  // New content only widens a window that is now too narrow. One the user
  // spread over two screens stays as it is.
  const bool usable = win.w() >= room.min_w && win.h() >= room.min_h;
  if (!moved && !changed && usable) return;
  // FLTK keeps the logical client size on zoom, even if the frame no longer
  // fits. What did not fit comes back with a size it fits in.
  win.place(room, win.chosen_.w, moved || (kept && !usable));
}

void EditorApp::relayout_main() { relayout(content_fits_); }

void EditorApp::fit_main() { relayout(true); }

void EditorApp::refit_main() {
  (void)layout_main_window(*this);
  if (content == nullptr) return;
  window.redraw();
  window.fit_content(true);
  clamp_scroll(*content);
}

void EditorApp::relayout(const bool grow) {
  const int needed = layout_main_window(*this);
  if (content == nullptr) return;
  // Moving a widget repaints neither its old place nor its new one.
  window.redraw();
  if (!grow) {
    // Content that fits again for a moment, as between two kinds of panel item,
    // does not let the next change grow a window the user made shorter.
    content_fits_ = false;
    return;
  }
  if (needed <= content->h()) return;
  window.fit_content(false);
  // Growing the window resizes the Fl_Scroll, and FLTK's resize handling
  // can leave a negative scroll offset; clamp again to the laid extent.
  clamp_scroll(*content);
}

} // namespace layerc::editor
