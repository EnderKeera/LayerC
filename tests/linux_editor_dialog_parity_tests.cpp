// Dialog behavior the replaced Win32 editor had: the Detected tasks chooser,
// export file names and the question before isolated capture. No native dialog
// or pointer capture is used.
#include "linux_editor_widget_fixture.hpp"
#include "tasks_window.hpp"
#include "layerc/platform/text.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace layerc::editor {
// The same definition as in linux_editor_dialog_tasks_tests.cpp.
struct TasksWindowTestAccess {
  static void provide(TasksWindow &window, const TaskCandidate &task) {
    window.actions_.scan = [&task](std::string &) { return std::vector{task}; };
    window.refresh();
  }
};
} // namespace layerc::editor

void editor_dialog_parity_tests();

namespace {
using Access = editor::EditorAppTestAccess;
using Mode = editor::EditorFileRequest::Mode;
using editor::TaskRequest;

constexpr bool on_windows = editor::windows_editor_keys;
constexpr auto old_path = on_windows ? "C:\\Games\\old\\fixture.exe" : "/opt/old/fixture.exe";
constexpr auto new_path = on_windows ? "C:\\Games\\new\\fixture.exe" : "/opt/new/fixture.exe";
constexpr auto no_match = "No running window matches this profile. Start the game, or check the "
                          "profile's Application, then press Refresh.";

struct Chooser {
  Fl_Window *window{};
  Fl_Hold_Browser *rows{};
  Fl_Check_Button *folder{}, *show_all{};
  Fl_Button *use{}, *refresh{};
};

Fl_Hold_Browser *task_rows(Fl_Group &group) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    if (auto *rows = dynamic_cast<Fl_Hold_Browser *>(child)) return rows;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *rows = task_rows(*nested)) return rows;
  }
  return nullptr;
}

std::optional<Chooser> open_chooser() {
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window)) {
    if (std::string_view(window->label() ? window->label() : "") != "Detected tasks — LayerE")
      continue;
    Chooser chooser{window,
                    task_rows(*window),
                    dynamic_cast<Fl_Check_Button *>(find_control(*window, "Match its &folder")),
                    dynamic_cast<Fl_Check_Button *>(find_control(*window, "Show all windows")),
                    find_button(*window, "&Use selected task"),
                    find_button(*window, "&Refresh")};
    if (expect(chooser.rows && chooser.folder && chooser.show_all && chooser.use && chooser.refresh,
               "the chooser has its list, boxes and buttons"))
      return chooser;
    return std::nullopt;
  }
  expect(false, "the chooser is open");
  return std::nullopt;
}

editor::TaskCandidate task(const std::uint64_t window, std::string name, std::string path = {}) {
  editor::TaskCandidate result;
  result.window = window;
  result.title = "Window " + std::to_string(window);
  result.executable_name = std::move(name);
  result.executable_path = std::move(path);
  return result;
}

bool label_contains(const Fl_Group &group, const std::string_view text) {
  for (int index = 0; index < group.children(); ++index) {
    const auto *child = group.child(index);
    if (child->label() && std::string_view(child->label()).find(text) != std::string_view::npos)
      return true;
    if (const auto *nested = child->as_group(); nested && label_contains(*nested, text))
      return true;
  }
  return false;
}

void store_exact(const Fixture &fixture, const bool exact) {
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  if (exact) profile.game.executable_path = old_path;
  expect(platform::write_profile_file(fixture.path, core::serialize_profile_json(profile)).ok(),
         "store the private chooser profile");
}

void chosen_task_keeps_a_narrowed_match(const bool exact) {
  Fixture fixture;
  store_exact(fixture, exact);
  editor::EditorApp app;
  show(app);
  const auto chosen = task(101, "fixture.exe", new_path);
  app.command(editor::EditorCommand::tasks);
  auto *tasks = Access::tasks_window(app);
  if (!expect(tasks && app.session.has_document(), "the chooser opens for the stored profile"))
    return;
  editor::TasksWindowTestAccess::provide(*tasks, chosen);
  const auto chooser = open_chooser();
  if (!chooser) return;
  expect((chooser->folder->value() != 0) == exact,
         "the chooser's box starts from the open profile");
  chooser->rows->value(1);
  chooser->use->do_callback();
  const auto &game = app.session.document().profile().game;
  expect(game.executable_path.empty() && game.executable_path_contains == (exact ? "new" : "") &&
             game.executable_name == "fixture.exe" && !Access::exact_path(app)->visible(),
         "choosing an application replaces a stored exact path with the new folder, and adds no "
         "folder to a match by name");
  expect(std::string_view(Access::status(app)->value()) ==
             (exact ? "Application selected — matching it under new. The stored exact path was "
                      "removed."
                    : "Application selected — matching by executable name."),
         "the status says what the match became");

  chooser->folder->value(exact ? 0 : 1);
  chooser->use->do_callback();
  expect(game.executable_path_contains == (exact ? "" : "new") && game.executable_path.empty() &&
             (chooser->folder->value() != 0) != exact,
         "a box changed in the chooser is honoured");
  tasks->hide();
  app.command(editor::EditorCommand::undo);
  app.command(editor::EditorCommand::tasks);
  expect((chooser->folder->value() != 0) == exact,
         "reopening the chooser follows the profile again");
  tasks->hide();
  Access::window(app).hide();
}

void unreadable_path_is_refused() {
  Fixture fixture;
  store_exact(fixture, true);
  editor::EditorApp app;
  show(app);
  const auto unreadable = task(101, "other.exe");
  app.command(editor::EditorCommand::tasks);
  auto *tasks = Access::tasks_window(app);
  if (!expect(tasks && app.session.has_document(), "the chooser opens for the exact profile"))
    return;
  editor::TasksWindowTestAccess::provide(*tasks, unreadable);
  const auto chooser = open_chooser();
  if (!chooser) return;
  const auto before = app.session.document().profile();
  const auto generation = app.session.edit_generation();
  chooser->rows->value(1);
  chooser->use->do_callback();
  expect(app.session.document().profile() == before &&
             app.session.edit_generation() == generation && !app.session.can_undo() &&
             Access::status_kind(app) == editor::StatusKind::failure &&
             chooser->folder->value() != 0,
         "a process without a readable path is refused and the box stays on");
  chooser->folder->value(0);
  chooser->use->do_callback();
  expect(app.session.document().profile().game.executable_name == "other.exe" &&
             app.session.document().profile().game.executable_path.empty() &&
             app.session.document().profile().game.executable_path_contains.empty(),
         "with the box turned off the same process can be used by name");
  tasks->hide();
  Access::window(app).hide();
}

void box_follows_another_profile() {
  Fixture fixture;
  core::GameMatch game;
  game.executable_name = "fixture.exe";
  std::vector<bool> used;
  editor::TasksWindow::Actions actions;
  actions.scan = [](std::string &) { return std::vector{task(101, "fixture.exe", new_path)}; };
  actions.game_match = [&] { return std::optional{game}; };
  actions.use = [&](const editor::TaskCandidate &, const bool exact) { used.push_back(exact); };
  editor::TasksWindow tasks(std::move(actions));
  tasks.show();
  const auto chooser = open_chooser();
  if (!chooser) return;
  chooser->rows->value(1);
  chooser->use->do_callback();
  game.executable_path = old_path;
  chooser->use->do_callback();
  expect(used == std::vector{false, true},
         "a chooser left open follows a profile whose setting differs");
  chooser->folder->value(0);
  chooser->refresh->do_callback();
  expect(chooser->folder->value() == 0, "Refresh keeps a box the user changed");
  tasks.hide();
  tasks.show();
  expect(chooser->folder->value() != 0, "each opening starts from the profile");
  tasks.hide();
}

void requested_chooser_lists_matches_only() {
  Fixture fixture;
  core::GameMatch game;
  game.executable_name = "fixture.exe";
  std::vector windows{task(101, "fixture.exe"), task(102, "other.exe"), task(103, "fixture.exe")};
  editor::TasksWindow::Actions actions;
  actions.scan = [&](std::string &) { return windows; };
  actions.game_match = [&] { return std::optional{game}; };
  editor::TasksWindow tasks(std::move(actions));
  for (const auto request : {TaskRequest::position, TaskRequest::calibrate}) {
    tasks.show("Several windows match", request);
    const auto chooser = open_chooser();
    if (!chooser) return;
    expect(chooser->rows->size() == 2 && find_control(*chooser->window, "Several windows match"),
           "a requested chooser lists the matching windows under its reason");
    chooser->rows->value(2);
    expect(tasks.selected() && tasks.selected()->window == 103, "a row selects its own window");
    chooser->show_all->value(1);
    chooser->show_all->do_callback();
    expect(chooser->rows->size() == 2, "Show all windows adds no window of another application");
    chooser->show_all->value(0);
    tasks.hide();
    tasks.show();
    expect(chooser->rows->size() == 3, "the ordinary chooser lists every window");
    tasks.hide();
  }

  tasks.show("Several windows match", TaskRequest::position);
  const auto chooser = open_chooser();
  if (!chooser) return;
  const auto all = windows;
  windows = {all[1]};
  chooser->refresh->do_callback();
  expect(chooser->rows->size() == 0 && find_control(*chooser->window, no_match),
         "the empty list says that no window matches any more");
  tasks.hide();
  tasks.show("Several windows match", TaskRequest::position);
  expect(chooser->rows->size() == 0 && find_control(*chooser->window, no_match),
         "a match lost before the chooser opened is reported, not the old reason");
  windows = {all[0]};
  windows.front().hidden = true;
  chooser->refresh->do_callback();
  expect(chooser->rows->size() == 0 && !find_control(*chooser->window, no_match),
         "a hidden match is not reported as missing");
  windows = all;
  game.global = true;
  chooser->refresh->do_callback();
  expect(chooser->rows->size() == 3, "a global profile can use every window");
  tasks.hide();
}

void save_name_rules() {
  const std::vector<std::string> pack{"layercprofile"}, json{"json"};
  using Name = std::optional<std::string>;
  const auto final_is = [&](const std::string_view typed, const Name &expected) {
    const auto actual = editor::final_save_name(typed, pack);
    expect(actual == expected, "'" + std::string(typed) + "' is saved as '" +
                                   expected.value_or("(refused)") + "', not '" +
                                   actual.value_or("(refused)") + "'");
  };
  final_is("mypack", "mypack.layercprofile");
  final_is("mypack.layercprofile", "mypack.layercprofile");
  final_is("mypack.LayerCProfile", "mypack.LayerCProfile");
  final_is("mypack.", "mypack.layercprofile");
  final_is("mypack. . ", "mypack.layercprofile");
  final_is("mypack.layercprofile. ", "mypack.layercprofile");
  final_is("notes.txt", "notes.layercprofile");
  final_is("archive.tar.gz", "archive.tar.layercprofile");
  final_is("Raid 1.2", "Raid 1.2.layercprofile");
  final_is("Dr. Who", "Dr. Who.layercprofile");
  final_is(".layercprofile", ".layercprofile.layercprofile");
  final_is("\xE6\x97\xA5\xE6\x9C\xAC", "\xE6\x97\xA5\xE6\x9C\xAC.layercprofile");
  for (const auto *refused :
       {"", ".", " .. ", "a:b", "a*b", "a?b", "a\"b", "a<b", "a>b", "a|b", "a/b", "a\\b", "a\tb",
        "CON", "nul.txt", "Com1.layercprofile", "lpt9 .x"})
    final_is(refused, std::nullopt);

  const auto suggests = [&](const std::string_view name, const std::string_view expected) {
    const auto actual = editor::suggested_save_name(name, json);
    expect(actual == expected, "'" + std::string(name) + "' suggests '" + std::string(expected) +
                                   "', not '" + actual + "'");
  };
  suggests("fixture.json", "fixture.json");
  suggests("Boss: phase 1/2?", "Boss_ phase 1_2_.json");
  suggests("Raid 1.2. ", "Raid 1.2.json");
  suggests("con.json", "_con.json");
  suggests("", "");
  suggests(" . ", "");
}

struct PresenterReset {
  ~PresenterReset() { editor::set_native_file_presenter_for_test({}); }
};

void save_asks_once_for_the_final_name() {
  Fixture fixture;
  fixture.store();
  const layerc::test::TempDirectory folder("LayerC-DialogParity");
  const auto &root = folder.path();
  const auto root_text = platform::path_to_utf8(root).value_or("");
  editor::EditorApp app;
  show(app);
  drain_autosave(app);
  const PresenterReset reset;
  // The names the user types, one per time the chooser opens; then Cancel.
  std::vector<std::string> typed;
  std::vector<std::pair<std::string, std::string>> opened; // suggestion, folder
  editor::set_native_file_presenter_for_test(
      [&](const editor::EditorFileRequest &request,
          const std::string &directory) -> std::optional<std::filesystem::path> {
        opened.emplace_back(request.suggested_name, directory);
        if (opened.size() > typed.size()) return std::nullopt;
        return root / typed[opened.size() - 1];
      });
  const auto choose = [&](std::vector<std::string> names, const Mode mode = Mode::save) {
    typed = std::move(names);
    opened.clear();
    return editor::choose_editor_file({app,
                                       mode,
                                       "Export",
                                       "Export",
                                       "LayerC profile pack",
                                       {"layercprofile"},
                                       editor::EditorFileRequest::DirectoryMemory::none,
                                       "Start"});
  };
  using Opened = std::vector<std::pair<std::string, std::string>>;
  const Opened first{{"Start.layercprofile", ""}};

  {
    Answer unexpected("Cancel");
    expect(choose({"mypack"}) == root / "mypack.layercprofile" && opened == first &&
               !unexpected.delivered(),
           "a new name gets its extension without a question");
    expect(!choose({}) && opened == first && !unexpected.delivered(), "Cancel chooses nothing");
    expect(choose({"mypack"}, Mode::open) == root / "mypack" && !unexpected.delivered(),
           "opening a file changes no name");
  }

  const auto existing = root / "mypack.layercprofile";
  layerc::test::write_file(existing, "keep");
  for (const auto *name : {"mypack", "mypack.layercprofile", "mypack.txt", "mypack. "}) {
    bool named = false;
    Answer replace("Replace", [&] {
      named = label_contains(*Fl::modal(), "'mypack.layercprofile' already exists. Replace it?");
    });
    expect(choose({name}) == existing && replace.delivered() && named && opened == first,
           std::string(name) + " asks once, about the final name");
  }
  {
    Answer keep("Cancel");
    expect(!choose({"mypack"}) && keep.delivered() &&
               opened == Opened{first.front(), {"mypack.layercprofile", root_text}},
           "declining opens the chooser again with that name and folder");
  }
  {
    Answer keep("Cancel");
    expect(choose({"mypack", "second"}) == root / "second.layercprofile" && keep.delivered(),
           "another name can be chosen after declining");
  }
  layerc::test::write_file(root / "notes.txt", "other");
  {
    Answer unexpected("Cancel");
    expect(choose({"notes.txt"}) == root / "notes.layercprofile" && !unexpected.delivered(),
           "a file that will not be written is not asked about");
  }
  {
    Answer refused("OK");
    expect(!choose({"NUL"}) && refused.delivered() && opened.size() == 2,
           "a name Windows does not allow is refused and the chooser opens again");
  }
  expect(layerc::test::read_file(existing) == "keep" &&
             layerc::test::read_file(root / "notes.txt") == "other",
         "choosing a name writes nothing");
  Access::window(app).hide();
}

void exports_suggest_and_complete_names() {
  Fixture fixture;
  fixture.store();
  const layerc::test::TempDirectory folder("LayerC-DialogParity");
  const auto &root = folder.path();
  editor::EditorApp app;
  show(app);
  drain_autosave(app);
  const PresenterReset reset;
  std::string suggested;
  editor::set_native_file_presenter_for_test(
      [&](const editor::EditorFileRequest &request, const std::string &) {
        suggested = request.suggested_name;
        return std::optional{root / "backup"};
      });
  app.export_profile(false);
  expect(suggested == "fixture.json" && std::filesystem::is_regular_file(root / "backup.json"),
         "Export JSON suggests the profile's file name and adds .json");
  {
    Answer selection("&Export");
    app.export_profile(true);
    expect(selection.delivered(), "Export pack shows its checklist");
  }
  expect(suggested == "LayerC profiles.layercprofile" &&
             std::filesystem::is_regular_file(root / "backup.layercprofile") &&
             !std::filesystem::exists(root / "backup"),
         "Export pack suggests the Win32 name and adds .layercprofile");
  layerc::test::write_file(root / "backup.json", "keep");
  {
    Answer keep("Cancel", [&] {
      editor::set_native_file_presenter_for_test(
          [](const auto &, const auto &) { return std::nullopt; });
    });
    app.export_profile(false);
    expect(keep.delivered() && layerc::test::read_file(root / "backup.json") == "keep",
           "declining an export leaves the existing file alone");
  }
  Access::window(app).hide();
}

void isolate_capture_asks_first() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(editor::EditorCommand::visual_page);
  app.set_advanced_shown(true);
  drain_autosave(app);
  auto &isolated = visual_control<Fl_Check_Button>(app, "Isolate capture");
  const auto &session = app.session;
  if (!expect(session.has_document() && !isolated.value(), "isolation starts off")) return;
  const auto before = session.document().profile();
  const auto generation = session.edit_generation();
  const auto disk = layerc::test::read_file(fixture.path);
  const auto untouched = [&] {
    return !isolated.value() && session.document().profile() == before &&
           session.edit_generation() == generation && !session.can_undo() &&
           !session.has_unsaved_changes() && layerc::test::read_file(fixture.path) == disk;
  };
  const auto turn_on = [&] {
    isolated.value(1);
    isolated.do_callback();
  };
  {
    bool explained = false;
    Answer decline("Cancel", [&] {
      explained = label_contains(*Fl::modal(), "starts one bounded layerw.exe") &&
                  label_contains(*Fl::modal(), "uses additional process memory");
    });
    turn_on();
    expect(decline.delivered() && decline.title() == "Isolate visual capture" && explained &&
               untouched(),
           "the question names the cost, and declining changes nothing");
  }
  auto *duration = Access::duration(app);
  const std::string valid = duration->value();
  duration->value("unfinished");
  app.field_changed(duration);
  {
    Answer decline("Cancel");
    turn_on();
    expect(decline.delivered() && untouched() && Access::pending(app) &&
               std::string_view(duration->value()) == "unfinished",
           "declining keeps an unfinished field as typed");
  }
  {
    Answer accept("Isolate capture");
    turn_on();
    expect(accept.delivered() && untouched(), "an unfinished field still refuses the change");
  }
  duration->value(valid.c_str());
  app.field_changed(duration);
  {
    Answer accept("Isolate capture");
    turn_on();
    expect(accept.delivered() && isolated.value() &&
               session.document().profile().visual_runtime == core::VisualRuntime::isolated,
           "accepting turns isolation on");
  }
  {
    Answer unexpected("Cancel");
    isolated.value(0);
    isolated.do_callback();
    expect(!unexpected.delivered() && !isolated.value() &&
               session.document().profile().visual_runtime == core::VisualRuntime::inline_process,
           "turning isolation off asks nothing");
  }
  app.set_advanced_shown(false);
  Access::window(app).hide();
}
} // namespace

void editor_dialog_parity_tests() {
  chosen_task_keeps_a_narrowed_match(true);
  chosen_task_keeps_a_narrowed_match(false);
  unreadable_path_is_refused();
  box_follows_another_profile();
  requested_chooser_lists_matches_only();
  save_name_rules();
  save_asks_once_for_the_final_name();
  exports_suggest_and_complete_names();
  isolate_capture_asks_first();
}
