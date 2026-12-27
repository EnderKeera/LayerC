#include "linux_editor_dialog_fixture.hpp"
#include "kit/layout.hpp"

#include "platform/editor_options.hpp"
#include "fltk_pixel_capture.hpp"
#include "kit/text_scale.hpp"

#include <FL/fl_draw.H>

#include <cstdlib>
#include <fstream>
#include <iostream>

namespace layerc::editor {
struct TasksWindowTestAccess {
  static void provide(TasksWindow &window, const TaskCandidate &task) {
    window.actions_.scan = [&task](std::string &) { return std::vector{task}; };
    window.refresh();
  }
};
} // namespace layerc::editor

using namespace std::chrono_literals;
namespace {

Fl_Window *detected_tasks_window() {
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
    if (std::string_view(window->label() ? window->label() : "") == "Detected tasks — LayerE")
      return window;
  return nullptr;
}

Fl_Hold_Browser *task_rows(Fl_Group &group) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    if (auto *rows = dynamic_cast<Fl_Hold_Browser *>(child)) return rows;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *rows = task_rows(*nested)) return rows;
  }
  return nullptr;
}

editor::EditorStatusMark *find_status_mark(Fl_Group &group) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(child)) return mark;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *mark = find_status_mark(*nested)) return mark;
  }
  return nullptr;
}

editor::TaskCandidate task_fixture() {
  editor::TaskCandidate task;
  task.window = 101;
  task.title = "Fixture game";
  task.executable_name = "fixture.exe";
  return task;
}

struct FltkEventState {
  int event{Fl::e_number}, key{Fl::e_keysym}, x{Fl::e_x}, y{Fl::e_y}, clicks{Fl::e_clicks},
      is_click{Fl::e_is_click}, length{Fl::e_length};
  char *text{Fl::e_text};
  ~FltkEventState() {
    Fl::e_number = event;
    Fl::e_keysym = key;
    Fl::e_x = x;
    Fl::e_y = y;
    Fl::e_clicks = clicks;
    Fl::e_is_click = is_click;
    Fl::e_text = text;
    Fl::e_length = length;
  }
};

void enter_task(Fl_Hold_Browser &rows) {
  const FltkEventState restore;
  Fl::e_keysym = FL_Enter;
  expect(rows.handle(FL_KEYDOWN) == 1, "the task list handles Enter");
}

void double_click_task(Fl_Hold_Browser &rows) {
  const FltkEventState restore;
  Fl::e_x = rows.x() + 6;
  Fl::e_y = rows.y() + 6;
  Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
  Fl::e_clicks = 1;
  Fl::e_is_click = 1;
  Fl::e_number = FL_PUSH;
  expect(rows.handle(FL_PUSH) == 1, "the task list receives the second click");
  Fl::e_number = FL_RELEASE;
  expect(rows.handle(FL_RELEASE) == 1, "the task list receives its release");
}

void resizing_keeps_every_task_action() {
  namespace kit = editor::kit;
  const auto task = task_fixture();
  editor::TasksWindow::Actions actions;
  actions.scan = [&task](std::string &) { return std::vector{task}; };
  editor::TasksWindow tasks(std::move(actions));
  tasks.show();
  Fl::check();
  auto *window = detected_tasks_window();
  auto *rows = window ? task_rows(*window) : nullptr;
  if (!expect(window && rows, "the resizable chooser is shown with its list")) return;
  std::vector<const char *> labels{"&Refresh"};
  if (editor::window_picking_supported()) labels.push_back("Pick &window");
  labels.insert(labels.end(),
                {"&Use selected task", "&Position on window", "&Calibrate...", "Close"});
  const auto actions_visible = [&](const std::string &stage) {
    int left = 0;
    for (const char *label : labels) {
      const auto *button = find_button(*window, label);
      if (!expect(button != nullptr, std::string(label) + " stays visible " + stage)) continue;
      expect(button->x() >= left && button->x() + button->w() <= window->w() &&
                 button->w() >= kit::button_width(label) && button->y() >= rows->y() + rows->h() &&
                 button->y() + button->h() <= window->h(),
             std::string(label) + " keeps its full size below the list, inside the window " +
                 stage);
      left = button->x() + button->w();
    }
  };
  const int fitted_w = window->w(), fitted_h = window->h();
  int min_w = 0, min_h = 0, max_w = 0, max_h = 0;
  if (!expect(window->resizable() && window->get_size_range(&min_w, &min_h, &max_w, &max_h) &&
                  max_w == 0 && max_h == 0 && min_w > 0 && min_h > 0,
              "Detected tasks is resizable, with a minimum size and no maximum"))
    return;
  expect(min_w <= fitted_w && min_h <= fitted_h,
         "the smallest Detected tasks window is no larger than its fitted size: " +
             std::to_string(min_w) + "x" + std::to_string(min_h) + " against " +
             std::to_string(fitted_w) + "x" + std::to_string(fitted_h));
  actions_visible("at the fitted size");
  window->size(fitted_w + kit::scaled(60), fitted_h + kit::scaled(60));
  Fl::check();
  expect(window->w() == fitted_w + kit::scaled(60) && window->h() == fitted_h + kit::scaled(60),
         "Detected tasks takes a larger size");
  actions_visible("after growing");
  window->size(min_w, min_h);
  Fl::check();
  expect(window->w() == min_w && window->h() < fitted_h + kit::scaled(60),
         "Detected tasks shrinks again to its minimum width and its content height");
  actions_visible("at the minimum size");
  tasks.hide();
}

} // namespace

void open_profiles_folder_passes_private_store_to_launcher() {
  Fixture fixture;
  const std::string utf8 = "\xE6\x97\xA5\xE6\x9C\xAC-\xC3\xA9";
  const auto directory = platform::path_from_utf8(utf8);
  if (!expect(directory.has_value(), "decode the UTF-8 folder name")) return;
  const auto config = fixture.path.parent_path() / *directory;
  std::filesystem::create_directories(config);
  const layerc::test::ScopedEnvironment store(
      editor::windows_editor_keys ? "LAYERC_PROFILE_DIR" : "XDG_CONFIG_HOME", config);
  if (!expect(store.applied(), "override the profile directory in the private fixture")) return;
  std::vector<std::filesystem::path> requests;
  editor::EditorApp app;
  app.build();
  editor::EditorFolderTestAccess::set_start(app, [&](const auto &path) {
    requests.push_back(path);
    return requests.size() == 1;
  });
  app.command(editor::EditorCommand::open_folder);
  const auto expected = app.session.directory();
  const auto *status = editor::EditorAppTestAccess::status(app);
  const auto path_text = platform::path_to_utf8(expected);
  if (!expect(status && path_text && path_text->find(utf8) != std::string::npos,
              "the status and UTF-8 profile path exist"))
    return;
  expect(expected == platform::profile_directory() && requests == std::vector{expected} &&
             std::string_view(status->value()) == "Opening the profiles folder: " + *path_text,
         "Open profiles folder starts the file manager at the private store");
  app.command(editor::EditorCommand::open_folder);
  expect(requests == std::vector{expected, expected} &&
             std::string_view(status->value()) == "Could not start " +
                                                      std::string(editor::folder_opener_name()) +
                                                      "; the profiles folder is " + *path_text,
         "a refused file manager launch leaves the folder path in the error status");
}

void choose_running_opens_detected_tasks() {
  Fixture fixture;
  editor::EditorApp app;
  app.build();
  editor::EditorAppTestAccess::window(app).show();
  auto &bar = editor::EditorAppTestAccess::menus(app)->bar();
  const auto *item = bar.find_item("&Tools/Detected &tasks...");
  if (!expect(item && item->active(), "the FLTK Detected tasks command is available")) return;
  item->do_callback(&bar);
  auto *tasks = editor::EditorAppTestAccess::tasks_window(app);
  expect(tasks && tasks->shown() && detected_tasks_window(),
         "invoking the real menu command shows the app-owned task chooser");
}

void application_transactions() {
  using Access = editor::EditorAppTestAccess;
  Fixture fixture;
  auto task = task_fixture();
  task.executable_name.clear();
  task.class_name = "Class";
  editor::EditorApp app;
  app.build();
  auto &owner = Access::window(app);
  owner.show();
  app.command(editor::EditorCommand::new_profile);
  auto *choose = find_button(owner, "Choose &running...");
  if (!expect(choose && choose->active_r(), "a new draft can open Choose running")) return;
  choose->do_callback();
  auto *tasks = Access::tasks_window(app);
  auto *window = detected_tasks_window();
  if (!expect(tasks && window, "Choose running opens the app-owned chooser")) return;
  editor::TasksWindowTestAccess::provide(*tasks, task);
  auto *use = find_button(*window, "&Use selected task");
  auto *folder = find_control<Fl_Check_Button>(*window, "Match its &folder");
  auto *rows = task_rows(*window);
  if (!expect(use && folder && rows && rows->size() == 1, "the chooser exposes the fixture task"))
    return;
  const auto before = app.session.document().profile();
  const auto generation = app.session.edit_generation();
  rows->value(1);
  use->do_callback();
  expect(app.session.document().profile() == before && app.session.is_draft() &&
             generation == app.session.edit_generation() && !app.session.can_undo() &&
             Access::status_kind(app) == editor::StatusKind::failure &&
             std::string_view(Access::application(app)->value()).empty(),
         "a class alone is refused without changing the draft or history");
  task.executable_name = "game.exe";
  task.executable_path = editor::windows_editor_keys ? "C:\\Games\\game.exe" : "/opt/game.exe";
  tasks->refresh();
  rows->value(1);
  folder->value(1);
  use->do_callback();
  tasks->hide();
  expect(app.save(), "the selected task supplies the new draft's first application");
  const auto path = app.session.document().path();
  expect(!path.empty() && !app.session.open_path(path) &&
             app.session.document().profile().game.executable_path.empty() &&
             app.session.document().profile().game.executable_path_contains ==
                 (editor::windows_editor_keys ? "Games" : "opt") &&
             app.session.document().profile().game.executable_name == task.executable_name,
         "the selected application survives reopen");
  owner.hide();
}

// Puts the text size back. FLTK's wait for a paint has no end of its own, so a
// paint that never comes ends the test.
struct TextScaleChange {
  static void expired(void *) {
    std::cerr << "a text size change waits for a paint that never comes\n";
    std::_Exit(1);
  }
  TextScaleChange() { Fl::add_timeout(20.0, expired); }
  ~TextScaleChange() {
    editor::kit::apply_text_scale(percent);
    Fl::remove_timeout(expired);
  }
  TextScaleChange(const TextScaleChange &) = delete;
  TextScaleChange &operator=(const TextScaleChange &) = delete;
  int percent{editor::current_editor_text_scale()};
};

// Windows delivers a key before a paint, so Esc can close a dialog after FLTK
// resized it and before it is painted. The wait must end with the window.
void dialog_closed_during_text_scale_ends_the_wait() {
  const TextScaleChange change;
  struct Closing final : Fl_Double_Window {
    Closing() : Fl_Double_Window(120, 120, 420, 240, "Dialog") {
      end();
      Fl::add_check(close, this);
    }
    ~Closing() override { Fl::remove_check(close, this); }
    void resize(int x, int y, int w, int h) override {
      Fl_Double_Window::resize(x, y, w, h);
      resized = armed;
    }
    static void close(void *data) {
      auto &self = *static_cast<Closing *>(data);
      if (self.resized) self.hide();
    }
    bool armed{}, resized{};
  };
  editor::kit::apply_text_scale(100);
  Fl_Double_Window owner(40, 40, 700, 480, "Owner");
  owner.end();
  owner.show();
  Closing dialog;
  dialog.show();
  for (int pass = 0; pass < 10; ++pass) Fl::wait(0.02);
  dialog.armed = true;
  editor::kit::apply_text_scale(115);
  for (int pass = 0; pass < 10; ++pass) Fl::wait(0.02);
  expect(!dialog.shown() && owner.shown(), "a dialog can close while its text size changes");
}

// The same gap, with the dialog minimized in it, or hidden because its owner is.
// Windows still paints a minimized window, but never a hidden one. Either way the
// wait must end, and the restore must show the dialog whole at its new size.
void dialog_minimized_during_text_scale_ends_the_wait() {
#ifndef _WIN32
  std::cout << "Not applicable: only Windows waits for a paint after a resize\n";
#else
  const TextScaleChange change;
  struct Minimizing final : Fl_Double_Window {
    explicit Minimizing(Fl_Window *owner)
        : Fl_Double_Window(120, 120, 420, 240, "Dialog"), minimized(owner ? owner : this) {
      end();
      color(fl_rgb_color(20, 120, 60));
      if (owner) set_non_modal(); // Windows hides it with the window below it.
      Fl::add_check(minimize, this);
      Fl::add_timeout(0.01, tick);
    }
    ~Minimizing() override {
      Fl::remove_timeout(tick);
      Fl::remove_check(minimize, this);
    }
    void resize(int x, int y, int w, int h) override {
      Fl_Double_Window::resize(x, y, w, h);
      resized = armed;
    }
    void draw() override {
      ++draws;
      Fl_Double_Window::draw();
    }
    static void minimize(void *data) {
      auto &self = *static_cast<Minimizing *>(data);
      if (!self.resized) return;
      self.armed = self.resized = false;
      self.draws = 0;
      self.minimized->iconize();
    }
    // Keeps the event loop turning, as further input would.
    static void tick(void *) { Fl::repeat_timeout(0.01, tick); }
    Fl_Window *minimized;
    bool armed{}, resized{};
    int draws{};
  };
  const auto settle = [] {
    for (int pass = 0; pass < 20; ++pass) Fl::wait(0.02);
  };
  for (const bool with_owner : {false, true}) {
    std::cerr << (with_owner ? "the owner is minimized\n" : "the dialog is minimized\n");
    editor::kit::apply_text_scale(100);
    Fl_Double_Window owner(40, 40, 700, 480, "Owner");
    owner.end();
    owner.show();
    Minimizing dialog(with_owner ? &owner : nullptr);
    dialog.show();
    settle();
    dialog.armed = true;
    editor::kit::apply_text_scale(115);
    settle();
    expect(!dialog.armed, "the window is minimized while the dialog's text size changes");
    expect(dialog.shown() && !dialog.visible() && (owner.visible() != 0) == !with_owner,
           "the dialog stays out of view, with its owner if that is minimized");
    if (!expect(Fl::damage() == 0, "a dialog out of view does not hold the text size change"))
      std::cerr << "damage: application " << int(Fl::damage()) << ", dialog "
                << int(dialog.damage()) << ", owner " << int(owner.damage()) << '\n';
    dialog.draws = 0;
    dialog.minimized->show();
    settle();
    if (!expect(dialog.visible() && dialog.draws > 0 && std::abs(dialog.w() - 420) <= 1 &&
                    std::abs(dialog.h() - 240) <= 1,
                "the restored dialog is painted at its size"))
      std::cerr << dialog.w() << 'x' << dialog.h() << ", " << dialog.draws << " draws\n";
    const std::unique_ptr<Fl_RGB_Image> seen(
        fl_capture_window(&dialog, dialog.w() - 4, dialog.h() - 4, 2, 2));
    if (!expect(seen && seen->array && seen->d() >= 3, "the restored dialog's corner is captured"))
      return;
    const auto *pixel = seen->array;
    expect(pixel[0] == 20 && pixel[1] == 120 && pixel[2] == 60,
           "the restored dialog is painted to its corner");
  }
#endif
}

// FLTK rescales the windows in turn and waits for the paint of each. A dialog
// may fit itself to the new size while FLTK still waits for its owner, so it
// already has its size when its own turn comes. It must be painted all the
// same, to its far corner, and the wait must end.
void open_dialog_repaints_whole_after_text_scale() {
  const TextScaleChange change;
  // Fits itself before the event loop blocks, as kit::DialogFrame does.
  struct Fitted final : Fl_Double_Window {
    Fitted()
        : Fl_Double_Window(120, 120, 420, 240, "Dialog"), scale(Fl::screen_scale(screen_num())) {
      end();
      color(fl_rgb_color(20, 120, 60));
      Fl::add_check(fit, this);
    }
    ~Fitted() override { Fl::remove_check(fit, this); }
    static void fit(void *data) {
      auto &self = *static_cast<Fitted *>(data);
      const float now = Fl::screen_scale(self.screen_num());
      if (!self.shown() || now == self.scale) return;
      self.scale = now;
      ++self.fits;
      self.size(self.w(), self.h() - 4);
    }
    float scale;
    int fits{};
  };
  editor::kit::apply_text_scale(100);
  Fl_Double_Window owner(40, 40, 700, 480, "Owner");
  owner.end();
  owner.show();
  Fitted dialog;
  dialog.show();
  const auto settle = [] {
    for (int pass = 0; pass < 10; ++pass) Fl::wait(0.02);
  };
  settle();
  for (const int percent : {115, 130, 115, 100}) {
    const int before = dialog.fits;
    editor::kit::apply_text_scale(percent);
    settle();
    expect(dialog.fits == before + 1, "the dialog fits itself once for each text size");
    const std::unique_ptr<Fl_RGB_Image> seen(
        fl_capture_window(&dialog, dialog.w() - 4, dialog.h() - 4, 2, 2));
    if (!expect(seen && seen->array && seen->d() >= 3, "the dialog's corner is captured")) return;
    const auto *pixel = seen->array;
    if (!expect(pixel[0] == 20 && pixel[1] == 120 && pixel[2] == 60,
                "an open dialog is painted to its corner after a text size change"))
      std::cerr << percent << " %: " << int{pixel[0]} << ',' << int{pixel[1]} << ','
                << int{pixel[2]} << '\n';
  }
}

// A path without a space cannot wrap, so one wider than the window reaches both
// ends of its line, and the window grows for it.
void a_long_path_stays_clear_of_its_border() {
  using editor::kit::metric;
  using Metric = editor::kit::Metric;
  auto task = task_fixture();
  editor::TasksWindow::Actions actions;
  actions.scan = [&](std::string &) { return std::vector{task}; };
  editor::TasksWindow tasks(std::move(actions));
  tasks.show();
  auto *window = detected_tasks_window();
  auto *empty =
      window ? find_control<Fl_Box>(*window, "Select a task to see its executable path.") : nullptr;
  if (!expect(empty != nullptr, "the chooser shows its path line")) return;
  fl_font(FL_HELVETICA, editor::kit::body());
  task.executable_path = "C:/";
  while (fl_width(task.executable_path.c_str()) < empty->w() + 20) task.executable_path += 'W';
  tasks.hide();
  tasks.show();
  window = detected_tasks_window();
  auto *rows = window ? task_rows(*window) : nullptr;
  if (!expect(rows && rows->size() == 1, "the task with the long path is listed")) return;
  rows->value(1);
  rows->do_callback();
  Fl::check();
  auto *line = find_control<Fl_Box>(*window, task.executable_path);
  if (!expect(line != nullptr, "the path line shows the selected task's path")) return;
  const layerc::test::fltk_pixels::Pixels pixels(*line);
  const int inset = metric(Metric::accent_rail) + metric(Metric::list_text_inset);
  const int edge = metric(Metric::outline);
  const auto fill = pixels.at(edge, edge);
  bool clear = true, drawn = false;
  for (int y = edge; y < line->h() - edge; ++y) {
    // Smooth glyph edges may reach one pixel into the inset.
    for (int x = edge; x < inset - 1; ++x)
      clear = clear && pixels.at(x, y) == fill && pixels.at(line->w() - 1 - x, y) == fill;
    for (int x = inset; x < line->w() - inset; ++x) drawn = drawn || pixels.at(x, y) != fill;
  }
  expect(drawn && clear, "the longest path stays as clear of its border as the list's text");
  tasks.hide();
}

void detected_tasks_refreshes_and_closes() {
  Fixture fixture;
  resizing_keeps_every_task_action();
  a_long_path_stays_clear_of_its_border();
  auto task = task_fixture();
  int scans = 0;
  editor::TasksWindow::Actions actions;
  actions.scan = [&](std::string &) {
    if (++scans == 1) return std::vector{task};
    auto next = task;
    next.window += 1;
    next.title = "@b evil\ttab";
    return std::vector{next};
  };
  editor::TasksWindow tasks(std::move(actions));
  tasks.show();
  auto *window = detected_tasks_window();
  if (!expect(window != nullptr, "the injected chooser is shown")) return;
  auto *rows = task_rows(*window);
  auto *refresh = find_button(*window, "&Refresh");
  auto *close = find_button(*window, "Close");
  if (!expect(rows && refresh && close, "the chooser exposes rows, Refresh and Close")) return;
  if (!expect(scans == 1 && rows->size() == 1, "opening scans for the initial row")) return;
  expect(std::string_view(rows->text(1)).find(task.title) != std::string_view::npos,
         "the original task appears");
  const auto *path = find_control<Fl_Box>(*window, "Select a task to see its executable path.");
  expect(path && path->h() >= editor::kit::metric(editor::kit::Metric::control_height) - 1,
         "the path line is as tall as a control");
  rows->value(1);
  refresh->do_callback();
  expect(scans == 2 && rows->size() == 1 && rows->value() == 0 && rows->format_char() == 0,
         "Refresh repopulates rows and drops a vanished selection");
  {
    // The title's tab became a space inside its cell (task_row_text), so no
    // cell holds a control character and review_text quotes none of them:
    // three literal columns, no surrounding quotes, no literal \t text.
    const std::string_view row = rows->text(1);
    std::vector<std::string_view> cells;
    for (std::size_t at = 0;;) {
      const auto tab = row.find('\t', at);
      cells.push_back(
          row.substr(at, tab == std::string_view::npos ? std::string_view::npos : tab - at));
      if (tab == std::string_view::npos) break;
      at = tab + 1;
    }
    expect(cells.size() == 3 && cells[0] == "fixture.exe" && cells[1] == "@b evil tab" &&
               cells[2] == "-" && row.find("\\t") == std::string_view::npos,
           "the '@' tab-title row keeps exactly three literal columns with no quoted cells");
  }
  {
    auto *use = find_button(*window, "&Use selected task");
    auto *position = find_button(*window, "&Position on window");
    auto *calibrate = find_button(*window, "&Calibrate...");
    expect(use && position && calibrate && refresh->x() < use->x() && use->x() < position->x() &&
               position->x() < calibrate->x() && calibrate->x() < close->x() && close->label() &&
               std::string_view(close->label()) == "Close" && editor::is_primary_button(*close),
           "the footer runs Refresh, Use selected task, Position on window, Calibrate..., then "
           "the primary Close");
  }
  close->do_callback();
  expect(!tasks.shown() && !detected_tasks_window(), "the Close button hides Detected Tasks");
}

void tasks_double_click_runs_requested_action() {
  using enum editor::TaskRequest;
  Fixture fixture;
  const auto task = task_fixture();
  std::vector<editor::TaskRequest> calls;
  editor::TasksWindow::Actions actions;
  actions.scan = [&task](std::string &) { return std::vector{task}; };
  actions.use = [&](const auto &picked, bool) {
    expect(picked == task, "Use selected receives the selected task");
    calls.push_back(none);
  };
  actions.position = [&](const auto &picked) {
    expect(picked == task, "Position receives the selected task");
    calls.push_back(position);
  };
  actions.calibrate = [&](const auto &picked) {
    expect(picked == task, "Calibrate receives the selected task");
    calls.push_back(calibrate);
  };
  editor::TasksWindow tasks(std::move(actions));
  for (const auto mode : {none, position, calibrate}) {
    for (const auto activate : {double_click_task, enter_task}) {
      calls.clear();
      tasks.show({}, mode);
      Fl::check();
      auto *window = detected_tasks_window();
      auto *rows = window ? task_rows(*window) : nullptr;
      if (!expect(window && rows && rows->size() == 1, "the task chooser shows the injected row"))
        return;
      rows->value(1);
      activate(*rows);
      activate(*rows);
      expect(calls == std::vector{mode, none},
             "each gesture runs the requested action once, then goes back to Use selected");
      tasks.show({}, position);
      window->do_callback();
      expect(!tasks.shown(), "the close callback hides the task chooser");
      calls.clear();
      enter_task(*rows);
      expect(calls == std::vector{none}, "closing clears the pending request");
    }
  }
}

void tasks_calibrate_button_uses_selected_task() {
  Fixture fixture;
  const auto task = task_fixture();
  std::vector<editor::TaskCandidate> calls;
  editor::TasksWindow::Actions actions;
  actions.scan = [&task](std::string &) { return std::vector{task}; };
  actions.calibrate = [&](const auto &picked) { calls.push_back(picked); };
  editor::TasksWindow tasks(std::move(actions));
  tasks.show();
  auto *window = detected_tasks_window();
  auto *button = window ? find_button(*window, "&Calibrate...") : nullptr;
  auto *rows = window ? task_rows(*window) : nullptr;
  if (!expect(window && button && rows, "the chooser has a Calibrate button and a task list"))
    return;
  expect((find_button(*window, "Pick &window") != nullptr) == editor::window_picking_supported(),
         "the Pick window button appears only where point picking is supported");
  auto *mark = find_status_mark(*window);
  expect(mark && !mark->visible_r(), "a plain scan outcome carries no failure mark");
  button->do_callback();
  const bool needs_selection = find_control<Fl_Box>(*window, "Select a task first.") != nullptr;
  expect(calls.empty() && needs_selection && mark && mark->visible_r() &&
             mark->kind() == editor::StatusKind::failure,
         "Calibrate without a row explains the missing selection under the failure mark");
  rows->value(1);
  button->do_callback();
  expect(calls == std::vector{task}, "Calibrate passes the selected task to the action");
}

void decide_pick_rules() {
  using enum editor::TaskRequest;
  using editor::PickOutcome;
  auto task = task_fixture();
  constexpr std::uint32_t own = 13;
  expect(editor::decide_pick(std::nullopt, own, none, true, true) == PickOutcome::ineligible,
         "a missing window is ineligible");
  task.pid = own;
  expect(editor::decide_pick(task, own, position, true, true) == PickOutcome::ineligible,
         "an editor window cannot be picked even for a global profile");
  task.pid = 42;
  expect(editor::decide_pick(task, own, none, false, false) == PickOutcome::use,
         "plain picking uses the task without requiring an existing match");
  expect(editor::decide_pick(task, own, position, false, false) == PickOutcome::mismatch &&
             editor::decide_pick(task, own, calibrate, false, false) == PickOutcome::mismatch,
         "a non-matching window is refused for either pending request");
  expect(editor::decide_pick(task, own, position, true, false) == PickOutcome::position &&
             editor::decide_pick(task, own, calibrate, true, false) == PickOutcome::calibrate,
         "a global profile bypasses only the picker's match guard");
  expect(editor::decide_pick(task, own, position, false, true) == PickOutcome::position &&
             editor::decide_pick(task, own, calibrate, false, true) == PickOutcome::calibrate,
         "a matching window dispatches either pending request");
}

void tasks_selection_error_lifecycle() {
  auto first = task_fixture();
  auto second = task_fixture();
  second.window = 202;
  second.title = "Second game";
  second.executable_name = "second.exe";
  bool fail_scan = false, one_window = false;
  unsigned used = 0;
  editor::TasksWindow::Actions actions;
  actions.scan = [&](std::string &error) {
    if (fail_scan) error = "scan boom";
    return one_window ? std::vector{first} : std::vector{first, second};
  };
  actions.use = [&](const editor::TaskCandidate &, bool) { ++used; };
  editor::TasksWindow tasks(std::move(actions));
  tasks.show();
  auto *window = detected_tasks_window();
  auto *rows = window ? task_rows(*window) : nullptr;
  auto *mark = window ? find_status_mark(*window) : nullptr;
  auto *use = window ? find_button(*window, "&Use selected task") : nullptr;
  if (!expect(window && rows && mark && use, "the chooser exposes rows, mark and Use")) {
    tasks.hide();
    return;
  }
  const auto status_is = [&](const char *text) {
    return find_control<Fl_Widget>(*window, text) != nullptr;
  };
  const auto select_row = [&](const int row) {
    rows->value(row);
    const FltkEventState event_restore;
    Fl::e_number = FL_KEYUP;
    rows->do_callback();
  };
  rows->value(0);
  use->do_callback();
  expect(mark->visible_r() && status_is("Select a task first.") && used == 0,
         "Use with no row reports a marked failure and runs nothing");
  rows->take_focus();
  {
    const FltkEventState event_restore;
    Fl::e_keysym = FL_Enter;
    expect(rows->handle(FL_KEYDOWN) == 1, "Enter reaches the row activation path");
  }
  expect(status_is("Select a task first.") && used == 0,
         "Enter with no row reports the same failure and runs nothing");
  select_row(1);
  expect(status_is("2 windows detected.") && !mark->visible_r(),
         "selecting a row clears the no-selection transient failure");
  tasks.selection_error("saved mismatch");
  expect(mark->visible_r() && status_is("saved mismatch"),
         "the transient failure marks the chooser status");
  select_row(1);
  expect(status_is("saved mismatch"), "reselecting the same row keeps the transient failure");
  select_row(2);
  expect(status_is("2 windows detected.") && !mark->visible_r(),
         "selecting a different row restores the cached scan status");
  tasks.selection_error("saved mismatch");
  rows->value(1);
  use->do_callback();
  expect(used == 1 && status_is("2 windows detected."),
         "activating a different row clears the transient failure before Use runs");
  fail_scan = true;
  tasks.refresh();
  expect(mark->visible_r() && status_is("Window discovery: scan boom"),
         "a failed scan keeps its marked status");
  select_row(1);
  tasks.selection_error("saved mismatch");
  select_row(2);
  expect(mark->visible_r() && status_is("Window discovery: scan boom"),
         "clearing restores the retained scan failure, mark included");
  tasks.selection_error("saved mismatch");
  rows->value(1);
  rows->take_focus();
  {
    const FltkEventState event_restore;
    Fl::e_keysym = FL_Enter;
    expect(rows->handle(FL_KEYDOWN) == 1, "Enter activates the newly selected row");
  }
  expect(used == 2 && status_is("Window discovery: scan boom"),
         "Enter on a different row clears the transient failure before the action");
  fail_scan = false;
  tasks.refresh();
  rows->deselect();
  expect(rows->value() == 0, "the fresh phase starts with no selected row");
  use->do_callback();
  expect(mark->visible_r(), "a fresh no-row activation marks the failure");
  expect(status_is("Select a task first.") && used == 2,
         "a fresh no-row activation reports the transient failure again");
  rows->value(1);
  use->do_callback();
  expect(used == 3 && status_is("2 windows detected."),
         "programmatic activation of a row clears the no-row failure before Use runs");
  one_window = true;
  tasks.refresh();
  expect(status_is("1 window detected."), "one window is counted in the singular");
  tasks.hide();
}

void task_mismatch_reports_both_surfaces() {
  using Access = editor::EditorAppTestAccess;
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  app.build();
  auto &window = Access::window(app);
  window.show();
  if (!expect(!app.session.open_path(fixture.path), "open the saved fixture profile")) {
    window.hide();
    return;
  }
  app.command(editor::EditorCommand::tasks);
  auto *tasks = Access::tasks_window(app);
  auto *chooser = detected_tasks_window();
  auto *mark = chooser ? find_status_mark(*chooser) : nullptr;
  if (!expect(tasks && tasks->shown() && chooser && mark,
              "Detected tasks opens beside the main window")) {
    window.hide();
    return;
  }
  auto differing = task_fixture();
  differing.executable_name = "other.exe";
  differing.executable_path =
      editor::windows_editor_keys ? "C:\\Games\\other.exe" : "/opt/other.exe";
  editor::TasksWindowTestAccess::provide(*tasks, differing);
  auto *rows = task_rows(*chooser);
  auto *position = find_button(*chooser, "&Position on window");
  auto *calibrate = find_button(*chooser, "&Calibrate...");
  if (!expect(rows && position && calibrate && rows->size() == 1,
              "the differing task is listed with both actions")) {
    tasks->hide();
    window.hide();
    return;
  }
  rows->value(1);
  const auto profile_before = app.session.document().profile();
  const auto visual_before = app.session.document().visual();
  const auto generation_before = app.session.edit_generation();
  const auto read_bytes = [](const std::filesystem::path &path) {
    std::ifstream stream(path, std::ios::binary);
    return std::string{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
  };
  const auto durable_before = read_bytes(fixture.path);
  constexpr std::string_view mismatch =
      "That window does not match this profile. Use selected task first to change the "
      "profile's Application.";
  const auto *status = Access::status(app);
  const auto expect_mismatch = [&](const char *what) {
    expect(Access::status_kind(app) == editor::StatusKind::failure && status && status->value() &&
               std::string_view(status->value()).find(mismatch) != std::string_view::npos &&
               mark->visible_r() && find_control<Fl_Widget>(*chooser, mismatch) && tasks->shown() &&
               !app.placement_active() && app.session.document().profile() == profile_before &&
               app.session.document().visual() == visual_before &&
               app.session.edit_generation() == generation_before,
           what);
  };
  expect(!durable_before.empty(), "the saved profile bytes are read before the refusals");
  position->do_callback();
  expect_mismatch(
      "Position refuses the differing task on both surfaces without placement or edits");
  expect(read_bytes(fixture.path) == durable_before,
         "the refused Position leaves the saved profile bytes unchanged");
  app.report(editor::StatusKind::information, "neutral between actions");
  tasks->set_message("neutral between actions");
  calibrate->do_callback();
  expect_mismatch(
      "Calibrate refuses the differing task on both surfaces without calibration or edits");
  expect(read_bytes(fixture.path) == durable_before,
         "the refused Calibrate leaves the saved profile bytes unchanged");
  tasks->hide();
  window.hide();
}

#ifdef _WIN32
void task_at_screen_point_maps_fixture_window() {
  Fl_Window fixture(80, 80, 320, 180, "LayerC point-pick fixture");
  fixture.end();
  fixture.show();
  Fl::check();
  const auto hwnd = fl_xid(&fixture);
  if (!expect(hwnd && SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE),
              "make the private fixture unobstructed"))
    return;
  RECT client{};
  if (!expect(GetClientRect(hwnd, &client) != FALSE, "read the fixture client size")) return;
  POINT centre{client.right / 2, client.bottom / 2};
  if (!expect(ClientToScreen(hwnd, &centre) != FALSE, "get the fixture's physical centre")) return;
  const auto picked =
      editor::task_at_screen_point(static_cast<int>(centre.x), static_cast<int>(centre.y));
  expect(picked && picked->window == reinterpret_cast<std::uintptr_t>(hwnd) &&
             picked->pid == GetCurrentProcessId() && picked->title == "LayerC point-pick fixture" &&
             picked->width == client.right && picked->height == client.bottom,
         "the physical point maps the HWND, PID, title and client size");
  expect(!editor::task_at_screen_point(GetSystemMetrics(SM_XVIRTUALSCREEN) - 1,
                                       GetSystemMetrics(SM_YVIRTUALSCREEN) - 1),
         "a point outside the virtual desktop has no attachable window");
}

void tasks_picker_restores_capture() {
  Fixture fixture;
  // The left release below picks whatever window is under the real pointer. In
  // an unsaved new profile that edit would make closing wait for an answer.
  fixture.store();
  constexpr int width = 200, height = 120;
  RECT work{};
  const bool fits = SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) != FALSE &&
                    work.right - work.left >= width && work.bottom - work.top >= height;
  struct PointerTarget {
    HWND window;
    ~PointerTarget() {
      if (window) DestroyWindow(window);
    }
  } target{fits ? CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC",
                                  L"LayerC picker pointer target",
                                  WS_POPUP | WS_VISIBLE | SS_NOTIFY, work.left, work.top, width,
                                  height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr)
                : nullptr};
  if (fits && !expect(target.window != nullptr, "create the disposable picker pointer target"))
    return;

  const auto before_editor = Fl::event_dispatch();
  for (const bool close_owner : {false, true}) {
    {
      editor::EditorApp app;
      app.build();
      auto *owner = app.main_window();
      owner->show();

      std::optional<POINT> centre;
      RECT owner_rect{};
      if (target.window && GetWindowRect(fl_xid(owner), &owner_rect)) {
        for (const POINT corner :
             std::array<POINT, 4>{{{work.left, work.top},
                                   {work.right - width, work.top},
                                   {work.left, work.bottom - height},
                                   {work.right - width, work.bottom - height}}}) {
          const RECT bounds{corner.x, corner.y, corner.x + width, corner.y + height};
          RECT overlap{};
          if (IntersectRect(&overlap, &bounds, &owner_rect)) continue;
          if (!expect(SetWindowPos(target.window, HWND_TOPMOST, corner.x, corner.y, width, height,
                                   SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE,
                      "place the disposable target without activation"))
            return;
          centre = POINT{corner.x + width / 2, corner.y + height / 2};
          break;
        }
      }
      if (!centre) {
        if (target.window) ShowWindow(target.window, SW_HIDE);
        std::cerr
            << "[skip] picker pointer probe: no primary work-area corner outside the editor\n";
      }
      const auto expect_pointer_restored = [&](const std::string &path) {
        const HWND capture = GetCapture();
        if (!expect(capture == nullptr, path + " leaves no native mouse capture"))
          std::cerr << "  capture=" << capture << '\n';
        if (!centre) return;
        const HWND hit = WindowFromPoint(*centre);
        if (!expect(hit == target.window, path + " gives the pointer back to the target")) {
          std::cerr << "  point=(" << centre->x << ", " << centre->y << "), hit=" << hit
                    << ", target=" << target.window << '\n';
        }
      };

      app.command(editor::EditorCommand::tasks);
      auto *tasks = editor::EditorAppTestAccess::tasks_window(app);
      auto *window = detected_tasks_window();
      auto *pick = window ? find_button(*window, "Pick &window") : nullptr;
      if (!expect(tasks && pick, "the editor opens a chooser with point picking")) return;
      const auto prior = Fl::event_dispatch();
      pick->do_callback();
      expect(!tasks->shown() && Fl::grab() == owner && Fl::event_dispatch() != prior &&
                 GetCapture() == fl_xid(owner),
             "picking hides the list and captures only the editor window");
      expect(std::string_view(editor::EditorAppTestAccess::status(app)->value()) ==
                 "Pick window active — click a game window, or press Esc to cancel.",
             "the editor announces the exact pick instructions");
      {
        const FltkEventState event_restore;
        Fl::e_keysym = FL_Escape;
        expect(Fl::handle(FL_KEYDOWN, owner) == 1, "Escape is handled by the picker");
      }
      expect(tasks->shown(), "Escape re-shows Detected Tasks");
      expect(!Fl::grab(), "Escape clears the FLTK grab");
      expect(Fl::event_dispatch() == prior, "Escape restores the previous dispatcher");
      expect(GetCapture() != fl_xid(owner), "Escape releases the editor's native capture");
      expect_pointer_restored("Escape");

      pick->do_callback();
      {
        const FltkEventState event_restore;
        Fl::e_keysym = FL_Button + FL_RIGHT_MOUSE;
        expect(Fl::handle(FL_PUSH, owner) == 1 && Fl::grab() == owner,
               "a right press is swallowed without finishing the pick");
        expect(Fl::handle(FL_RELEASE, owner) == 1 && Fl::grab() == owner,
               "a right release is swallowed without finishing the pick");
        Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
        expect(Fl::handle(FL_PUSH, owner) == 1 && Fl::grab() == owner,
               "a left press alone leaves the picker armed");
        expect(Fl::handle(FL_RELEASE, owner) == 1 && !Fl::grab() && Fl::event_dispatch() == prior &&
                   !tasks->shown(),
               "a left release finishes the pick and restores the dispatcher and grab");
      }
      expect_pointer_restored("Left release");

      tasks->show();
      pick->do_callback();
      const auto hwnd = fl_xid(owner);
      SendMessageW(hwnd, WM_CAPTURECHANGED, 0, reinterpret_cast<LPARAM>(hwnd));
      Fl::check();
      expect(Fl::grab() == owner, "capture notification naming the owner does not cancel");
      SendMessageW(hwnd, WM_CAPTURECHANGED, 0, 0);
      expect(Fl::grab() == owner && !tasks->shown(),
             "capture loss queues cancellation without running it in WndProc");
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
      while (!tasks->shown() && std::chrono::steady_clock::now() < deadline) Fl::wait(0.01);
      expect(tasks->shown() && !Fl::grab() && Fl::event_dispatch() == prior && GetCapture() != hwnd,
             "capture loss re-shows Detected Tasks and restores the dispatcher and grab");
      expect(std::string_view(editor::EditorAppTestAccess::status(app)->value()) ==
                 "Window picking cancelled.",
             "capture loss reports the same cancellation as Escape");
      expect_pointer_restored("Capture loss");

      pick->do_callback();
      if (close_owner) {
        Fl::handle(FL_CLOSE, owner);
        expect(!owner->shown(), "closing the main window hides it");
        expect(!Fl::grab(), "closing the main window clears the FLTK grab before teardown");
        expect(Fl::event_dispatch() == prior,
               "closing the main window restores the previous dispatcher");
        expect_pointer_restored("Closing the main window");
      } else {
        SendMessageW(hwnd, WM_CAPTURECHANGED, 0, 0);
        expect(Fl::grab() == owner, "the pick and queued cancellation are still armed at teardown");
      }
    }
    Fl::check();
    expect(!Fl::grab(), "editor destruction leaves no grab behind");
    expect(Fl::event_dispatch() == before_editor, "editor destruction leaves no dispatcher behind");
  }
}

// Pick window needs both a watch and native capture. Direct drag is told to
// end before the grab, never when the watch could not be installed.
void tasks_pick_needs_capture_watch() {
  Fixture fixture;
  Fl_Window owner(60, 60, 240, 160, "LayerC pick owner fixture");
  owner.end();
  owner.show();
  Fl::check();
  struct StubWatch final : editor::PickCaptureWatch {
    explicit StubWatch(const bool captured) : captured_(captured) {}
    bool owns_capture() const noexcept override { return captured_; }
    bool captured_;
  };
  bool watch_available = false, capture_available = false;
  std::optional<std::string> refusal;
  int watches = 0, starts = 0;
  std::vector<std::pair<editor::StatusKind, std::string>> reports;
  editor::TasksWindow::Actions actions;
  actions.scan = [](std::string &) { return std::vector<editor::TaskCandidate>{}; };
  actions.pick_owner = &owner;
  actions.report = [&](const editor::StatusKind kind, const std::string &text) {
    reports.emplace_back(kind, text);
  };
  actions.pick_starting = [&]() -> std::optional<std::string> {
    expect(!Fl::grab(), "Direct drag ends before Pick window takes the pointer");
    ++starts;
    return refusal;
  };
  actions.watch_capture = [&](const std::uintptr_t window,
                              std::function<void()>) -> std::unique_ptr<editor::PickCaptureWatch> {
    ++watches;
    expect(window == reinterpret_cast<std::uintptr_t>(fl_xid(&owner)) && !Fl::grab(),
           "the owner's capture watch attaches before any grab");
    if (!watch_available) return nullptr;
    return std::make_unique<StubWatch>(capture_available);
  };
  editor::TasksWindow tasks(std::move(actions));
  {
    int work_x{}, work_y{}, work_w{}, work_h{};
    Fl::screen_work_area(work_x, work_y, work_w, work_h, owner.screen_num());
    owner.position(work_x + (work_w - owner.w()) / 2, work_y + (work_h - owner.h()) / 2);
  }
  tasks.show();
  auto *window = detected_tasks_window();
  auto *pick = window ? find_button(*window, "Pick &window") : nullptr;
  if (!expect(pick != nullptr, "the chooser offers Pick window")) return;
  expect(window->x() == owner.x() + (owner.w() - window->w()) / 2 &&
             window->y() == owner.y() + (owner.h() - window->h()) / 2,
         "on first show Detected Tasks is centred on its owner before it maps");
  const auto prior = Fl::event_dispatch();

  pick->do_callback();
  expect(watches == 1 && starts == 0 && !Fl::grab() && GetCapture() != fl_xid(&owner) &&
             Fl::event_dispatch() == prior && tasks.shown(),
         "without a capture watch Pick window takes nothing and leaves Direct drag alone");
  expect(reports.size() == 1 && reports.back().first == editor::StatusKind::failure &&
             reports.back().second ==
                 "Pick window is unavailable: the editor could not watch its pointer "
                 "capture. Choose the window from the list instead.",
         "the refusal names the reason and the list alternative");

  watch_available = true;
  pick->do_callback();
  expect(watches == 2 && starts == 1 && !Fl::grab() && GetCapture() != fl_xid(&owner) &&
             Fl::event_dispatch() == prior && tasks.shown(),
         "if capture fails Pick window restores the chooser, dispatcher and grab");
  expect(reports.size() == 2 && reports.back().first == editor::StatusKind::failure &&
             reports.back().second ==
                 "Pick window is unavailable: the editor could not take pointer "
                 "capture. Choose the window from the list instead.",
         "failed acquisition has its own reason and does not report active");

  // Direct drag still turning off: Pick waits, takes nothing, keeps the list.
  capture_available = true;
  refusal = "Pick window waits until LayerD has turned Direct drag off.";
  pick->do_callback();
  expect(watches == 3 && starts == 2 && !Fl::grab() && GetCapture() != fl_xid(&owner) &&
             Fl::event_dispatch() == prior && tasks.shown(),
         "Pick window does not start until Direct drag has settled");
  expect(reports.size() == 3 && reports.back().first == editor::StatusKind::information &&
             reports.back().second == *refusal,
         "the wait is reported with the editor's reason");

  refusal.reset();
  pick->do_callback();
  expect(watches == 4 && starts == 3 && Fl::grab() == &owner && !tasks.shown(),
         "with a watch and capture Pick window arms after ending Direct drag");
  {
    const FltkEventState event_restore;
    Fl::e_keysym = FL_Escape;
    expect(Fl::handle(FL_KEYDOWN, &owner) == 1 && !Fl::grab() && Fl::event_dispatch() == prior &&
               tasks.shown(),
           "Escape cancels the armed pick");
  }
  tasks.hide();
}

// layer57 L57-03: a capture loss still waiting for its deferred notice ends
// the pick on the next release without choosing a window or taking capture
// back from the editor-thread window that holds it. A key other than a
// modifier ends the pick, then reaches the editor.
void tasks_pick_loss_and_keys() {
  Fixture fixture;
  struct KeyProbe final : Fl_Box {
    KeyProbe() : Fl_Box(10, 10, 80, 30, "probe") {}
    int handle(const int event) override {
      if (event == FL_FOCUS || event == FL_UNFOCUS) return 1;
      if (event == FL_KEYBOARD) {
        ++keys;
        return 1;
      }
      return Fl_Box::handle(event);
    }
    int keys = 0;
  };
  Fl_Window owner(60, 60, 240, 160, "LayerC pick owner fixture");
  auto *const probe = new KeyProbe;
  owner.end();
  owner.show();
  Fl::check();
  int actions_run = 0;
  std::vector<std::string> reports;
  editor::TasksWindow::Actions actions;
  actions.scan = [](std::string &) { return std::vector<editor::TaskCandidate>{}; };
  actions.pick_owner = &owner;
  actions.use = [&](const editor::TaskCandidate &, bool) { ++actions_run; };
  actions.position = [&](const editor::TaskCandidate &) { ++actions_run; };
  actions.calibrate = [&](const editor::TaskCandidate &) { ++actions_run; };
  actions.report = [&](editor::StatusKind, const std::string &text) { reports.push_back(text); };
  editor::TasksWindow tasks(std::move(actions));
  tasks.show();
  auto *window = detected_tasks_window();
  auto *pick = window ? find_button(*window, "Pick &window") : nullptr;
  if (!expect(pick != nullptr, "the chooser offers Pick window")) return;
  const auto prior = Fl::event_dispatch();
  const HWND hwnd = fl_xid(&owner);
  struct Successor {
    HWND window;
    ~Successor() {
      if (window && GetCapture() == window) ReleaseCapture();
      if (window) DestroyWindow(window);
    }
  } successor{CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC",
                              L"LayerC capture successor", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr,
                              GetModuleHandleW(nullptr), nullptr)};
  if (!expect(successor.window != nullptr, "create the editor-thread capture successor")) return;

  pick->do_callback();
  if (!expect(Fl::grab() == &owner && GetCapture() == hwnd && !tasks.shown(),
              "the armed pick holds the owner's capture"))
    return;
  SetCapture(successor.window);
  expect(GetCapture() == successor.window, "an editor-thread window takes capture");
  {
    const FltkEventState event_restore;
    Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
    expect(Fl::handle(FL_RELEASE, &owner) == 1, "the picker takes the release");
  }
  expect(actions_run == 0 && !reports.empty() && reports.back() == "Window picking cancelled.",
         "a release after capture loss cancels instead of choosing a window");
  expect(!Fl::grab() && Fl::event_dispatch() == prior && tasks.shown(),
         "the cancelled pick restores the dispatcher and the chooser");
  expect(GetCapture() == successor.window, "ending the pick leaves the successor's capture");
  const auto reported = reports.size();
  for (int pass = 0; pass < 5; ++pass) Fl::wait(0.01);
  expect(reports.size() == reported && GetCapture() == successor.window && !Fl::grab(),
         "the deferred loss notice never runs after the pick ended");
  ReleaseCapture();

  // The chooser stays hidden, so ending this pick moves no keyboard focus.
  tasks.hide();
  (void)Fl::handle(FL_FOCUS, &owner);
  pick->do_callback();
  if (!expect(Fl::grab() == &owner && GetCapture() == hwnd, "the pick arms again")) return;
  Fl::focus(probe);
  {
    const FltkEventState event_restore;
    // An unused key reaches FLTK's case-swapping shortcut retry, which
    // rewrites the event text in place: give each key writable text.
    char no_text[] = "", letter[] = "a";
    Fl::e_text = no_text;
    Fl::e_length = 0;
    Fl::e_keysym = FL_Shift_L;
    (void)Fl::handle(FL_KEYDOWN, &owner);
    expect(Fl::grab() == &owner && !tasks.shown(), "a modifier alone leaves the pick armed");
    const int keys = probe->keys;
    Fl::e_text = letter;
    Fl::e_length = 1;
    Fl::e_keysym = 'a';
    expect(Fl::handle(FL_KEYDOWN, &owner) == 1 && probe->keys == keys + 1,
           "another key reaches the editor's focused widget");
  }
  expect(!Fl::grab() && GetCapture() != hwnd && Fl::event_dispatch() == prior && !tasks.shown() &&
             actions_run == 0 && reports.back() == "Window picking cancelled.",
         "another key first ends the pick and gives back capture");
}
#endif
