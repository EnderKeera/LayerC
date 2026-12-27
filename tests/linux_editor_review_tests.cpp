// Regressions for review/archiv/layer2.review-2026-11-15.md. Native widgets in a
// disposable X11 display; these checks are not physical/Orca speech evidence.
#include "a11y/fltk_actions.hpp"
#include "accessible_widgets.hpp"
#include "appearance_floor.hpp"
#include "appearance_window.hpp"
#include "diagnostics_window.hpp"
#include "editor_color.hpp"
#include "editor_color_chooser.hpp"
#include "editor_commands.hpp"
#include "editor_palette.hpp"
#include "shortcuts_window.hpp"
#include "editor_popup.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "fltk_a11y_snapshot_support.hpp"
#include "fltk_pixel_capture.hpp"
#include "kit/check_box.hpp"
#include "kit/layout.hpp"
#include "kit/metrics.hpp"
#include "import_review.hpp"
#include "editor_session.hpp"
#include "profile_edit.hpp"
#include "layerc/core/profile.hpp"
#include "editor_test_environment.hpp"
#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Slider.H>
#include <FL/Fl_Scrollbar.H>
#include <FL/Fl_Value_Input.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>
#include <FL/platform.H>
#ifndef _WIN32
#include <X11/Xutil.h>
#endif
#include <algorithm>
#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace editor = layerc::editor;
namespace a11y = layerc::editor::a11y;
namespace a11y_snapshot = layerc::test::a11y_snapshot;
using layerc::test::expect;
// The node owning `widget`, or the row or menu item it publishes at `index`.
const a11y::Node *find(a11y::FltkTree &tree, const a11y::Snapshot &snapshot, Fl_Widget &widget,
                       const a11y::TargetKind kind = a11y::TargetKind::widget,
                       const int index = 0) {
  return a11y_snapshot::find(tree, snapshot, widget, kind, index);
}
// The focused node in a pass, so a test can tell whether focus moved between
// two passes the way the legacy state-change signal reported.
const a11y::Node *focused_node(const a11y::Snapshot &snapshot) {
  for (const auto &[id, node] : snapshot.nodes) {
    (void)id;
    if (node.states.focused) return &node;
  }
  return nullptr;
}
template <class T>
T *control(Fl_Group &group, std::string_view name) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *typed = dynamic_cast<T *>(child);
        typed && child->visible_r() &&
        editor::accessibility::accessible_name(*child).value_or(child->label() ? child->label()
                                                                               : "") == name)
      return typed;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *found = control<T>(*nested, name)) return found;
  }
  return nullptr;
}
class DuringModal final {
public:
  explicit DuringModal(std::function<void(Fl_Window &)> callback) : callback_(std::move(callback)) {
    Fl::add_timeout(.01, run, this);
  }
  ~DuringModal() {
    Fl::remove_timeout(run, this);
    expect(delivered_, "modal regression probe ran");
  }

private:
  std::function<void(Fl_Window &)> callback_;
  int attempts_{};
  bool delivered_{};
  static void run(void *data) {
    auto &self = *static_cast<DuringModal *>(data);
    if (auto *modal = Fl::modal()) {
      self.delivered_ = true;
      self.callback_(*modal);
    } else if (++self.attempts_ < 100)
      Fl::repeat_timeout(.01, run, data);
    else
      expect(false, "modal regression probe timed out");
  }
};
void key(int value) {
  const int previous = Fl::e_keysym;
  Fl::e_keysym = value;
  if (auto *grab = Fl::grab()) grab->handle(FL_KEYBOARD);
  Fl::e_keysym = previous;
}
void scroll_focus_and_effective_extents() {
  Fl_Window window(500, 300);
  editor::EditorScroll host(0, 0, 500, 300);
  Fl_Group canvas(0, 0, 900, 700);
  Fl_Input near_field(12, 12, 160, 28, "Near");
  Fl_Input far_field(680, 600, 160, 28, "Far");
  canvas.end();
  host.end();
  window.resizable(host);
  window.end();
  window.show();
  near_field.take_focus();
  Fl::check();
  a11y::FltkTree tree;
  auto snapshot = tree.snapshot();
  const a11y::Node *object = find(tree, snapshot, far_field);
  if (!expect(object != nullptr, "LNX-01 offscreen widget stays exported")) return;
  const auto far_id = object->id;
  expect(!a11y_snapshot::showing(object) &&
             a11y_snapshot::bounds(object) == a11y_snapshot::Bounds{},
         "LNX-01 fully clipped controls are not showing and have zero extents");
  expect(far_field.take_focus() != 0, "LNX-01 offscreen input can take keyboard focus");
  Fl::check();
  snapshot = tree.snapshot();
  object = a11y_snapshot::lookup(snapshot, far_id);
  const auto view = host.viewport();
  expect(host.xposition() > 0 && host.yposition() > 0 && far_field.x() >= view.x &&
             far_field.y() >= view.y && far_field.x() + far_field.w() <= view.x + view.width &&
             far_field.y() + far_field.h() <= view.y + view.height,
         "LNX-01 a focus transition reveals the whole input on both axes, excluding scrollbars");
  expect(a11y_snapshot::showing(object) && a11y_snapshot::focused(object),
         "LNX-01 revealed input reports focused and showing");
  host.scroll_to(host.xposition() + far_field.x() - host.viewport().x + far_field.w() / 2,
                 host.yposition());
  Fl::check();
  snapshot = tree.snapshot();
  object = a11y_snapshot::lookup(snapshot, far_id);
  const auto partial = a11y_snapshot::bounds(object);
  expect(partial[2] > 0 && partial[2] < far_field.w() && a11y_snapshot::showing(object),
         "LNX-01 partially clipped extents are intersected, without undoing manual scroll");
  near_field.take_focus();
  Fl::check();
  snapshot = tree.snapshot();
  object = a11y_snapshot::lookup(snapshot, far_id);
  expect(!a11y_snapshot::showing(object),
         "LNX-01 reverse focus scrolls back and clips the distant input");
  window.hide();
}
void popup_semantics_and_recovery() {
  Fl_Window window(460, 300);
  editor::EditorMenuBar bar(0, 0, 460, 28);
  int invoked = 0;
  auto callback = [](Fl_Widget *, void *data) { ++*static_cast<int *>(data); };
  bar.add("&Help/&First", 0, callback, &invoked);
  bar.add("&Help/Disabled", 0, callback, &invoked, FL_MENU_INACTIVE);
  bar.add("&Help/&Last", 0, callback, &invoked);
  bar.add("&View/&Size/&Small", 0, callback, &invoked);
  bar.add("&View/&Size/&Large", 0, callback, &invoked);
  editor::EditorChoice choice(20, 80, 200, editor::kit::metric(editor::kit::Metric::combo_height),
                              "Mode");
  choice.add("One|Two|Three");
  choice.value(0);
  choice.callback(callback, &invoked);
  Fl_Button previous(20, 150, 150, editor::kit::metric(editor::kit::Metric::control_height),
                     "Previous focus");
  window.end();
  window.show();
  previous.take_focus();
  Fl::check();
  a11y::FltkTree tree;
  auto snapshot = tree.snapshot();
  const a11y::Node *first = find(tree, snapshot, bar, a11y::TargetKind::menu_item, 1);
  const a11y::Node *last = find(tree, snapshot, bar, a11y::TargetKind::menu_item, 3);
  const a11y::Node *previous_object = find(tree, snapshot, previous);
  if (!expect(first && last && previous_object, "LNX-02 menu items and focus owner are exported"))
    return;
  const auto first_id = first->id;
  const auto last_id = last->id;
  const auto previous_id = previous_object->id;
  expect(!a11y_snapshot::showing(first) && a11y_snapshot::bounds(first) == a11y_snapshot::Bounds{},
         "LNX-02 closed dropdown items have no onscreen rectangle");
  // Focus entering the first row, counted between snapshot passes. This sees
  // the model only; delivery of the focused-state event over the bus is
  // asserted in linux_editor_accessibility_popup_focus_events.
  int focus_events = 0;
  a11y::NodeId observed_focus = focused_node(snapshot) ? focused_node(snapshot)->id : a11y::no_node;
  const auto sync = [&] {
    snapshot = tree.snapshot();
    const auto now = focused_node(snapshot);
    const auto focused_id = now ? now->id : a11y::no_node;
    if (focused_id == first_id && focused_id != observed_focus) ++focus_events;
    observed_focus = focused_id;
    first = a11y_snapshot::lookup(snapshot, first_id);
    last = a11y_snapshot::lookup(snapshot, last_id);
    previous_object = a11y_snapshot::lookup(snapshot, previous_id);
  };
  {
    DuringModal probe([&](Fl_Window &) {
      key(FL_Down);
      sync();
      expect(a11y_snapshot::enabled(first) && a11y_snapshot::showing(first) &&
                 a11y_snapshot::focused(first) && a11y_snapshot::selected(first),
             "LNX-02 highlighted open item is enabled/showing/focused/selected");
      expect(a11y_snapshot::enabled(previous_object) && !a11y_snapshot::focused(previous_object),
             "LNX-02 popup preserves real owner enabled state but owns focus");
      const auto one = a11y_snapshot::bounds(first), other = a11y_snapshot::bounds(last);
      expect(one[2] > 0 && one[3] > 0 && one[1] + one[3] <= other[1],
             "LNX-02 visible menu rows have distinct ordered extents");
      key(FL_Down);
      sync();
      expect(a11y_snapshot::focused(last) && !a11y_snapshot::focused(first) && focus_events == 1,
             "LNX-02 arrows skip disabled items and move focus into the first row once");
      key(FL_Escape);
    });
    editor::track_editor_popup(bar, 0);
  }
  sync();
  expect(!editor::popup_owner() && !Fl::grab() && invoked == 0 &&
             a11y_snapshot::focused(previous_object) && !a11y_snapshot::showing(last),
         "LNX-02 Escape releases tracking, restores focus and invokes nothing");
  {
    DuringModal probe([&](Fl_Window &) {
      key(FL_Down);
      sync();
      const auto *one = find(tree, snapshot, choice, a11y::TargetKind::menu_item, 0);
      const auto *two = find(tree, snapshot, choice, a11y::TargetKind::menu_item, 1);
      expect(one && two && choice.value() == 0 && !a11y_snapshot::selected(one) &&
                 a11y_snapshot::selected(two) && a11y_snapshot::focused(two),
             "LNX-02 open choice selection follows highlight, not the committed value");
      key(FL_Enter);
    });
    editor::track_editor_popup(choice);
  }
  expect(choice.value() == 1 && invoked == 1, "LNX-02 choice commits once after tracking ends");
  {
    DuringModal probe([&](Fl_Window &) {
      key(FL_Down);
      key(FL_Escape);
    });
    editor::track_editor_popup(choice);
  }
  expect(choice.value() == 1 && invoked == 1,
         "LNX-02 cancelled choice retains the committed value");
  {
    DuringModal probe([&](Fl_Window &) {
      key(FL_Down);
      key(FL_Right);
      sync();
      const int small = static_cast<int>(bar.find_item("&View/&Size/&Small") - bar.menu());
      const auto *item = find(tree, snapshot, bar, a11y::TargetKind::menu_item, small);
      expect(item && a11y_snapshot::focused(item) && a11y_snapshot::showing(item),
             "LNX-02 keyboard reaches an owned nested submenu");
      if (item)
        expect(a11y_snapshot::activate(tree, item), "LNX-02 accessible popup action queues a pick");
      else
        key(FL_Escape);
    });
    const int view = static_cast<int>(bar.find_item("&View") - bar.menu());
    editor::track_editor_popup(bar, view);
  }
  expect(invoked == 2 && !editor::popup_owner() && !Fl::grab(),
         "LNX-02 deferred accessible pick closes the modal wait and invokes once");
  Fl_Group::current(&window);
  Fl_Menu_Button context(0, 0, 0, 0);
  context.add("Action", 0, callback, &invoked);
  Fl_Group::current(nullptr);
  {
    DuringModal probe([&](Fl_Window &) {
      key(FL_Down);
      sync();
      const auto *owner = find(tree, snapshot, context);
      const auto *item = find(tree, snapshot, context, a11y::TargetKind::menu_item, 0);
      expect(owner && item && a11y_snapshot::enabled(item) && a11y_snapshot::focused(item),
             "LNX-02 zero-sized temporary context owner is exported while tracking");
      key(FL_Escape);
    });
    editor::track_editor_popup(context);
  }
  sync();
  expect(find(tree, snapshot, context) == nullptr,
         "LNX-02 closed temporary context owner is removed");
  window.hide();
}

void popup_owner_changes_during_dispatch() {
  Fl_Window window(460, 300);
  auto choice = std::make_unique<editor::EditorChoice>(
      20, 80, 200, editor::kit::metric(editor::kit::Metric::combo_height), "Mode");
  const auto count = [](Fl_Widget *, void *data) { ++*static_cast<int *>(data); };
  int invoked = 0;
  choice->add("One|Two");
  choice->value(0);
  choice->callback(count, &invoked);
  Fl_Button previous(20, 150, 150, editor::kit::metric(editor::kit::Metric::control_height),
                     "Previous focus");
  window.end();
  window.show();
  previous.take_focus();
  Fl::check();
  for (const bool destroy : {false, true}) {
    DuringModal change([&](Fl_Window &pane) {
      // The queued action was valid when offered, but must never fall
      // through to a live callback in a replaced or destroyed model.
      expect(a11y::activate({choice.get(), a11y::TargetKind::menu_item, 1}),
             "a row in the old popup queues an accessibility pick");
      pane.redraw();
      const char *what = destroy ? "owner deletion" : "menu replacement";
      if (destroy) {
        choice.reset();
      } else {
        // Exercise the snapshot backstop without the production clear helper.
        choice->clear();
        choice->add("New one|New two");
        choice->value(0);
      }
      expect(!editor::popup_owner(), what);
      // FLTK can flush damage after this timeout, before leaving Fl::wait.
      Fl_Image_Surface surface(pane.w(), pane.h());
      surface.draw(&pane);
    });
    editor::track_editor_popup(*choice);
    Fl::check();
    expect(!editor::popup_owner() && !Fl::grab() && Fl::focus() == &previous && invoked == 0,
           "invalidated popup releases the grab, restores focus and invokes no stale action");
    if (!destroy) expect(choice->value() == 0, "replacement retains its own selection");
  }
  window.hide();
}
// The first column with ink at or after `from`, or the width when there is none.
int ink_column(const layerc::test::fltk_pixels::Pixels &pixels, const int from) {
  const auto ground = pixels.at(0, 0);
  for (int x = from; x < pixels.width(); ++x)
    for (int y = 0; y < pixels.height(); ++y)
      if (pixels.at(x, y) != ground) return x;
  return pixels.width();
}
// Every row's keys start at the left edge and every action starts at one
// column to the right of the widest keys, measured on the drawn pixels.
void shortcut_columns(Fl_Window &modal) {
  using editor::kit::Metric;
  using layerc::test::fltk_pixels::Pixels;
  // Wider than the gaps between key chips; the columns are a full margin apart.
  const int column_gap = editor::kit::metric(Metric::margin) - 2;
  const auto background = modal.color();
  std::set<int> lefts, columns;
  for (const auto &row : editor::shortcut_help()) {
    const auto name = row.keys + ", " + row.action;
    auto *line = control<Fl_Box>(modal, name);
    if (!expect(line && line->w() > 0 && line->h() > 0, "the dialog draws the row " + name)) return;
    // One pixel of plain ground on the left, for ink_column's reference.
    const Pixels drawn(line->w() + 1, line->h(), [&](Fl_Image_Surface &surface) {
      fl_rectf(0, 0, line->w() + 1, line->h(), background);
      surface.draw(line, 1, 0);
    });
    const int keys = ink_column(drawn, 0);
    lefts.insert(line->x() + keys);
    int action = keys, last_ink = keys;
    for (int x = keys; x < drawn.width(); ++x) {
      if (ink_column(drawn, x) != x) continue;
      if (x - last_ink > column_gap) {
        action = x;
        break;
      }
      last_ink = x;
    }
    if (!expect(action > keys, "a clear gap separates keys and action in " + name)) return;
    // Letters do not all start at their origin: compare the text origins,
    // clipping an overhang on the left as the dialog does.
    constexpr int origin = 8;
    const int text_width = drawn.width() - action;
    const Pixels reference(origin + text_width, line->h(), [&](Fl_Image_Surface &) {
      fl_rectf(0, 0, origin + text_width, line->h(), background);
      fl_font(FL_HELVETICA, editor::kit::body());
      fl_color(line->labelcolor());
      fl_draw(row.action.c_str(), origin, 0, text_width, line->h(),
              FL_ALIGN_LEFT | FL_ALIGN_WRAP | FL_ALIGN_CLIP, nullptr, 0);
    });
    columns.insert(line->x() + action - (ink_column(reference, 1) - origin));
  }
  expect(lefts.size() == 2, "the shortcuts use two aligned columns of keys");
  expect(columns.size() == 2, "the actions align in two columns");
}
void text_dialog_layouts() {
  const auto inspect = [](Fl_Window &modal) {
    using editor::kit::metric;
    using editor::kit::Metric;
    const bool shortcuts = std::string_view(modal.label()) == "Keyboard shortcuts — LayerE";
    if (!shortcuts) {
      auto *prose = control<editor::DialogProse>(modal, modal.label());
      expect(prose && prose->readonly() && prose->box() == FL_FLAT_BOX &&
                 prose->color() == modal.color(),
             "selectable prose uses the plain dialog surface");
      if (prose) {
        for (const auto theme :
             {editor::EditorTheme::dark, editor::EditorTheme::copper, editor::EditorTheme::teal,
              editor::EditorTheme::plum, editor::EditorTheme::system}) {
          editor::EditorAppearance appearance;
          appearance.theme = theme;
          editor::apply_editor_appearance(appearance, modal);
          expect(editor::kit::rgb_of(prose->selection_color()) !=
                     editor::kit::rgb_of(prose->color()),
                 "selected prose stands out from the dialog in every preset");
        }
        editor::apply_editor_appearance({}, modal);
      }
    }
    auto *close = control<Fl_Button>(modal, shortcuts ? "OK" : "Close");
    if (!expect(close && editor::is_primary_button(*close),
                "dialog has a primary dismissal action")) {
      modal.hide();
      return;
    }
    const int width = close->w(), height = close->h();
    const int right = modal.w() - close->x() - width, bottom = modal.h() - close->y() - height;
    const int margin = metric(Metric::margin);
    expect(right == margin && bottom == margin && height == metric(Metric::control_height) &&
               width == editor::kit::button_width(close->label()),
           "dialog dismissal uses kit margins, height and measured width");
#ifdef _WIN32
    int min_width{}, min_height{};
    modal.get_size_range(&min_width, &min_height, nullptr, nullptr, nullptr, nullptr, nullptr);
    MINMAXINFO info{};
    SendMessageW(fl_xid(&modal), WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&info));
    const float scale = Fl::screen_scale(modal.screen_num());
    expect(min_width > width && min_height > height &&
               info.ptMinTrackSize.x >= static_cast<LONG>(scale * static_cast<float>(min_width)) &&
               info.ptMinTrackSize.y >= static_cast<LONG>(scale * static_cast<float>(min_height)),
           "measured minimum geometry is published in Windows track sizes");
    const std::array sizes{std::array{1400, 320}, std::array{min_width, 850}, std::array{560, 400}};
    for (const auto size : sizes) {
      modal.size(std::max(size[0], min_width), std::max(size[1], min_height));
#else
    XSizeHints hints{};
    long supplied{};
    expect(XGetWMNormalHints(fl_display, fl_xid(&modal), &hints, &supplied) &&
               (hints.flags & PMinSize) && hints.min_width > width && hints.min_height > height,
           "LNX-03 measured minimum geometry is published to the window manager");
    for (const auto size :
         {std::array{1400, 320}, std::array{static_cast<int>(hints.min_width), 850},
          std::array{560, 400}}) {
      modal.size(std::max(size[0], static_cast<int>(hints.min_width)),
                 std::max(size[1], static_cast<int>(hints.min_height)));
#endif
      expect(close->w() == width && close->h() == height &&
                 modal.w() - close->x() - close->w() == right &&
                 modal.h() - close->y() - close->h() == bottom,
             "LNX-03 resizing preserves fixed action dimensions and right/bottom anchors");
      if (auto *copy = control<Fl_Button>(modal, "&Copy details"))
        expect(copy->x() == margin && copy->y() == close->y() && copy->h() == height &&
                   copy->x() + copy->w() + metric(Metric::gap_dialog) <= close->x() &&
                   copy->w() == editor::kit::button_width(copy->label()),
               "About keeps a measured leading copy action separate from Close");
    }
    close->do_callback();
  };
  Fl_Window owner(400, 250, "Shortcut fixture owner");
  owner.end();
  {
    DuringModal probe([&](Fl_Window &modal) {
      auto *scroll = control<editor::EditorScroll>(modal, "Keyboard shortcuts");
      auto *ok = control<Fl_Button>(modal, "OK");
      auto *row = control<Fl_Box>(modal, "Ctrl+0, Reset text size");
      if (expect(scroll && ok && row, "shortcuts export a complete row and a single action")) {
        a11y::FltkTree tree;
        const auto snapshot = tree.snapshot();
        const auto *object = find(tree, snapshot, *row);
        expect(object && object->name == "Ctrl+0, Reset text size" &&
                   object->role == a11y::Role::label && object->children.empty() &&
                   object->actions.empty() && !object->states.focusable,
               "one non-interactive accessible name per shortcut, no per-chip nodes");
        expect(!scroll->scrollbar.visible() && !scroll->hscrollbar.visible(),
               "the compact shortcut reference opens without scrolling");
        shortcut_columns(modal);
        modal.size(480, 240); // Exercise keyboard scrolling only under constraint.
        const auto keys = Fl::e_keysym;
        const auto state = Fl::e_state;
        Fl::focus(ok);
        Fl::e_state = 0;
        for (const auto &[key, at_top] :
             {std::pair{FL_Home, true}, std::pair{FL_End, false}, std::pair{FL_Home, true}}) {
          Fl::e_keysym = key;
          expect(modal.handle(FL_KEYDOWN) == 1 && (scroll->yposition() == 0) == at_top &&
                     Fl::focus() == ok,
                 "keyboard scroll keeps focus on OK");
        }
        Fl::e_keysym = keys;
        Fl::e_state = state;
      }
      inspect(modal);
    });
    editor::show_shortcuts_dialog(owner);
  }
  {
    DuringModal probe(inspect);
    editor::show_text_dialog(owner, "Options — LayerE", "Options content");
  }
  {
    DuringModal probe(inspect);
    editor::show_about_dialog(owner, "LayerD offline", "Accessibility fixture");
  }
}
void named_color_chooser_and_roles() {
  Fl_Window owner(400, 250);
  Fl_Value_Input number(10, 10, 100, 28, "Number");
  Fl_Slider slider(10, 50, 200, 28, "Slider");
  Fl_Scrollbar scrollbar(10, 90, 200, 28, "Scrollbar");
  Fl_Button opener(10, 130, 120, 28, "Choose color...");
  owner.end();
  owner.show();
  Fl::check();
  a11y::FltkTree tree;
  auto snapshot = tree.snapshot();
  const auto *number_node = find(tree, snapshot, number);
  const auto *slider_node = find(tree, snapshot, slider);
  const auto *scrollbar_node = find(tree, snapshot, scrollbar);
  expect(number_node && slider_node && scrollbar_node &&
             number_node->role == a11y::Role::number_field &&
             slider_node->role == a11y::Role::slider &&
             scrollbar_node->role == a11y::Role::scroll_bar,
         "LNX-04 concrete valuators have spin/slider/scrollbar roles");
  const auto choice = editor::overlay_color_choice({0x50BAC8, 0x202A31, 0x80D8E8, 0xF1F5F7, true},
                                                   editor::OverlayColorPart::fill, "panel fixture");
  {
    DuringModal probe([&](Fl_Window &modal) {
      struct Close {
        Fl_Window &window;
        ~Close() { window.hide(); }
      } guard{modal};
      const auto field = [&](std::string_view label) {
        for (const auto &[id, node] : tree.snapshot().nodes) {
          if (node.name != label) continue;
          if (auto target = tree.target(id);
              target && target->widget && modal.contains(target->widget))
            if (auto *input = dynamic_cast<Fl_Input *>(target->widget)) return input;
        }
        return static_cast<Fl_Input *>(nullptr);
      };
      auto *red = field("Red");
      auto *green = field("Green");
      auto *blue = field("Blue");
      auto *hex = field("Hex");
      auto *palette = control<Fl_Group>(modal, "Palette");
      auto *teal = control<Fl_Button>(modal, "Teal #50BAC8, 15 of 24");
      auto *sky = control<Fl_Button>(modal, "Sky blue #5DADE2, 16 of 24");
      auto *ok = control<Fl_Button>(modal, "OK");
      if (!expect(red && green && blue && hex && palette && teal && sky && ok,
                  "LNX-04 picker names its radio and value controls"))
        return;
      snapshot = tree.snapshot();
      const auto *group = find(tree, snapshot, *palette);
      const auto *swatch = find(tree, snapshot, *teal);
      expect(group && group->children.size() == 24 && swatch &&
                 swatch->role == a11y::Role::radio_button && swatch->states.checked &&
                 swatch->description.find("Text 2.0") != std::string::npos &&
                 swatch->description.find("won't save") == std::string::npos,
             "the named palette radio reports its own advisory contrast and checked state");
      for (auto *channel : {red, green, blue}) {
        const auto *node = find(tree, snapshot, *channel);
        expect(node && node->role == a11y::Role::number_field && node->range &&
                   node->range->minimum == 0 && node->range->maximum == 255 &&
                   node->range->step == 1,
               "RGB channels expose their numeric domain");
      }
      expect(hex->textfont() == FL_COURIER, "Hex uses the native mono face");

      // Each swatch speaks its own contrast with the bar's text, so moving the
      // selection cannot change what any of them says.
      auto *graphite = control<Fl_Button>(modal, "Graphite #1F1F1F, 1 of 24");
      auto *charcoal = control<Fl_Button>(modal, "Charcoal #2D2D2D, 2 of 24");
      if (!expect(graphite && charcoal, "the picker offers Graphite and Charcoal")) return;
      const auto descriptions = [&] {
        std::vector<std::string> spoken;
        for (int i = 0; i < palette->children(); ++i)
          spoken.push_back(editor::accessibility::accessible_description(*palette->child(i)));
        return spoken;
      };
      const auto before = descriptions();
      bool each_own = before.size() == editor::color_palette.size();
      for (std::size_t i = 0; each_own && i < before.size(); ++i)
        each_own = before[i].starts_with("Text " +
                                         editor::contrast_ratio_label(editor::rgb_contrast_ratio(
                                             editor::color_palette[i].value, 0xF1F5F7)) +
                                         " needs ");
      expect(each_own, "each swatch describes the contrast of its own color");
      graphite->do_callback();
      expect(graphite->value() && before.size() > 1 && before[0] == "Text 15.0:1 needs 4.5:1" &&
                 before[1] == "Text 12.5:1 needs 4.5:1" && descriptions() == before,
             "Graphite and Charcoal describe different contrasts while Graphite is selected");
      charcoal->do_callback();
      expect(charcoal->value() && !graphite->value() && descriptions() == before,
             "selecting Charcoal changes no swatch's description");
      teal->do_callback();
      expect(teal->value() && std::string_view(hex->value()) == "#50BAC8",
             "selecting Teal again restores the initial color");

      const auto send = [&](int symbol, int mods = 0) {
        const int key = Fl::e_keysym, state = Fl::e_state, len = Fl::e_length;
        Fl::e_keysym = symbol;
        Fl::e_state = mods;
        Fl::e_length = 0;
        Fl::handle(FL_KEYDOWN, &modal);
        Fl::e_keysym = key;
        Fl::e_state = state;
        Fl::e_length = len;
      };
      (void)teal->take_focus();
      send(FL_Right);
      expect(Fl::focus() == sky && sky->value() && !teal->value() &&
                 std::string_view(hex->value()) == "#5DADE2",
             "arrow switches the selected swatch and synchronizes Hex");
      send(FL_Tab);
      expect(Fl::focus() == red, "palette is one Tab stop before the RGB fields");
      send(FL_Tab, FL_SHIFT);
      expect(Fl::focus() == sky, "Shift+Tab returns to the active swatch");

      (void)hex->take_focus();
      hex->value("#1");
      hex->do_callback();
      snapshot = tree.snapshot();
      const auto *invalid = find(tree, snapshot, *hex);
      expect(invalid && invalid->description.find("Hex must be #RRGGBB.") != std::string::npos &&
                 !ok->active() && std::string_view(red->value()) == "93",
             "invalid Hex explains itself, preserves the last valid RGB and disables OK");
      send(FL_KP_Enter);
      expect(modal.shown(), "invalid Hex cannot accept with Enter");
      hex->value("#102030");
      hex->do_callback();
      (void)red->take_focus();
      send(FL_Up);
      expect(ok->active() && std::string_view(hex->value()) == "#112030",
             "valid Hex re-enables OK and a channel step updates Hex");
      send(FL_Escape);
      expect(!modal.shown(), "Escape cancels after a valid change");
    });
    expect(!editor::choose_color(opener, choice) && Fl::focus() == &opener,
           "LNX-04 cancel returns no color and restores the opener");
  }
  {
    const auto textless =
        editor::overlay_color_choice({0x50BAC8, 0x202A31, 0x80D8E8, 0xF1F5F7, false},
                                     editor::OverlayColorPart::fill, "panel fixture");
    DuringModal probe([](Fl_Window &modal) {
      struct Close {
        Fl_Window &window;
        ~Close() { window.hide(); }
      } guard{modal};
      auto *palette = control<Fl_Group>(modal, "Palette");
      if (!expect(palette && palette->children() == 24, "the picker shows its palette")) return;
      bool silent = true;
      for (int i = 0; i < palette->children(); ++i)
        silent =
            silent && editor::accessibility::accessible_description(*palette->child(i)).empty();
      expect(silent, "swatches without contrast targets have no description");
    });
    expect(!editor::choose_color(opener, textless), "closing the picker returns no color");
  }
  {
    DuringModal probe([](Fl_Window &modal) {
      if (auto *ok = control<Fl_Button>(modal, "OK"))
        ok->do_callback();
      else
        modal.hide();
    });
    expect(editor::choose_color(opener, choice) == 0x50BAC8,
           "an overlay warning never refuses the initial value");
  }
  owner.hide();
}

void import_review_checks_destinations() {
  const layerc::test::EditorTestEnvironment isolated("layerc-import-review");
  const auto directory = layerc::platform::profile_directory();
  const auto source = isolated.path() / "incoming.json";
  const auto existing = directory / "existing.json";
  const auto collision = directory / source.filename();
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "review.exe";
  profile.name = "@Profile & Tools";
  const auto original = layerc::core::serialize_profile_json(profile);
  profile.id += "-other";
  const auto other = layerc::core::serialize_profile_json(profile);
  if (!expect(layerc::test::write_file(source, original) &&
                  layerc::test::write_file(existing, original) &&
                  layerc::test::write_file(collision, other),
              "seed separate ID and filename conflicts"))
    return;

  editor::EditorSession session(directory);
  auto result = session.plan_import(source);
  auto *plan = std::get_if<editor::ImportPlan>(&result);
  if (!expect(plan && plan->rows.size() == 1 && plan->rows[0].collides,
              "initial import offers the colliding row"))
    return;
  Fl_Window owner(400, 250);
  Fl_Button opener(12, 12, 100, editor::kit::metric(editor::kit::Metric::control_height), "Opener");
  owner.end();
  owner.show();
  opener.take_focus();
  Fl::check();
  std::string reviewed_filename;
  {
    DuringModal probe([&](Fl_Window &modal) {
      auto *all = control<Fl_Button>(modal, "Select &all");
      auto *none = control<Fl_Button>(modal, "Select &none");
      auto *review = control<Fl_Button>(modal, "&Review");
      auto *import = control<Fl_Button>(modal, "&Import");
      auto *check = control<editor::kit::CheckBox>(modal, profile.name);
      auto *action = control<editor::EditorChoice>(modal, "Action for " + profile.name);
      if (!expect(all && none && review && import && check && action,
                  "import exposes all review controls")) {
        modal.hide();
        return;
      }
      a11y::FltkTree tree;
      const auto initial = tree.snapshot();
      const auto *row = find(tree, initial, *check);
      expect(
          row && row->role == a11y::Role::check_box && row->states.checked &&
              row->name == profile.name && row->description == "Existing profile collision." &&
              Fl::focus() == check && action->value() == 0 && !import->active_r(),
          "included row has its literal name, collision description, focus and safe Copy default");
      const int wide = modal.w() + editor::kit::scaled(80),
                tall = modal.h() + editor::kit::scaled(120);
      modal.size(wide, tall);
      expect(modal.w() == wide && modal.h() == tall, "the import review can be resized");

      none->do_callback();
      expect(!check->value() && !action->active_r() && !review->active_r() && !import->active_r(),
             "empty selection disables every review and commit path");
      all->do_callback();
      expect(check->value() && action->active_r() && review->active_r(),
             "Select all restores inclusion");
      action->value(1);
      action->do_callback();
      review->do_callback();
      const auto failure = editor::accessibility::accessible_description(*import);
      expect(modal.shown() && !import->active_r() &&
                 failure.find("conflict with different files") != std::string::npos &&
                 failure.find("No files changed.") != std::string::npos,
             "ambiguous replacement is refused in place with an accessible explanation");
      action->value(0);
      action->do_callback();
      review->take_focus();
      review->do_callback();
      review->do_callback();
      reviewed_filename = plan->rows[0].filename;
      const auto destination = reviewed_filename + " — copy";
      expect(modal.shown() && import->active_r() &&
                 reviewed_filename != collision.filename().string() &&
                 control<Fl_Box>(modal, destination) &&
                 editor::accessibility::accessible_description(*check) == destination,
             "review twice shows the exact copy destination without accepting");
      expect(modal.w() == wide && modal.h() == tall, "reviewing keeps the size the user chose");
      check->value(0);
      check->do_callback();
      expect(!import->active_r() && !control<Fl_Box>(modal, destination),
             "changing a reviewed choice disables Import and removes the stale destination");
      all->do_callback();
      review->do_callback();
      const int old_key = Fl::e_keysym, old_state = Fl::e_state;
      Fl::e_keysym = FL_Escape;
      Fl::e_state = 0;
      expect(modal.handle(FL_KEYDOWN) == 1 && !modal.shown(), "Escape cancels a reviewed import");
      Fl::e_keysym = old_key;
      Fl::e_state = old_state;
      if (modal.shown()) modal.hide();
    });
    expect(!editor::review_profile_import(owner, session, *plan, nullptr) && Fl::focus() == &opener,
           "closed review restores its opener without accepting");
  }
  expect(!reviewed_filename.empty() && !std::filesystem::exists(directory / reviewed_filename) &&
             layerc::test::read_file(existing) == original &&
             layerc::test::read_file(collision) == other,
         "failed, previewed, and canceled choices do not publish files");

  {
    DuringModal probe([&](Fl_Window &modal) {
      auto *review = control<Fl_Button>(modal, "&Review");
      auto *import = control<Fl_Button>(modal, "&Import");
      if (expect(review && import, "second review has separate actions")) {
        review->do_callback();
        if (expect(import->active_r(), "a valid review authorizes final confirmation"))
          import->do_callback();
      }
      if (modal.shown()) modal.hide();
    });
    expect(editor::review_profile_import(owner, session, *plan, nullptr) &&
               !std::filesystem::exists(directory / plan->rows[0].filename),
           "accepting the dialog returns a reviewed plan without publishing");
  }
  owner.hide();
}
} // namespace
void linux_editor_review_regressions() {
  layerc::test::ScopedEnvironment backend("FLTK_BACKEND", std::filesystem::path("x11"));
  layerc::test::require_editor_window();
  scroll_focus_and_effective_extents();
  popup_semantics_and_recovery();
  popup_owner_changes_during_dispatch();
  text_dialog_layouts();
  named_color_chooser_and_roles();
  import_review_checks_destinations();
}
