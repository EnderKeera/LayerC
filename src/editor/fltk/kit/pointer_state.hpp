#pragma once

class Fl_Widget;
class Fl_Window;

namespace layerc::editor::kit {

void refresh_pointer_state(Fl_Window *handled_key_window = nullptr);
[[nodiscard]] Fl_Widget *hot_widget();
[[nodiscard]] Fl_Widget *pressed_widget();
[[nodiscard]] Fl_Widget *keyed_widget();
void set_pointer_state_for_test(Fl_Widget *hot, Fl_Widget *pressed, Fl_Widget *keyed = nullptr);
void clear_pointer_state_for_test();

} // namespace layerc::editor::kit
