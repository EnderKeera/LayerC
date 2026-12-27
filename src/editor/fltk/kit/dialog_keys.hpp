#pragma once

#include <FL/Fl_Double_Window.H>

class Fl_Button;

namespace layerc::editor::kit {

// Handles keys that bubble up from the focused control. The actions are
// children of this window and live for the lifetime of the dialog.
class DialogWindow : public Fl_Double_Window {
public:
  using Fl_Double_Window::Fl_Double_Window;
  void dialog_actions(Fl_Button &primary, Fl_Button &cancel);
  int handle(int event) override;
  void resize(int x, int y, int w, int h) override;
  // DialogFrame registers here so a user resize reaches the frame without
  // dialogs subclassing this window. The callback must tolerate the
  // re-entrant resize that the frame's own refit triggers.
  void set_resize_sink(void *data, void (*callback)(void *, int, int)) {
    sink_data_ = data;
    sink_ = callback;
  }

private:
  Fl_Button *primary_{};
  Fl_Button *cancel_{};
  void *sink_data_{};
  void (*sink_)(void *, int, int){};
};

} // namespace layerc::editor::kit
