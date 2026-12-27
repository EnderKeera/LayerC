#include "kit/pointer_state.hpp"

#include "kit/list_browser.hpp"

#include "editor_style.hpp"

#include <FL/Fl_Light_Button.H>
#include <FL/Fl_Window.H>

#include <algorithm>
#include <array>
#include <optional>

namespace layerc::editor::kit {
namespace {

std::optional<Fl_Widget_Tracker> hot_tracker, pressed_tracker, keyed_tracker;

Fl_Button *keyed_button(const Fl_Group &group, const Fl_Widget *pushed) {
  for (int i = 0; i < group.children(); ++i) {
    auto *widget = group.child(i);
    if (!widget->visible() || !widget->active()) continue;
    if (auto *nested = widget->as_group()) {
      if (auto *button = keyed_button(*nested, pushed)) return button;
    } else if (auto *button = dynamic_cast<Fl_Button *>(widget);
               button && button != pushed && button->type() == FL_NORMAL_BUTTON &&
               button->value() != 0 && !dynamic_cast<Fl_Light_Button *>(button)) {
      return button;
    }
  }
  return nullptr;
}

void repaint(Fl_Widget *widget) {
  if (!dynamic_cast<Fl_Button *>(widget) && !dynamic_cast<EditorChoice *>(widget) &&
      !dynamic_cast<ListBrowser *>(widget))
    return;
  if (widget->box() == FL_NO_BOX)
    widget->redraw_label();
  else
    widget->redraw();
}

void update(Fl_Widget *hot, Fl_Widget *pressed, Fl_Widget *keyed) {
  const auto old_hot = hot_widget(), old_pressed = pressed_widget(), old_keyed = keyed_widget();
  const bool hot_changed = old_hot != hot, pressed_changed = old_pressed != pressed,
             keyed_changed = old_keyed != keyed;
  if (hot_changed) hot_tracker.emplace(hot);
  if (pressed_changed) pressed_tracker.emplace(pressed);
  if (keyed_changed) keyed_tracker.emplace(keyed);
  const std::array changes{
      hot_changed ? old_hot : nullptr,         hot_changed ? hot : nullptr,
      pressed_changed ? old_pressed : nullptr, pressed_changed ? pressed : nullptr,
      keyed_changed ? old_keyed : nullptr,     keyed_changed ? keyed : nullptr};
  for (auto it = changes.begin(); it != changes.end(); ++it)
    if (*it && std::find(changes.begin(), it, *it) == it) repaint(*it);
}

} // namespace

void refresh_pointer_state(Fl_Window *handled_key_window) {
  auto *const pushed = Fl::pushed();
  auto *keyed = keyed_widget();
  if (handled_key_window) {
    keyed = handled_key_window->visible_r() && handled_key_window->active_r()
                ? keyed_button(*handled_key_window, pushed)
                : nullptr;
  } else if (const auto *button = dynamic_cast<const Fl_Button *>(keyed);
             button && (!button->value() || !button->visible_r() || !button->active_r())) {
    keyed = nullptr;
  }
  update(Fl::belowmouse(), pushed, keyed);
}

Fl_Widget *hot_widget() { return hot_tracker ? hot_tracker->widget() : nullptr; }
Fl_Widget *pressed_widget() { return pressed_tracker ? pressed_tracker->widget() : nullptr; }
Fl_Widget *keyed_widget() { return keyed_tracker ? keyed_tracker->widget() : nullptr; }

void set_pointer_state_for_test(Fl_Widget *hot, Fl_Widget *pressed, Fl_Widget *keyed) {
  update(hot, pressed, keyed);
}
void clear_pointer_state_for_test() { update(nullptr, nullptr, nullptr); }

} // namespace layerc::editor::kit
