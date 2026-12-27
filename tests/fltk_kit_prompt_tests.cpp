#include "accessible_widgets.hpp"
#include "editor_style.hpp"
#include "prompt_dialog.hpp"
#include "test_support.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Input.H>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace layerc::test {
void press_dialog_key(Fl_Window &window, int key);
} // namespace layerc::test

namespace {
using layerc::test::expect;
using layerc::test::press_dialog_key;
namespace editor = layerc::editor;

struct Parts {
  std::vector<Fl_Button *> buttons;
  std::vector<Fl_Input *> inputs;
  std::vector<Fl_Widget *> all;
};

void collect(Fl_Group &group, Parts &parts) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    parts.all.push_back(child);
    if (auto *button = dynamic_cast<Fl_Button *>(child); button && button->visible_r())
      parts.buttons.push_back(button);
    if (auto *input = dynamic_cast<Fl_Input *>(child)) parts.inputs.push_back(input);
    if (auto *nested = dynamic_cast<Fl_Group *>(child)) collect(*nested, parts);
  }
}

Parts parts_of(Fl_Window &window) {
  Parts parts;
  collect(window, parts);
  std::sort(parts.buttons.begin(), parts.buttons.end(),
            [](const Fl_Button *a, const Fl_Button *b) { return a->x() < b->x(); });
  return parts;
}

Fl_Button *button_named(Fl_Window &window, const std::string &label) {
  for (auto *button : parts_of(window).buttons)
    if (button->label() && label == button->label()) return button;
  return nullptr;
}

// Acts on the prompt once it is the shown modal; a prompt that never
// appears or stays open after the act is closed so the test cannot hang.
class Script final {
public:
  explicit Script(std::function<void(Fl_Window &)> act) : act_(std::move(act)) {
    Fl::add_timeout(.01, tick, this);
  }
  ~Script() { Fl::remove_timeout(tick, this); }
  Script(const Script &) = delete;
  Script &operator=(const Script &) = delete;
  [[nodiscard]] bool ran() const noexcept { return ran_; }

private:
  static void tick(void *data) {
    auto &self = *static_cast<Script *>(data);
    auto *modal = Fl::modal();
    if (modal && modal->shown() && !self.ran_) {
      self.ran_ = true;
      self.act_(*modal);
    } else if (self.ran_) {
      if (!modal) return;
      if (++self.after_ > 50) {
        modal->hide();
        return;
      }
    } else if (++self.attempts_ > 300) {
      return;
    }
    Fl::repeat_timeout(.01, tick, data);
  }
  std::function<void(Fl_Window &)> act_;
  bool ran_{};
  int attempts_{};
  int after_{};
};

editor::PromptRequest request(Fl_Window *owner, std::vector<std::string> buttons) {
  editor::PromptRequest value;
  value.owner = owner;
  value.title = "Unsaved changes";
  value.text = "This profile has unsaved changes.";
  value.buttons = std::move(buttons);
  return value;
}
} // namespace

void fltk_kit_prompt_contracts() {
  Fl_Double_Window owner(200, 150, 640, 420, "Prompt owner");
  owner.end();
  owner.show();
  Fl::check();

  { // Order, right alignment, caption, centring and the chosen index.
    std::vector<std::string> order;
    std::vector<int> lefts;
    int right_gap{-1}, centre_dx{-1}, centre_dy{-1};
    std::string title;
    Script script([&](Fl_Window &modal) {
      title = modal.label() ? modal.label() : "";
      const auto parts = parts_of(modal);
      for (auto *button : parts.buttons) {
        order.emplace_back(button->label() ? button->label() : "");
        lefts.push_back(button->x());
      }
      if (!parts.buttons.empty())
        right_gap = modal.w() - (parts.buttons.back()->x() + parts.buttons.back()->w());
      centre_dx = std::abs((modal.x() + modal.w() / 2) - (owner.x() + owner.w() / 2));
      centre_dy = std::abs((modal.y() + modal.h() / 2) - (owner.y() + owner.h() / 2));
      if (auto *discard = button_named(modal, "Discard")) discard->do_callback();
    });
    const auto result = editor::run_prompt(request(&owner, {"Save", "Discard", "Cancel"}));
    expect(script.ran() && result.button == 1, "clicking the second button returns index 1");
    expect(order == std::vector<std::string>{"Save", "Discard", "Cancel"},
           "buttons keep the requested left-to-right order");
    expect(std::is_sorted(lefts.begin(), lefts.end()) && right_gap >= 0 &&
               right_gap <= owner.w() / 8,
           "the button row sits at the right edge");
    expect(title == "Unsaved changes", "the caption is the request title");
    expect(centre_dx <= 16 && centre_dy <= 16, "the prompt is centred on its owner");
  }

  { // Enter runs the primary (first) button.
    Script script([](Fl_Window &modal) { press_dialog_key(modal, FL_Enter); });
    const auto result = editor::run_prompt(request(&owner, {"Save", "Discard", "Cancel"}));
    expect(script.ran() && result.button == 0, "Enter returns the primary index 0");
  }

  { // Esc returns cancel_index; the default is the last button.
    Script esc_default([](Fl_Window &modal) { press_dialog_key(modal, FL_Escape); });
    const auto last = editor::run_prompt(request(&owner, {"Save", "Discard", "Cancel"}));
    expect(esc_default.ran() && last.button == 2, "Esc defaults to the last button");
  }
  {
    auto custom = request(&owner, {"Update shared", "Cancel", "Clone"});
    custom.cancel_index = 1;
    Script esc([](Fl_Window &modal) { press_dialog_key(modal, FL_Escape); });
    const auto result = editor::run_prompt(custom);
    expect(esc.ran() && result.button == 1, "Esc returns an explicit cancel_index");
  }

  { // Closing the window counts as cancel.
    Script close([](Fl_Window &modal) { modal.do_callback(); });
    const auto result = editor::run_prompt(request(&owner, {"Delete", "Cancel"}));
    expect(close.ran() && result.button == 1, "closing the window returns the cancel index");
  }

  { // Body text is literal and readable by accessibility; messages carry a mark.
    const std::string text = "Save 50% @ home & away";
    bool named{}, marked{};
    Script script([&](Fl_Window &modal) {
      for (auto *widget : parts_of(modal).all) {
        if (const auto name = editor::accessibility::accessible_name(*widget);
            name && *name == text)
          named = true;
        if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(widget);
            mark && mark->kind() == editor::StatusKind::failure)
          marked = true;
      }
      if (auto *ok = button_named(modal, "OK")) ok->do_callback();
    });
    editor::message_prompt(&owner, "Options — LayerE", text, editor::StatusKind::failure);
    expect(script.ran() && named, "'@' and '&' stay literal in the body's accessible text");
    expect(marked, "a message shows its status mark");
  }

  { // The input variant starts focused with its value and returns the edit.
    bool focused{};
    std::string initial;
    Script script([&](Fl_Window &modal) {
      const auto parts = parts_of(modal);
      if (parts.inputs.size() == 1) {
        auto *input = parts.inputs.front();
        initial = input->value() ? input->value() : "";
        focused = Fl::focus() == input;
        input->value("Renamed");
      }
      press_dialog_key(modal, FL_Enter);
    });
    auto save_as = request(&owner, {"OK", "Cancel"});
    save_as.title = "Save profile as";
    save_as.input = "Main (copy)";
    const auto result = editor::run_prompt(save_as);
    expect(script.ran() && initial == "Main (copy)" && focused,
           "the input shows its initial value and has focus");
    expect(result.button == 0 && result.input == "Renamed", "Enter in the input accepts the edit");
  }

  { // confirm_prompt is true only for the action button.
    Script esc([](Fl_Window &modal) { press_dialog_key(modal, FL_Escape); });
    expect(!editor::confirm_prompt(&owner, "Remove panel", "Remove this panel?", "Remove") &&
               esc.ran(),
           "Esc declines a confirmation");
    Script act([](Fl_Window &modal) {
      if (auto *remove = button_named(modal, "Remove")) remove->do_callback();
    });
    expect(editor::confirm_prompt(&owner, "Remove panel", "Remove this panel?", "Remove") &&
               act.ran(),
           "the action button accepts a confirmation");
  }

  { // An unbroken long word cannot widen the prompt past the screen.
    int width{};
    Script script([&](Fl_Window &modal) {
      width = modal.w();
      press_dialog_key(modal, FL_Escape);
    });
    editor::message_prompt(&owner, "Path", "C:/" + std::string(400, 'x'),
                           editor::StatusKind::warning);
    int sx{}, sy{}, sw{}, sh{};
    Fl::screen_work_area(sx, sy, sw, sh, owner.screen_num());
    expect(script.ran() && width > 0 && width <= sw, "a long word stays within the work area");
  }

  owner.hide();
  Fl::check();
}
