#include "kit/dialog_keys.hpp"
#include "test_support.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Multi_Browser.H>
#include <FL/Fl_Multiline_Input.H>
#include <FL/Fl_Multiline_Output.H>

#include <string_view>

// Deliver only to the fixture, through FLTK's normal focus/parent dispatch.
namespace layerc::test {
void press_dialog_key(Fl_Window &window, int key) {
  const int event = Fl::e_number, symbol = Fl::e_keysym, original = Fl::e_original_keysym,
            state = Fl::e_state, length = Fl::e_length;
  auto *text = Fl::e_text;
  char input[]{key == FL_Escape ? '\033' : '\r', '\0'};
  Fl::e_keysym = Fl::e_original_keysym = key;
  Fl::e_state = 0;
  Fl::e_text = input;
  Fl::e_length = 1;
  Fl::handle(FL_KEYDOWN, &window);
  Fl::e_number = event;
  Fl::e_keysym = symbol;
  Fl::e_original_keysym = original;
  Fl::e_state = state;
  Fl::e_text = text;
  Fl::e_length = length;
}
} // namespace layerc::test

namespace {
using layerc::test::expect;
using layerc::test::press_dialog_key;

class GrabPopup final : public Fl_Window {
public:
  using Fl_Window::Fl_Window;
  int escapes{};
  int handle(int event) override {
    if (event == FL_KEYDOWN && Fl::event_key() == FL_Escape) {
      ++escapes;
      return 1;
    }
    return Fl_Window::handle(event);
  }
};

void count(Fl_Widget *, void *data) { ++*static_cast<int *>(data); }
} // namespace

void fltk_kit_dialog_keys_contracts() {
  layerc::editor::kit::DialogWindow window(300, 220);
  Fl_Input line(5, 5, 150, 25);
  Fl_Multiline_Input multi(5, 35, 150, 55);
  Fl_Multiline_Output output(5, 95, 150, 55);
  Fl_Multi_Browser browser(165, 5, 130, 145);
  Fl_Button ok(5, 165, 90, 25, "OK"), cancel(100, 165, 90, 25, "Cancel");
  window.end();
  int accepted{}, cancelled{}, rows{}, window_closes{};
  ok.callback(count, &accepted);
  cancel.callback(count, &cancelled);
  window.callback(count, &window_closes);
  browser.add("Row one");
  browser.value(1);
  browser.when(FL_WHEN_ENTER_KEY);
  browser.callback(count, &rows);
  const int children = window.children();
  window.dialog_actions(ok, cancel);
  expect(window.children() == children, "registering actions adds no accessibility object");
  window.show();
  Fl::check();
  const auto press = [&](Fl_Widget &focus, int key) {
    Fl::focus(&focus);
    press_dialog_key(window, key);
  };
  press(line, FL_Enter);
  press(line, FL_KP_Enter);
  expect(accepted == 2 && !cancelled,
         "both Enter keys invoke the primary from a single-line input");
  press(multi, FL_Enter);
  press(multi, FL_KP_Enter);
  expect(std::string_view(multi.value()) == "\n\n" && accepted == 2,
         "both Enter keys insert a newline in the multiline input instead of invoking the primary");
  press(browser, FL_Enter);
  expect(rows == 1 && accepted == 2, "a browser keeps Enter to activate its row");
  press(output, FL_Enter);
  expect(accepted == 3 && !*output.value(),
         "read-only multiline output lets Enter reach the primary");
  press(cancel, FL_Enter);
  expect(accepted == 3 && cancelled == 1, "focused Cancel is the push button activated by Enter");
  ok.deactivate();
  press(line, FL_Enter);
  ok.activate();
  ok.hide();
  press(line, FL_KP_Enter);
  expect(accepted == 3 && cancelled == 1 && window.shown() && Fl::focus() == &line,
         "an inactive or hidden primary has no callback, close or focus fallback");
  ok.show();
  press(multi, FL_Escape);
  expect(cancelled == 2 && !window_closes && window.shown(),
         "Esc in multiline runs the cancel callback, not the default window close");

  GrabPopup popup(100, 60);
  popup.end();
  popup.show();
  Fl::grab(&popup);
  press_dialog_key(window, FL_Escape);
  Fl::grab(nullptr);
  expect(popup.escapes == 1 && cancelled == 2 && window.shown(), "a grabbed popup owns Esc");
  popup.hide();

  int sibling_calls{};
  {
    layerc::editor::kit::DialogWindow sibling(160, 80);
    Fl_Input field(5, 5, 150, 25);
    Fl_Button close(5, 40, 90, 25, "Close");
    sibling.end();
    close.callback(count, &sibling_calls);
    sibling.dialog_actions(close, close);
    sibling.show();
    Fl::focus(&field);
    press_dialog_key(sibling, FL_Escape);
    expect(sibling_calls == 1 && cancelled == 2, "an open sibling has its own cancel action");
  }
  press(line, FL_Enter);
  expect(accepted == 4 && sibling_calls == 1,
         "destroying the sibling leaves the original actions intact");
  window.hide();
}
