#include "fltk_actions.hpp"

#include "fltk_hooks.hpp"
#include "fltk_semantics.hpp"

#include "layerc/core/utf8.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Browser.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Input_.H>
#include <FL/Fl_Menu_.H>
#include <FL/Fl_Menu_Item.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Valuator.H>
#include <FL/Fl_Widget.H>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace layerc::editor::a11y {
namespace {

// Application callbacks may open modal dialogs, so, like GTK, they run from
// FLTK's own loop after the protocol call has returned; a deleted widget
// cancels its step.
std::vector<std::function<void()>> deferred;

ChangedHandler changed_handler = nullptr;
void *changed_handler_data = nullptr;

// A bridge that published a tree hears about every action that took effect;
// the hook only marks that tree stale, so it never walks here.
void notify_changed() {
  if (changed_handler != nullptr) changed_handler(changed_handler_data);
}

void run_deferred(void *) {
  auto steps = std::move(deferred);
  deferred.clear();
  for (auto &step : steps) step();
}

void defer(Fl_Widget *widget, std::function<void(Fl_Widget &)> step) {
  auto tracker = std::make_shared<Fl_Widget_Tracker>(widget);
  if (deferred.empty()) Fl::add_timeout(0.0, run_deferred);
  deferred.push_back([tracker, step = std::move(step)] {
    if (auto *live_widget = tracker->widget();
        live_widget && live_widget->active_r() && modal_allows(*live_widget)) {
      step(*live_widget);
      notify_changed();
    }
  });
}

void queue_callback(Fl_Widget &widget) {
  defer(&widget, [](Fl_Widget &target) { target.do_callback(); });
}

Fl_Input_ *input_of(const Target &target) {
  return target.kind == TargetKind::widget || target.kind == TargetKind::number_edit
             ? dynamic_cast<Fl_Input_ *>(target.widget)
             : nullptr;
}

Fl_Valuator *valuator_of(const Target &target) {
  if (target.kind != TargetKind::widget || target.widget == nullptr) return nullptr;
  return dynamic_cast<Fl_Valuator *>(target.widget);
}

std::string field_text(const Fl_Input_ &field) {
  return field.value() != nullptr
             ? std::string(field.value(), static_cast<std::size_t>(field.size()))
             : std::string{};
}

// A byte offset the model can publish: inside the text and on a code point
// boundary. The adaptors translate their own units before they get here.
bool addressable(const std::string &text, std::size_t offset) {
  return offset <= text.size() &&
         (offset == text.size() || (static_cast<unsigned char>(text[offset]) & 0xc0U) != 0x80U);
}

// The field a text action may read offsets from, or nullptr when its value is
// not what the model exported.
Fl_Input_ *addressable_field(const Target &target, std::string &text) {
  auto *field = input_of(target);
  if (field == nullptr) return nullptr;
  text = field_text(*field);
  return core::is_valid_utf8(text) ? field : nullptr;
}

} // namespace

void set_changed_handler(ChangedHandler handler, void *data) {
  changed_handler = handler;
  changed_handler_data = data;
}

void cancel_deferred() {
  Fl::remove_timeout(run_deferred);
  deferred.clear();
}

// Actions invoke the application's own callbacks; no input is synthesized.
bool activate(const Target &target) {
  auto *widget = target.widget;
  if (widget == nullptr || !enabled(target) ||
      (target.kind == TargetKind::menu_item ? !widget->visible_r() : !showing(target)))
    return false;
  if (target.kind == TargetKind::menu_item) {
    auto *menu = static_cast<Fl_Menu_ *>(widget);
    const auto *item = menu_item_of(target);
    if (!item || !item->label() || !item->activevisible()) return false;
    const auto revision = popup_revision(*menu);
    const bool tracking = revision != 0 || popup_owner() == menu;
    // A visible popup row may only be chosen by its own tracking session.
    if (tracking && !showing(target)) return false;
    defer(menu,
          [index = target.index, revision, tracking, array = menu->menu()](Fl_Widget &chosen) {
            auto &owner = static_cast<Fl_Menu_ &>(chosen);
            if (popup_revision(owner) != revision || owner.menu() != array) return;
            if (tracking) {
              (void)popup_pick(owner, index);
              return;
            }
            const auto *live_item = menu_item_of({&owner, TargetKind::menu_item, index});
            if (!live_item || !live_item->label() || !live_item->activevisible()) return;
            if (live_item->submenu())
              (void)popup_open(owner, index);
            else
              (void)owner.picked(live_item);
          });
    return true;
  }
  const auto kind = target.kind;
  const int index = target.index;
  defer(widget, [kind, index, key = row_identity(target)](Fl_Widget &chosen) {
    if (kind == TargetKind::row) {
      auto &list = static_cast<Fl_Browser &>(chosen);
      if (!key || key != row_identity({&list, kind, index})) return;
      list.value(index);
      list.redraw();
      // Application callbacks may destroy the list or its window.
      list.do_callback();
    } else if (auto *tabs = dynamic_cast<Fl_Tabs *>(chosen.parent())) {
      const bool changed = tabs->value(&chosen) != 0;
      tabs->redraw();
      if (changed) tabs->do_callback();
    } else if (auto *button = dynamic_cast<Fl_Button *>(&chosen);
               button != nullptr && button->type() == FL_RADIO_BUTTON) {
      button->setonly();
      button->do_callback();
    } else if (button != nullptr && button->type() == FL_TOGGLE_BUTTON) {
      button->value(!button->value());
      button->do_callback();
    } else {
      chosen.do_callback();
    }
  });
  return true;
}

bool toggle(const Target &target) {
  if (target.kind != TargetKind::row) return activate(target);
  const auto *rows = dynamic_cast<const RowGeometry *>(target.widget);
  if (rows == nullptr || !rows->row_checked(target.index) || !enabled(target) || !showing(target))
    return false;
  defer(target.widget, [index = target.index, key = row_identity(target)](Fl_Widget &chosen) {
    if (!key || key != row_identity({&chosen, TargetKind::row, index})) return;
    if (auto *live_rows = dynamic_cast<RowGeometry *>(&chosen)) live_rows->toggle_row(index);
  });
  return true;
}

bool grab_focus(const Target &target) {
  auto *widget = target.widget;
  if (widget == nullptr || !showing(target) || !enabled(target)) return false;
  if (target.kind == TargetKind::menu_item) {
    // An open menu's focus is its highlighted row; no callback runs for it.
    if (popup_owner() != widget || !popup_highlight(static_cast<Fl_Menu_ &>(*widget), target.index))
      return false;
    notify_changed();
    return true;
  }
  // take_focus() runs unfocus/focus handlers that may open a modal; like every
  // action, it runs from FLTK's loop rather than inside this call.
  const bool accepted = target.kind == TargetKind::row || widget->visible_focus();
  if (!accepted) return false;
  // An open menu takes the keys, and restores the earlier focus when it ends.
  popup_cancel();
  const auto key = row_identity(target);
  defer(widget, [target, key](Fl_Widget &chosen) {
    if (target.kind != TargetKind::row || (key && key == row_identity(target)))
      (void)chosen.take_focus();
  });
  if (target.kind == TargetKind::row) {
    defer(widget, [row = target.index, key](Fl_Widget &chosen) {
      auto &list = static_cast<Fl_Browser &>(chosen);
      if (!key || key != row_identity({&list, TargetKind::row, row})) return;
      list.value(row);
      list.do_callback();
    });
  }
  widget->redraw();
  return true;
}

bool set_caret(const Target &target, std::size_t offset) {
  std::string text;
  auto *field = addressable_field(target, text);
  if (field == nullptr || !addressable(text, offset)) return false;
  field->insert_position(static_cast<int>(offset));
  field->redraw();
  notify_changed();
  return true;
}

bool select_text(const Target &target, std::size_t anchor, std::size_t caret) {
  std::string text;
  auto *field = addressable_field(target, text);
  if (field == nullptr || !addressable(text, anchor) || !addressable(text, caret)) return false;
  field->insert_position(static_cast<int>(caret), static_cast<int>(anchor));
  field->redraw();
  notify_changed();
  return true;
}

// Edits go through the field's own callback, exactly like typed text.
bool set_text(const Target &target, std::string_view text) {
  auto *field = input_of(target);
  if (field == nullptr || !editable(target) || !core::is_valid_utf8(text)) return false;
  field->value(text.data(), static_cast<int>(text.size()));
  field->redraw();
  queue_callback(*field);
  notify_changed();
  return true;
}

bool insert_text(const Target &target, std::size_t offset, std::string_view text) {
  auto *field = input_of(target);
  std::string value;
  if (field == nullptr || !editable(target) || !core::is_valid_utf8(text)) return false;
  value = field_text(*field);
  if (!addressable(value, offset)) return false;
  value.insert(offset, text.data(), text.size());
  // value() never runs callbacks; replace() would run FL_WHEN_CHANGED ones
  // inside this protocol call, before the deferred callback repeats them.
  field->value(value.data(), static_cast<int>(value.size()));
  field->insert_position(static_cast<int>(offset + text.size()));
  field->redraw();
  queue_callback(*field);
  notify_changed();
  return true;
}

bool delete_text(const Target &target, std::size_t begin, std::size_t end) {
  auto *field = input_of(target);
  std::string value;
  if (field == nullptr || !editable(target) || !addressable_field(target, value)) return false;
  if (begin > end || !addressable(value, begin) || !addressable(value, end)) return false;
  value.erase(begin, end - begin);
  field->value(value.data(), static_cast<int>(value.size()));
  field->insert_position(static_cast<int>(begin));
  field->redraw();
  queue_callback(*field);
  notify_changed();
  return true;
}

bool set_number(const Target &target, double value) {
  if (target.kind != TargetKind::widget || !target.widget || !std::isfinite(value)) return false;
  if (auto *field = dynamic_cast<NumberValue *>(target.widget)) {
    if (!editable(target)) return false;
    const auto range = field->number_range();
    if (!range || value < range->minimum || value > range->maximum) return false;
    if (field->replace_number(value)) {
      target.widget->redraw();
      queue_callback(*target.widget);
      notify_changed();
    }
    return true;
  }
  auto *valuator = valuator_of(target);
  if (valuator == nullptr || !enabled(target) || !showing(target)) return false;
  const auto low = std::min(valuator->minimum(), valuator->maximum());
  const auto high = std::max(valuator->minimum(), valuator->maximum());
  if (value < low || value > high) return false;
  if (valuator->value(value)) {
    notify_changed();
    queue_callback(*valuator);
  }
  valuator->redraw();
  return true;
}

bool expand(const Target &target) {
  auto *menu = expansion_menu(target);
  if (menu == nullptr || !expansion_published(target) || expanded_now(target)) return false;
  // A popup runs its own modal loop, so it opens from FLTK's loop and only when
  // a frontend owns popups; otherwise the caller sees the failure.
  if (!popup_supported() || !enabled(target) || !showing(target)) return false;
  const int index = target.kind == TargetKind::menu_item ? target.index : -1;
  defer(menu, [index, revision = popup_revision(*menu), array = menu->menu()](Fl_Widget &widget) {
    auto &owner = static_cast<Fl_Menu_ &>(widget);
    if (popup_revision(owner) == revision && owner.menu() == array) (void)popup_open(owner, index);
  });
  return true;
}

bool collapse(const Target &target) {
  auto *menu = expansion_menu(target);
  const int index = target.kind == TargetKind::menu_item ? target.index : -1;
  if (menu == nullptr || !expanded_now(target) || !popup_dismiss(*menu, index)) return false;
  notify_changed();
  return true;
}

bool scroll_to(const Target &target, double horizontal, double vertical) {
  if ((horizontal < 0 && vertical < 0) || !set_scroll(target, horizontal, vertical)) return false;
  notify_changed();
  return true;
}

} // namespace layerc::editor::a11y
