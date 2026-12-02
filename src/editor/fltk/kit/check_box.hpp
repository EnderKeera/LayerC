#pragma once

#include "editor_geometry.hpp"
#include "kit/painters.hpp"

#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Round_Button.H>

namespace layerc::editor::kit {

struct CheckState {
  bool checked{}, enabled{true}, hot{}, pressed{}, focused{}, radio{};
};

EditorBounds paint_check_box(const EditorBounds &row, CheckState state, const ControlInk &ink);

class CheckBox final : public Fl_Check_Button {
public:
  using Fl_Check_Button::Fl_Check_Button;
private:
  void draw() override;
};

class RadioButton final : public Fl_Round_Button {
public:
  using Fl_Round_Button::Fl_Round_Button;
private:
  void draw() override;
};

} // namespace layerc::editor::kit
