// Which windows a profile runs on, as the editor shows and changes it: the
// folder a match requires, a stored exact path, Wine and Proton programs, and
// attaching for this session.
#include "linux_editor_widget_fixture.hpp"
#include "a11y/fltk_tree.hpp"
#include "kit/field_error.hpp"
#include "task_list.hpp"
#include "tasks_window.hpp"
#include "layerc/platform/profile_store.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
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

void editor_match_tests();

namespace {
using Access = editor::EditorAppTestAccess;
using editor::AttachTarget;
using editor::DaemonCommandResult;
using editor::DaemonCommandState;
using editor::StatusKind;
using editor::TaskCandidate;

constexpr auto proton_path = "Z:\\home\\me\\.steam\\steamapps\\common\\Foo\\Foo.exe";
constexpr auto steam_path = "D:\\Steam\\steamapps\\common\\Foo\\Foo.exe";
constexpr auto steam_folder = "steamapps/common/Foo";

std::string text(const char *value) { return value ? value : ""; }

void type(Fl_Input &field, const char *value) {
  field.value(value);
  field.do_callback();
}

std::string spoken_name(Fl_Widget &widget) {
  return editor::a11y::name({&widget, editor::a11y::TargetKind::widget});
}

std::string spoken_description(Fl_Widget &widget) {
  return editor::a11y::description({&widget, editor::a11y::TargetKind::widget});
}

TaskCandidate task(std::string name, std::string path) {
  TaskCandidate result;
  result.window = 101;
  result.pid = 4242U;
  result.title = "Fixture game";
  result.executable_name = std::move(name);
  result.executable_path = std::move(path);
  return result;
}

TaskCandidate proton_task() {
  auto result =
      task("wine64-preloader", "/home/me/.steam/steamapps/common/Proton 9/bin/wine64-preloader");
  result.program_path = proton_path;
  return result;
}

core::GameMatch match(std::string name, std::string folder = {}, std::string path = {}) {
  core::GameMatch result;
  result.executable_name = std::move(name);
  result.executable_path_contains = std::move(folder);
  result.executable_path = std::move(path);
  return result;
}

void store(const Fixture &fixture, const core::GameMatch &game) {
  auto profile = editor::make_new_profile();
  profile.game = game;
  expect(platform::write_profile_file(fixture.path, core::serialize_profile_json(profile)).ok(),
         "store the private match profile");
}

const core::GameMatch &accepted(const editor::EditorApp &app) {
  return app.session.document().profile().game;
}

void folders_are_suggested_from_program_paths() {
  struct Case {
    const char *path;
    std::optional<std::string> folder;
  };
  const std::array cases{
      Case{"C:\\Games\\Foo\\Foo.exe", "Foo"},
      Case{steam_path, steam_folder},
      Case{"D:\\Steam\\SteamApps\\Common\\Foo\\Game\\Binaries\\Win64\\Foo-Win64-Shipping.exe",
           "SteamApps/Common/Foo"},
      Case{"D:\\Epic\\Foo\\Game\\Binaries\\Win64\\Foo-Win64-Shipping.exe", "Game"},
      Case{"C:/Games/Foo/bin/x64/Release/foo.exe", "Foo"},
      Case{proton_path, steam_folder},
      Case{"/home/me/.steam/steamapps/common/Foo/foo", steam_folder},
      Case{"/opt/foo/bin/foo", "foo"},
      Case{"C:\\Foo.exe", std::nullopt},
      Case{"D:\\bin\\Win64\\foo.exe", std::nullopt},
      Case{"/foo", std::nullopt},
      Case{"foo.exe", std::nullopt},
      Case{"", std::nullopt},
      // Stored as Game, this would never match the folder it came from.
      Case{"/opt/ Game/foo", std::nullopt},
      Case{"/opt/a\\b/foo", std::nullopt},
  };
  for (const auto &[path, folder] : cases) {
    const auto actual = editor::suggested_folder(path);
    expect(actual == folder, std::string("'") + path + "' suggests '" + folder.value_or("(none)") +
                                 "', not '" + actual.value_or("(none)") + "'");
    if (!folder) continue;
    // What is suggested has to match the program it came from.
    auto running = task("", "");
    running.program_path = path;
    const auto name = editor::task_program_name(running);
    expect(editor::task_matches(running, match(name, *folder)),
           std::string("the suggested folder matches ") + path);
  }
}

void a_proton_task_is_its_windows_program() {
  const auto game = proton_task();
  expect(editor::task_row_text(game) == "Foo.exe\tFixture game\t4242" &&
             editor::task_detail_text(game) == proton_path,
         "a Proton row shows the Windows program, not the loader");
  auto profile = editor::make_new_profile();
  profile.game = match("old.exe", "old", "/opt/old/old.exe");
  const auto applied = editor::apply_task(profile, game, true, false);
  expect(applied.applied && profile.game == match("Foo.exe", steam_folder) &&
             applied.status == "Application selected — matching it under steamapps/common/Foo. "
                               "The stored exact path was removed.",
         "using a Proton task stores its Windows program and says what it replaced");
  auto other = game;
  other.window = 102;
  other.program_path = "Z:\\home\\me\\.steam\\steamapps\\common\\Bar\\Foo.exe";
  const auto found = editor::matching_task({other, game}, profile.game);
  expect(found && *found == game && !editor::task_matches(other, profile.game),
         "the chooser matches a Proton window by its program and folder, as LayerD does");
  expect(editor::task_matches(game, match("wine64-preloader")),
         "a profile that names the loader still matches");
}

void applying_a_folder_needs_one() {
  auto profile = editor::make_new_profile();
  const auto before = profile;
  auto refused = editor::apply_task(profile, task("foo.exe", ""), true, false);
  expect(!refused.applied && refused.kind == StatusKind::failure && profile == before &&
             refused.status == "Could not read this application's folder. Turn off Match its "
                               "folder to match by name alone.",
         "an unreadable path is refused with a way on");
  refused = editor::apply_task(profile, task("foo.exe", "C:\\foo.exe"), true, false);
  expect(!refused.applied && profile == before &&
             refused.status == "This application has no folder name that sets it apart. Turn off "
                               "Match its folder to match by name alone.",
         "a program outside any folder of its own is refused with a way on");
  expect(editor::apply_task(profile, task("foo.exe", ""), false, false).applied &&
             profile.game == match("foo.exe"),
         "the name alone still works");
}

void untouched_matches_keep_their_bytes() {
  auto path_only = match("", "", "/opt/game");
  for (const auto &game :
       {match("Foo.exe"), match("Foo.exe", steam_folder), match("Foo.exe", "", steam_path),
        match("Foo.exe", steam_folder, steam_path), match("alias", "", "/opt/game"), path_only}) {
    Fixture fixture;
    store(fixture, game);
    const auto bytes = layerc::test::read_file(fixture.path);
    editor::EditorApp app;
    show(app);
    for (const bool advanced : {true, false}) {
      app.set_advanced_shown(advanced);
      expect(app.apply_fields() && !app.session.has_unsaved_changes(),
             "showing a stored match edits nothing");
    }
    expect(app.save() && bytes && layerc::test::read_file(fixture.path) == bytes,
           "saving an untouched match keeps the file's bytes");
    type(*Access::name(app), "Renamed");
    expect(app.save() && accepted(app) == game, "another edit leaves the match alone");
    Access::window(app).hide();
  }
}

void folder_field_takes_folder_names() {
  Fixture fixture;
  store(fixture, match("Foo.exe"));
  editor::EditorApp app;
  show(app);
  auto &folder = *Access::folder(app);
  expect(!folder.visible_r(), "Folder contains is an advanced setting");
  app.set_advanced_shown(true);
  expect(folder.visible_r() && spoken_name(folder) == "Folder contains (optional)" &&
             spoken_description(folder).starts_with("Folder names in a row above"),
         "Folder contains names and describes itself");

  folder.value("steamapps\\common\\Foo");
  folder.insert_position(5, 2);
  folder.do_callback();
  expect(text(folder.value()) == steam_folder && folder.insert_position() == 5 &&
             folder.mark() == 2,
         "backslashes turn into slashes without moving the caret");
  expect(accepted(app) == match("Foo.exe", steam_folder) && Access::folder_error(app).empty(),
         "the typed folder narrows the match");
  expect(text(Access::application(app)->tooltip()) ==
             "Matches Foo.exe only under steamapps/common/Foo",
         "the Application field tells what the match needs");
  type(folder, "/steamapps/common/Foo/");
  expect(accepted(app).executable_path_contains == steam_folder, "outer slashes are not stored");

  for (const auto &[typed, reason] :
       {std::pair{"a/../b", "Use folder names only, without . or .. between the slashes."},
        std::pair{"./a", "Use folder names only, without . or .. between the slashes."},
        std::pair{"\\", "Enter a folder name, such as steamapps/common/Foo."},
        std::pair{"a\tb", "Remove tabs and line breaks from the folder names."},
        std::pair{"common/Foo/foo.EXE", "Leave out Foo.exe and keep only the folders above it."}}) {
    type(folder, typed);
    expect(Access::folder_error(app) == reason && accepted(app) == match("Foo.exe", steam_folder) &&
               Access::pending(app),
           std::string("a refused folder says how to fix it and stores nothing: ") + typed);
    expect(spoken_description(folder).ends_with(reason) &&
               text(Access::status(app)->value()) == "Not autosaved — finish the invalid field.",
           "the reason belongs to the field, and the status says that nothing was saved");
  }
  const auto *checked = dynamic_cast<editor::kit::FieldError *>(&folder);
  expect(checked && checked->error_height() > 0, "the reason has a line of its own");
  app.set_advanced_shown(false);
  expect(app.advanced_shown(), "the refused field cannot be hidden");

  type(folder, steam_folder);
  app.session.end_text_edit();
  type(folder, "  ");
  expect(Access::folder_error(app).empty() && accepted(app) == match("Foo.exe"),
         "an empty folder matches any folder again");
  app.command(editor::EditorCommand::undo);
  expect(accepted(app).executable_path_contains == steam_folder &&
             text(folder.value()) == steam_folder,
         "Undo brings the folder back");
  app.set_advanced_shown(false);
  Access::window(app).hide();
}

void a_folder_needs_an_application_name() {
  Fixture fixture;
  core::GameMatch global;
  global.global = true;
  store(fixture, global);
  editor::EditorApp app;
  show(app);
  app.set_advanced_shown(true);
  type(*Access::folder(app), steam_folder);
  expect(Access::folder_error(app) ==
                 "Enter the application name first. A folder can't match alone." &&
             accepted(app) == global,
         "a folder without an application is refused");
  type(*Access::application(app), "Foo.exe");
  expect(Access::folder_error(app).empty() && accepted(app) == match("Foo.exe", steam_folder),
         "naming the application accepts the waiting folder too");
  type(*Access::application(app), "");
  expect(Access::application_error(app) == "Enter an application name or a full file path." &&
             accepted(app) == match("Foo.exe", steam_folder),
         "a cleared application name is refused under its own field");
  type(*Access::application(app), "Foo.exe");
  app.set_advanced_shown(false);
  Access::window(app).hide();
}

void a_new_name_keeps_the_hidden_folder() {
  Fixture fixture;
  store(fixture, match("Foo.exe", steam_folder));
  editor::EditorApp app;
  show(app);
  auto &note = *Access::folder_note(app);
  expect(note.visible_r() &&
             text(note.label()) == "Only under steamapps/common/Foo. Show advanced to change it.",
         "the basic view says which folder the match needs");
  type(*Access::application(app), "Bar.exe");
  expect(accepted(app) == match("Bar.exe", steam_folder) && note.visible_r(),
         "another application name keeps the folder, still in view");
  app.set_advanced_shown(true);
  expect(!note.visible() && text(Access::folder(app)->value()) == steam_folder,
         "the advanced view shows the field instead");
  app.set_advanced_shown(false);
  expect(note.visible_r(), "hiding advanced settings brings the note back");
  Access::window(app).hide();
}

void a_stored_exact_path_can_only_be_removed() {
  Fixture fixture;
  const auto stored = match("Foo.exe", steam_folder, steam_path);
  store(fixture, stored);
  editor::EditorApp app;
  show(app);
  auto &exact = *Access::exact_path(app);
  auto &value = *Access::exact_value(app);
  auto &application = *Access::application(app);
  expect(exact.visible_r() && exact.value() && value.visible_r() &&
             text(value.value()) == steam_path && text(application.value()) == "Foo.exe" &&
             spoken_name(exact) == "Match exact path" && spoken_name(value) == "Stored exact path",
         "a stored exact path is shown beside its box, in the basic view too");
  type(application, "Bar.exe");
  expect(Access::application_error(app) ==
                 "Turn off Match exact path to use another application." &&
             accepted(app) == stored,
         "a name the stored path cannot have is refused, not saved as a dead match");
  type(application, "Foo.exe");
  expect(Access::application_error(app).empty() && !Access::pending(app) && accepted(app) == stored,
         "typing the stored name again changes nothing");
  type(application, "Bar.exe");
  exact.value(0);
  exact.do_callback();
  expect(accepted(app) == match("Bar.exe", steam_folder) && !exact.visible() && !value.visible() &&
             Access::application_error(app).empty(),
         "turning the box off removes the path and accepts the waiting name");
  expect(text(Access::status(app)->value()) == "Exact path removed — Undo restores it.",
         "the status says that the path went and how to get it back");
  exact.value(1);
  exact.do_callback();
  expect(accepted(app) == match("Bar.exe", steam_folder) && !exact.visible(),
         "an exact path cannot be set again");
  app.command(editor::EditorCommand::undo);
  expect(accepted(app) == stored && exact.visible_r() && exact.value() &&
             text(value.value()) == steam_path,
         "Undo restores the path and its box");
  Access::window(app).hide();
}

void a_path_only_profile_gets_its_name_when_the_path_goes() {
  Fixture fixture;
  store(fixture, match("", "", steam_path));
  editor::EditorApp app;
  show(app);
  expect(text(Access::application(app)->value()) == "Foo.exe",
         "a profile with only a path shows that program's name");
  Access::exact_path(app)->value(0);
  Access::exact_path(app)->do_callback();
  expect(accepted(app) == match("Foo.exe"), "removing the path leaves a match by its name");
  Access::window(app).hide();
}

void the_folder_access_key_is_unique() {
  Fixture fixture;
  store(fixture, match("Foo.exe", steam_folder, steam_path));
  editor::EditorApp app;
  show(app);
  app.set_advanced_shown(true);
  std::string keys;
  const auto key_of = [](const char *label) {
    const auto at = text(label).find('&');
    return at == std::string::npos ? '\0' : static_cast<char>(text(label)[at + 1] | 0x20);
  };
  const std::function<void(Fl_Group &)> walk = [&](Fl_Group &group) {
    for (int index = 0; index < group.children(); ++index) {
      auto *child = group.child(index);
      if (!child->visible_r() || child->labeltype() == FL_NO_LABEL) continue;
      if (auto *nested = child->as_group(); nested && !dynamic_cast<Fl_Browser_ *>(child))
        walk(*nested);
      else if (const char key = key_of(child->label()))
        keys += key;
    }
  };
  walk(*Access::content(app));
  expect(std::ranges::count(keys, 'o') == 1 && std::ranges::count(keys, 'x') == 1,
         "Folder contains and Match exact path have access keys of their own: " + keys);
  app.set_advanced_shown(false);
  Access::window(app).hide();
}

struct Chooser {
  Fl_Window *window{};
  Fl_Hold_Browser *rows{};
  Fl_Button *attach{}, *detach{};
};

Fl_Hold_Browser *task_rows(Fl_Group &group) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    if (auto *rows = dynamic_cast<Fl_Hold_Browser *>(child)) return rows;
    if (auto *nested = child->as_group())
      if (auto *rows = task_rows(*nested)) return rows;
  }
  return nullptr;
}

bool shows(const Fl_Group &group, const std::string_view label) {
  for (int index = 0; index < group.children(); ++index) {
    const auto *child = group.child(index);
    if (child->visible_r() && child->label() && label == child->label()) return true;
    if (const auto *nested = child->as_group(); nested && shows(*nested, label)) return true;
  }
  return false;
}

std::optional<Chooser> open_chooser() {
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window)) {
    if (text(window->label()) != "Detected tasks — LayerE") continue;
    const Chooser chooser{window, task_rows(*window),
                          find_button(*window, "&Attach for this session"),
                          find_button(*window, "&Detach")};
    if (expect(chooser.rows && chooser.attach && chooser.detach,
               "the chooser has its list, Attach and Detach"))
      return chooser;
    return std::nullopt;
  }
  expect(false, "the chooser is open");
  return std::nullopt;
}

constexpr auto attach_hint = "Runs this profile only on the selected window until it closes, "
                             "LayerD exits or you detach. The profile is not changed.";

void attach_says_what_holds_it() {
  Fixture fixture;
  std::vector windows{task("Foo.exe", steam_path), task("Bar.exe", "")};
  windows[1].window = 102;
  windows[1].pid.reset();
  std::string reason;
  std::vector<std::uint64_t> attached;
  int detached = 0;
  editor::TasksWindow::Actions actions;
  actions.scan = [&](std::string &) { return windows; };
  actions.attach = [&](const TaskCandidate &chosen) { attached.push_back(chosen.window); };
  actions.detach = [&] { ++detached; };
  actions.attach_reason = [&] { return reason; };
  editor::TasksWindow tasks(std::move(actions));
  tasks.show();
  const auto chooser = open_chooser();
  if (!chooser) return;
  const auto select = [&](const int row) {
    chooser->rows->value(row);
    chooser->rows->do_callback();
  };
  expect(chooser->attach->active() && chooser->detach->active() &&
             shows(*chooser->window, attach_hint) &&
             spoken_name(*chooser->attach) == "Attach for this session" &&
             spoken_description(*chooser->attach) == attach_hint,
         "Attach is offered with what it does under it");
  chooser->attach->do_callback();
  expect(attached.empty() && shows(*chooser->window, "Select a task first."),
         "Attach without a selection asks for one");
  select(1);
  chooser->attach->do_callback();
  expect(attached == std::vector<std::uint64_t>{101}, "Attach passes on the selected window");
  chooser->detach->do_callback();
  expect(detached == 1, "Detach needs no window");

  const std::string no_process = "This window does not report its process, so LayerD can't attach "
                                 "to it.";
  select(2);
  expect(!chooser->attach->active() && chooser->detach->active() &&
             shows(*chooser->window, no_process) &&
             spoken_description(*chooser->attach) == no_process,
         "a window without a process says why it cannot be attached");
  select(1);
  expect(chooser->attach->active() && shows(*chooser->window, attach_hint),
         "another window brings Attach back");
  for (const auto &[open, draft, global, expected] :
       {std::tuple{false, false, false, "Open a profile to attach it."},
        std::tuple{true, true, false, "Save this new profile once before attaching it."},
        std::tuple{true, false, true,
                   "A global profile is not tied to one window, so it can't be attached."}}) {
    reason = editor::attach_profile_reason(open, draft, global);
    tasks.profile_changed();
    expect(reason == expected && !chooser->attach->active() && !chooser->detach->active() &&
               shows(*chooser->window, reason) && spoken_description(*chooser->detach) == reason,
           "both buttons say what the profile lacks: " + reason);
  }
  expect(editor::attach_profile_reason(true, false, false).empty(),
         "a saved profile with an application can be attached");
  reason.clear();
  tasks.profile_changed();
  expect(chooser->attach->active() && chooser->detach->active(),
         "saving the profile enables both without a refresh");
  tasks.hide();
}

void attach_reports_the_daemons_answer() {
  using enum DaemonCommandState;
  const auto attach = [](const DaemonCommandState state, std::string answer) {
    return editor::attach_report({state, std::move(answer)}, "Foo");
  };
  expect(attach(acknowledged, "Attached for this session.") ==
             std::pair{StatusKind::success,
                       std::string("Attached for this session — this profile runs only on \"Foo\" "
                                   "until it closes, LayerD exits or you detach.")},
         "an attached window is named");
  expect(editor::attach_report({acknowledged, {}}, "").second.find("only on the window until") !=
             std::string::npos,
         "an untitled window still reads as a sentence");
  expect(
      attach(refused, "The profile is disabled.") ==
          std::pair{StatusKind::failure, std::string("Could not attach: The profile is disabled.")},
      "a refusal gives LayerD's reason");
  expect(attach(daemon_unavailable, "LayerD is not running.") ==
             std::pair{StatusKind::failure,
                       std::string("Could not attach: LayerD is not running. Make sure LayerC is "
                                   "running, then try again.")},
         "a missing daemon says what to do");
  expect(attach(unsupported, "").second ==
             "Could not attach — this LayerD is too old for session attach. Update LayerC, "
             "restart LayerD, then try again.",
         "an older daemon says what to do");
  expect(editor::detach_report({acknowledged, {}}) ==
                 std::pair{StatusKind::success,
                           std::string("Detached — this profile finds its own windows again.")} &&
             editor::detach_report({refused, "No."}).second == "Could not detach: No.",
         "Detach has its own words");
}

void attach_uses_the_saved_profile() {
  Fixture fixture;
  store(fixture, match("Foo.exe"));
  editor::EditorApp app;
  show(app);
  struct Request {
    std::filesystem::path profile;
    std::optional<AttachTarget> target;
    std::optional<std::string> on_disk;
  };
  std::vector<Request> requests;
  DaemonCommandResult answer{DaemonCommandState::acknowledged, "Attached for this session."};
  Access::set_request_attach(app, [&](const auto &profile, const auto target) {
    requests.push_back({profile, target, layerc::test::read_file(profile)});
    return answer;
  });
  app.command(editor::EditorCommand::tasks);
  auto *tasks = Access::tasks_window(app);
  if (!expect(tasks != nullptr, "the chooser opens")) return;
  const auto game = proton_task();
  editor::TasksWindowTestAccess::provide(*tasks, game);
  const auto chooser = open_chooser();
  if (!chooser) return;
  chooser->rows->value(1);
  chooser->rows->do_callback();
  type(*Access::name(app), "Renamed");
  const auto before = accepted(app);
  chooser->attach->do_callback();
  expect(requests.size() == 1 && requests[0].profile == app.session.document().path() &&
             requests[0].target && requests[0].target->window == game.window &&
             requests[0].target->pid == *game.pid,
         "Attach sends the open profile, the window and its process");
  expect(!requests.empty() && requests[0].on_disk &&
             requests[0].on_disk->find("Renamed") != std::string::npos,
         "pending edits reach the disk before LayerD attaches the saved profile");
  const auto attached = editor::attach_report(answer, game.title).second;
  expect(accepted(app) == before && text(Access::status(app)->value()) == attached &&
             shows(*chooser->window, attached),
         "both windows report the attachment, and the match stays as it was");

  answer = {DaemonCommandState::refused, "The window was not found. It may have closed."};
  chooser->attach->do_callback();
  const std::string refused = "Could not attach: The window was not found. It may have closed.";
  expect(text(Access::status(app)->value()) == refused &&
             Access::status_kind(app) == StatusKind::failure && shows(*chooser->window, refused),
         "a refusal is a failure in both windows");

  answer = {DaemonCommandState::acknowledged, "Detached."};
  chooser->detach->do_callback();
  expect(requests.size() == 3 && !requests.back().target &&
             text(Access::status(app)->value()) == editor::detach_report(answer).second,
         "Detach sends no window");

  auto *duration = Access::duration(app);
  type(*duration, "bad");
  chooser->attach->do_callback();
  expect(requests.size() == 3 && text(Access::status(app)->value()) ==
                                     "Not attached. Not autosaved — finish the invalid field.",
         "an unfinished field stops Attach before LayerD is asked");
  type(*duration, "8");
  app.command(editor::EditorCommand::new_profile);
  expect(!chooser->attach->active() && !chooser->detach->active() &&
             shows(*chooser->window, "Save this new profile once before attaching it."),
         "a new profile disables both and says why");
  tasks->hide();
  Access::window(app).hide();
}

// LayerD's status with these profiles attached, as the editor reads it.
editor::DaemonStatus running_with(std::vector<std::string> keys) {
  editor::DaemonStatus status;
  status.running = true;
  status.version = "test";
  status.visual_recognition = "Visual recognition: inactive"; // a connected LayerD reports it
  auto &attachments = status.attachments.emplace();
  for (auto &key : keys)
    attachments.push_back({.profile_id = "game", .source_key = std::move(key), .window = 1});
  return status;
}

editor::DaemonStatus layerd_absent() {
  editor::DaemonStatus status;
  status.socket_missing = true;
  return status;
}

// Attaches the open profile, lets `end` end the attachment, and checks that
// neither window goes on claiming it.
void attachment_ends(const std::string &name, const bool daemon_running,
                     const std::function<void(editor::EditorApp &, editor::TasksWindow &,
                                              editor::DaemonStatus &)> &end) {
  Fixture fixture;
  store(fixture, match("Foo.exe"));
  editor::EditorApp app;
  show(app);
  const auto key = layerc::platform::canonical_profile_key(app.session.document().path());
  auto status = running_with({});
  Access::set_query_daemon(app, [&] { return status; });
  const DaemonCommandResult answer{DaemonCommandState::acknowledged, "Attached."};
  Access::set_request_attach(app, [&](const auto &, const auto target) {
    status = target ? running_with({key}) : running_with({});
    return answer;
  });
  app.command(editor::EditorCommand::tasks);
  auto *tasks = Access::tasks_window(app);
  if (!expect(tasks != nullptr, name + ": the chooser opens")) return;
  const auto game = proton_task();
  editor::TasksWindowTestAccess::provide(*tasks, game);
  const auto chooser = open_chooser();
  if (!chooser) return;
  const std::string none = "No window is attached to this profile.";
  expect(!chooser->detach->active() && spoken_description(*chooser->detach) == none,
         name + ": Detach is off and says why while nothing is attached");
  chooser->rows->value(1);
  chooser->rows->do_callback();
  chooser->attach->do_callback();
  const auto claim = editor::attach_report(answer, game.title).second;
  expect(chooser->detach->active() && Access::attach_tick(app) &&
             text(Access::status(app)->value()) == claim && shows(*chooser->window, claim),
         name + ": the claim stays, and is checked again, while LayerD lists the attachment");
  auto unread = running_with({});
  unread.attachments.reset();
  const auto listed = std::exchange(status, unread);
  expect(Access::attach_tick(app) && chooser->detach->active() &&
             text(Access::status(app)->value()) == claim,
         name + ": an answer that cannot be read ends nothing");
  status = {};
  status.unanswered = true;
  status.error = "the daemon did not return a control response";
  expect(Access::attach_tick(app) && chooser->detach->active() &&
             text(Access::status(app)->value()) == claim,
         name + ": a busy LayerD ends nothing");
  status = listed;

  end(app, *tasks, status);
  const auto [kind, ended] = editor::attach_ended_report(daemon_running);
  expect(text(Access::status(app)->value()) == ended && Access::status_kind(app) == kind &&
             !shows(*chooser->window, claim),
         name + ": neither window claims the attachment");
  expect(!chooser->detach->active() && spoken_description(*chooser->detach) == none &&
             chooser->attach->active(),
         name + ": Detach goes with it, and Attach stays");
  expect(!Access::attach_tick(app), name + ": nothing is left to check");
  tasks->hide();
  Access::window(app).hide();
}

void an_ended_attachment_is_not_claimed() {
  attachment_ends("target closed", true, [](auto &app, auto &, auto &status) {
    status = running_with({"another profile"});
    expect(!Access::attach_tick(app), "the timer stops with the attachment");
  });
  attachment_ends("target closed, Refresh", true, [](auto &, auto &tasks, auto &status) {
    status = running_with({});
    tasks.refresh();
  });
  attachment_ends("LayerD exited", false, [](auto &app, auto &, auto &status) {
    status = layerd_absent();
    expect(!Access::attach_tick(app), "the timer stops with LayerD");
  });
  attachment_ends("LayerD crashed", false, [](auto &app, auto &, auto &status) {
    status = {};
    status.error = "Connection refused"; // its socket is still there
    expect(!Access::attach_tick(app), "the timer stops with a LayerD that does not answer");
  });
  attachment_ends("connection closed", false, [](auto &app, auto &, auto &status) {
    status = layerd_absent();
    app.set_visual_status({});
  });
}

void an_ended_attachment_keeps_newer_reports() {
  Fixture fixture;
  store(fixture, match("Foo.exe"));
  editor::EditorApp app;
  show(app);
  const auto key = layerc::platform::canonical_profile_key(app.session.document().path());
  auto status = running_with({key});
  Access::set_query_daemon(app, [&] { return status; });
  Access::set_request_attach(app, [](const auto &, const auto) {
    return DaemonCommandResult{DaemonCommandState::acknowledged, "Attached."};
  });
  app.command(editor::EditorCommand::tasks);
  auto *tasks = Access::tasks_window(app);
  if (!expect(tasks != nullptr, "the chooser opens")) return;
  const auto game = proton_task();
  editor::TasksWindowTestAccess::provide(*tasks, game);
  const auto chooser = open_chooser();
  if (!chooser) return;
  chooser->rows->value(1);
  chooser->rows->do_callback();
  chooser->attach->do_callback();
  app.report(StatusKind::success, "Something newer.");
  status = running_with({});
  expect(!Access::attach_tick(app) && text(Access::status(app)->value()) == "Something newer." &&
             shows(*chooser->window, editor::attach_ended_report(true).second),
         "only a report that still claims the attachment is replaced");

  status = running_with({key});
  chooser->attach->do_callback();
  app.report(StatusKind::success, "Something newer.");
  tasks->hide();
  unsigned asked = 0;
  Access::set_query_daemon(app, [&] {
    ++asked;
    return status;
  });
  expect(!Access::attach_tick(app) && asked == 0,
         "LayerD is not asked while nothing on screen depends on it");
  Access::window(app).hide();
}
} // namespace

void editor_match_tests() {
  folders_are_suggested_from_program_paths();
  a_proton_task_is_its_windows_program();
  applying_a_folder_needs_one();
  untouched_matches_keep_their_bytes();
  folder_field_takes_folder_names();
  a_folder_needs_an_application_name();
  a_new_name_keeps_the_hidden_folder();
  a_stored_exact_path_can_only_be_removed();
  a_path_only_profile_gets_its_name_when_the_path_goes();
  the_folder_access_key_is_unique();
  attach_says_what_holds_it();
  attach_reports_the_daemons_answer();
  attach_uses_the_saved_profile();
  an_ended_attachment_is_not_claimed();
  an_ended_attachment_keeps_newer_reports();
}
