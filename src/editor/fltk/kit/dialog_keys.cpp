#include "kit/dialog_keys.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>

namespace layerc::editor::kit {

void DialogWindow::resize(const int x, const int y, const int w, const int h) {
  Fl_Double_Window::resize(x, y, w, h);
  if (sink_) sink_(sink_data_, w, h);
}

void DialogWindow::dialog_actions(Fl_Button &primary, Fl_Button &cancel) {
  primary_ = &primary;
  cancel_ = &cancel;
}

int DialogWindow::handle(const int event) {
  // KEYDOWN bubbles from focus to its parents. SHORTCUT is only needed if
  // there is no focus at all; normally FLTK offers it to the pointer window.
  const auto *focus = Fl::focus();
  if ((event == FL_KEYDOWN || (event == FL_SHORTCUT && !focus && Fl::first_window() == this)) &&
      !Fl::grab() && !Fl::event_state(FL_SHIFT | FL_CTRL | FL_ALT | FL_META)) {
    Fl_Button *action = nullptr;
    switch (Fl::event_key()) {
    case FL_Enter:
    case FL_KP_Enter:
      action = primary_;
      if (auto *button = dynamic_cast<Fl_Button *>(Fl::focus());
          button && button->window() == this && button->type() == FL_NORMAL_BUTTON)
        action = button;
      break;
    case FL_Escape:
      action = cancel_;
      break;
    default:
      break;
    }
    if (action) {
      if (action->active_r() && action->visible_r()) action->do_callback(FL_REASON_SELECTED);
      return 1; // An unavailable action must not fall through to focus navigation or close.
    }
  }
  return Fl_Double_Window::handle(event);
}

} // namespace layerc::editor::kit
