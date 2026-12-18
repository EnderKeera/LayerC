#include "linux_editor_widget_fixture.hpp"
#include "../src/editor/editor_layout_rules.hpp"

#include "kit/layout.hpp"

#include <algorithm>

namespace {
void expect_options_fit(const Fl_Choice &choice) {
  fl_font(choice.textfont(), choice.textsize());
  const int available = choice.w() - editor::kit::metric(editor::kit::Metric::chevron_zone)
                        - editor::kit::metric(editor::kit::Metric::swatch_inset);
  for (int n = 0; n < choice.size(); ++n) {
    if (const char *option = choice.text(n))
      if (!expect(available >= fl_width(option) - 0.5, "every option fits beside its chevron"))
        std::fprintf(stderr, "%s: %s needs %.1f, available %d\n",
                     choice.label(), option, fl_width(option), available);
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
              "the automation window shows")) return;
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
  if (!expect(content != nullptr && view != nullptr, "the automation content group is found")) return;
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
               Fl::focus() == focus, "measurement is stable and leaves controls and focus untouched");
    view->position(original, view->y());
  };
  struct Rect { int x, y, w, h; };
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
          std::fprintf(stderr, "outside parent (%s): \"%s\" at %d,%d %dx%d in group at %d,%d %dx%d\n",
                       tag, child->label() ? child->label() : "", child->x(), child->y(),
                       child->w(), child->h(), group->x(), group->y(), group->w(), group->h());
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
    check(v == 1 ? "automation simulation view: measured siblings do not overlap and stay inside"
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
  struct Rect { int x, y, w, h; };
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
            if (rects_overlap(ra, rb)) { overlap = true; break; }
          }
          if (overlap) break;
        }
    expect(!overlap, message);
  };
  const int wide_w = editor::kit::metric(editor::kit::Metric::preview_from) +
                     editor::kit::metric(editor::kit::Metric::sidebar_max) +
                     editor::kit::metric(editor::kit::Metric::slot_min) * 3 +
                     editor::kit::metric(editor::kit::Metric::margin) * 4 +
                     editor::kit::metric(editor::kit::Metric::gap_main) * 4 + editor::kit::scaled(100);
  window.size(wide_w, editor::kit::scaled(800));
  Fl::check();
  expect(Access::preview(app) != nullptr && Access::preview(app)->visible_r(),
         "the preview is visible at 1200 px wide");
  editor::EditorAppTestAccess::show_page(app, Access::cooldown_tab(app));
  auto *visual_group = Access::visual(app)->group();
  auto *visual_summary = visual_group->children() > 0 ? visual_group->child(0) : nullptr;
  expect(visual_summary != nullptr &&
             abs_x(Access::cooldown_name(app)) < abs_x(visual_summary) &&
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
        std::fprintf(stderr, "outside extent: pageIndex %d page \"%s\" widget \"%s\" at %d,%d %dx%d page at %d,%d %dx%d\n",
                     i, page->label() ? page->label() : "", widget->label() ? widget->label() : "",
                     abs_x(widget), abs_y(widget), widget->w(), widget->h(), abs_x(page), abs_y(page),
                     page->w(), page->h());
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
  expect(binding && binding->visible_r() && binding->w() >= editor::kit::scaled(editor::binding_field_floor),
         "hidden HID capture leaves the binding readable in the compact layout");
  window.size(wide_w, window.h());
  app.set_advanced_shown(true);
  Fl::check();
  no_cross_group_overlap("toggling advanced on keeps page groups overlap-free");
  auto *bindings = Access::bindings(app);
  auto *outcome = Access::status(app);
  int label_w = 0, label_h = 0;
  outcome->measure_label(label_w, label_h);
  expect(bindings->visible_r() && label_h > 0 &&
             bindings->y() + bindings->h() + editor::kit::metric(editor::kit::Metric::section_gap)
                 <= outcome->y() - label_h,
         "advanced bindings leave the section gap above the outcome label");
  const auto lists_show_three_rows = [&](const char *message) {
    const auto three_rows = [](Fl_Widget *list) {
      if (list == nullptr)
        return false;
      int lw = 0, lh = 0;
      list->measure_label(lw, lh);
      return list->h() >= 3 * lh;
    };
    expect(three_rows(Access::cooldowns(app)) && three_rows(Access::items(app)), message);
  };
  lists_show_three_rows("cooldown and panel lists each show at least three rows at wide size");
  const auto label_rects_clear = [&](const char *message) {
    struct Entry {
      Fl_Widget *widget;
      Rect label;
      Rect rect;
    };
    std::vector<Entry> entries;
    const std::function<void(Fl_Widget *)> walk = [&](Fl_Widget *widget) {
      if (auto *sub = widget->as_group())
        for (int i = 0; i < sub->children(); ++i)
          walk(sub->child(i));
      if (!widget->visible_r() || widget->label() == nullptr || widget->label()[0] == '\0')
        return;
      int lw = (widget->align() & FL_ALIGN_WRAP) ? widget->w() : 0, lh = 0;
      widget->measure_label(lw, lh);
      if (lw <= 0 || lh <= 0)
        return;
      Rect lr{};
      const int align = widget->align();
      if ((align & FL_ALIGN_INSIDE) != 0)
        return;
      if ((align & FL_ALIGN_TOP) != 0 && (align & FL_ALIGN_LEFT) != 0)
        lr = Rect{widget->x(), widget->y() - lh, lw, lh};
      else if ((align & FL_ALIGN_LEFT) != 0)
        lr = Rect{widget->x() - lw - Fl::box_dw(widget->box()),
                  widget->y() + std::max(0, (widget->h() - lh) / 2), lw, lh};
      else
        return;
      entries.push_back(Entry{widget, lr, Rect{widget->x(), widget->y(), widget->w(), widget->h()}});
    };
    for (int i = 0; i < content->children(); ++i)
      walk(content->child(i));
    const auto related = [](Fl_Widget *a, Fl_Widget *b) {
      for (Fl_Widget *p = b; p != nullptr; p = p->parent())
        if (p == a)
          return true;
      for (Fl_Widget *p = a; p != nullptr; p = p->parent())
        if (p == b)
          return true;
      return false;
    };
    bool clear = true;
    for (const auto &entry : entries) {
      if (!clear)
        break;
      for (const auto &other : entries) {
        if (&other == &entry || related(entry.widget, other.widget))
          continue;
        if (rects_overlap(entry.label, other.rect) || rects_overlap(entry.label, other.label)) {
          clear = false;
          std::fprintf(stderr, "label overlap: \"%s\" label rect %d,%d %dx%d vs \"%s\"\n",
                       entry.widget->label(), entry.label.x, entry.label.y, entry.label.w,
                       entry.label.h, other.widget->label() ? other.widget->label() : "");
          break;
        }
      }
    }
    expect(clear, message);
  };
  label_rects_clear("no visible label overlaps another widget or label at wide size");
  window.size(editor::kit::scaled(1200), editor::kit::scaled(800));
  Fl::check();
  auto *code = Access::key_code(app);
  expect(code && code->visible_r() && code->w() >= editor::kit::scaled(editor::binding_field_floor),
         "advanced scan code stays readable beside or above Add key");
  editor::EditorAppTestAccess::show_page(app, Access::cooldown_tab(app));
  Fl::check();
  Fl_Widget *save_button = nullptr;
  const std::function<void(Fl_Widget *)> find_save = [&](Fl_Widget *widget) {
    if (save_button == nullptr && widget->label() != nullptr &&
        (std::string(widget->label()) == "&Save" || std::string(widget->label()) == "Save"))
      save_button = widget;
    if (auto *sub = widget->as_group())
      for (int i = 0; i < sub->children(); ++i)
        find_save(sub->child(i));
  };
  find_save(content);
  const int save_rel_bottom =
      save_button ? save_button->y() + save_button->h() -
                        (content->y() - content->yposition())
                  : -1;
  const int viewport_h = content->h();
  const int margin = editor::kit::metric(editor::kit::Metric::margin);
  int laid_bottom = 0;
  for (int index = 0; index < content->children(); ++index) {
    const Fl_Widget *child = content->child(index);
    laid_bottom = std::max(laid_bottom, child->y() + child->h() -
                                            (content->y() - content->yposition()));
  }
  expect(content->xposition() >= 0 && content->yposition() >= 0,
         "relayout leaves the scroll positions non-negative");
  {
    // The scroll origin marker is the first child, placed at the origin on
    // every layout, and never a label or accessible element.
    const Fl_Widget *marker = content->children() > 0 ? content->child(0) : nullptr;
    expect(marker != nullptr && marker->w() == 1 && marker->h() == 1 &&
               marker->box() == FL_NO_BOX && (marker->label() == nullptr || *marker->label() == '\0') &&
               marker->x() == content->x() - content->xposition() &&
               marker->y() == content->y() - content->yposition(),
           "the scroll origin marker sits at the content origin after relayout");
    for (Fl_Hold_Browser *list : {Access::profiles(app), Access::items(app)})
      expect(list != nullptr && list->has_scrollbar() == Fl_Browser_::VERTICAL,
             "sidebar lists never show a horizontal scrollbar");
  }
  if (content->yposition() == 0) {
    Fl_Widget *first_sidebar_button = nullptr;
    const std::function<void(Fl_Widget *)> find_first = [&](Fl_Widget *widget) {
      if (first_sidebar_button != nullptr) return;
      if (widget->label() != nullptr && widget->visible_r() &&
          (std::string(widget->label()) == "&New" ||
           std::string(widget->label()) == "New"))
        first_sidebar_button = widget;
      if (auto *sub = widget->as_group())
        for (int i = 0; i < sub->children(); ++i) find_first(sub->child(i));
    };
    find_first(content);
    expect(first_sidebar_button != nullptr &&
               first_sidebar_button->y() == content->y() + margin,
           "with no scroll offset the first sidebar button sits at the top margin");
  }
  {
    // N11: the scrolling fallback is allowed only when the work area itself
    // cannot hold the laid content; otherwise the window must have grown.
    int work_x = 0, work_y = 0, work_w = 0, work_h = 0;
    Fl::screen_work_area(work_x, work_y, work_w, work_h, window.screen_num());
    const int decorations = std::max(0, window.decorated_h() - window.h());
    const int room = work_h - decorations - editor::EditorMenus::bar_height();
    expect(laid_bottom <= viewport_h || laid_bottom > room,
           "the editor scrolls only when the work area cannot fit its content");
  }
  if (laid_bottom <= viewport_h) {
    content->position(0, 0);
    Fl::check();
    expect(save_button != nullptr && save_rel_bottom <= viewport_h &&
               save_button->visible_r(),
           "at 1200x800 the grown window shows all content without scrolling and "
           "Save is inside the viewport");
  } else {
    const int target = std::max(0, laid_bottom + margin - viewport_h);
    content->scroll_to(content->xposition(), target);
    Fl::check();
    const int inner_bottom =
        content->y() + content->h() -
        (content->hscrollbar.visible() ? content->hscrollbar.h() : 0);
    expect(save_button != nullptr && save_button->y() >= content->y() &&
               save_button->y() + save_button->h() <= inner_bottom,
           "when the needed height exceeds the work area, scrolling to the end "
           "brings Save inside the viewport");
  }
  window.size(editor::kit::metric(editor::kit::Metric::preview_from) - editor::kit::scaled(50), editor::kit::scaled(800));
  Fl::check();
  expect(Access::preview(app) == nullptr || !Access::preview(app)->visible_r(),
         "the preview hides at 900 px wide");
  editor::EditorAppTestAccess::show_page(app, Access::panel_tab(app));
  Fl_Widget *position_button = nullptr;
  const std::function<void(Fl_Widget *)> find_button = [&](Fl_Widget *widget) {
    if (widget->label() != nullptr && std::string(widget->label()).starts_with("Position on window"))
      position_button = widget;
    if (auto *sub = widget->as_group())
      for (int i = 0; i < sub->children(); ++i) find_button(sub->child(i));
  };
  find_button(Access::panel_tab(app));
  auto *panel_group = Access::panel_tab(app);
  expect(position_button != nullptr && position_button->visible_r() &&
             abs_x(position_button) >= abs_x(panel_group) && abs_y(position_button) >= abs_y(panel_group) &&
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
    auto *modules = Access::module_status(app);
    auto *daemon = Access::daemon_status(app);
    for (auto *output : {modules, daemon}) {
      int w = (output->align() & FL_ALIGN_WRAP) ? output->w() : 0, h = 0;
      output->measure_label(w, h);
      expect(w <= output->w(), "the status heading fits inside the sidebar");
      if (output == daemon)
        expect(daemon->y() - h >= modules->y() + modules->h() && daemon->h() >= h,
               "the wrapped LayerD heading clears module faults and leaves room for status");
    }
  }
  window.hide();
}
