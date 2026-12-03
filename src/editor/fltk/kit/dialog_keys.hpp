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

private:
  Fl_Button *primary_{};
  Fl_Button *cancel_{};
};

} // namespace layerc::editor::kit
