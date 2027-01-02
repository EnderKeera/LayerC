#include "linux_editor_widget_fixture.hpp"
#include "a11y/fltk_semantics.hpp"
#include "editor_layout_rules.hpp"
#include "accessible_widgets.hpp"
#include "editor_scroll.hpp"
#include "main_layout.hpp"
#include "shortcuts_window.hpp"
#include "platform/contrast.hpp"
#include "platform/editor_options.hpp"
#include "layerc/core/panel_geometry.hpp"

#include "kit/layout.hpp"
#include "kit/painters.hpp"
#include "kit/text_scale.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Tooltip.H>
#include <FL/platform.H>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>

namespace {
void expect_options_fit(const Fl_Choice &choice) {
  fl_font(choice.textfont(), choice.textsize());
  const int available = choice.w() - editor::kit::metric(editor::kit::Metric::chevron_zone) -
                        editor::kit::metric(editor::kit::Metric::swatch_inset);
  for (int n = 0; n < choice.size(); ++n) {
    if (const char *option = choice.text(n))
      if (!expect(available >= fl_width(option) - 0.5, "every option fits beside its chevron"))
        std::fprintf(stderr, "%s: %s needs %.1f, available %d\n", choice.label(), option,
                     fl_width(option), available);
  }
}
} // namespace

void automation_window_measured_layout() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  using Access = editor::EditorAppTestAccess;
  Access::automation(app)->show();
  Fl::check();
  auto *win = Access::automation_window(app);
  if (!expect(win != nullptr && Access::automation(app)->shown() && win->visible_r(),
              "the automation window shows"))
    return;
  // The page group is the measured AutomationContent: the group whose direct
  // children include the view choice.
  Fl_Group *content = nullptr;
  Fl_Choice *view = nullptr;
  const std::function<void(Fl_Group *)> find = [&](Fl_Group *group) {
    if (content != nullptr || group == nullptr) return;
    for (int i = 0; i < group->children(); ++i) {
      auto *child = group->child(i);
      if (child->label() != nullptr && std::string(child->label()) == "Automation view") {
        content = group;
        view = dynamic_cast<Fl_Choice *>(child);
        return;
      }
    }
    for (int i = 0; i < group->children(); ++i) find(group->child(i)->as_group());
  };
  find(win->as_group());
  if (!expect(content != nullptr && view != nullptr, "the automation content group is found"))
    return;
  auto *layout = dynamic_cast<editor::kit::DialogContent *>(content);
  if (!expect(layout != nullptr, "the view provides measured dialog content")) return;
  const auto check_measurement = [&] {
    // Leave deliberately non-layout geometry in place. A trial resize and
    // restore to the canonical layout would destroy it even at the same width.
    const int original = view->x();
    view->position(original + 1, view->y());
    Fl_Widget *focus = Fl::focus();
    const int width = layout->minimum_width();
    const int height = layout->height_for(width);
    expect(width > 0 && height > 0 && layout->minimum_width() == width &&
               layout->height_for(width) == height && view->x() == original + 1 &&
               Fl::focus() == focus,
           "measurement is stable and leaves controls and focus untouched");
    view->position(original, view->y());
  };
  struct Rect {
    int x, y, w, h;
  };
  const auto rects_overlap = [](const Rect &a, const Rect &b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
  };
  const auto check = [&](const char *tag) {
    bool siblings_ok = true;
    bool inside_ok = true;
    const std::function<void(Fl_Group *)> walk = [&](Fl_Group *group) {
      if (group == nullptr || !group->visible_r()) return;
      std::vector<Fl_Widget *> visible;
      for (int i = 0; i < group->children(); ++i) {
        auto *child = group->child(i);
        if (!child->visible_r()) continue;
        if (child->label() && std::string_view(child->label()) == "Node palette")
          expect_options_fit(dynamic_cast<Fl_Choice &>(*child));
        if (child->w() <= 0 || child->h() <= 0) continue;
        visible.push_back(child);
        if (child->x() < group->x() || child->y() < group->y() ||
            child->x() + child->w() > group->x() + group->w() ||
            child->y() + child->h() > group->y() + group->h()) {
          inside_ok = false;
          std::fprintf(stderr,
                       "outside parent (%s): \"%s\" at %d,%d %dx%d in group at %d,%d %dx%d\n", tag,
                       child->label() ? child->label() : "", child->x(), child->y(), child->w(),
                       child->h(), group->x(), group->y(), group->w(), group->h());
        }
        if (child->x() < content->x() || child->y() < content->y() ||
            child->x() + child->w() > content->x() + content->w() ||
            child->y() + child->h() > content->y() + content->h()) {
          inside_ok = false;
          std::fprintf(stderr, "outside content (%s): \"%s\" at %d,%d %dx%d content %dx%d\n", tag,
                       child->label() ? child->label() : "", child->x(), child->y(), child->w(),
                       child->h(), content->w(), content->h());
        }
      }
      for (std::size_t a = 0; a < visible.size(); ++a)
        for (std::size_t b = a + 1; b < visible.size(); ++b) {
          const Rect ra{visible[a]->x(), visible[a]->y(), visible[a]->w(), visible[a]->h()};
          const Rect rb{visible[b]->x(), visible[b]->y(), visible[b]->w(), visible[b]->h()};
          if (rects_overlap(ra, rb)) {
            siblings_ok = false;
            std::fprintf(stderr, "overlap (%s): \"%s\" and \"%s\"\n", tag,
                         visible[a]->label() ? visible[a]->label() : "",
                         visible[b]->label() ? visible[b]->label() : "");
          }
        }
      for (int i = 0; i < group->children(); ++i) walk(group->child(i)->as_group());
    };
    walk(content);
    expect(siblings_ok, tag);
    expect(inside_ok, tag);
  };
  check_measurement();
  check("automation basic view: measured siblings do not overlap and stay inside");
  int area_x = 0, area_y = 0, area_w = 0, area_h = 0;
  Fl::screen_work_area(area_x, area_y, area_w, area_h, win->screen_num());
  expect(win->decorated_w() <= area_w && win->decorated_h() <= area_h,
         "the automation window fits the work area");
  const int opening_width = win->w();
  for (const int width : {editor::kit::scaled(700), editor::kit::scaled(1200), opening_width}) {
    win->size(std::min(area_w, width), win->h());
    Fl::check();
    check("automation basic view after resize: controls fit and do not overlap");
  }
  for (int v = 1; v < 4; ++v) {
    view->value(v);
    view->do_callback();
    Fl::check();
    check_measurement();
    expect(Access::automation(app)->shown() && win->visible_r(), "automation window stays shown");
    check(v == 1   ? "automation simulation view: measured siblings do not overlap and stay inside"
          : v == 2 ? "automation advanced view: measured siblings do not overlap and stay inside"
                   : "automation live view: measured siblings do not overlap and stay inside");
  }
  Access::automation(app)->hide();
  Access::window(app).hide();
}
void main_window_three_slots() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  using Access = editor::EditorAppTestAccess;
  auto &window = Access::window(app);
  auto *content = Access::content(app);
  // Layout flows store content coordinates in children (the same convention
  // fltk_kit_metrics_tests edges() checks), so compare stored x/y directly.
  const auto abs_x = [](const Fl_Widget *widget) { return widget->x(); };
  const auto abs_y = [](const Fl_Widget *widget) { return widget->y(); };
  struct Rect {
    int x, y, w, h;
  };
  const auto rects_overlap = [](const Rect &a, const Rect &b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
  };
  const auto visible_widgets = [](Fl_Group *group) {
    std::vector<Fl_Widget *> result;
    const std::function<void(Fl_Widget *)> walk = [&](Fl_Widget *widget) {
      if (widget->visible_r()) result.push_back(widget);
      if (auto *sub = widget->as_group())
        for (int i = 0; i < sub->children(); ++i) walk(sub->child(i));
    };
    for (int i = 0; i < group->children(); ++i) walk(group->child(i));
    return result;
  };
  const auto no_cross_group_overlap = [&](const char *message) {
    std::vector<std::pair<Fl_Group *, std::vector<Fl_Widget *>>> pages;
    for (int i = 0; i < content->children(); ++i) {
      auto *page = content->child(i)->as_group();
      if (page != nullptr && page->visible_r()) pages.emplace_back(page, visible_widgets(page));
    }
    bool overlap = false;
    for (std::size_t a = 0; a < pages.size() && !overlap; ++a)
      for (std::size_t b = a + 1; b < pages.size() && !overlap; ++b)
        for (auto *wa : pages[a].second) {
          const Rect ra{abs_x(wa), abs_y(wa), wa->w(), wa->h()};
          for (auto *wb : pages[b].second) {
            const Rect rb{abs_x(wb), abs_y(wb), wb->w(), wb->h()};
            if (rects_overlap(ra, rb)) {
              overlap = true;
              break;
            }
          }
          if (overlap) break;
        }
    expect(!overlap, message);
  };
  const int wide_w = editor::kit::metric(editor::kit::Metric::preview_from) +
                     editor::kit::metric(editor::kit::Metric::sidebar_max) +
                     editor::kit::metric(editor::kit::Metric::slot_min) * 3 +
                     editor::kit::metric(editor::kit::Metric::margin) * 4 +
                     editor::kit::metric(editor::kit::Metric::gap_main) * 4 +
                     editor::kit::scaled(100);
  window.size(wide_w, editor::kit::scaled(800));
  Fl::check();
  expect(Access::preview(app) != nullptr && Access::preview(app)->visible_r(),
         "the preview is visible at 1200 px wide");
  editor::EditorAppTestAccess::show_page(app, Access::cooldown_tab(app));
  auto *visual_group = Access::visual(app)->group();
  auto *visual_summary = visual_group->children() > 0 ? visual_group->child(0) : nullptr;
  expect(visual_summary != nullptr && abs_x(Access::cooldown_name(app)) < abs_x(visual_summary) &&
             abs_x(visual_summary) < abs_x(Access::panel_name(app)),
         "the three slots run cooldown, visual, panel left to right");
  bool inside = true;
  for (int i = 0; i < content->children() && inside; ++i) {
    auto *page = content->child(i)->as_group();
    if (page == nullptr || !page->visible_r()) continue;
    for (auto *widget : visible_widgets(page)) {
      if (abs_x(widget) < abs_x(page) || abs_y(widget) < abs_y(page) ||
          abs_x(widget) + widget->w() > abs_x(page) + page->w() ||
          abs_y(widget) + widget->h() > abs_y(page) + page->h()) {
        inside = false;
        std::fprintf(stderr,
                     "outside extent: pageIndex %d page \"%s\" widget \"%s\" at %d,%d %dx%d page "
                     "at %d,%d %dx%d\n",
                     i, page->label() ? page->label() : "", widget->label() ? widget->label() : "",
                     abs_x(widget), abs_y(widget), widget->w(), widget->h(), abs_x(page),
                     abs_y(page), page->w(), page->h());
      }
    }
  }
  expect(inside, "every visible widget stays inside its page group's laid-out extent");
  no_cross_group_overlap("visible widgets of different page groups do not overlap");
  app.set_advanced_shown(false);
  Fl::check();
  no_cross_group_overlap("toggling advanced off keeps page groups overlap-free");
  window.size(editor::kit::scaled(1030), window.h());
  Fl::check();
  auto *binding = Access::binding_output(app);
  expect(binding && binding->visible_r() &&
             binding->w() >= editor::kit::scaled(editor::binding_field_floor),
         "hidden HID capture leaves the binding readable in the compact layout");
  window.size(wide_w, window.h());
  app.set_advanced_shown(true);
  Fl::check();
  no_cross_group_overlap("toggling advanced on keeps page groups overlap-free");
  auto *bindings = Access::bindings(app);
  auto *outcome = Access::status(app);
  expect(bindings->visible_r() && outcome->y() >= content->y() + content->h() &&
             outcome->y() + outcome->h() == window.h(),
         "the status strip stays under the scrolling content, at the window's bottom");
  const auto lists_show_three_rows = [&](const char *message) {
    const auto three_rows = [](Fl_Widget *list) {
      if (list == nullptr) return false;
      int lw = 0, lh = 0;
      list->measure_label(lw, lh);
      return list->h() >= 3 * lh;
    };
    expect(three_rows(Access::cooldowns(app)) && three_rows(Access::items(app)), message);
  };
  lists_show_three_rows("cooldown and panel lists each show at least three rows at wide size");
  // Every drawn label: a field's caption box, or the label FLTK draws outside
  // the widget. None may be cut off or touch another control or label.
  const auto label_rects_clear = [&](const char *message) {
    struct Entry {
      Fl_Widget *widget;
      std::optional<Rect> label;
      Rect rect;
    };
    std::vector<Entry> entries;
    bool clear = true;
    const std::function<void(Fl_Widget *)> walk = [&](Fl_Widget *widget) {
      if (widget == nullptr || !widget->visible_r() || widget == &content->scrollbar ||
          widget == &content->hscrollbar)
        return;
      const bool list = dynamic_cast<Fl_Browser_ *>(widget) != nullptr;
      auto *sub = list ? nullptr : widget->as_group();
      if (sub != nullptr)
        for (int i = 0; i < sub->children(); ++i) walk(sub->child(i));
      const Rect rect{widget->x(), widget->y(), widget->w(), widget->h()};
      std::optional<Rect> drawn;
      if (const auto *caption = dynamic_cast<editor::kit::RowLabel *>(widget)) {
        const int text = editor::kit::text_width(caption->label());
        if (text > rect.w) {
          clear = false;
          std::fprintf(stderr, "caption cut off: \"%s\" needs %d, has %d\n", caption->label(), text,
                       rect.w);
        }
        entries.push_back(Entry{widget, rect, rect});
        return;
      }
      const int align = widget->align();
      if (widget->label() != nullptr && *widget->label() != '\0' &&
          widget->labeltype() != FL_NO_LABEL && (align & FL_ALIGN_INSIDE) == 0) {
        int lw = (align & FL_ALIGN_WRAP) ? widget->w() : 0, lh = 0;
        widget->measure_label(lw, lh);
        if ((align & FL_ALIGN_TOP) != 0 && (align & FL_ALIGN_LEFT) != 0)
          drawn = Rect{widget->x(), widget->y() - lh, lw, lh};
        else if ((align & FL_ALIGN_LEFT) != 0)
          drawn = Rect{widget->x() - lw - Fl::box_dw(widget->box()),
                       widget->y() + std::max(0, (widget->h() - lh) / 2), lw, lh};
      }
      if (sub == nullptr || drawn) entries.push_back(Entry{widget, drawn, rect});
    };
    for (int i = 0; i < content->children(); ++i) walk(content->child(i));
    const auto related = [](Fl_Widget *a, Fl_Widget *b) {
      for (Fl_Widget *p = b; p != nullptr; p = p->parent())
        if (p == a) return true;
      for (Fl_Widget *p = a; p != nullptr; p = p->parent())
        if (p == b) return true;
      return false;
    };
    for (const auto &entry : entries) {
      if (!clear) break;
      if (!entry.label) continue;
      for (const auto &other : entries) {
        if (&other == &entry || related(entry.widget, other.widget)) continue;
        if (rects_overlap(*entry.label, other.rect) ||
            (other.label && rects_overlap(*entry.label, *other.label))) {
          clear = false;
          std::fprintf(stderr, "label overlap: \"%s\" label rect %d,%d %dx%d vs \"%s\"\n",
                       entry.widget->label(), entry.label->x, entry.label->y, entry.label->w,
                       entry.label->h, other.widget->label() ? other.widget->label() : "");
          break;
        }
      }
    }
    expect(clear, message);
  };
  label_rects_clear("no visible label overlaps another widget or label at wide size");
  {
    using editor::kit::Metric;
    using editor::kit::metric;
    using editor::kit::scaled;
    const int opening = editor::main_three_slot_width(
        metric(Metric::margin), metric(Metric::sidebar_max), metric(Metric::gap_main),
        scaled(editor::main_opening_slot_width));
    // Exercise a 1080p client synchronously, before a smaller test desktop
    // can clamp the window. Leave room for decorations and the taskbar.
    window.size(opening, 1000);
    expect(editor::layout_main_window(app) <= content->h(),
           "the full advanced layout fits a standard desktop without scrolling");
    expect(Access::name(app)->y() == Access::profile_id(app)->y() &&
               Access::application(app)->w() >= scaled(360) &&
               Access::application(app)->w() <= metric(Metric::field_cap),
           "identity shares one row and Application has room independent of its buttons");
    expect(Access::duration(app)->y() == Access::active_duration(app)->y() &&
               Access::retrigger(app)->y() == Access::recovery(app)->y(),
           "timing values and choices share rows when their labels and values fit");
    auto *fill = Access::fill(app);
    auto *background = Access::background(app);
    auto *border = Access::border(app);
    auto *text = Access::text_color(app);
    for (auto *field : {fill, background, border, text})
      expect(field->visible_r() && !field->readonly() &&
                 field->w() >= metric(Metric::color_hex_width),
             "each colour keeps a visible editable hex field");
    expect(fill->y() == background->y() && border->y() == text->y() && fill->x() == border->x() &&
               background->x() == text->x() && background->x() > fill->x() &&
               border->y() == fill->y() + metric(Metric::row_pitch),
           "the four colour edits form two ordered pairs");
    expect(Access::panels(app)->h() >= 2 * metric(Metric::list_row) &&
               Access::panels(app)->h() < 3 * metric(Metric::list_row) &&
               bindings->h() <= 4 * metric(Metric::list_row) + 2 * metric(Metric::outline),
           "short secondary lists keep usable rows without crowding adjacent actions");
    label_rects_clear("advanced pairs leave every label clear at the opening width");
  }
  window.size(editor::kit::scaled(1200), editor::kit::scaled(800));
  Fl::check();
  auto *code = Access::key_code(app);
  expect(code && code->visible_r() && code->w() >= editor::kit::scaled(editor::binding_field_floor),
         "advanced scan code stays readable beside or above Add key");
  // The user's own resize is kept; the next change of view fits the window.
  app.fit_main();
  Fl::check();
  const int viewport_h = content->h();
  const int margin = editor::kit::metric(editor::kit::Metric::margin);
  int laid_bottom = 0;
  for (int index = 0; index < content->children(); ++index) {
    const Fl_Widget *child = content->child(index);
    if (!child->visible() || child == &content->scrollbar || child == &content->hscrollbar)
      continue;
    laid_bottom =
        std::max(laid_bottom, child->y() + child->h() - (content->y() - content->yposition()));
  }
  expect(content->xposition() >= 0 && content->yposition() >= 0,
         "relayout leaves the scroll positions non-negative");
  {
    // The scroll origin marker is the first child, as tall as the content on
    // every layout, and never a label or accessible element.
    const Fl_Widget *marker = content->children() > 0 ? content->child(0) : nullptr;
    expect(marker != nullptr && marker->w() == 1 &&
               marker->h() == std::max(content->h(), editor::layout_main_window(app)) &&
               marker->box() == FL_NO_BOX &&
               (marker->label() == nullptr || *marker->label() == '\0') &&
               marker->x() == content->x() - content->xposition() &&
               marker->y() == content->y() - content->yposition(),
           "the scroll origin marker sits at the content origin after relayout");
    for (Fl_Hold_Browser *list : {Access::profiles(app), Access::items(app)})
      expect(list != nullptr && list->has_scrollbar() == Fl_Browser_::VERTICAL,
             "sidebar lists never show a horizontal scrollbar");
  }
  if (content->yposition() == 0)
    expect(Access::profiles(app)->y() ==
               content->y() + margin + editor::kit::metric(editor::kit::Metric::heading_pitch),
           "with no scroll offset the profile list starts one heading under the top margin");
  {
    // N11: the scrolling fallback is allowed only when the work area itself
    // cannot hold the laid content; otherwise the window must have grown.
    int work_x = 0, work_y = 0, work_w = 0, work_h = 0;
    Fl::screen_work_area(work_x, work_y, work_w, work_h, window.screen_num());
    const int decorations = std::max(0, window.decorated_h() - window.h());
    // The menu bar, the status strip and its notices stay outside the content.
    const int room = work_h - decorations - (window.h() - content->h());
    if (!expect(laid_bottom <= viewport_h || laid_bottom > room,
                "the editor scrolls only when the work area cannot fit its content"))
      std::fprintf(stderr, "content %d, viewport %d, room %d\n", laid_bottom, viewport_h, room);
  }
  {
    auto *last = Access::show_text(app);
    const int strip_y = outcome->y();
    if (laid_bottom > viewport_h)
      content->scroll_to(content->xposition(), laid_bottom + margin - viewport_h);
    else
      content->position(0, 0);
    Fl::check();
    const int inner_bottom =
        content->y() + content->h() - (content->hscrollbar.visible() ? content->hscrollbar.h() : 0);
    expect(last->visible_r() && last->y() >= content->y() && last->y() + last->h() <= inner_bottom,
           "Show bar text is in view at 1200x800, after scrolling when the screen is short");
    expect(outcome->y() == strip_y, "scrolling never moves the status strip");
  }
  window.size(editor::kit::metric(editor::kit::Metric::preview_from) - editor::kit::scaled(50),
              editor::kit::scaled(800));
  Fl::check();
  expect(Access::preview(app) == nullptr || !Access::preview(app)->visible_r(),
         "the preview hides at 900 px wide");
  editor::EditorAppTestAccess::show_page(app, Access::panel_tab(app));
  Fl_Widget *position_button = Access::position_button(app);
  auto *panel_group = Access::panel_tab(app);
  expect(
      position_button != nullptr && position_button->visible_r() &&
          panel_group->contains(position_button) && abs_x(position_button) >= abs_x(panel_group) &&
          abs_y(position_button) >= abs_y(panel_group) &&
          abs_x(position_button) + position_button->w() <= abs_x(panel_group) + panel_group->w() &&
          abs_y(position_button) + position_button->h() <= abs_y(panel_group) + panel_group->h(),
      "Position on window stays inside the panel group at 900 px wide");
  lists_show_three_rows("cooldown and panel lists each show at least three rows at 900 px wide");
  label_rects_clear("no visible label overlaps another widget or label at 900 px wide");
  for (const int width : {880, 1000, 1100, 1200}) {
    window.size(editor::kit::scaled(width), editor::kit::scaled(650));
    Fl::check();
    expect_options_fit(*Access::recovery(app));
    expect_options_fit(*Access::retrigger(app));
    auto *daemon = Access::daemon_status(app);
    expect(outcome->x() == 0 && outcome->x() + outcome->w() == daemon->x() &&
               daemon->x() + daemon->w() == window.w() && daemon->y() == outcome->y() &&
               daemon->h() == outcome->h(),
           "the two halves of the status strip share one row across the window");
  }
  {
    // A module fault is a notice over the strip. It takes its height from the
    // content while it lasts and gives it back when it ends.
    auto *modules = Access::module_status(app);
    auto &pane = Access::status_pane(app);
    const auto chrome = [&] { return window.h() - content->h(); };
    pane.set_modules(editor::StatusKind::none, "");
    Fl::check();
    const int free_chrome = chrome();
    expect(!modules->visible(), "healthy modules show no notice");
    pane.set_modules(editor::StatusKind::failure, "Visual capture stopped.\nAudio is unavailable.");
    Fl::check();
    expect(modules->visible_r() && modules->y() >= content->y() + content->h() &&
               modules->y() + modules->h() <= outcome->y() && chrome() > free_chrome,
           "a module fault shows between the content and the status strip");
    pane.set_modules(editor::StatusKind::none, "");
    Fl::check();
    expect(!modules->visible() && chrome() == free_chrome,
           "an ended module fault gives its room back to the content");
  }
  window.hide();
}

// F3: the cooldown list ends on the preview's bottom line with its buttons
// and the Remove reason beside it; the wide preview holds twice the Actual
// size strip.
void list_reason_and_wide_strip() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  using Access = editor::EditorAppTestAccess;
  auto &window = Access::window(app);
  {
    int work_x = 0, work_y = 0, work_w = 0, work_h = 0;
    Fl::screen_work_area(work_x, work_y, work_w, work_h, window.screen_num());
    const int want_h = std::max(editor::kit::scaled(800),
                                layout_main_window(app) + window.h() - Access::content(app)->h());
    const int frame_h = std::max(0, window.decorated_h() - window.h());
    const int lo = std::min(want_h, work_h - frame_h);
    const int hi = std::min(want_h, work_h);
    expect(window.h() >= lo && window.h() <= hi,
           "default launch height is the compact layout height (work-area-capped)");
  }
  layerc::core::Panel one_bar;
  one_bar.style = layerc::core::PanelStyle::bar;
  const int strip_h = layerc::core::panel_geometry(one_bar, 1).size.height +
                      editor::kit::metric(editor::kit::Metric::profile_row) +
                      editor::kit::metric(editor::kit::Metric::gap_dialog);
  {
    const int vw = window.w();
    const int margin = editor::kit::metric(editor::kit::Metric::margin);
    const int gap_main = editor::kit::metric(editor::kit::Metric::gap_main);
    const int sidebar_w = std::clamp(vw / 5, editor::kit::metric(editor::kit::Metric::sidebar_min),
                                     editor::kit::metric(editor::kit::Metric::sidebar_max));
    const int detail_left = margin + sidebar_w + gap_main;
    const int slot_w3 = editor::main_slot_width(vw, margin, detail_left, gap_main);
    const bool wide = editor::main_layout_wide(
        vw, slot_w3, editor::kit::metric(editor::kit::Metric::preview_from),
        editor::kit::metric(editor::kit::Metric::slot_min));
    if (wide)
      expect(Access::preview_strip_height(app) == strip_h,
             "the compact wide launch shows the Actual size strip");
  }
  window.size(editor::kit::scaled(1500), editor::kit::scaled(800));
  Fl::check();
  // Compare the settled application layout, not a transient native resize
  // against a later automatic work-area refit during the confirmation.
  app.relayout_main();
  Fl::check();
  auto *reason = Access::remove_cooldown_reason(app);
  auto *list = Access::cooldowns(app);
  auto *remove = Access::remove_cooldown(app);
  auto *preview = Access::preview(app);
  const auto list_meets_preview = [&] {
    return list->y() + list->h() == preview->y() + preview->h();
  };
  const auto reason_beside_list = [&] {
    return reason->visible() && reason->x() == remove->x() &&
           reason->x() >= list->x() + list->w() && reason->y() >= remove->y() + remove->h() &&
           reason->y() + reason->h() <= list->y() + list->h();
  };
  if (!expect(reason && list && remove && preview && reason->visible(),
              "one cooldown shows the Remove reason"))
    return;
  expect(Access::preview_strip_height(app) == strip_h,
         "the Actual size strip matches the default one-bar geometry");
  expect(list_meets_preview() && reason_beside_list(),
         "the cooldown list ends with the preview and the reason sits under Remove");
  app.command(editor::EditorCommand::add_cooldown);
  Fl::check();
  expect(!reason->visible() && list_meets_preview(),
         "two cooldowns need no reason and leave the list on the preview's line");
  // A successful autosave advances the generation pinned by Remove. Settle
  // the add before confirming so this geometry test has an unchanged target.
  expect(app.flush_autosave(), "the added cooldown is saved before removal");
  {
    Answer remove_answer("Remove");
    remove->do_callback();
    Fl::check();
    expect(remove_answer.delivered(), "removing the added cooldown asks for confirmation");
  }
  expect(app.session.document().profile().cooldowns.size() == 1 && list_meets_preview() &&
             reason_beside_list(),
         "the reason returns under Remove at one cooldown");
  expect(preview && preview->visible_r() && preview->h() >= 2 * strip_h,
         "the wide preview holds twice the Actual size strip");
  auto *position = Access::position_button(app);
  expect(position && position->visible_r(), "position controls stay visible in the wide layout");
  window.hide();
}

namespace {
using Access = editor::EditorAppTestAccess;
using editor::kit::Metric;
using editor::kit::metric;
using editor::kit::scaled;

struct Bounds {
  int x{}, y{}, w{}, h{};
  bool operator==(const Bounds &) const = default;
};
std::ostream &operator<<(std::ostream &out, const Bounds &bounds) {
  return out << bounds.x << ',' << bounds.y << ' ' << bounds.w << 'x' << bounds.h;
}

// The shown main window on one stored profile, starting with advanced settings
// off unless a test asks for them. Linux keeps that choice for the whole process, so it is put back.
struct MainWindow {
  using Change = std::function<void(core::GameProfile &)>;
  explicit MainWindow(const Change &change = {}, const bool advanced = false)
      : stored(store(fixture, change)) {
    (void)editor::save_editor_advanced_view(advanced);
    show(app);
    expect(stored && app.session.has_document() && !app.session.is_draft(),
           "the stored profile opens");
    content = Access::content(app);
    (void)settle();
  }
  ~MainWindow() {
    window.hide();
    (void)editor::save_editor_advanced_view(false);
  }
  MainWindow(const MainWindow &) = delete;
  MainWindow &operator=(const MainWindow &) = delete;

  // Runs the event loop until nothing is left to paint.
  bool settle() {
    Fl::check();
    for (int spin = 0; spin < 200 && window.damage() != 0; ++spin) Fl::wait(0.01);
    return window.damage() == 0;
  }
  // What the menu bar, the status strip and its notices take.
  [[nodiscard]] int chrome() const { return window.h() - content->h(); }
  // The window height that shows all the content.
  [[nodiscard]] int full_height() {
    const int needed = editor::layout_main_window(app);
    return chrome() + needed;
  }
  // The tallest client area the work area holds.
  [[nodiscard]] int room() const {
    int x = 0, y = 0, w = 0, h = 0;
    Fl::screen_work_area(x, y, w, h, window.screen_num());
    return h - std::max(0, window.decorated_h() - window.h());
  }
  // The bounds once the window system has answered.
  [[nodiscard]] Bounds bounds() {
    for (int pass = 0; pass < 5; ++pass) Fl::wait(0.01);
    (void)settle();
    return {window.x(), window.y(), window.w(), window.h()};
  }
  // Leaves no spare height and puts the window into the corner of the work area
  // where growing must move it, as a user would.
  Bounds to_corner() {
    int x = 0, y = 0, w = 0, h = 0;
    Fl::screen_work_area(x, y, w, h, window.screen_num());
    const int side = std::max(0, window.decorated_w() - window.w()) / 2;
    const int height =
        std::min(room(), std::max(full_height(), scaled(editor::main_client_min_height)));
    window.resize(x + w - side - window.w(), y + h - side - height, window.w(), height);
    return bounds();
  }
  // Makes the window too short for its content, as a user would. The simple
  // view can fit the shortest window; the advanced view does not.
  [[nodiscard]] bool shorten() {
    app.set_advanced_shown(true);
    const int least = scaled(editor::main_client_min_height);
    window.size(window.w(), std::max(least, std::min(window.h(), full_height()) - scaled(60)));
    (void)settle();
    if (content->h() < editor::layout_main_window(app)) return true;
    std::cout << "Not applicable: the shortest main window shows all its content\n";
    return false;
  }

  // EditorApp reads the store when it is constructed.
  static bool store(const Fixture &fixture, const Change &change) {
    auto profile = editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
    if (change) change(profile);
    return platform::write_profile_file(fixture.path, core::serialize_profile_json(profile)).ok();
  }

  Fixture fixture;
  bool stored;
  editor::EditorApp app;
  editor::EditorWindow &window{Access::window(app)};
  Fl_Scroll *content{};
};

void type(Fl_Input &field, const char *text) {
  field.value(text);
  field.do_callback();
}

int error_height(const Fl_Input *field) {
  const auto *number = dynamic_cast<const editor::kit::NumberField *>(field);
  return number ? number->error_height() : 0;
}

void press(Fl_Window &window, const char letter, const int modifiers) {
  const int old_event = Fl::e_number, old_key = Fl::e_keysym, original = Fl::e_original_keysym,
            state = Fl::e_state, length = Fl::e_length;
  char *const text = Fl::e_text;
  // FLTK swaps the letter's case in place for its second try.
  char typed[]{letter, '\0'};
  Fl::e_keysym = Fl::e_original_keysym =
      letter >= 'A' && letter <= 'Z' ? letter - 'A' + 'a' : letter;
  Fl::e_state = modifiers;
  Fl::e_text = typed;
  Fl::e_length = 1;
#ifndef _WIN32
  fl_xevent = nullptr;
#endif
  (void)Fl::handle(FL_KEYBOARD, &window);
  Fl::e_number = old_event;
  Fl::e_keysym = old_key;
  Fl::e_original_keysym = original;
  Fl::e_state = state;
  Fl::e_length = length;
  Fl::e_text = text;
}

// Counts the paints that reach its own place. FLTK also flags full damage for
// a clipped region, so the window's damage bits alone do not prove a repaint.
class PaintProbe final : public Fl_Box {
public:
  using Fl_Box::Fl_Box;
  int painted{};

private:
  void draw() override {
    if (fl_not_clipped(x(), y(), w(), h())) ++painted;
  }
};
} // namespace

void strip_tooltip_follows_the_message() {
  using editor::StatusKind;
  MainWindow main;
  auto *strip = Access::status(main.app);
  const auto tip = [&] { return std::string(strip->tooltip() ? strip->tooltip() : ""); };
  main.app.report(StatusKind::information, "First message");
  Fl::belowmouse(nullptr);
  Fl_Tooltip::current(strip);
  if (!expect(Fl_Tooltip::current() == strip, "the strip's tooltip can be the current one")) return;
  main.app.report(StatusKind::information, "Second message");
  expect(Fl_Tooltip::current() == nullptr && tip() == "Second message",
         "a new message drops the tooltip that still points at the old text");
  Fl_Tooltip::current(strip);
  main.app.report(StatusKind::information, "Second message");
  expect(Fl_Tooltip::current() == strip && tip() == "Second message",
         "the same message again leaves the tooltip and its text alone");
  main.app.report(StatusKind::information, "C:\\Users\\me@corp");
  expect(tip() == "C:\\Users\\me@@corp" && std::string_view(strip->value()) == "C:\\Users\\me@corp",
         "the tooltip escapes '@' for FLTK while the value keeps the message as it is");
  Fl_Tooltip::current(nullptr);
}

void tooltips_survive_a_new_reason() {
  MainWindow main;
  auto &button = *Access::advanced_button(main.app);
  editor::accessibility::describe_with_tooltip(button, "First reason");
  const char *const shown = button.tooltip();
  Fl_Tooltip::current(&button);
  if (!expect(Fl_Tooltip::current() == &button, "the button's tooltip can be the current one"))
    return;
  editor::accessibility::describe_with_tooltip(button, "First reason");
  expect(button.tooltip() == shown && Fl_Tooltip::current() == &button,
         "the same reason again keeps the text the open tooltip points at");
  editor::accessibility::describe_with_tooltip(button, "Second reason");
  expect(Fl_Tooltip::current() == nullptr && std::string_view(button.tooltip()) == "Second reason",
         "a new reason drops the tooltip that still points at the old text");
}

void saving_keeps_the_caret_in_a_position_field() {
  MainWindow main;
  main.app.set_advanced_shown(true);
  auto *x = Access::anchor_x(main.app);
  if (!expect(x->take_focus() && Fl::focus() == x, "X takes the focus")) return;
  type(*x, "0.2");
  x->insert_position(3);
  main.app.command(editor::EditorCommand::save);
  expect(std::string_view(x->value()) == "0.2" && x->insert_position() == 3,
         "saving while typing leaves the caret behind the typed digits");
}

void standing_warning_shows_above_the_strip() {
  MainWindow main;
  const std::string warning = "Capture exclusion fixture warning.";
  const std::string outcome = "Could not save the fixture.";
  auto *strip = Access::status(main.app);
  auto *notice = Access::standing_warning(main.app);
  const int free_chrome = main.chrome();
  // Without an accessibility bridge its own notice stays between the two.
  const int free_gap = strip->y() - main.content->y() - main.content->h();
  expect(!notice->visible(), "no notice shows without a standing warning");
  main.app.set_capture_exclusion_warning(warning);
  main.app.report(editor::StatusKind::failure, outcome);
  (void)main.settle();
  const std::string value = strip->value();
  expect(value.find(warning) != std::string::npos && value.find(outcome) != std::string::npos &&
             Access::status_kind(main.app) == editor::StatusKind::failure,
         "the strip's value holds the warning and the failure, and counts as a failure");
  expect(notice->visible_r() && notice->label() && warning == notice->label() && notice->w() > 0 &&
             notice->h() >= editor::kit::wrapped_height(notice->label(), notice->w()),
         "the notice shows the whole warning");
  expect(notice->x() >= 0 && notice->x() + notice->w() <= main.window.w() &&
             notice->y() >= main.content->y() + main.content->h() &&
             notice->y() + notice->h() <= strip->y(),
         "the notice lies inside the window, between the content and the strip");
  main.app.set_capture_exclusion_warning({});
  (void)main.settle();
  expect(!notice->visible() && main.chrome() == free_chrome &&
             strip->y() - main.content->y() - main.content->h() == free_gap &&
             outcome == strip->value(),
         "an ended warning hides its notice and gives the content its height back");
}

void relayout_repaints_the_whole_window() {
  MainWindow main;
  const int full = main.full_height() + scaled(100);
  if (full > main.room()) {
    std::cout << "Not applicable: the work area has no room for a window taller than its content\n";
    return;
  }
  main.window.size(main.window.w(), full);
  // In the empty margin at the window's left edge, which no control repaints.
  const int size = std::max(1, metric(Metric::margin) / 4);
  auto *probe = new PaintProbe(size, main.content->y() + main.content->h() / 2, size, size);
  main.window.add(probe);
  if (!expect(main.settle(), "the window finishes painting")) return;
  probe->painted = 0;
  main.app.relayout_main();
  expect((main.window.damage() & FL_DAMAGE_ALL) != 0, "a relayout marks the whole window");
  (void)main.settle();
  expect(probe->painted > 0, "a relayout repaints even the margin that no control covers");

  // Learn where the notice goes, then watch the margin beside it.
  const std::string warning = "Capture exclusion fixture warning.";
  main.app.set_capture_exclusion_warning(warning);
  const auto *notice = Access::standing_warning(main.app);
  probe->position(size, notice->y() + (notice->h() - size) / 2);
  main.app.set_capture_exclusion_warning({});
  if (!expect(main.settle(), "the window finishes painting without the warning")) return;
  const int height = main.window.h();
  probe->painted = 0;
  main.app.set_capture_exclusion_warning(warning);
  expect((main.window.damage() & FL_DAMAGE_ALL) != 0 && main.window.h() == height,
         "a warning in a window with room to spare marks the whole window without growing it");
  (void)main.settle();
  expect(probe->painted > 0, "the space the content gave up to the warning is repainted");
}

void field_errors_keep_a_shortened_window() {
  MainWindow main;
  if (!main.shorten()) return;
  const int width = main.window.w(), height = main.window.h();
  auto *duration = Access::duration(main.app);
  type(*duration, "");
  (void)main.settle();
  expect(error_height(duration) > 0, "an empty duration shows its error line");
  expect(main.window.w() == width && main.window.h() == height,
         "an error does not resize a window the user made too short");
}

void field_errors_never_start_scrolling() {
  MainWindow main;
  const int full = std::max(main.full_height(), scaled(editor::main_client_min_height));
  if (full + scaled(60) > main.room()) {
    std::cout << "Not applicable: the work area is too short for all the content and an error\n";
    return;
  }
  main.window.size(main.window.w(), full);
  (void)main.settle();
  const auto shows_all = [&] {
    return main.content->yposition() == 0 && !main.content->scrollbar.visible();
  };
  if (!expect(shows_all(), "a window of the content's height does not scroll")) return;
  auto *duration = Access::duration(main.app);
  type(*duration, "");
  (void)main.settle();
  expect(error_height(duration) > 0 && shows_all(),
         "a window that showed all its content still does when an error appears");
  expect(main.window.h() >= full && main.window.h() <= main.room(),
         "the window grows only as far as the work area allows");
}

void show_advanced_grows_a_shortened_window() {
  MainWindow main;
  main.window.size(main.window.w(), scaled(editor::main_client_min_height));
  (void)main.settle();
  const int before = main.window.h();
  if (before >= main.room()) {
    std::cout << "Not applicable: the work area leaves the window no room to grow\n";
    return;
  }
  main.app.set_advanced_shown(true);
  const int grown = main.window.h();
  expect(grown > before && grown >= std::min(main.room(), main.full_height()) &&
             grown <= main.room(),
         "showing advanced settings grows a shortened window, up to the work area");
}

void hiding_advanced_gives_the_height_back() {
  MainWindow main;
  const Bounds first = main.to_corner();
  for (int round = 1; round <= 2; ++round) {
    main.app.set_advanced_shown(true);
    const Bounds grown = main.bounds();
    if (grown.h <= first.h) {
      std::cout << "Not applicable: the work area leaves advanced settings no more height\n";
      return;
    }
    expect(grown.y < first.y, "a window that grows at the bottom of the screen moves up");
    main.app.set_advanced_shown(false);
    const Bounds after = main.bounds();
    if (!expect(after == first, "hiding advanced settings puts the window back"))
      std::cerr << "round " << round << ": " << first << " became " << after << '\n';
  }
}

void hiding_advanced_keeps_what_the_user_changed() {
  {
    MainWindow main;
    const Bounds first = main.to_corner();
    main.app.set_advanced_shown(true);
    const Bounds grown = main.bounds();
    if (grown.h <= first.h) {
      std::cout << "Not applicable: the work area leaves advanced settings no more height\n";
      return;
    }
    main.window.position(grown.x - scaled(30), grown.y);
    const Bounds moved = main.bounds();
    main.app.set_advanced_shown(false);
    const Bounds after = main.bounds();
    if (!expect(after == Bounds{moved.x, moved.y, first.w, first.h},
                "a window the user only moved shrinks where it is"))
      std::cerr << moved << " became " << after << '\n';
  }
  MainWindow main;
  const Bounds first = main.to_corner();
  main.app.set_advanced_shown(true);
  const Bounds grown = main.bounds();
  // Taller where the screen has room for it, else a little shorter.
  const int change = grown.h + scaled(20) <= main.room() ? scaled(20) : -scaled(10);
  if (grown.h + change <= first.h) {
    std::cout << "Not applicable: advanced settings add too little height to change\n";
    return;
  }
  main.window.size(grown.w, grown.h + change);
  const Bounds sized = main.bounds();
  main.app.set_advanced_shown(false);
  const Bounds after = main.bounds();
  if (!expect(after == sized, "a height the user chose stays when advanced settings hide"))
    std::cerr << sized << " became " << after << '\n';
}

void restored_window_fits_what_changed_while_maximized() {
  for (const bool opened_maximized : {false, true}) {
    MainWindow main;
    const Bounds first = main.bounds();
    main.window.size(first.w, first.h + scaled(20));
    const Bounds chosen = main.bounds();
    // As the start does with a stored place.
    if (opened_maximized) main.app.keep_window_place();
    main.window.maximize();
    (void)main.bounds();
    if (!main.window.maximize_active()) {
      std::cout << "Not applicable: nothing here maximizes windows\n";
      return;
    }
    main.app.set_advanced_shown(true);
    main.window.un_maximize();
    const Bounds restored = main.bounds();
    const int needed = std::min(main.room(), main.full_height());
    if (needed <= chosen.h) {
      std::cout << "Not applicable: the work area leaves advanced settings no more height\n";
      return;
    }
    if (!expect(restored.h >= needed,
                "a restored window shows what was added while it was maximized"))
      std::cerr << (opened_maximized ? "opened maximized: " : "maximized later: ") << chosen
                << " became " << restored << ", needs " << needed << '\n';
    main.app.set_advanced_shown(false);
    const Bounds after = main.bounds();
    if (!expect(after.h == chosen.h, "the height chosen before maximizing comes back"))
      std::cerr << (opened_maximized ? "opened maximized: " : "maximized later: ") << chosen
                << " became " << after << '\n';
  }
}

// A minimized start lays the content out before the stored place is known. That
// is no change to it: a height the user stored shorter must not grow.
void stored_short_window_stays_short_after_a_minimized_start() {
  MainWindow main;
  if (!main.shorten()) return;
  const Bounds stored = main.bounds();
  main.window.iconize();
  if (main.window.visible()) {
    std::cout << "Not applicable: nothing here minimizes windows\n";
    return;
  }
  main.app.fit_main();
  main.app.keep_window_place();
  main.window.show();
  const Bounds restored = main.bounds();
  if (!expect(main.window.visible() && restored.h == stored.h,
              "a stored short window stays short after a minimized start"))
    std::cerr << stored << " became " << restored << '\n';
}

void saved_advanced_view_opens_over_the_first_height() {
  Bounds basic;
  {
    MainWindow main;
    basic = main.bounds();
  }
  MainWindow main({}, true);
  if (!expect(main.app.advanced_shown(), "the window opens with advanced settings")) return;
  const Bounds advanced = main.bounds();
  if (advanced.h <= basic.h) {
    std::cout << "Not applicable: both views open at the same height on this screen\n";
    return;
  }
  main.app.set_advanced_shown(false);
  const Bounds after = main.bounds();
  if (!expect(after.w == basic.w && after.h == basic.h,
              "hiding saved advanced settings gives the size the basic view opens at"))
    std::cerr << basic << " expected, not " << after << '\n';
}

namespace {
struct TextSizeRestore {
  ~TextSizeRestore() { editor::kit::apply_text_scale(percent); }
  int percent{editor::current_editor_text_scale()};
};
} // namespace

void text_size_cycles_return_the_window() {
  MainWindow main;
  const TextSizeRestore restore;
  const auto at = [&](const int percent) {
    editor::kit::apply_text_scale(percent);
    return main.bounds();
  };
  const auto pixels = [&](const int units) {
    return static_cast<float>(units) * Fl::screen_scale(main.window.screen_num());
  };
  (void)at(100);
  const Bounds first = main.to_corner();
  const float first_left = pixels(first.x);
  int work_x = 0, work_y = 0, work_w = 0, work_h = 0;
  Fl::screen_work_area(work_x, work_y, work_w, work_h, main.window.screen_num());
  // A window as wide as the screen has no other place to be.
  const bool roomy = first.x >= work_x + scaled(60);
  const auto returned = [&](const char *what) {
    const Bounds after = main.bounds();
    if (!expect(after == first, what)) std::cerr << first << " became " << after << '\n';
  };
  for (int round = 1; round <= 2; ++round) {
    (void)at(115);
    const Bounds large = at(130);
    expect(!roomy || pixels(large.x) < first_left,
           "larger text moves the window back onto the screen");
    (void)at(100);
    returned("the first text size puts the window back");
  }
  main.app.set_advanced_shown(true);
  (void)at(130);
  main.app.set_advanced_shown(false);
  (void)at(100);
  returned("so does it when advanced settings were shown meanwhile");

  // The window limited by larger text stays on the screen when settings show.
  (void)at(130);
  main.app.set_advanced_shown(true);
  const Bounds limited = main.bounds();
  expect(limited.h <= main.room(), "advanced settings at larger text keep to the work area");
  main.app.set_advanced_shown(false);
  (void)at(100);
  returned("hiding them at larger text changes nothing either");

  if (!roomy) {
    std::cout << "Not applicable: the window is too wide for this screen to be moved\n";
    return;
  }
  const Bounds large = at(130);
  main.window.position(large.x + scaled(20), large.y);
  const Bounds moved = main.bounds();
  const float left = pixels(moved.x), top = pixels(moved.y);
  (void)at(100);
  expect(std::abs(pixels(main.window.x()) - left) <= 2.0F &&
             std::abs(pixels(main.window.y()) - top) <= 2.0F,
         "a window the user moved at the larger text size stays there");
}

void text_size_cycle_returns_the_shortcuts_window() {
  MainWindow main;
  const TextSizeRestore restore;
  editor::kit::apply_text_scale(100);
  (void)main.bounds();
  Answer ok("OK", [&] {
    auto *dialog = Fl::modal();
    const auto height_at = [&](const int percent) {
      editor::kit::apply_text_scale(percent);
      (void)main.bounds();
      return dialog->h();
    };
    const int first = dialog->h();
    if (height_at(130) >= first)
      std::cout << "Not applicable: the shortcuts fit this screen at 130 %\n";
    expect(height_at(100) == first,
           "the shortcuts window gets back the height larger text cost it");
  });
  editor::show_shortcuts_dialog(main.window);
  expect(ok.delivered(), "OK closes the shortcuts window");
}

void passing_messages_keep_the_minimum_width() {
  MainWindow main;
  auto &app = main.app;
  const int stacked = main.window.stacked_height();
  expect(stacked > 0, "the window knows how tall its stacked rows would be");
  type(*Access::fill(app), "#606060");
  type(*Access::background(app), "#5A5A5A");
  type(*Access::border(app), "#646464");
  type(*Access::text_color(app), "#707070");
  expect(Access::contrast_line(app)->visible() && main.window.stacked_height() == stacked,
         "a contrast warning leaves the stacked height alone");
  type(*Access::duration(app), "");
  expect(error_height(Access::duration(app)) > 0 && main.window.stacked_height() == stacked,
         "a field error leaves the stacked height alone");
  app.set_capture_exclusion_warning("Capture exclusion fixture warning.");
  expect(Access::standing_warning(app)->visible() && main.window.stacked_height() == stacked,
         "a standing warning leaves the stacked height alone");
}

void binding_field_shows_its_keys_whole() {
  MainWindow main;
  auto &app = main.app;
  auto *binding = Access::binding_output(app);
  auto *capture = Access::capture_key_button(app);
  constexpr core::InputToken key_e{core::InputDevice::keyboard, 0x12, 0};
  constexpr core::InputToken left_shift{core::InputDevice::keyboard, 0x2A, 0};
  constexpr core::InputToken left_ctrl{core::InputDevice::keyboard, 0x1D, 0};
  const auto bind = [&](const core::InputChord &chord) {
    const std::string cooldown = app.session.document().profile().cooldowns.front().id;
    expect(!app.session.edit([&](core::GameProfile &profile) {
      std::erase_if(profile.bindings,
                    [&](const auto &item) { return item.cooldown_id == cooldown; });
      profile.bindings.push_back({.cooldown_id = cooldown, .chord = chord});
      return std::optional<std::string>{};
    }),
           "the fixture's keys are stored");
    app.refresh();
    (void)main.settle();
  };
  const auto whole = [&] {
    return binding->w() >= editor::kit::field_text_width(*binding, binding->value());
  };
  const auto beside = [&] { return capture->y() == binding->y(); };

  // The narrowest window with three slots leaves the least room for the field.
  main.window.size(editor::kit::metric(editor::kit::Metric::preview_from), main.window.h());
  (void)main.settle();
  bind({{key_e}});
  const int stacked = main.window.stacked_height();
  expect(whole() && beside(), "a single key keeps Capture key on its row");
  bind({{left_shift, key_e}});
  expect(whole(), "Left Shift + E shows its last key in the narrowest three slots");
  bind({{left_ctrl, left_shift, key_e}});
  expect(whole() && capture->y() >= binding->y() + binding->h() &&
             capture->x() + capture->w() <= binding->x() + binding->w(),
         "a longer chord takes the row and moves Capture key under it");
  expect(main.window.stacked_height() == stacked, "the keys leave the minimum width alone");

  // Resizing decides again, and so do other keys.
  main.window.size(editor::main_opening_size().w, main.window.h());
  (void)main.settle();
  expect(whole() && beside(), "the opening width has room for the chord and Capture key");
  main.window.size(editor::kit::metric(editor::kit::Metric::preview_from), main.window.h());
  (void)main.settle();
  expect(whole() && !beside(), "narrowing the window moves Capture key down again");
  bind({{key_e}});
  expect(whole() && beside(), "a short key brings Capture key back beside it");
}

void hiding_the_bar_text_keeps_the_settings_row() {
  MainWindow main;
  auto &app = main.app;
  auto *show = Access::show_text(app);
  const auto set = [&](const int on) {
    show->value(on);
    app.field_changed(show);
    (void)main.settle();
  };
  type(*Access::fill(app), "#606060");
  type(*Access::background(app), "#5A5A5A");
  type(*Access::border(app), "#FFFFFF");
  type(*Access::text_color(app), "#707070");
  set(1);
  const int top = show->y(), height = main.window.h();
  expect(Access::contrast_line(app)->visible(), "faint text shows the contrast line");
  set(0);
  expect(!Access::contrast_line(app)->visible() && show->y() == top && main.window.h() == height,
         "hiding the text ends the warning and leaves Show text under the pointer");
  set(1);
  expect(Access::contrast_line(app)->visible() && show->y() == top && main.window.h() == height,
         "showing the text again leaves it there too");
}

void plain_letters_are_not_access_keys() {
  MainWindow main;
  const auto profile = [&]() -> const core::GameProfile & {
    return main.app.session.document().profile();
  };
  for (Fl_Widget *focus : {static_cast<Fl_Widget *>(Access::status(main.app)),
                           static_cast<Fl_Widget *>(Access::advanced_button(main.app))}) {
    // FLTK tries an unused letter again in the other case, so both cases of a
    // label's letter count: "Add coo&ldown" and "&Show text".
    for (const auto &[letter, modifiers] : {std::pair{'l', 0}, std::pair{'L', FL_SHIFT},
                                            std::pair{'s', 0}, std::pair{'S', FL_SHIFT}}) {
      if (!expect(focus->take_focus() && Fl::focus() == focus, "the control takes the focus"))
        return;
      const auto before = profile();
      press(main.window, letter, modifiers);
      expect(profile() == before,
             std::string("typing ") + letter + " outside a field runs no access key");
    }
    if (!expect(focus->take_focus() != 0, "the control takes the focus again")) return;
    const auto count = profile().cooldowns.size();
    press(main.window, 'l', FL_ALT);
    expect(profile().cooldowns.size() == count + 1, "Alt+L adds a cooldown");
  }
}

void hidden_controls_pass_the_focus_on() {
  {
    MainWindow main([](core::GameProfile &profile) {
      auto second = profile.panels.front();
      second.id = "second";
      second.name = "Second";
      profile.panels.push_back(std::move(second));
    });
    auto *remove = Access::remove_panel(main.app);
    if (!expect(remove->visible_r() && remove->take_focus() && Fl::focus() == remove,
                "two panels show Remove, which takes the focus"))
      return;
    Answer answer("Remove");
    main.app.command(editor::EditorCommand::delete_panel);
    Fl::check();
    // A display without a window manager may not hand the focus back itself
    // after the question.
    (void)Fl::handle(FL_FOCUS, &main.window);
    expect(answer.delivered() && main.app.session.document().profile().panels.size() == 1 &&
               !Access::panels(main.app)->visible_r() && !remove->visible_r(),
           "one panel left needs no panel rows");
    expect(Fl::focus() == Access::bar_width(main.app),
           "the focus goes from the hidden Remove button to the bar width");
  }
  MainWindow main;
  main.app.set_advanced_shown(true);
  auto *field = Access::window_class(main.app);
  if (!expect(field->take_focus() && Fl::focus() == field, "Window class takes the focus")) return;
  main.app.set_advanced_shown(false);
  expect(!field->visible_r() && Fl::focus() == Access::advanced_button(main.app),
         "the focus goes from a field that hides to Show advanced");
}

void refused_field_keeps_advanced_open() {
  MainWindow main;
  auto &app = main.app;
  app.set_advanced_shown(true);
  auto *fill = Access::fill(app);
  const std::string valid = fill->value();
  type(*fill, "zzz");
  app.set_advanced_shown(false);
  expect(app.advanced_shown() && fill->visible_r() &&
             Access::status_kind(app) == editor::StatusKind::failure &&
             std::string_view(Access::status(app)->value()).find("Fill") != std::string_view::npos,
         "a refused color keeps advanced settings open and the status names Fill");
  expect(std::string_view(Access::status(app)->value()).starts_with("Advanced settings stay open."),
         "the status says that the view did not change");
  type(*fill, valid.c_str());
  app.set_advanced_shown(false);
  expect(!app.advanced_shown() && !fill->visible_r(), "a valid color lets advanced settings close");
}

void missing_application_lets_advanced_close() {
  // A new profile takes no edit before it has an application.
  Fixture fixture;
  editor::EditorApp app;
  (void)editor::save_editor_advanced_view(false);
  show(app);
  app.set_advanced_shown(true);
  type(*Access::name(app), "Draft");
  expect(app.session.document().profile().name != "Draft",
         "a draft without an application does not take the edit");
  app.set_advanced_shown(false);
  expect(!app.advanced_shown(),
         "the missing application, always shown, lets advanced settings close");
  app.set_advanced_shown(true);
  type(*Access::fill(app), "zzz");
  app.set_advanced_shown(false);
  expect(app.advanced_shown(), "a refused color still keeps them open");
  if constexpr (editor::windows_editor_keys) {
    auto *id = Access::profile_id(app);
    type(*Access::fill(app), "#50BAC8");
    type(*id, "");
    app.set_advanced_shown(false);
    expect(app.advanced_shown(), "so does an empty Profile ID, which is refused first");
  }
  Access::window(app).hide();
  (void)editor::save_editor_advanced_view(false);
}

void main_captions_follow_the_labels_override() {
  if (editor::platform_contrast_palette()) {
    std::cout << "Not applicable: a desktop contrast theme sets the overrides aside\n";
    return;
  }
  MainWindow main;
  auto *profiles = Access::profiles(main.app);
  auto *preview = Access::preview(main.app);
  constexpr std::uint32_t ink = 0xE0C060;
  editor::EditorAppearance appearance;
  appearance.overrides[static_cast<std::size_t>(editor::EditorRole::label)].text = ink;
  editor::apply_editor_appearance(appearance, main.window, profiles, preview);
  const auto *caption = dynamic_cast<editor::kit::RowLabel *>(
      editor::accessibility::accessible_label(*Access::name(main.app)));
  expect(caption && editor::kit::rgb_of(caption->labelcolor()) == ink,
         "a field's caption takes the Labels text override");
  editor::apply_editor_appearance({}, main.window, profiles, preview);
}

void main_title_speaks_the_ampersand() {
  MainWindow main([](core::GameProfile &profile) { profile.name = "Tom & Jerry"; });
  expect(editor::a11y::name({Access::title(main.app), editor::a11y::TargetKind::widget}) ==
             "Tom & Jerry",
         "the title's spoken name keeps the ampersand of the profile name");
}

void sidebar_lists_stay_put_while_the_content_scrolls() {
  MainWindow main;
  if (!main.shorten()) return;
  auto *profiles = Access::profiles(main.app);
  auto *items = Access::items(main.app);
  const auto places = [&] {
    return std::array{profiles->y(), profiles->h(), items->y(), items->h()};
  };
  auto *reason = Access::item_reason(main.app);
  if (!expect(reason->visible(), "a panel with one item says why Remove is off")) return;
  const int items_y = items->y();
  reason->hide();
  (void)editor::layout_main_window(main.app);
  expect(items->y() == items_y, "a reason under the buttons does not move the items list");
  const auto before = places();
  expect(items->y() + items->h() < main.content->y() + main.content->h(),
         "both sidebar lists show without scrolling");
  // The settings lose rows, as they do for another kind of panel item.
  const int tall = editor::layout_main_window(main.app);
  Access::visual_group(main.app)->hide();
  const auto show_rows = [&](const bool shown) {
    for (Fl_Widget *group : std::initializer_list<Fl_Widget *>{
             Access::cooldown_fields_group(main.app), Access::binding_tab(main.app)}) {
      if (shown)
        group->show();
      else
        group->hide();
    }
  };
  show_rows(false);
  for (Fl_Widget *field : std::initializer_list<Fl_Widget *>{
           Access::fill(main.app), Access::layout(main.app), Access::style(main.app)})
    field->hide();
  const int shorter = editor::layout_main_window(main.app);
  expect(shorter < tall && places() == before,
         "shorter settings do not move the sidebar lists under the pointer");
  const int height = main.window.h();
  if (shorter > main.content->h()) {
    std::cout << "Not applicable: the shorter settings still need more than the window\n";
    return;
  }
  // Measuring the shorter settings noted that they fit, as a resize by the user
  // would. The editor only relayouts, so go back to content that does not fit.
  show_rows(true);
  if (editor::layout_main_window(main.app) <= main.content->h()) {
    std::cout << "Not applicable: the settings fit without the visual rows\n";
    return;
  }
  show_rows(false);
  main.app.relayout_main();
  show_rows(true);
  main.app.relayout_main();
  expect(main.window.h() == height && places() == before,
         "content that fitted for a moment does not let a shortened window grow");
}

void scrolling_to_the_end_keeps_the_margin() {
  MainWindow main;
  if (!main.shorten()) return;
  auto *scroll = dynamic_cast<editor::EditorScroll *>(main.content);
  if (!expect(scroll && scroll->scrollbar.visible(), "a too-short window scrolls")) return;
  scroll->scroll_to(scroll->xposition(), static_cast<int>(scroll->scrollbar.maximum()));
  (void)main.settle();
  const auto view = scroll->viewport();
  int lowest = 0, rightmost = 0;
  // The first child only marks the content's extent.
  for (int index = 1; index < scroll->children(); ++index) {
    const Fl_Widget *child = scroll->child(index);
    if (!child->visible() || child == &scroll->scrollbar || child == &scroll->hscrollbar) continue;
    lowest = std::max(lowest, child->y() + child->h());
    rightmost = std::max(rightmost, child->x() + child->w());
  }
  expect(view.y + view.height - lowest == metric(Metric::margin),
         "the end of the content keeps the bottom margin");
  if (scroll->hscrollbar.visible())
    std::cout << "Not applicable: a window this narrow scrolls sideways\n";
  else
    expect(scroll->scrollbar.x() - rightmost == metric(Metric::margin),
           "the content keeps its right margin beside the scroll bar: " +
               std::to_string(scroll->scrollbar.x() - rightmost));
  const int end = scroll->yposition();
  main.app.relayout_main();
  expect(end > 0 && scroll->yposition() == end, "a relayout at the end does not scroll");
  (void)main.settle();
  expect(scroll->yposition() == end, "painting after that relayout does not scroll either");
}

void a_stored_profile_opens_with_the_autosave_status() {
  MainWindow main;
  const auto *status = Access::status(main.app);
  expect(status && std::string_view(status->value()) ==
                       "Profile loaded. Changes autosave; new profiles need Save once.",
         "the first status says that changes save themselves");
}

void drag_hint_names_what_the_window_shows() {
  MainWindow main;
  auto *hint = Access::drag_hint(main.app);
  auto *preview = Access::preview(main.app);
  const auto text = [&] { return std::string(hint->label() ? hint->label() : ""); };
  const auto says = [&](const char *words) { return text().find(words) != std::string::npos; };
  const int wide = metric(Metric::margin) * 2 + metric(Metric::sidebar_max) +
                   metric(Metric::gap_main) * 3 + metric(Metric::slot_min) * 3;
  const auto widen = [&] {
    main.window.size(std::max(wide, metric(Metric::preview_from)), main.window.h());
    (void)main.settle();
    return preview->visible() != 0;
  };
  if (!widen()) {
    std::cout << "Not applicable: the window cannot be wide enough for the preview\n";
    return;
  }
  const std::string wide_hint = text();
  expect(says("Drag the bar in the preview"), "with a preview, the hint is about dragging in it");
  main.window.size(metric(Metric::preview_from) - scaled(20), main.window.h());
  (void)main.settle();
  if (main.window.w() >= metric(Metric::preview_from)) {
    std::cout << "Not applicable: the window cannot be too narrow for the preview\n";
    return;
  }
  expect(!preview->visible() && !says("in the preview") &&
             says("Widen the editor to show the preview"),
         "without a preview, the hint says how to get one");
  expect(says("Position on window") == (Access::direct_drag(main.app) != nullptr),
         "the hint offers Position on window only where the bar is dragged there");
  expect(hint->visible_r() && hint->h() > 0 &&
             hint->h() >= editor::wrapped_widget_text_height(hint, hint->w()),
         "the narrow hint fits its wrapped text");
  if (widen()) expect(text() == wide_hint, "a wide window gets its hint back");
}

// Larger text or a denser screen raises the smallest usable window. A window
// left below it grows back, but never past the work area.
void scale_change_restores_minimum_window() {
  using Access = editor::EditorAppTestAccess;
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  auto &window = Access::window(app);
  struct ScaleRestore {
    int screen;
    float scale;
    ~ScaleRestore() { Fl::screen_scale(screen, scale); }
  } restore{window.screen_num(), Fl::screen_scale(window.screen_num())};
  const int floor_w = editor::kit::scaled(editor::main_client_min_width);
  const int floor_h = editor::kit::scaled(editor::main_client_min_height);
  struct Area {
    int x{}, y{}, w{}, h{};
  };
  const auto work_area = [&] {
    Area area;
    Fl::screen_work_area(area.x, area.y, area.w, area.h, restore.screen);
    return area;
  };
  // The window system reports a new size later, so take events until it settles.
  const auto settles = [](const auto &reached) {
    for (int spin = 0; spin < 200 && !reached(); ++spin) Fl::wait(0.01);
    return reached();
  };
  const auto regrows_at = [&](const float scale, const char *what) {
    // Drop the published floor first, or the window system may enforce it here.
    window.size_range(1, 1);
    window.size(floor_w / 2, floor_h / 2);
    Fl::check();
    if (!expect(settles([&] { return window.w() < floor_w && window.h() < floor_h; }),
                std::string(what) + ": the window starts below its minimum"))
      return Area{};
    Fl::screen_scale(restore.screen, scale);
    Fl::check();
    const auto area = work_area();
    const int available_w = area.w - (window.decorated_w() - window.w());
    const int available_h = area.h - (window.decorated_h() - window.h());
    const Area minimum{0, 0, std::min(floor_w, available_w), std::min(floor_h, available_h)};
    // One pixel of slack: the frame is measured in device pixels.
    int range_w{}, range_h{};
    const bool grown = settles([&] {
      (void)window.get_size_range(&range_w, &range_h);
      return range_w >= minimum.w - 1 && range_h >= minimum.h - 1 && window.w() >= range_w - 1 &&
             window.h() >= range_h - 1;
    });
    // Stacked rows too tall for the screen need a wider floor instead
    // (parity_main_minimum_width).
    const bool stacks = window.stacked_height() <= available_h;
    expect(grown && std::abs(range_h - minimum.h) <= 1 &&
               (stacks ? std::abs(range_w - minimum.w) <= 1 : range_w <= available_w + 1),
           std::string(what) + ": the window grows back to its minimum size (" +
               std::to_string(window.w()) + "x" + std::to_string(window.h()) + ", floor " +
               std::to_string(range_w) + "x" + std::to_string(range_h) + ", stacked rows " +
               std::to_string(window.stacked_height()) + " of " + std::to_string(available_h) +
               ")");
    expect(window.w() <= available_w + 1 && window.h() <= available_h + 1,
           std::string(what) + ": the window stays within the work area");
    return area;
  };

  // Leave the 880 x 560 floor room, then leave it less than its width.
  const auto start = work_area();
  const float roomy =
      restore.scale * std::min(static_cast<float>(start.w) / (1.25F * static_cast<float>(floor_w)),
                               static_cast<float>(start.h) / (1.35F * static_cast<float>(floor_h)));
  const auto roomy_area = regrows_at(roomy == restore.scale ? roomy * 0.9F : roomy, "roomy screen");
  if (!expect(roomy_area.w > floor_w && roomy_area.h > floor_h && window.w() >= floor_w &&
                  window.h() >= floor_h,
              "with room, the window has at least the full 880 x 560 scaled minimum")) {
    window.hide();
    return;
  }
  const float tight = Fl::screen_scale(restore.screen) * static_cast<float>(roomy_area.w) /
                      (0.75F * static_cast<float>(floor_w));
  const auto tight_area = regrows_at(tight, "tight screen");
  expect(tight_area.w > 0 && tight_area.w < floor_w && window.w() < floor_w,
         "without room, the work area caps the minimum width");
  window.hide();
}
