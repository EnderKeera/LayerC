// Keys, double-clicks and cut names in the editor's lists and closed drop-downs,
// as the Windows list controls had them. Events go straight to the widgets;
// nothing here is native input.
#include "linux_editor_widget_fixture.hpp"
#include "a11y/fltk_semantics.hpp"
#include "editor_popup.hpp"
#include "fltk_pixel_capture.hpp"
#include "kit/layout.hpp"
#include "kit/list_browser.hpp"
#include "kit/metrics.hpp"

#include <FL/Fl_Tooltip.H>
#include <FL/fl_utf8.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <optional>
#include <vector>

void editor_list_keys_tests();

namespace {
using namespace std::chrono_literals;
using Access = editor::EditorAppTestAccess;
using Command = editor::EditorCommand;
using editor::kit::Metric;
using layerc::test::fltk_pixels::PaintWindow;
using layerc::test::fltk_pixels::Pixels;

constexpr std::string_view ellipsis = "\xE2\x80\xA6";

struct EventState {
  int number{Fl::e_number}, key{Fl::e_keysym}, state{Fl::e_state}, length{Fl::e_length};
  int x{Fl::e_x}, y{Fl::e_y}, clicks{Fl::e_clicks}, dy{Fl::e_dy};
  char *text{Fl::e_text};
  EventState() = default;
  ~EventState() {
    Fl::e_number = number;
    Fl::e_keysym = key;
    Fl::e_state = state;
    Fl::e_length = length;
    Fl::e_x = x;
    Fl::e_y = y;
    Fl::e_clicks = clicks;
    Fl::e_dy = dy;
    Fl::e_text = text;
  }
  EventState(const EventState &) = delete;
  EventState &operator=(const EventState &) = delete;
};

int press(Fl_Widget &widget, const int key, std::string text = {}, const int state = 0) {
  const EventState restore;
  Fl::focus(&widget);
  Fl::e_number = FL_KEYDOWN;
  Fl::e_keysym = key;
  Fl::e_state = state;
  Fl::e_text = text.data();
  Fl::e_length = static_cast<int>(text.size());
  return widget.handle(FL_KEYDOWN);
}

// One key event for each character.
void type(Fl_Widget &widget, const std::string_view text) {
  for (std::size_t at = 0; at < text.size();) {
    int length = 0;
    const auto character = fl_utf8decode(text.data() + at, text.data() + text.size(), &length);
    (void)press(widget, static_cast<int>(character),
                std::string(text.substr(at, static_cast<std::size_t>(length))));
    at += static_cast<std::size_t>(length);
  }
}

int mouse(Fl_Widget &widget, const int event, const int x, const int y, const int clicks = 0,
          const int wheel = 0) {
  const EventState restore;
  Fl::e_number = event;
  Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
  Fl::e_state = event == FL_PUSH ? FL_BUTTON1 : 0;
  Fl::e_x = x;
  Fl::e_y = y;
  Fl::e_dy = wheel;
  Fl::e_clicks = clicks;
  return widget.handle(event);
}

// Counts callbacks, and can answer one as an editor that refuses the change.
struct Changes {
  int count{}, veto{};
};

void name_searches_keep_time() {
  const std::vector<std::string> names{"Dash", "Block", "Bravo", "Zeta"};
  const auto name = [&](const int entry) { return names[static_cast<std::size_t>(entry)]; };
  const editor::kit::TypeSearch::Clock::time_point start{100s};
  editor::kit::TypeSearch search;
  expect(!search.type(" ", start) && search.find(0, 4, name) == -1, "a Space starts no name");
  expect(search.type("b", start) && search.find(0, 4, name) == 1, "a letter finds the next name");
  expect(search.type("r", start + 900ms) && search.find(1, 4, name) == 2,
         "a letter within the pause extends the prefix");
  expect(search.type(" ", start + 1800ms) && search.find(2, 4, name) == -1,
         "a Space extends a prefix, and no match is no entry");
  expect(search.type("z", start + 1800ms + editor::kit::TypeSearch::pause) &&
             search.find(2, 4, name) == 3,
         "a letter after the pause starts a new prefix");
  expect(!search.type("\r", start + 3s) && !search.type("", start + 3s),
         "Enter and an empty text type nothing");
  expect(search.find(-1, 0, name) == -1, "an empty list has no match");
}

void list_keys_select_rows() {
  Fl_Double_Window window(320, 240);
  editor::kit::ListBrowser list(10, 10, 260, 200);
  window.end();
  Changes changes;
  list.callback(
      [](Fl_Widget *widget, void *data) {
        auto &seen = *static_cast<Changes *>(data);
        ++seen.count;
        if (seen.veto) static_cast<Fl_Hold_Browser *>(widget)->value(seen.veto);
      },
      &changes);
  window.show();
  Fl::check();

  (void)press(list, FL_Home);
  (void)press(list, FL_End);
  type(list, "a");
  expect(list.value() == 0 && changes.count == 0, "keys in an empty list do nothing");

  for (const char *row :
       {"Dash \xC2\xB7 6.5 s", "Block", "bravo two", "Bravo three", "\xC3\x84rger", "Zeta"})
    list.add(row);
  expect(press(list, FL_End) == 1 && list.value() == 6 && changes.count == 1,
         "End selects the last row through the callback");
  expect(press(list, FL_Home) == 1 && list.value() == 1 && changes.count == 2,
         "Home selects the first row through the callback");
  (void)press(list, FL_Home);
  expect(list.value() == 1 && changes.count == 2, "Home on the first row changes nothing");

  std::vector<int> steps;
  for (int step = 0; step < 4; ++step) {
    type(list, "b");
    steps.push_back(list.value());
  }
  expect(steps == std::vector<int>{2, 3, 4, 2} && changes.count == 6,
         "one repeated letter steps through its rows and starts again");
  (void)press(list, FL_Home);
  type(list, "bravo t");
  expect(list.value() == 3, "a typed Space belongs to the name");
  type(list, "h");
  expect(list.value() == 4, "the prefix grows with each letter");
  (void)press(list, FL_Home);
  type(list, "z");
  expect(list.value() == 6, "Home ends the prefix, so the next letter starts a name");
  for (const char *letter : {"\xC3\xA4", "\xC3\x84"}) {
    (void)press(list, FL_Home);
    type(list, letter);
    expect(list.value() == 5, "matching ignores the case of a letter outside ASCII");
  }

  (void)press(list, FL_Home);
  const int before = changes.count;
  expect(press(list, 'q', "q") == 1 && list.value() == 1, "a letter without a match stays here");
  (void)press(list, FL_Home);
  // Both platforms send Ctrl+Z with the control character, not with its letter.
  for (const int modifier : {FL_CTRL, FL_ALT, FL_META})
    (void)press(list, 'z', modifier == FL_CTRL ? "\x1a" : "z", modifier);
  (void)press(list, FL_End, {}, FL_CTRL);
  expect(press(list, ' ', " ") == 0 && list.value() == 1 && changes.count == before,
         "shortcuts and a Space without a prefix are left alone");

  changes.veto = 1;
  (void)press(list, FL_End);
  expect(list.value() == 1 && changes.count == before + 1, "a refused End keeps the former row");
  type(list, "z");
  expect(list.value() == 1 && changes.count == before + 2, "a refused name keeps the former row");
  changes.veto = 0;

  for (int row = 0; row < 40; ++row) list.add("Another row");
  list.add("Yonder");
  (void)press(list, FL_End);
  expect(list.row_bounds(list.size()).has_value() && !list.row_bounds(1), "End shows the last row");
  (void)press(list, FL_Home);
  expect(list.row_bounds(1).has_value() && !list.row_bounds(list.size()),
         "Home shows the first row");
  type(list, "y");
  expect(list.value() == list.size() && list.row_bounds(list.size()).has_value(),
         "a typed name shows its row");
  // Unlike a letter, a digit keeps its own text under Ctrl.
  list.add("1st");
  (void)press(list, FL_Home);
  (void)press(list, '1', "1", FL_CTRL);
  expect(list.value() == 1, "Ctrl with a digit is no search");
  type(list, "1");
  expect(list.value() == list.size(), "the digit alone is");
  Fl::focus(nullptr);
}

struct OpenProbe {
  Fl_Choice &choice;
  bool opened{};
  static void run(void *data) {
    auto &probe = *static_cast<OpenProbe *>(data);
    probe.opened = editor::popup_owner() == &probe.choice;
    auto *popup = Fl::grab();
    if (!popup) return;
    const EventState restore;
    Fl::e_keysym = FL_Escape;
    (void)popup->handle(FL_KEYBOARD);
  }
};

bool opens(Fl_Choice &choice, const int key, const std::string &text, const int state) {
  OpenProbe probe{choice};
  Fl::add_timeout(0.0, OpenProbe::run, &probe);
  (void)press(choice, key, text, state);
  Fl::remove_timeout(OpenProbe::run, &probe);
  return probe.opened;
}

void closed_choice_keys() {
  Fl_Double_Window window(320, 120);
  editor::EditorChoice choice(10, 10, 200, editor::kit::metric(Metric::combo_height));
  editor::EditorChoice empty(10, 50, 200, editor::kit::metric(Metric::combo_height));
  window.end();
  choice.add("Alpha|Bravo|Block|Charlie|Delta|[6] Zulu");
  choice.mode(2, FL_MENU_INACTIVE);
  choice.value(0);
  Changes changes;
  choice.callback([](Fl_Widget *, void *data) { ++static_cast<Changes *>(data)->count; }, &changes);
  window.show();
  Fl::check();

  expect(press(choice, FL_Down) == 1 && choice.value() == 1 && changes.count == 1,
         "Down takes the next entry without opening the list");
  (void)press(choice, FL_Down);
  expect(choice.value() == 3 && changes.count == 2, "Down skips a disabled entry");
  (void)press(choice, FL_Up);
  expect(choice.value() == 1 && changes.count == 3, "Up skips it too");
  (void)press(choice, FL_End);
  expect(choice.value() == 5 && changes.count == 4, "End takes the last entry");
  expect(press(choice, FL_Down) == 1 && choice.value() == 5 && changes.count == 4,
         "Down on the last entry neither wraps nor calls back");
  (void)press(choice, FL_Home);
  expect(choice.value() == 0 && changes.count == 5, "Home takes the first entry");
  expect(press(choice, FL_Up) == 1 && choice.value() == 0 && changes.count == 5,
         "Up on the first entry neither wraps nor calls back");

  type(choice, "b");
  expect(choice.value() == 1 && changes.count == 6, "a letter takes the entry it starts");
  type(choice, "b");
  expect(choice.value() == 1 && changes.count == 6,
         "a repeated letter passes over a disabled entry and does not call back in place");
  (void)press(choice, FL_Home);
  type(choice, "CH");
  expect(choice.value() == 3, "typing ignores case");
  (void)press(choice, FL_Home);
  type(choice, "z");
  expect(choice.value() == 5, "typing passes over the ordinal of an authored name");
  (void)press(choice, FL_Home);

  const int before = changes.count;
  for (const int modifier : {FL_SHIFT, FL_CTRL, FL_META})
    (void)press(choice, FL_Down, {}, modifier);
  (void)press(choice, 'd', "\x04", FL_CTRL);
  (void)mouse(choice, FL_MOUSEWHEEL, choice.x() + 5, choice.y() + 5, 0, 1);
  expect(choice.value() == 0 && changes.count == before,
         "other key combinations and the wheel change nothing");

  expect(opens(choice, ' ', " ", 0), "Space opens the list");
  expect(opens(choice, FL_F + 4, {}, 0), "F4 opens the list");
  expect(opens(choice, FL_Down, {}, FL_ALT), "Alt+Down opens the list");
  expect(!opens(choice, FL_F + 4, {}, FL_CTRL), "Ctrl+F4 does not");
  expect(choice.value() == 0 && changes.count == before, "opening and Esc change nothing");

  for (int entry = 0; entry < 6; ++entry) choice.mode(entry, FL_MENU_INACTIVE);
  (void)press(choice, FL_Down);
  (void)press(choice, FL_End);
  type(choice, "d");
  (void)press(empty, FL_Down);
  type(empty, "d");
  expect(choice.value() == 0 && changes.count == before && empty.value() == -1,
         "a list without a usable entry keeps its value");
  Fl::focus(nullptr);
}

#ifdef _WIN32
// Sets only this thread's own key table, which GetKeyState reads. No input is
// synthesized, and GetAsyncKeyState still sees the real keyboard.
class AltGrDown final {
public:
  AltGrDown() {
    read_ = GetKeyboardState(before_) != FALSE;
    BYTE keys[256]{};
    std::copy(std::begin(before_), std::end(before_), std::begin(keys));
    for (const int key : {VK_MENU, VK_RMENU, VK_CONTROL, VK_LCONTROL}) keys[key] = 0x80;
    if (read_) (void)SetKeyboardState(keys);
  }
  ~AltGrDown() {
    if (read_) (void)SetKeyboardState(before_);
  }
  AltGrDown(const AltGrDown &) = delete;
  AltGrDown &operator=(const AltGrDown &) = delete;
  [[nodiscard]] static bool down() { return GetKeyState(VK_MENU) < 0; }

private:
  BYTE before_[256]{};
  bool read_{};
};

// The Polish layout types these with AltGr+Z and AltGr+N. FLTK reports AltGr as
// Ctrl alone, so only the text tells them from Undo and New profile.
const std::string altgr_z = "\xC5\xBC", altgr_n = "\xC5\x84";

void altgr_letters_search_lists() {
  Fl_Double_Window window(320, 240);
  editor::kit::ListBrowser list(10, 10, 260, 150);
  editor::EditorChoice choice(10, 180, 200, editor::kit::metric(Metric::combo_height));
  window.end();
  list.add("Dash");
  list.add("\xC5\xBBubr");
  choice.add("Dash|\xC5\xBBubr");
  choice.value(0);
  window.show();
  Fl::check();
  (void)press(list, FL_Home);
  (void)press(list, 'z', altgr_z, FL_CTRL);
  (void)press(choice, 'z', altgr_z, FL_CTRL);
  expect(!AltGrDown::down() && list.value() == 1 && choice.value() == 0,
         "the same key event with Alt up is a shortcut");
  {
    const AltGrDown altgr;
    (void)press(list, 'z', altgr_z, FL_CTRL);
    (void)press(choice, 'z', altgr_z, FL_CTRL);
    expect(AltGrDown::down() && list.value() == 2 && choice.value() == 1,
           "an AltGr letter finds a name in a list and in a closed drop-down");
  }
  Fl::focus(nullptr);
}

void altgr_letters_are_no_shortcuts() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  auto &window = Access::window(app);
  auto *name = Access::name(app);
  const auto &session = app.session;
  if (!expect(session.has_document() && !session.is_draft(), "open the profile to type in")) return;
  const auto send = [&](const int key, std::string text) {
    const EventState restore;
    Fl::belowmouse(nullptr);
    Fl::e_number = FL_KEYDOWN;
    Fl::e_keysym = key;
    Fl::e_state = FL_CTRL;
    Fl::e_text = text.data();
    Fl::e_length = static_cast<int>(text.size());
    (void)Fl::handle(FL_KEYDOWN, &window);
  };
  name->value("First");
  app.field_changed(name);
  app.session.end_text_edit();
  Fl::focus(name);
  name->insert_position(name->size());
  {
    const AltGrDown altgr;
    send('z', altgr_z);
    expect(AltGrDown::down() && name->value() == "First" + altgr_z &&
               session.document().profile().name == "First" + altgr_z,
           std::string("AltGr+Z types its letter in a text field and undoes nothing: ") +
               name->value());
  }
  send('z', "\x1a");
  expect(session.document().profile().name == "First" && std::string_view(name->value()) == "First",
         "a real Ctrl+Z in the field still undoes the last edit");

  Fl::focus(Access::position_button(app));
  {
    const AltGrDown altgr;
    send('n', altgr_n);
    expect(AltGrDown::down() && !session.is_draft(),
           "a letter that no field took runs no shortcut");
  }
  send('n', "\x0e");
  expect(session.is_draft(), "a real Ctrl+N still starts a new profile");
  window.hide();
}
#endif

class CheckList final : public editor::kit::ListBrowser {
public:
  using ListBrowser::ListBrowser;
  std::string name;

protected:
  std::optional<editor::kit::CheckRow> check_row(int) const override {
    return editor::kit::CheckRow{.name = name};
  }
};

void cut_rows_show_it() {
  const std::string text =
      "\xC3\x84\xC3\x96\xC3\x9C user@home with a name much too long for its list";
  PaintWindow window(400, 240);
  editor::kit::ListBrowser list(10, 10, 160, 60);
  CheckList checks(10, 80, 160, 60);
  editor::kit::ListBrowser table(10, 150, 160, 60);
  window.end();
  for (auto *browser : {&list, static_cast<editor::kit::ListBrowser *>(&checks), &table})
    browser->has_scrollbar(Fl_Browser_::VERTICAL);
  list.tooltip("The list's own hint");
  list.add(text.c_str());
  list.add("Short");
  checks.name = text;
  checks.add(text.c_str());
  const int columns[]{60, 0};
  table.column_widths(columns);
  table.add("A long first cell\tSecond");
  window.show();
  Fl::check();

  fl_font(FL_HELVETICA, editor::kit::body());
  const auto width_of = [](const std::string &value) { return fl_width(value.c_str()); };
  bool whole = true;
  for (int width = 0; width < static_cast<int>(width_of(text)); ++width) {
    const auto cut = editor::kit::elided_text(text, width);
    whole = whole && cut.ends_with(ellipsis) &&
            fl_utf8test(cut.data(), static_cast<unsigned>(cut.size())) != 0 &&
            text.starts_with(cut.substr(0, cut.size() - ellipsis.size())) &&
            (cut == ellipsis || width_of(cut) <= width);
  }
  expect(whole, "a cut name is a start of whole characters with an ellipsis, inside its width");
  expect(editor::kit::elided_text(text, static_cast<int>(width_of(text)) + 1) == text,
         "a name that fits stays whole");

  const auto paint = [&] {
    return Pixels(window.w(), window.h(), [&](Fl_Image_Surface &) { window.paint(); });
  };
  // A new FLTK browser counts its scroll bar as visible until its first draw. An
  // X11 window draws only once it is exposed, which need not have happened yet.
  const auto undrawn = list.row_bounds(1);
  (void)paint();
  const auto first = list.row_bounds(1), second = list.row_bounds(2), check = checks.row_bounds(1),
             cells = table.row_bounds(1);
  if (!expect(undrawn && first && second && check && cells, "the rows are visible")) return;
  // The painted row equals one whose whole text is the expected cut name.
  const int inset =
      editor::kit::metric(Metric::accent_rail) + editor::kit::metric(Metric::list_text_inset);
  const int room = first->width - inset - editor::kit::metric(Metric::focus_width);
  const int check_room = check->width - inset - editor::kit::check_label_offset() -
                         editor::kit::metric(Metric::gap_dialog) -
                         editor::kit::metric(Metric::focus_width);
  std::string cut, cut_check;
  const Pixels drawn(window.w(), window.h(), [&](Fl_Image_Surface &) {
    window.paint();
    // Measured on the surface that the rows were painted on.
    fl_font(FL_HELVETICA, editor::kit::body());
    cut = editor::kit::elided_text(text, room);
    cut_check = editor::kit::elided_text(text, check_room);
  });
  list.text(1, cut.c_str());
  checks.name = cut_check;
  const Pixels expected = paint();
  std::string difference = "none";
  for (int y = window.h() - 1; y >= 0; --y)
    for (int column = window.w() - 1; column >= 0; --column)
      if (drawn.at(column, y) != expected.at(column, y))
        difference = std::to_string(column) + "," + std::to_string(y);
  expect(cut != text && cut_check != text && drawn.matches(expected, 0, window.w()),
         "cut list rows and check rows end in an ellipsis (row width " +
             std::to_string(undrawn->width) + " before the first draw, " +
             std::to_string(first->width) + " after; rooms " + std::to_string(room) + " and " +
             std::to_string(check_room) + "; '" + cut + "' and '" + cut_check +
             "'; first difference at " + difference + ")");
  list.text(1, text.c_str());
  checks.name = text;

  using editor::a11y::TargetKind;
  std::string literal = text;
  literal.insert(literal.find('@'), "@");
  const auto middle = [](const editor::EditorBounds &box) { return box.y + box.height / 2; };
  const int x = first->x + first->width / 2;
  (void)mouse(list, FL_ENTER, x, middle(*first));
  expect(list.row_tip() == literal && Fl_Tooltip::current() == &list,
         "a cut row offers its full text");
  expect(std::string_view(list.tooltip()) == "The list's own hint" &&
             editor::a11y::name({&list, TargetKind::row, 1}) == text,
         "the list keeps its own tooltip, and the row its full accessible name");
  (void)mouse(list, FL_MOVE, x, middle(*second));
  expect(list.row_tip().empty() && Fl_Tooltip::current() == &list,
         "a row that fits brings the list's own tooltip back");
  (void)mouse(list, FL_MOVE, x, middle(*first));
  (void)mouse(list, FL_LEAVE, x, middle(*first));
  expect(list.row_tip().empty() && Fl_Tooltip::current() != &list,
         "leaving the list ends the tooltip");
  (void)mouse(checks, FL_ENTER, x, middle(*check));
  expect(checks.row_tip() == literal, "a cut check row offers its full text");
  (void)mouse(checks, FL_LEAVE, x, middle(*check));
  (void)mouse(table, FL_ENTER, x, middle(*cells));
  expect(table.row_tip() == "A long first cell \xC2\xB7 Second", "a cut cell offers the whole row");
  (void)mouse(table, FL_LEAVE, x, middle(*cells));

  for (int row = 0; row < 20; ++row) list.add("Short");
  (void)paint();
  (void)mouse(list, FL_ENTER, x, middle(*first));
  const bool offered = !list.row_tip().empty();
  (void)mouse(list, FL_MOUSEWHEEL, x, middle(*first), 0, 3);
  expect(offered && list.vposition() > 0 && list.row_tip().empty(),
         "scrolling a cut row away takes its text with it");
  (void)mouse(list, FL_LEAVE, x, middle(*first));
}

void refused_profile_keeps_its_row() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(Command::new_profile);
  auto *application = Access::application(app);
  application->value("draft.exe");
  app.field_changed(application);
  auto *profiles = Access::profiles(app);
  const int before = profiles->value();
  Answer cancel("Cancel");
  (void)press(*profiles, FL_Home);
  expect(cancel.delivered() && app.session.is_draft() && profiles->value() == before,
         "Home asks about unsaved changes as Up does, and Cancel keeps the row");
  Access::window(app).hide();
}

void double_click(Fl_Widget &widget, const int x, const int y) {
  for (const int clicks : {0, 1}) {
    (void)mouse(widget, FL_PUSH, x, y, clicks);
    (void)mouse(widget, FL_RELEASE, x, y, clicks);
  }
}

void panel_item_keys() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(Command::add_cooldown);
  app.command(Command::add_cooldown);
  if (!expect(!app.session.edit_items([](auto &profile, auto &) -> std::optional<std::string> {
        auto &panel = profile.panels.front();
        panel.items.reset();
        panel.cooldown_ids.clear();
        for (const auto &cooldown : profile.cooldowns) panel.cooldown_ids.push_back(cooldown.id);
        return std::nullopt;
      }),
              "show every cooldown on the first panel"))
    return;
  app.refresh();
  // Each new cooldown selected its own panel.
  Access::panels(app)->value(1);
  Access::panels(app)->do_callback();
  auto *list = dynamic_cast<editor::kit::ListBrowser *>(Access::items(app));
  if (!expect(list && list->size() == 3, "the panel has three items")) return;
  drain_autosave(app);

  Access::select_item(app, 2);
  {
    Answer cancel("&Cancel");
    expect(press(*list, FL_F + 2) == 1 && cancel.delivered() && list->value() == 2 &&
               Fl::focus() != Access::cooldown_name(app),
           "F2 edits the item and does not go to the cooldown name");
  }
  {
    Answer cancel("Cancel");
    expect(press(*list, FL_Delete) == 1 && cancel.delivered() &&
               cancel.title() == "Remove overlay item" && list->size() == 3,
           "Del asks before it removes the item");
  }
  {
    Answer no_question("Cancel");
    (void)press(*list, FL_Delete, {}, FL_CTRL);
    expect(!no_question.delivered(), "Ctrl+Del is not Del");
  }
  {
    Answer no_dialog("&Cancel");
    (void)press(*list, FL_F + 2, {}, FL_ALT);
    expect(!no_dialog.delivered(), "Alt+F2 is not F2");
  }
  {
    Answer remove("Remove");
    (void)press(*list, FL_Delete);
    expect(remove.delivered() && list->size() == 2, "Del removes the item once confirmed");
  }
  drain_autosave(app);

  Access::select_item(app, 1);
  const auto row = list->row_bounds(2);
  if (!expect(row.has_value(), "the second item is visible")) return;
  const int x = row->x + row->width / 2, y = row->y + row->height / 2;
  {
    Answer none("&Cancel");
    (void)mouse(*list, FL_PUSH, x, y);
    (void)mouse(*list, FL_RELEASE, x, y);
    expect(!none.delivered() && list->value() == 2, "one click only selects");
  }
  Access::select_item(app, 1);
  {
    Answer cancel("&Cancel");
    double_click(*list, x, y);
    expect(cancel.delivered() && list->value() == 2, "a double-click edits the item under it");
  }
  {
    const int below = list->row_tops().back() + 2;
    if (!expect(below < list->y() + list->h() - 2 && list->row_at(x, below) == 0,
                "there is empty space below the items"))
      return;
    Answer none("&Cancel");
    double_click(*list, x, below);
    expect(!none.delivered(), "a double-click below the items does nothing");
  }

  Access::select_item(app, 1);
  auto *duration = Access::duration(app);
  duration->value("unfinished");
  app.field_changed(duration);
  {
    Answer none("&Cancel");
    Answer no_question("Cancel");
    expect(press(*list, FL_F + 2) == 1 && press(*list, FL_Delete) == 1 && !none.delivered() &&
               !no_question.delivered() && list->size() == 2,
           "an invalid field refuses both keys, as it does the buttons");
    double_click(*list, x, y);
    expect(!none.delivered() && list->value() == 1 && Access::pending(app),
           "a refused double-click keeps the former row and opens nothing");
  }
  Access::window(app).hide();
}

void panel_item_keys_follow_the_buttons() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  auto *list = Access::items(app);
  const auto fill = [&](const std::size_t count) {
    expect(!app.session.edit_items([&](auto &profile, auto &) -> std::optional<std::string> {
      using Value = core::json::Value;
      core::OverlayItem item;
      item.content =
          core::OpaqueOverlayItem{Value(Value::Object{{"kind", Value(std::string("future"))}})};
      auto &panel = profile.panels.front();
      panel.items.emplace(count, item);
      panel.cooldown_ids.clear();
      return std::nullopt;
    }),
           "seed items that cannot be edited");
    app.refresh();
    Access::select_item(app, 1);
  };
  fill(2);
  {
    Answer none("&Cancel");
    expect(!Access::edit_item(app)->active() && press(*list, FL_F + 2) == 1 && !none.delivered() &&
               Fl::focus() == list,
           "F2 on an item that cannot be edited stays in the list");
  }
  fill(1);
  {
    Answer none("Cancel");
    expect(!Access::remove_item(app)->active() && press(*list, FL_Delete) == 1 &&
               !none.delivered() && list->size() == 1,
           "Del leaves the last item");
  }
  list->value(0);
  {
    Answer none("&Cancel");
    Answer no_question("Cancel");
    list->do_callback();
    (void)press(*list, FL_F + 2);
    (void)press(*list, FL_Delete);
    expect(!none.delivered() && !no_question.delivered() && list->size() == 1,
           "without a selected item the keys do nothing");
  }
  Access::window(app).hide();
}
} // namespace

void editor_list_keys_tests() {
  layerc::test::require_fltk_editor_window();
  name_searches_keep_time();
  {
    Fixture fixture;
    editor::install_editor_style();
    list_keys_select_rows();
    closed_choice_keys();
#ifdef _WIN32
    altgr_letters_search_lists();
#endif
    cut_rows_show_it();
  }
#ifdef _WIN32
  altgr_letters_are_no_shortcuts();
#endif
  refused_profile_keeps_its_row();
  panel_item_keys();
  panel_item_keys_follow_the_buttons();
}
