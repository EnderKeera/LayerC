#pragma once

#include "accessible_widgets.hpp"
#include "editor_menus.hpp"
#include "editor_style.hpp"
#include "kit/keyed_list_browser.hpp"
#include "kit/layout.hpp"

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
    const bool click = event == FL_RELEASE && Fl::event_button() == FL_LEFT_MOUSE &&
                       Fl::event_inside(this);
    const bool enter = event == FL_KEYDOWN && Fl::focus() == this &&
                       (Fl::event_key() == FL_Enter || Fl::event_key() == FL_KP_Enter);
    if ((click || enter) && jump && jump()) return 1;
    return EditorField<Fl_Output>::handle(event);
  }
};

// An automation list with the shared empty-state painting: rows stay real
// (no fake rows), and the empty copy only shows while the list is empty.
// The copy pointers name static literals owned by the refresh code.
class AutomationList final : public kit::KeyedListBrowser, public PaintedTextSource {
public:
  using kit::KeyedListBrowser::KeyedListBrowser;
  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    return editor_empty_list_text();
  }
  // Sets (or clears, with nullptr) the empty copy and its accessible
  // description together, and repaints even between two empty copies.
  void set_empty_state(const EditorEmptyState *copy) {
    empty_copy_ = copy;
    accessibility::set_accessible_description(
        *this, copy != nullptr && copy->hint ? copy->hint : "");
    redraw();
  }

protected:
  void draw() override {
    kit::ListBrowser::draw();
    if (empty_copy_ != nullptr && size() == 0)
      draw_editor_empty_state(viewport(), *empty_copy_, textfont(), textsize());
  }

private:
  const EditorEmptyState *empty_copy_{};
};

// The Automation window's controls, which FLTK owns, and where each view puts
// them (automation_layout.cpp).
struct AutomationControls {
  Fl_Group *page{}, *basic{}, *advanced{}, *simulation{}, *live_view{}, *properties{}, *action_fields{};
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
  struct KeyedLabel {
    kit::RowLabel *label;
    Fl_Widget *field;
  };
  std::vector<KeyedLabel> keyed_labels;
  int current_view{};

  struct Extent { int width, height; };
  // A dry pass (commit=false) only measures.
  Extent place(int x, int y, int width, bool commit) const;

private:
  Extent place_basic(int x, int y, int width, bool commit) const;
  void place_basic_fields(RowFlow &flow, int x, bool with_view, bool commit) const;
  void basic_columns(RowFlow &flow, bool with_view) const;
  [[nodiscard]] bool basic_splits(int width) const;
  Extent place_advanced(int x, int y, int width, bool commit) const;
  Extent place_simulation(int x, int y, int width, bool commit) const;
  Extent place_live(int x, int y, int width, bool commit) const;
};
} // namespace layerc::editor
