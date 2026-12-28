#pragma once

#include "accessible_widgets.hpp"
#include "editor_style.hpp"
#include "empty_state_list.hpp"
#include "kit/field_error.hpp"
#include "kit/keyed_list_browser.hpp"
#include "kit/layout.hpp"
#include "kit/number_field.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Multiline_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Scroll.H>

#include <functional>
#include <span>
#include <vector>

namespace layerc::editor {
class RowFlow;

class ValidationOutput final : public EditorField<Fl_Output> {
public:
  using EditorField<Fl_Output>::EditorField;
  std::function<bool()> jump;

  int handle(const int event) override {
    const bool click =
        event == FL_RELEASE && Fl::event_button() == FL_LEFT_MOUSE && Fl::event_inside(this);
    const bool enter = event == FL_KEYDOWN && Fl::focus() == this &&
                       (Fl::event_key() == FL_Enter || Fl::event_key() == FL_KP_Enter);
    if ((click || enter) && jump && jump()) return 1;
    return EditorField<Fl_Output>::handle(event);
  }
};

using AutomationList = EmptyStateList<kit::KeyedListBrowser>;

// The Automation window's controls, which FLTK owns, and where each view puts
// them (automation_layout.cpp).
struct AutomationControls {
  Fl_Group *page{}, *basic{}, *advanced{}, *simulation{}, *live_view{}, *properties{},
      *action_fields{};
  AutomationList *automations{}, *nodes{};
  Fl_Choice *view{}, *preset{}, *palette{}, *event{}, *action{}, *sim_event{}, *speed{};
  Fl_Input *name{}, *rule_id{}, *source{}, *priority{}, *target{}, *value{};
  Fl_Input *sim_source{}, *sim_fields{}, *breakpoint{}, *assertions{};
  Fl_Check_Button *enabled{}, *repeating{}, *trace_enabled{};
  Fl_Multiline_Input *json{};
  ValidationOutput *validation{};
  Fl_Multiline_Output *state{}, *trace_state{};
  Fl_Scroll *state_scroll{};
  Fl_Button *create{}, *remove{}, *add{}, *erase{}, *apply{}, *json_apply{};
  Fl_Button *json_validate{}, *retry{};
  Fl_Button *reset{}, *step{}, *play{}, *event_add{}, *load_trace{}, *save_trace{}, *trace_replay{};
  // Why New automation, Add node and Validate / Apply JSON are disabled.
  Fl_Box *create_reason{}, *add_reason{}, *json_reason{};
  // The selected rule as a sentence, in place of `properties`
  // (automation_editor_sentence.cpp).
  Fl_Group *sentence{};
  Fl_Box *sentence_words{};
  Fl_Choice *when{}, *when_input{}, *when_cooldown{}, *when_timer{};
  Fl_Choice *then{}, *then_counter{}, *then_variable{}, *then_cooldown{}, *then_panel{},
      *then_timer{};
  kit::TextField *amount{}, *set_number{};
  Fl_Choice *set_state{}, *panel_state{};
  kit::NumberField *set_time{}, *panel_time{}, *timer_time{};
  Fl_Check_Button *timer_repeats{}, *as_fields{};
  Fl_Button *capture_input{}, *try_it{}, *wiring_go{};
  Fl_Box *panel_time_hint{}, *try_text{}, *try_note{}, *wiring_text{}, *fields_reason{};
  EditorStatusMark *try_mark{}, *wiring_mark{};
  struct KeyedLabel {
    kit::RowLabel *label;
    Fl_Widget *field;
  };
  std::vector<KeyedLabel> keyed_labels;
  int current_view{};

  struct Extent {
    int width, height;
  };
  // A dry pass (commit=false) only measures.
  Extent place(int x, int y, int width, bool commit) const;
  // Sizes the simulator's text to show all of it. The area around it scrolls,
  // and keeps its place from one step to the next.
  void place_state() const;

private:
  Extent place_basic(int x, int y, int width, bool commit) const;
  void place_basic_fields(RowFlow &flow, int x, bool with_view, bool commit) const;
  void place_sentence(RowFlow &flow) const;
  void place_basic_end(RowFlow &flow) const;
  void basic_columns(RowFlow &flow, bool with_view) const;
  [[nodiscard]] bool basic_splits(int width) const;
  Extent place_advanced(int x, int y, int width, bool commit) const;
  Extent place_simulation(int x, int y, int width, bool commit) const;
  Extent place_live(int x, int y, int width, bool commit) const;
};
} // namespace layerc::editor
