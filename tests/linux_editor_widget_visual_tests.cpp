#include "linux_editor_widget_fixture.hpp"
#include "accessible_widgets.hpp"
#include <cstring>
#include "platform/editor_options.hpp"
#ifdef _WIN32
#include "platform/win32/window_settings.hpp"
#endif

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

void editor_file_chooser_routing() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
#ifdef _WIN32
  editor::WindowsWindowDecorator decorator;
#endif
  show(app);
  using editor::FilePromptStage;
  unsigned native{}, prompts{};
  bool prerequisite = true;
  std::string title;
  editor::set_native_file_presenter_for_test(
      [&](const auto &request, const std::string &directory) {
        ++native;
        expect(prerequisite && request.title == title,
               "the native presenter receives the requested action after its prerequisite");
        if (title == "Choose the game application")
          expect(directory.empty(), "Browse application does not remember a directory");
        return std::nullopt;
      });
  editor::set_file_prompt_observer_for_test([&](const auto &view, const auto stage) {
    ++prompts;
    expect(stage == FilePromptStage::shown_and_verified && view.window.label() &&
               title == view.window.label() && prerequisite,
           "the correct privacy prompt follows the action's other dialogs");
    view.cancel.do_callback();
  });
  struct ResetSeams {
    ~ResetSeams() {
      editor::set_native_file_presenter_for_test({});
      editor::set_file_prompt_observer_for_test({});
    }
  } reset;
  const auto run = [&](std::string name, const auto &choose) {
    title = std::move(name);
    const auto previous = native, prompted = prompts;
    choose();
    if (editor::editor_capture_exclusion_requested())
      expect(
          native == previous && prompts == prompted + 1,
          "routing with exclusion on cannot reach the native presenter without the privacy prompt");
    else
      expect(native == previous + 1 && prompts == prompted,
             "routing with exclusion off calls the native presenter directly");
  };
  const auto routes = [&] {
    run("Import JSON or LayerC profile pack", [&] { app.import_profiles(); });
    run("Export base JSON only", [&] { app.export_profile(false); });
    run("Export complete profile pack", [&] {
      prerequisite = false;
      Answer selection("&Export", [&] { prerequisite = true; });
      app.export_profile(true);
      expect(selection.delivered(), "Export pack shows the profile checklist first");
    });
#ifdef _WIN32
    tab(app, editor::EditorAppTestAccess::profile_tab(app));
    if (auto *browse = find_button(*app.main_window(), "&Browse..."))
      run("Choose the game application", [&] { browse->do_callback(); });
    else
      expect(false, "the Windows Profile page has the native Browse action");
#endif
    app.command(editor::EditorCommand::automation);
    run("Load automation trace",
        [&] { automation_control<Fl_Button>(app, "Load trace...").do_callback(); });
    auto &view = automation_control<Fl_Choice>(app, "Automation view");
    view.value(1);
    view.do_callback();
    automation_control<Fl_Button>(app, "Add event").do_callback();
    run("Save automation trace", [&] {
      prerequisite = false;
      Answer consent("Save", [&] { prerequisite = true; });
      automation_control<Fl_Button>(app, "Save trace...").do_callback();
      expect(consent.delivered() && consent.title() == "Save simulator trace",
             "Save trace warns about user-authored strings before opening file choice");
    });
  };
  routes();
#ifdef _WIN32
  editor::set_editor_capture_exclusion(true);
  routes();
  editor::set_editor_capture_exclusion(false);
#endif
}

#ifdef _WIN32
namespace layerc::editor {
// Token-identical to the struct in linux_editor_dialog_tasks_tests.cpp, which
// links into the same suite.
struct TasksWindowTestAccess {
  static void provide(TasksWindow &window, const TaskCandidate &task) {
    window.actions_.scan = [&task](std::string &) { return std::vector{task}; };
    window.refresh();
  }
};
} // namespace layerc::editor

void calibration_confirms_separate_window_only_when_exclusion_requested() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  editor::WindowsWindowDecorator decorator;
  show(app);
  app.command(editor::EditorCommand::visual_page);
  auto &calibrate = visual_control<Fl_Button>(app, "Calibrate...");
  {
    editor::set_editor_capture_exclusion(true);
    Answer cancel("Cancel", [&] {
      auto *modal = Fl::modal();
      expect(
          modal && find_button(*modal, "Open calibration...") &&
              find_control(*modal,
                           "Calibration opens in a separate window that screen capture can show."),
          "calibration names the separate capturable window before proceeding");
    });
    calibrate.do_callback();
    expect(cancel.delivered() && cancel.title() == "Open calibration" &&
               editor::EditorAppTestAccess::tasks_window(app) == nullptr,
           "Cancel prevents calibration target selection and launch");
  }
  editor::set_editor_capture_exclusion(false);
  {
    Answer unexpected("Cancel");
    const auto before = app.session.document().profile();
    const auto generation = app.session.edit_generation();
    const auto unedited = [&] {
      return app.session.document().profile() == before && !app.session.document().visual() &&
             app.session.edit_generation() == generation && !app.session.can_undo() &&
             !app.session.has_unsaved_changes();
    };
    calibrate.do_callback();
    auto *tasks = editor::EditorAppTestAccess::tasks_window(app);
    if (!expect(
            !unexpected.delivered() && tasks && tasks->shown(),
            "exclusion off proceeds into the ordinary calibration target selection without asking"))
      return;
    expect(unedited(), "asking for a calibration target edits nothing");

    // Choosing a window now resumes the calibration. This one has closed, so
    // the calibration stops at its own check, before any capture or helper.
    editor::TaskCandidate closed;
    {
      Fl_Window gone(120, 80);
      gone.end();
      gone.show();
      closed.window = reinterpret_cast<std::uintptr_t>(fl_xid(&gone));
      gone.hide();
    }
    if (!expect(closed.window != 0 && IsWindow(reinterpret_cast<HWND>(
                                          static_cast<std::uintptr_t>(closed.window))) == FALSE,
                "the candidate's window has closed"))
      return;
    closed.title = "Fixture game";
    closed.executable_name = "fixture.exe";
    editor::TasksWindowTestAccess::provide(*tasks, closed);
    Fl_Hold_Browser *rows = nullptr;
    for (auto *window = Fl::first_window(); window && !rows; window = Fl::next_window(window))
      rows = dynamic_cast<Fl_Hold_Browser *>(find_control(*window, "Detected tasks"));
    if (!expect(rows && rows->size() == 1, "Detected tasks lists the candidate")) return;
    rows->value(1);
    const int prior_key = Fl::e_keysym;
    Fl::e_keysym = FL_Enter;
    expect(rows->handle(FL_KEYDOWN) == 1, "Enter activates the selected task");
    Fl::e_keysym = prior_key;
    expect(std::string_view(editor::EditorAppTestAccess::status(app)->value())
                   .find("That window has closed.") != std::string_view::npos,
           "Enter in Detected tasks resumes the pending calibration, not Use selected");
    expect(unedited(), "a calibration without a live target edits nothing");
  }
}
#endif

void visual_page_history_and_cancel() {
  Fixture fixture;
  fixture.store();
  // Two files with one id make the store unreadable, so nothing opens.
  const auto copy = platform::profile_directory() / "same-id.json";
  std::error_code error;
  if (!expect(std::filesystem::copy_file(fixture.path, copy, error),
              "store the same profile twice"))
    return;
  editor::EditorApp bare_app;
  bare_app.build();
  expect(!bare_app.session.has_document() &&
             editor::EditorAppTestAccess::status_kind(bare_app) == editor::StatusKind::failure,
         "an unreadable store opens neither a profile nor a new one");
  expect(editor::EditorAppTestAccess::visual(bare_app)->group()->children() == 0,
         "Visual controls are created only once a document is open");
  std::filesystem::remove(copy, error);
  editor::EditorApp app;
  show(app);
  expect(app.session.has_document(), "show opens the only private fixture");
  expect(editor::EditorAppTestAccess::visual(app)->group()->children() > 0,
         "Visual controls exist once a document is open");
  app.command(editor::EditorCommand::visual_page);
  expect(editor::EditorAppTestAccess::visual(app)->group()->visible(),
         "View Visual opens the real page");
  const auto profile = app.session.document().profile();
  const auto id = profile.cooldowns.front().id;
  auto seed = editor::CalibrationModel::open(profile, id, std::nullopt);
  expect(seed.has_value(), "visual seed uses the selected cooldown");
  auto built = seed->build_result(seed->initial_controls(), {});
  expect(std::holds_alternative<core::VisualProfile>(built),
         "pixel calibration produces a valid module");
  auto prepared = app.session.prepare_calibration(id, std::get<core::VisualProfile>(built), {}, [] {
    return editor::SharedObservationChoice::update_shared;
  });
  auto *accepted = std::get_if<editor::AcceptedCalibration>(&prepared);
  expect(accepted != nullptr && !app.session.apply_calibration(std::move(*accepted)),
         "apply the validated visual draft");
  app.refresh();
  auto &enabled = visual_control<Fl_Check_Button>(app, "Enabled");
  app.command(editor::EditorCommand::automation);
  auto &view = automation_control<Fl_Choice>(app, "Automation view");
  view.value(2);
  view.do_callback();
  auto &json = automation_control<Fl_Multiline_Input>(app, "Advanced automation JSON");
  json.value("{unfinished");
  json.do_callback();
  enabled.value(0);
  enabled.do_callback();
  expect(!enabled.value() && std::string_view(json.value()) == "{unfinished" &&
             editor::EditorAppTestAccess::automation(app)->has_pending() &&
             !editor::find_visual_trigger(*app.session.document().visual(), id)->enabled,
         "unfinished automation JSON neither blocks a visual edit nor is consumed by it");
  app.command(editor::EditorCommand::undo);
  expect(std::string_view(json.value()) == "{unfinished" &&
             editor::find_visual_trigger(*app.session.document().visual(), id)->enabled,
         "Undo reverses the visual edit and keeps the pending JSON");
  editor::EditorAppTestAccess::automation(app)->discard_pending();
  app.refresh();
  editor::EditorAppTestAccess::automation(app)->hide();
  enabled.value(0);
  enabled.do_callback();
  expect(!editor::find_visual_trigger(*app.session.document().visual(), id)->enabled,
         "Enabled updates the complete visual draft");
  app.command(editor::EditorCommand::undo);
  expect(editor::find_visual_trigger(*app.session.document().visual(), id)->enabled,
         "document Undo restores the trigger");
  drain_autosave(app);
  {
    Answer remove("Remove trigger");
    visual_control<Fl_Button>(app, "Remove trigger").do_callback();
    expect(remove.delivered() && remove.title() == "Remove visual trigger",
           "Remove has an explicit titled confirmation");
  }
  expect(!app.session.document().visual(),
         "Remove erases the unreferenced observation and trigger");
  expect(Fl::focus() == &visual_control<Fl_Button>(app, "Calibrate..."),
         "with nothing left to remove, the focus moves on to Calibrate");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().visual().has_value(), "Undo restores the removed visual module");
  const auto before = *app.session.document().visual();
#ifndef _WIN32
  {
    Answer cancel("&Cancel");
    visual_control<Fl_Button>(app, "Calibrate...").do_callback();
    expect(cancel.delivered(), "calibration Cancel belongs to the real modal");
  }
  expect(*app.session.document().visual() == before &&
             std::string(editor::EditorAppTestAccess::status(app)->value())
                     .find("Calibration cancelled") == 0,
         "Cancel preserves the complete unsaved visual draft and explains no writes");
#else
  editor::CalibrationModel seed_for_cancel = std::move(*seed);
  const editor::CalibrationHost host{
      .report = [&](editor::StatusKind kind, const std::string &text) { app.report(kind, text); },
      .resolve_target = [] { return std::optional<editor::TaskCandidate>{}; },
      .owner_window = reinterpret_cast<std::uintptr_t>(fl_xid(app.main_window())),
      .wait =
          [](std::chrono::milliseconds) {
            expect(false, "declining the target does not start the calibration pump");
            return true;
          },
  };
  const auto declined = editor::run_platform_calibration(
      host, app.session.document(), id, std::move(seed_for_cancel),
      [](const editor::CalibrationDraft &) -> editor::CalibrationAcceptance {
        return std::string("Unexpected Apply");
      },
      {});
  expect(std::get<editor::CalibrationEnd>(declined) == editor::CalibrationEnd::reported &&
             *app.session.document().visual() == before,
         "Windows target cancellation never opens the helper or edits the draft");
#endif
  app.set_advanced_shown(true);
  auto &isolated = visual_control<Fl_Check_Button>(app, "Isolate capture");
  {
    Answer accept("Isolate capture");
    isolated.value(1);
    isolated.do_callback();
    expect(accept.delivered(), "isolated capture is asked about first");
  }
  if constexpr (editor::windows_editor_keys) {
    expect(app.session.document().profile().visual_runtime == core::VisualRuntime::isolated &&
               std::string_view(
                   visual_control<Fl_Multiline_Output>(app, "Visual availability / preservation")
                       .value())
                       .find("Job-bounded worker") != std::string_view::npos,
           "Windows isolated runtime is retained and explains the worker");
  } else {
    expect(app.session.document().profile().visual_runtime == core::VisualRuntime::isolated &&
               std::string(
                   visual_control<Fl_Multiline_Output>(app, "Visual availability / preservation")
                       .value())
                       .find("Unavailable:") != std::string::npos,
           "unsupported isolated runtime is retained with an explicit reason");
  }
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile().visual_runtime == core::VisualRuntime::inline_process,
         "runtime setting participates in document history");
  app.set_advanced_shown(false);
  editor::EditorAppTestAccess::window(app).hide();
}
void visual_remove_refuses_nested_selection_change() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  app.command(editor::EditorCommand::add_cooldown);
  app.command(editor::EditorCommand::visual_page);
  const auto profile = app.session.document().profile();
  for (const auto &cooldown : profile.cooldowns) {
    auto seed =
        editor::CalibrationModel::open(profile, cooldown.id, app.session.document().visual());
    auto built = seed->build_result(seed->initial_controls(), {});
    expect(std::holds_alternative<core::VisualProfile>(built),
           "seed each private visual assignment");
    auto prepared =
        app.session.prepare_calibration(cooldown.id, std::get<core::VisualProfile>(built), {}, [] {
          return editor::SharedObservationChoice::update_shared;
        });
    auto *accepted = std::get_if<editor::AcceptedCalibration>(&prepared);
    expect(accepted != nullptr && !app.session.apply_calibration(std::move(*accepted)),
           "apply each private assignment");
  }
  app.refresh();
  // The group follows the cooldown list's selection.
  auto *cooldowns = editor::EditorAppTestAccess::cooldowns(app);
  const auto select = [&](const int row) {
    cooldowns->value(row);
    app.selection_changed(cooldowns);
  };
  select(1);
  const auto before = app.session.document().visual();
  {
    Answer answer("Remove trigger", [&] { select(2); });
    visual_control<Fl_Button>(app, "Remove trigger").do_callback();
    expect(answer.delivered(),
           "a nested event changes selection inside the real Remove confirmation");
  }
  expect(app.session.document().visual() == before &&
             std::string(editor::EditorAppTestAccess::status(app)->value()).find("Not removed:") ==
                 0,
         "confirmation for A cannot remove B after a nested selection change");
  {
    Answer answer("Remove trigger", [&] {
      expect(!app.session.edit([](auto &candidate) { candidate.name = "Nested document edit"; }),
             "a nested document mutation succeeds independently");
    });
    visual_control<Fl_Button>(app, "Remove trigger").do_callback();
    expect(answer.delivered(), "a nested event changes the document inside Remove confirmation");
  }
  expect(app.session.document().visual() == before &&
             app.session.document().profile().name == "Nested document edit" &&
             std::string(editor::EditorAppTestAccess::status(app)->value()).find("Not removed:") ==
                 0,
         "changed document refuses stale removal without discarding the nested edit");
  editor::EditorAppTestAccess::window(app).hide();
}
#ifndef _WIN32
struct CalibrationProbe {
  bool delivered{};
  bool capture{};
  bool refuse_once{};
  int attempts{};
  Display *display{};
  Window window{};
};

// On an uncomposited Xvfb display the private target must be raised,
// repainted and synced immediately before passive capture reads its
// pixels with XGetImage; otherwise the capture sees a blank frame.
void raise_calibration_target(Display *display, const Window window) {
  if (display == nullptr || window == 0) return;
  XRaiseWindow(display, window);
  XMapWindow(display, window);
  auto *gc = XCreateGC(display, window, 0, nullptr);
  for (int row = 0; row < 100; ++row) {
    XSetForeground(display, gc,
                   static_cast<unsigned long>((row * 2) << 16 | (255 - row * 2) << 8 | row));
    XFillRectangle(display, window, gc, 0, row, 120, 1);
  }
  XFreeGC(display, gc);
  XSync(display, False);
}
void exercise_calibration(void *data) {
  auto &probe = *static_cast<CalibrationProbe *>(data);
  auto *modal = Fl::modal();
  if (!modal) {
    if (++probe.attempts < 100) Fl::add_timeout(.01, exercise_calibration, data);
    return;
  }
  auto *empty_target = dynamic_cast<Fl_Choice *>(find_control(*modal, "Calibration target window"));
  expect(empty_target && !empty_target->active() && !empty_target->take_focus(),
         "LNX-05 empty calibration target is disabled and cannot receive focus");
  const auto control = [&](const char *label) {
    auto *widget = find_control(*modal, label);
    expect(widget != nullptr, "real calibration owns each named control");
    return widget;
  };
  auto &live = *dynamic_cast<Fl_Check_Button *>(control("Live preview"));
  auto &status = *dynamic_cast<Fl_Multiline_Output *>(control("Capture / live match status"));
  auto *apply = control("&Apply calibration");
  expect(!apply->active(), "untouched calibration must disable Apply before any captured frame");
  apply->do_callback();
  expect(Fl::modal() == modal && std::string(status.value()) == core::calibration_sampling_required,
         "programmatic Apply cannot bypass unsampled refusal or dismiss the draft");
  {
    const std::function<editor::EditorStatusMark *(Fl_Group &)> find_mark =
        [&find_mark](Fl_Group &group) -> editor::EditorStatusMark * {
      for (int i = 0; i < group.children(); ++i) {
        auto *child = group.child(i);
        if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(child)) return mark;
        if (auto *nested = dynamic_cast<Fl_Group *>(child))
          if (auto *mark = find_mark(*nested)) return mark;
      }
      return nullptr;
    };
    auto *mark = find_mark(*modal);
    expect(mark && mark->kind() == editor::StatusKind::failure,
           "the unsampled calibration refusal shows the failure mark");
  }
  live.value(1);
  live.do_callback();
  expect(!live.value() && std::string(status.value()).find("Unavailable:") == 0,
         "capture without acknowledgement is refused visibly");
  if (!probe.capture) {
    control("Rescan windows")->do_callback();
    expect(!empty_target->active(),
           "LNX-05 a scan with no matching windows keeps the choice disabled");
    expect(std::string(status.value()).find("Unavailable:") == 0,
           "missing target has a visible unavailable reason");
    control("&Cancel")->do_callback();
    probe.delivered = true;
    return;
  }
  control("Rescan windows")->do_callback();
  auto &target = *dynamic_cast<Fl_Choice *>(control("Calibration target window"));
  expect(target.value() >= 0 && target.active() && target.take_focus(),
         "LNX-05 rescan enables the populated private target and keyboard focus");
  auto &notice = *dynamic_cast<Fl_Check_Button *>(
      control("I acknowledge passive capture of the selected game window"));
  notice.value(1);
  notice.do_callback();
  raise_calibration_target(probe.display, probe.window);
  live.value(1);
  live.do_callback();
  auto &preview = *dynamic_cast<editor::CalibrationPreview *>(control("Calibration preview"));
  expect(live.value() && preview.frame && preview.frame->view().valid(),
         "acknowledged real X11 capture produces a valid owned frame");
  if (!preview.frame || !preview.frame->view().valid()) {
    control("&Cancel")->do_callback();
    probe.delivered = true;
    return;
  }
  control("Capture reference")->do_callback();
  const bool staged =
      std::string(dynamic_cast<Fl_Output *>(control("Template references"))->value()).find("1/") ==
      0;
  expect(staged, "capture stages one structured template reference");
  if (!staged) {
    control("&Cancel")->do_callback();
    probe.delivered = true;
    return;
  }
  expect(apply->active(), "an evaluated captured frame enables Apply for the current predicate");
  notice.value(0);
  notice.do_callback();
  expect(!live.value() && std::string(status.value()).find("Stopped.") == 0,
         "withdrawing acknowledgement stops the capture session");
  control("&Apply calibration")->do_callback();
  if (probe.refuse_once) {
    expect(Fl::modal() == modal &&
               std::string(status.value()).find("Not applied: test refusal") == 0,
           "a refused Apply keeps the dialog and its draft open with the reason");
    control("&Apply calibration")->do_callback();
  }
  if (Fl::modal() == modal) control("&Cancel")->do_callback();
  probe.delivered = true;
}
std::size_t open_fds() {
  return static_cast<std::size_t>(std::distance(
      std::filesystem::directory_iterator("/proc/self/fd"), std::filesystem::directory_iterator{}));
}
#endif
void calibration_mask_coalesced_pointer_strokes() {
  Fixture fixture;
  struct EventState {
    int x{Fl::e_x}, y{Fl::e_y}, key{Fl::e_keysym};
    ~EventState() {
      Fl::e_x = x;
      Fl::e_y = y;
      Fl::e_keysym = key;
    }
  } event_state;
  Fl_Window window(320, 320);
  editor::CalibrationPreview preview(0, 0, 320, 320);
  window.end();
  core::TemplateImage image;
  image.width = image.height = 32;
  image.pixels.resize(32 * 32);
  image.alpha.assign(32 * 32, 255);
  preview.mask = &image;
  preview.painted = [&](const double x, const double y, const bool opaque) {
    expect(editor::paint_template_mask(image, x, y, opaque),
           "paint valid source-image mask pixels");
  };
  const auto paint_rows = [&](const int tool) {
    preview.tool = tool;
    Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
    for (int row = 1; row < 32; row += 3) {
      Fl::e_x = 1;
      Fl::e_y = row * 10 + 5;
      expect(preview.handle(FL_PUSH) == 1, "begin a mask brush stroke");
      Fl::e_x = 319;
      expect(preview.handle(FL_DRAG) == 1 && preview.handle(FL_RELEASE) == 1,
             "coalesced motion joins the complete brush stroke");
    }
  };
  paint_rows(1);
  expect(std::all_of(image.alpha.begin(), image.alpha.end(),
                     [](const auto alpha) { return alpha == 0; }),
         "sparse pointer events erase every pixel without holes between samples");
  paint_rows(2);
  expect(std::all_of(image.alpha.begin(), image.alpha.end(),
                     [](const auto alpha) { return alpha == 255; }),
         "a fully erased draft remains repairable by the restore brush");
  // A region dragged before a resize must map to the same normalized
  // profile coordinates after it: image_bounds() letterboxes from the
  // current widget rect in both draw() and handle().
  preview.tool = 0;
  std::vector<core::NormalizedRegion> regions;
  preview.selected = [&regions](const core::NormalizedRegion region) { regions.push_back(region); };
  const auto drag_region = [&](const int x0, const int y0, const int x1, const int y1) {
    Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
    Fl::e_x = x0;
    Fl::e_y = y0;
    expect(preview.handle(FL_PUSH) == 1, "begin a region drag at the resized preview");
    Fl::e_x = x1;
    Fl::e_y = y1;
    expect(preview.handle(FL_DRAG) == 1 && preview.handle(FL_RELEASE) == 1,
           "finish a region drag at the resized preview");
  };
  drag_region(80, 80, 240, 160);
  expect(regions.size() == 1, "the initial region drag reports one region");
  preview.resize(0, 0, 160, 640);
  drag_region(40, 280, 120, 320);
  expect(regions.size() == 2 && regions[1] == regions[0],
         "the same normalized region is dragged before and after the preview resize");
  preview.resize(0, 0, 0, 0);
  expect(preview.handle(FL_PUSH) == 0,
         "a collapsed preview refuses degenerate pointer coordinates");
}

#ifndef _WIN32
void positioning_without_x11_shows_its_reason() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  // The editor keeps its own connection; only a new discovery one fails.
  const layerc::test::ScopedEnvironment display("DISPLAY", "/nonexistent/layerc-display");
  expect(display.applied(), "discovery is pointed at a display that does not exist");
  app.command(editor::EditorCommand::position);
  auto *status = editor::EditorAppTestAccess::status(app);
  expect(editor::EditorAppTestAccess::status_kind(app) == editor::StatusKind::failure &&
             std::string_view(status->value()).starts_with("Window discovery failed: "),
         "the outcome line keeps the discovery failure");
  auto *tasks = editor::EditorAppTestAccess::tasks_window(app);
  if (!expect(tasks && tasks->shown(), "a failed discovery opens Detected tasks")) return;
  const std::function<bool(const Fl_Group &)> names_fault = [&](const Fl_Group &group) {
    for (int i = 0; i < group.children(); ++i) {
      const auto *child = group.child(i);
      if (child->visible() && child->label() &&
          std::string_view(child->label()).starts_with("Window discovery: "))
        return true;
      const auto *nested = dynamic_cast<const Fl_Group *>(child);
      if (nested && names_fault(*nested)) return true;
    }
    return false;
  };
  bool named = false;
  for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
    named = named || names_fault(*window);
  expect(named, "Detected tasks shows why no window can be chosen");
  tasks->hide();
}

void calibration_unavailable_and_owned_capture() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  expect(app.session.has_document(), "show opens the only private fixture");
  auto profile = app.session.document().profile();
  const auto id = profile.cooldowns.front().id;
  const auto before = open_fds();
  {
    CalibrationProbe probe;
    Fl::add_timeout(.01, exercise_calibration, &probe);
    auto seed = editor::CalibrationModel::open(profile, id, std::nullopt);
    const auto snapshot = app.session.document().profile();
    const auto generation = app.session.edit_generation();
    const auto owned = app.session.owned_template_assets().size();
    int unsampled_accepts{};
    const editor::CalibrationAccept accept =
        [&](const editor::CalibrationDraft &) -> editor::CalibrationAcceptance {
      ++unsampled_accepts;
      return std::string("unexpected apply");
    };
    const auto result = editor::run_x11_calibration(fixture.path, std::move(*seed), accept);
    Fl::remove_timeout(exercise_calibration, &probe);
    expect(probe.delivered && !result && unsampled_accepts == 0,
           "unavailable calibration Cancel returns no data and never accepts");
    expect(app.session.document().profile() == snapshot &&
               app.session.edit_generation() == generation &&
               app.session.owned_template_assets().size() == owned,
           "an unsampled Apply changes no document, generation or owned bytes");
  }
  expect(open_fds() == before, "unavailable modal releases its discovery display");
  struct X11Fixture {
    Display *display{XOpenDisplay(nullptr)};
    Window window{};
    X11Fixture() {
      expect(display != nullptr, "open only a disposable X11 fixture display");
      const int origin_x =
          std::min(1100, std::max(0, DisplayWidth(display, DefaultScreen(display)) - 120));
      const int origin_y =
          std::min(780, std::max(0, DisplayHeight(display, DefaultScreen(display)) - 100));
      window = XCreateSimpleWindow(display, DefaultRootWindow(display), origin_x, origin_y, 120,
                                   100, 0, 0, 0);
      XStoreName(display, window, "Private calibration target");
      XClassHint hint{const_cast<char *>("LayerCCalibrationFixture"),
                      const_cast<char *>("LayerCCalibrationFixture")};
      XSetClassHint(display, window, &hint);
      const unsigned long pid = static_cast<unsigned long>(::getpid());
      XChangeProperty(display, window, XInternAtom(display, "_NET_WM_PID", False), XA_CARDINAL, 32,
                      PropModeReplace, reinterpret_cast<const unsigned char *>(&pid), 1);
      raise_calibration_target(display, window);
    }
    ~X11Fixture() {
      if (display) {
        if (window) XDestroyWindow(display, window);
        XCloseDisplay(display);
      }
    }
  } target;
  profile.game.executable_name =
      std::filesystem::read_symlink("/proc/self/exe").filename().string();
  profile.game.window_class = "LayerCCalibrationFixture";
  const auto with_fixture = open_fds();
  {
    CalibrationProbe probe;
    probe.capture = true;
    probe.refuse_once = true;
    probe.display = target.display;
    probe.window = target.window;
    Fl::add_timeout(.01, exercise_calibration, &probe);
    auto seed = editor::CalibrationModel::open(profile, id, std::nullopt);
    int accepts{};
    const editor::CalibrationAccept accept =
        [&](const editor::CalibrationDraft &draft) -> editor::CalibrationAcceptance {
      if (++accepts == 1) return std::string("test refusal");
      expect(draft.images.size() == 1, "the retried Apply still carries the complete draft");
      if (!draft.images.empty())
        expect(core::template_image_has_structure(draft.images.front()) &&
                   !draft.images.front().asset_sha256.empty(),
               "captured reference has structure and canonical identity");
      editor::AcceptedCalibration accepted_value;
      accepted_value.visual = draft.visual;
      return accepted_value;
    };
    const auto result = editor::run_x11_calibration(fixture.path, std::move(*seed), accept);
    Fl::remove_timeout(exercise_calibration, &probe);
    expect(probe.delivered && accepts == 2 && result && result->visual.observations.size() == 1 &&
               result->visual.triggers.size() == 1,
           "real X11 calibration returns the typed accepted module");
    expect(result && !result->visual.observations.empty() &&
               std::holds_alternative<core::TemplateState>(result->visual.observations.front()),
           "the accepted template calibration keeps its template observation");
  }
  expect(open_fds() == with_fixture,
         "completed calibration releases capture and discovery connections");
  {
    struct IdentityProbe {
      Display *display{};
      Window window{};
      int stage{}, attempts{};
      bool delivered{};
      static void run(void *data) {
        auto &probe = *static_cast<IdentityProbe *>(data);
        auto *modal = Fl::modal();
        if (!modal) {
          if (++probe.attempts < 100) Fl::add_timeout(.01, run, data);
          return;
        }
        auto *live = dynamic_cast<Fl_Check_Button *>(find_control(*modal, "Live preview"));
        auto *notice = dynamic_cast<Fl_Check_Button *>(
            find_control(*modal, "I acknowledge passive capture of the selected game window"));
        auto *preview =
            dynamic_cast<editor::CalibrationPreview *>(find_control(*modal, "Calibration preview"));
        auto *status = dynamic_cast<Fl_Multiline_Output *>(
            find_control(*modal, "Capture / live match status"));
        expect(live && notice && preview && status, "identity probe uses the real modal controls");
        if (probe.stage++ == 0) {
          find_control(*modal, "Rescan windows")->do_callback();
          notice->value(1);
          notice->do_callback();
          raise_calibration_target(probe.display, probe.window);
          live->value(1);
          live->do_callback();
          expect(live->value() && preview->frame,
                 "identity test begins with available live capture");
          if (!preview->frame) {
            find_control(*modal, "&Cancel")->do_callback();
            probe.delivered = true;
            return;
          }
          const auto property = XInternAtom(probe.display, "_LAYERC_TEST_CAPTURE_CHURN", False);
          for (unsigned long value = 0; value < 3000; ++value)
            XChangeProperty(probe.display, probe.window, property, XA_CARDINAL, 32, PropModeReplace,
                            reinterpret_cast<const unsigned char *>(&value), 1);
          XStoreName(probe.display, probe.window, "Changed calibration identity");
          XSync(probe.display, False);
          Fl::add_timeout(.5, run, data);
          return;
        }
        expect(!live->value() && !notice->value() && !preview->frame &&
                   std::string(status->value()).find("changed identity") != std::string::npos,
               "live identity invalidation clears the frame and requires renewed capture consent");
        find_control(*modal, "&Cancel")->do_callback();
        probe.delivered = true;
      }
    } probe{.display = target.display, .window = target.window};
    Fl::add_timeout(.01, IdentityProbe::run, &probe);
    auto seed = editor::CalibrationModel::open(profile, id, std::nullopt);
    const editor::CalibrationAccept accept =
        [](const editor::CalibrationDraft &) -> editor::CalibrationAcceptance {
      return std::string("unexpected apply");
    };
    const auto result = editor::run_x11_calibration(fixture.path, std::move(*seed), accept);
    Fl::remove_timeout(IdentityProbe::run, &probe);
    expect(probe.delivered && !result, "identity loss never returns an accepted calibration");
  }
  expect(open_fds() == with_fixture, "identity failure joins and releases its private connections");
  {
    // The whole path from Calibrate to its Save, with automation text waiting.
    expect(!app.session.edit([&](core::GameProfile &stored) { stored.game = profile.game; }),
           "point the open profile at the private target");
    app.refresh();
    app.command(editor::EditorCommand::automation);
    automation_control<Fl_Choice>(app, "Starter preset").value(1);
    automation_control<Fl_Button>(app, "New automation").do_callback();
    expect(app.save(), "save the profile and its automation");
    auto &priority = automation_control<Fl_Input>(app, "Priority");
    priority.value("7");
    priority.do_callback();
    CalibrationProbe probe;
    probe.capture = true;
    probe.display = target.display;
    probe.window = target.window;
    Fl::add_timeout(.01, exercise_calibration, &probe);
    visual_control<Fl_Button>(app, "Calibrate...").do_callback();
    Fl::remove_timeout(exercise_calibration, &probe);
    const auto &document = app.session.document();
    expect(probe.delivered && document.visual() && document.visual()->triggers.size() == 1 &&
               !app.session.has_unsaved_changes(),
           "the accepted calibration is applied and saved");
    expect(document.automation() &&
               document.automation()->automations.at(0).rules.at(0).priority == 0 &&
               editor::EditorAppTestAccess::automation(app)->has_pending() &&
               std::string_view(priority.value()) == "7",
           "saving the calibration leaves the automation text waiting");
    editor::EditorAppTestAccess::automation(app)->discard_pending();
  }
  editor::EditorAppTestAccess::window(app).hide();
}
#endif

// F3: the visual summary and hint fully fit their measured wrapped heights
// in loaded and isolated states, wide and narrow; toggling Isolate changes
// the hint text and reflows instead of clipping.
void visual_text_fits_measured_heights() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  using Access = editor::EditorAppTestAccess;
  auto &summary = visual_control<Fl_Multiline_Output>(app, "Visual assignment");
  auto &hint = visual_control<Fl_Multiline_Output>(app, "Visual availability / preservation");
  expect(!summary.label() && !hint.label() && summary.box() == FL_FLAT_BOX &&
             hint.box() == FL_FLAT_BOX,
         "the summary and the hint are plain text under the section heading, with spoken names");
#ifdef _WIN32
  constexpr std::string_view capture_route = "capture uses Windows Graphics Capture";
#else
  constexpr std::string_view capture_route = "X11 capture uses Composite/Damage";
#endif
  app.set_advanced_shown(false);
  expect(std::string_view(hint.value()).find(capture_route) == std::string_view::npos,
         "how capture works stays out of the basic view");
  app.set_advanced_shown(true);
  Fl::check();
  expect(std::string_view(hint.value()).find(capture_route) != std::string_view::npos,
         "the advanced view names this platform's capture route while a display is connected");
  auto *duration = Access::active_duration(app);
  const auto duration_name =
      duration ? editor::accessibility::accessible_name(*duration) : std::optional<std::string>{};
  const auto *duration_caption =
      duration ? editor::accessibility::accessible_label(*duration) : nullptr;
  expect(duration_caption && duration_caption->visible_r() &&
             std::string_view(duration_caption->label()) == "Active (s)" && duration_name &&
             *duration_name == "Active duration (seconds; 0 = off)",
         "Active duration has a short caption and keeps its full spoken name");
  const std::vector<Fl_Multiline_Output *> texts{&summary, &hint};
  struct LineProbe final : Fl_Multiline_Output {
    using Fl_Multiline_Output::Fl_Multiline_Output;
    int end_of_line(const int pos) { return line_end(pos); }
  };
  const auto fits = [&] {
    // Independent oracle: a probe output with the same geometry, box, font
    // and wrap as the real widget; count its actual wrapped lines.
    bool ok = true;
    for (auto *output : texts) {
      auto *previous = Fl_Group::current();
      Fl_Group::current(nullptr);
      LineProbe probe(0, 0, output->w(), output->h());
      Fl_Group::current(previous);
      probe.box(output->box());
      probe.textfont(output->textfont());
      probe.textsize(output->textsize());
      probe.wrap(1);
      probe.value(output->value());
      fl_font(output->textfont(), output->textsize());
      const int len = static_cast<int>(std::strlen(probe.value() ? probe.value() : ""));
      int lines = 0;
      bool closed = len == 0;
      for (int pos = 0; pos < len && !closed; ++lines) {
        if (lines >= 64) break;
        const int end = probe.end_of_line(pos);
        if (end < pos) break;
        pos = end + 1;
        closed = pos >= len;
      }
      if (len == 0) lines = 1;
      ok &= closed && output->h() >= lines * fl_height() + Fl::box_dh(output->box());
    }
    return ok;
  };
  expect(fits(), "loaded visual texts fit at the default size");
  auto &window = Access::window(app);
  window.size(editor::kit::scaled(760), editor::kit::scaled(700));
  Fl::check();
  expect(fits(), "loaded visual texts fit when narrow");
  window.size(editor::kit::scaled(1200), editor::kit::scaled(800));
  Fl::check();
  auto *isolated = &visual_control<Fl_Check_Button>(app, "Isolate capture");
  {
    const std::string hint_before = hint.value() ? hint.value() : "";
    Answer accept("Isolate capture");
    isolated->value(1);
    isolated->do_callback();
    Fl::check();
    expect(isolated->value() == 1 &&
               std::string_view(hint.value() ? hint.value() : "") != hint_before && fits(),
           "isolated visual texts fit after the hint actually changes");
    isolated->value(0);
    isolated->do_callback();
    Fl::check();
    expect(fits(), "visual texts fit again after leaving isolation");
  }
  app.command(editor::EditorCommand::new_profile);
  Fl::check();
  expect(app.session.is_draft(), "the fresh profile is an unsaved draft");
  expect(hint.value() && hint.value()[0] != '\0', "the fresh-profile hint is present in the draft");
  expect(fits(), "draft visual texts fit in the fresh profile");
  for (auto *output : texts) output->textsize(14);
  app.relayout_main();
  Fl::check();
  expect(summary.textsize() == 14 && hint.textsize() == 14 && fits(),
         "visual texts fit at 14px text size after a forced relayout");
  window.hide();
}
