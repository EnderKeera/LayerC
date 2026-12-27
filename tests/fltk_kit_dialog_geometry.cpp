#include "fltk_kit_geometry_fixture.hpp"
#include "import_review.hpp"
#include "kit/check_box.hpp"

namespace {
class HidFixture final : public editor::HidBindingCapture {
public:
  std::vector<std::string> scan(bool) override { return {"Fixture HID controller"}; }
  editor::HidDeviceRows rescan(bool, const std::optional<std::size_t> selected) override {
    return {scan(false), selected};
  }
  void watch(std::function<void()>) override {}
  Update update;
  std::optional<std::string> start(std::size_t, Update next) override {
    update = std::move(next);
    return std::nullopt;
  }
  void stop() noexcept override { update = {}; }
  std::optional<std::string> assign_slot(const core::HidDeviceSelector &, bool) override {
    return "Not used";
  }
};
void group_member_scrolling(editor::EditorApp &app) {
  const int old_body = kit::body();
  kit::set_body(14);
  editor::CooldownGroupsDialog dialog(app.session);
  dialog.show();
  Fl::check();
  int work_x{}, work_y{}, work_w{}, work_h{};
  Fl::screen_work_area(work_x, work_y, work_w, work_h, dialog.screen_num());
  auto *save_button = control<Fl_Button>(dialog, "&Save groups");
  auto *cancel_button = control<Fl_Button>(dialog, "&Cancel");
  expect(dialog.w() <= work_w && dialog.h() <= work_h,
         "the cooldown groups dialog fits its work area at body 14");
  expect(save_button && cancel_button && save_button->visible_r() && cancel_button->visible_r() &&
             save_button->y() == cancel_button->y() && save_button->x() < cancel_button->x() &&
             save_button->y() + save_button->h() <= dialog.h(),
         "the body-14 groups dialog keeps Save groups before Cancel in a visible action row");
  expect(dialog.members.size() == app.session.document().profile().cooldowns.size(),
         "every cooldown has a group member row");
  fl_font(FL_HELVETICA, kit::body());
  const int caption_h = fl_height();
  const std::function<Fl_Widget *(Fl_Group &)> find_members_scroll =
      [&find_members_scroll](Fl_Group &group) -> Fl_Widget * {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (child->label() && std::string(child->label()) == "Group members") return child;
      if (auto *nested = dynamic_cast<Fl_Group *>(child))
        if (auto *match = find_members_scroll(*nested)) return match;
    }
    return nullptr;
  };
  auto *members_scroll = dynamic_cast<editor::EditorScroll *>(find_members_scroll(dialog));
  expect((dialog.groups->align() & FL_ALIGN_TOP_LEFT) == FL_ALIGN_TOP_LEFT &&
             dialog.groups->y() - caption_h >= dialog.groups->parent()->y(),
         "the Groups caption sits above its browser at its left edge, like Profiles");
  expect(members_scroll && (members_scroll->align() & FL_ALIGN_TOP_LEFT) == FL_ALIGN_TOP_LEFT &&
             members_scroll->y() - caption_h >= dialog.retrigger->y() + dialog.retrigger->h() &&
             members_scroll->x() > dialog.groups->x() + dialog.groups->w() &&
             members_scroll->x() < dialog.retrigger->x(),
         "the Group members caption sits above its scroll at the label column");
  dialog.hide();
  kit::set_body(old_body);
}

void export_profile_scrolling() {
  std::vector<platform::StoredProfile> many(64);
  for (std::size_t i{}; i < many.size(); ++i) {
    many[i].profile.name = "Profile " + std::to_string(i);
    many[i].profile.id = "profile-" + std::to_string(i);
  }
  editor::ExportSelectionDialog dialog(many, 0);
  dialog.show();
  Fl::check();
  int work_x{}, work_y{}, work_w{}, work_h{};
  Fl::screen_work_area(work_x, work_y, work_w, work_h, dialog.screen_num());
  auto *export_button = control<Fl_Button>(dialog, "&Export");
  auto *cancel_button = control<Fl_Button>(dialog, "&Cancel");
  expect(dialog.profiles.size() == 64 && dialog.w() <= work_w && dialog.h() <= work_h,
         "the 64-row export dialog fits its work area");
  expect(export_button && cancel_button && export_button->visible_r() &&
             cancel_button->visible_r() && export_button->y() == cancel_button->y() &&
             export_button->x() < cancel_button->x() &&
             export_button->y() + export_button->h() <= dialog.h(),
         "the 64-row export dialog keeps Export before Cancel in a visible action row");
  dialog.profiles.back()->take_focus();
  Fl::check();
  expect(Fl::focus() == dialog.profiles.back(),
         "the last of 64 export check boxes is keyboard reachable");
  dialog.hide();
}

void export_dialog_resizes() {
  std::vector<platform::StoredProfile> few(3);
  for (std::size_t i{}; i < few.size(); ++i) {
    few[i].profile.name = "Profile " + std::to_string(i);
    few[i].profile.id = "profile-" + std::to_string(i);
  }
  editor::ExportSelectionDialog dialog(few, 0);
  dialog.show();
  Fl::check();
  auto *export_button = control<Fl_Button>(dialog, "&Export");
  auto *cancel_button = control<Fl_Button>(dialog, "&Cancel");
  if (!expect(export_button && cancel_button, "the export dialog has its action row")) return;
  int min_w{}, min_h{}, max_w{}, max_h{};
  expect(dialog.get_size_range(&min_w, &min_h, &max_w, &max_h) && min_w <= dialog.w() &&
             min_h == dialog.h() && !max_w && !max_h,
         "the export dialog can grow from the size it opens at");
  const int row_w = dialog.profiles.front()->w();
  const int wide = dialog.w() + kit::scaled(80), tall = dialog.h() + kit::scaled(80);
  const auto keeps_size = [&] {
    const int margin = kit::metric(kit::Metric::margin);
    return dialog.w() == wide && dialog.h() == tall &&
           cancel_button->x() + cancel_button->w() == wide - margin &&
           cancel_button->y() + cancel_button->h() == tall - margin;
  };
  dialog.size(wide, tall);
  Fl::check();
  expect(keeps_size() && dialog.profiles.front()->w() == row_w + kit::scaled(80),
         "a resized export dialog widens its rows and keeps its actions at the bottom right");
  for (auto *profile : dialog.profiles) profile->value(0);
  export_button->do_callback();
  Fl::check();
  expect(dialog.shown() && !dialog.selection && keeps_size(),
         "refusing an empty export keeps the size the user chose");
  dialog.hide();
}

void import_profile_scrolling(editor::EditorApp &app) {
  constexpr std::size_t count = 64;
  editor::ImportPlan plan;
  for (std::size_t i{}; i < count; ++i) {
    layerc::bundle::PackProfile item;
    item.profile = app.session.document().profile();
    item.profile.id = "import-" + std::to_string(i);
    item.profile.name = "Profile " + std::to_string(i);
    item.suggested_filename = item.profile.id + ".json";
    item.base_json = core::serialize_profile_json(item.profile);
    plan.rows.push_back(
        {item.profile.name, item.suggested_filename, false, layerc::bundle::ImportAction::copy});
    layerc::bundle::ImportChoice choice;
    choice.profile_index = i;
    plan.reviewed.push_back(std::move(choice));
    plan.pack.profiles.push_back(std::move(item));
  }
  ModalProbe probe("Import profiles — LayerE", [&plan](Fl_Window &window) {
    inspect_surface(window, "Import profiles — LayerE");
    auto *review = control<Fl_Button>(window, "&Review");
    auto *import = control<Fl_Button>(window, "&Import");
    auto *cancel = control<Fl_Button>(window, "&Cancel");
    auto *scroll = control<editor::EditorScroll>(window);
    auto *first = control<kit::CheckBox>(window, "Profile 0");
    auto *last = control<kit::CheckBox>(window, "Profile 63");
    if (!expect(review && import && cancel && scroll && first && last,
                "the 64-row import dialog exposes its rows and actions"))
      return;
    const auto inspect_frame = [&](const std::string &stage) {
      int work_x{}, work_y{}, work_w{}, work_h{};
      Fl::screen_work_area(work_x, work_y, work_w, work_h, window.screen_num());
      expect(window.decorated_w() <= work_w && window.decorated_h() <= work_h,
             "the 64-row import dialog fits its work area " + stage);
      const auto view = scroll->viewport();
      expect(view.width * 5 >= window.w() * 4 && view.height > 0 &&
                 view.y + view.height <= review->y(),
             "the import list uses the available width without covering the actions " + stage);
      expect(review->visible_r() && import->visible_r() && cancel->visible_r() &&
                 review->y() == import->y() && import->y() == cancel->y() && review->x() >= 0 &&
                 review->x() + review->w() <= import->x() &&
                 import->x() + import->w() <= cancel->x() &&
                 cancel->x() + cancel->w() <= window.w() && cancel->y() + cancel->h() <= window.h(),
             "Review, Import and Cancel stay in one visible action row " + stage);
    };
    const auto reach_last = [&](const std::string &stage) {
      first->take_focus();
      Fl::check();
      last->take_focus();
      Fl::check();
      const auto view = scroll->viewport();
      expect(Fl::focus() == last && last->y() >= view.y &&
                 last->y() + last->h() <= view.y + view.height,
             "focusing the last of 64 import rows scrolls it into view " + stage);
    };
    inspect_frame("before review");
    reach_last("before review");
    // Every reviewed row also shows its destination, so the list grows.
    review->do_callback();
    const auto view = scroll->viewport();
    expect(import->active() &&
               control<Fl_Box>(window, (plan.rows.back().filename + " — copy").c_str()),
           "reviewing 64 rows shows the last destination and enables Import");
    expect(last->y() >= view.y + view.height,
           "the reviewed list returns to its status with the last row below the viewport");
    Fl::check();
    inspect_frame("after review");
    reach_last("after review");
  });
  expect(!editor::review_profile_import(*app.main_window(), app.session, plan, nullptr),
         "closing the 64-row import dialog accepts nothing");
}
} // namespace

void fltk_kit_dialog_control_geometry() {
  layerc::test::EditorTestEnvironment fixture("layerc-kit-dialog",
                                              layerc::test::EditorTestScope::widget);
  const auto profile = write_fixture();
  editor::install_editor_style();
  editor::EditorApp app;
  app.build();
  app.show();
  Fl::check();
  {
    editor::OptionsWindow options({}, app.appearance(), 640,
                                  [](const auto &) { return std::nullopt; }, {}, {});
    show_and_inspect(options);
    editor::CooldownGroupsDialog groups(app.session);
    show_and_inspect(groups);
    group_member_scrolling(app);
    editor::ExportSelectionDialog selection(app.session.profiles().profiles, 0);
    show_and_inspect(selection);
    export_profile_scrolling();
    export_dialog_resizes();
    import_profile_scrolling(app);
  }
  {
    editor::OptionsWindow options({}, app.appearance(), 640, {}, {}, {});
    options.show();
    auto *customize = control<Fl_Button>(options, "&Customize colors...");
    if (expect(customize, "Options opens the role editor"))
      inspect_modal("Appearance — LayerE", [&] { customize->do_callback(); });
    options.hide();
  }
  {
    ModalProbe probe("Capture focused binding", [](Fl_Window &window) {
      inspect_surface(window, "Capture focused binding");
      for (const char *label : {"Clear", "Use chord", "Cancel"}) {
        auto *button = control<Fl_Button>(window, label);
        expect(button && button->visible_r() && button->y() + button->h() <= window.h() &&
                   button->x() >= 0 && button->x() + button->w() <= window.w(),
               "the binding capture fit keeps every action button inside the window");
      }
      auto *pad =
          control<Fl_Box>(window, "Mouse capture area: click a button or turn the wheel here");
      auto *use_chord = control<Fl_Button>(window, "Use chord");
      auto *clear = control<Fl_Button>(window, "Clear");
      expect(pad && use_chord && clear, "the binding capture pad and footer are reachable");
      if (pad && use_chord && clear) {
        const int pad_y = pad->y();
        const int use_y = use_chord->y();
        editor::binding_capture_record_gallery_key(window);
        expect(pad->y() == pad_y && use_chord->y() == use_y,
               "recording a chord does not move the capture pad or the footer");
        clear->do_callback();
        expect(pad->y() == pad_y && use_chord->y() == use_y,
               "clearing the chord does not move the capture pad or the footer");
      }
    });
    (void)editor::capture_focused_binding();
  }
  {
    ModalProbe probe("Choose color — LayerE", [](Fl_Window &window) {
      inspect_surface(window, "Choose color — LayerE");
      close_by_key(window, control<Fl_Input>(window), FL_KP_Enter);
    });
    const auto choice = editor::overlay_color_choice(
        {0x334455, 0, 0, 0xFFFFFF, true}, editor::OverlayColorPart::fill, "panel fixture");
    expect(editor::choose_color(*app.main_window(), choice) == 0x334455,
           "Choose color retains its keypad Enter return button");
  }
  inspect_modal("Panel colors — LayerE", [&] {
    (void)editor::edit_panel_colors(*app.main_window(), {}, "panel fixture", true);
  });
  inspect_modal("Keyboard shortcuts — LayerE",
                [&] { app.command(editor::EditorCommand::shortcuts_help); });
  inspect_modal("About LayerE", [&] { app.command(editor::EditorCommand::about); });
  for (const auto &[command, title] :
       {std::pair{editor::EditorCommand::diagnostics, "Runtime diagnostics — LayerE"},
        std::pair{editor::EditorCommand::tasks, "Detected tasks — LayerE"}}) {
    app.command(command);
    Fl::check();
    auto *window = Fl::first_window();
    while (window && name(*window) != title) window = Fl::next_window(window);
    if (expect(window && window != app.main_window(),
               std::string(title) + ": modeless command opens its own window")) {
      inspect_surface(*window, title);
      if (command == editor::EditorCommand::diagnostics)
        window->do_callback();
      else {
        auto *rows = control<Fl_Hold_Browser>(*window);
        auto *close = control<Fl_Button>(*window, "Close");
        expect(rows && close && close->y() + close->h() <= window->h() &&
                   close->x() + close->w() <= window->w(),
               "Detected Tasks keeps its action row inside the window at the largest body");
        if (rows && close) {
          const int list_h = rows->h(), window_h = window->h();
          window->size(window->w(), window_h + kit::scaled(120));
          Fl::check();
          expect(rows->h() == list_h + kit::scaled(120) &&
                     window->h() == window_h + kit::scaled(120) &&
                     close->y() + close->h() <= window->h(),
                 "Detected Tasks grows its list by the resize delta with the action row kept");
        }
        window->hide();
      }
    }
  }
  HidFixture hid;
  {
    ModalProbe probe("Capture HID binding", [&](Fl_Window &window) {
      inspect_surface(window, "Capture HID binding");
      auto *save = control<Fl_Button>(window, "Use binding");
      auto *cancel = control<Fl_Button>(window, "Cancel");
      expect(save && cancel && save->x() < cancel->x() && save->y() == cancel->y() &&
                 save->x() + save->w() <= window.w() && cancel->x() + cancel->w() <= window.w(),
             "HID dialog footer is primary-first with its action row inside the window");
      if (auto *capture = control<Fl_Button>(window, "Capture")) capture->do_callback();
      if (expect(static_cast<bool>(hid.update), "fixture is listening for a HID control")) {
        hid.update({false, core::HidControlBinding{}, "Fixture control"});
        close_by_key(window, control<Fl_Input>(window, "Stable slot (1–32)"), FL_KP_Enter);
      }
    });
    expect(editor::capture_hid_binding(hid, app.appearance(), nullptr,
                                       [](const auto &, bool) { return std::nullopt; }),
           "HID binding retains its enabled keypad Enter activation");
  }
  {
    ModalProbe probe("Capture HID binding", [&](Fl_Window &window) {
      if (auto *capture = control<Fl_Button>(window, "Capture")) capture->do_callback();
      if (expect(static_cast<bool>(hid.update), "fixture is listening for a HID control")) {
        hid.update({false, core::HidControlBinding{}, "Fixture control"});
        close_by_key(window, control<Fl_Input>(window, "Stable slot (1–32)"), FL_Enter);
      }
    });
    expect(editor::capture_hid_binding(hid, app.appearance(), nullptr,
                                       [](const auto &, bool) { return std::nullopt; }),
           "HID binding retains its enabled Enter activation");
  }
#ifdef _WIN32
  {
    editor::WindowsWindowDecorator decorator;
    struct ResetPrompt {
      ~ResetPrompt() {
        editor::set_file_prompt_observer_for_test({});
        editor::set_native_file_presenter_for_test({});
        editor::set_editor_capture_exclusion(false);
      }
    } reset;
    bool inspected = false;
    editor::set_editor_capture_exclusion(true);
    editor::set_native_file_presenter_for_test([](const auto &, const auto &) {
      expect(false, "the typed file prompt does not reach the native chooser on cancel");
      return std::nullopt;
    });
    editor::set_file_prompt_observer_for_test([&](const auto &view, const auto stage) {
      if (stage != editor::FilePromptStage::shown_and_verified) return;
      inspect_surface(view.window, "Fixture file prompt");
      inspected = true;
      view.cancel.do_callback();
    });
    expect(!editor::choose_editor_file({app,
                                        editor::EditorFileRequest::Mode::open,
                                        "Fixture file prompt",
                                        "Import",
                                        "JSON",
                                        {"json"}}) &&
               inspected,
           "the private file prompt was inspected and cancelled");
  }
#else
  const int calibration_body = kit::body();
  for (const int body : {12, 14}) {
    kit::set_body(body);
    auto seed = editor::CalibrationModel::open(profile, profile.cooldowns.front().id, std::nullopt);
    if (expect(seed.has_value(), "the calibration fixture has a selected cooldown")) {
      ModalProbe probe("LayerE — X11 visual calibration", [](Fl_Window &window) {
        inspect_surface(window, "LayerE — X11 visual calibration");
        int work_x{}, work_y{}, work_w{}, work_h{};
        Fl::screen_work_area(work_x, work_y, work_w, work_h, window.screen_num());
        auto *apply = control<Fl_Button>(window, "&Apply calibration");
        auto *cancel = control<Fl_Button>(window, "&Cancel");
        expect(window.w() <= work_w && window.h() <= work_h && apply && cancel &&
                   apply->visible_r() && cancel->visible_r() && apply->y() == cancel->y() &&
                   apply->x() < cancel->x() && apply->y() + apply->h() <= window.h() &&
                   cancel->x() + cancel->w() <= window.w() && editor::is_primary_button(*apply),
               "the calibration dialog fits its work area with Apply before Cancel visible");
        // No field or caption may extend past the body width: fields and
        // captions wrap the capped width instead of pushing the dialog
        // wider than it was. The content writes fields in
        // [origin, origin+width] (mark-placed in the scroll body), so the
        // walk accumulates from the content group and bounds by that span.
        Fl_Group *content = nullptr;
        for (int i = 0; i < window.children() && !content; ++i)
          if (auto *scroll = dynamic_cast<Fl_Scroll *>(window.child(i)))
            for (int j = 0; j < scroll->children(); ++j)
              if (auto *group = dynamic_cast<Fl_Group *>(scroll->child(j))) content = group;
        const auto inside_body = [&content](Fl_Group &group, int origin_x, int origin_y,
                                            const auto &self) -> bool {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            const int child_x = origin_x + child->x();
            const int child_y = origin_y + child->y();
            if (child_x < content->x() || child_y < content->y() ||
                child_x + child->w() > content->x() + content->w() ||
                child_y + child->h() > content->y() + content->h())
              return false;
            if (auto *nested = dynamic_cast<Fl_Group *>(child))
              if (!self(*nested, child_x, child_y, self)) return false;
          }
          return true;
        };
        expect(window.w() <= 1060 && content && inside_body(*content, 0, 0, inside_body),
               "the calibration dialog stays within the old fixed footprint with nothing clipped");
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
        auto *mark = find_mark(window);
        expect(mark && mark->kind() == editor::StatusKind::none,
               "the calibration dialog starts without a failure mark");
        const std::function<editor::CalibrationPreview *(Fl_Group &)> find_preview =
            [&find_preview](Fl_Group &group) -> editor::CalibrationPreview * {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            if (auto *preview = dynamic_cast<editor::CalibrationPreview *>(child)) return preview;
            if (auto *nested = dynamic_cast<Fl_Group *>(child))
              if (auto *found = find_preview(*nested)) return found;
          }
          return nullptr;
        };
        if (auto *preview = find_preview(window)) {
          const int preview_h = preview->h();
          const int old_h = window.h();
          const int decorated = std::max(0, window.decorated_h() - window.h());
          const int usable = std::max(0, work_h - decorated);
          const int requested = old_h + kit::scaled(120);
          window.resize(window.x(), window.y(), window.w(), requested);
          Fl::check();
          const int actual = window.h() - old_h;
          const bool at_cap = old_h >= usable;
          if (at_cap) {
            expect(window.h() == old_h && actual == 0,
                   "the calibration dialog starts at the work-area cap");
          } else {
            expect(window.h() == std::min(requested, usable) && actual > 0,
                   "the calibration dialog grows to the work-area client limit");
          }
          expect(preview->h() == preview_h + actual,
                 "the calibration preview takes the actual resize delta");
          expect(apply && cancel && apply->visible_r() && cancel->visible_r() && apply->x() >= 0 &&
                     apply->y() >= 0 && cancel->x() >= 0 && cancel->y() >= 0 &&
                     apply->x() + apply->w() <= window.w() &&
                     apply->y() + apply->h() <= window.h() &&
                     cancel->x() + cancel->w() <= window.w() &&
                     cancel->y() + cancel->h() <= window.h(),
                 "the calibration actions stay inside the dialog after the resize");
          if (at_cap) {
            // At the cap the window cannot grow; prove the preview still
            // follows a genuine shrink and the restore back to the cap.
            window.resize(window.x(), window.y(), window.w(), old_h - kit::scaled(60));
            Fl::check();
            const int shrunk = window.h() - old_h;
            if (shrunk < 0) {
              expect(preview->h() == preview_h + shrunk,
                     "the calibration preview follows a genuine shrink at the cap");
              window.resize(window.x(), window.y(), window.w(), requested);
              Fl::check();
              expect(window.h() == old_h && preview->h() == preview_h,
                     "restoring the resize returns the calibration dialog to the cap");
            }
          }
          if (actual < kit::scaled(120) && content) {
            // Capped by the work area: grow the content itself by the full
            // delta so the preview-growth path keeps full-delta coverage,
            // then restore the content before Apply.
            const int content_h = content->h();
            content->size(content->w(), content_h + kit::scaled(120));
            Fl::check();
            expect(preview->h() == preview_h + actual + kit::scaled(120),
                   "growing the content gives the preview the full delta when capped");
            content->size(content->w(), content_h);
            Fl::check();
          }
        }
        if (apply) apply->do_callback();
        Fl::check();
        auto *status = control<Fl_Multiline_Output>(window, "Capture / live match status");
        expect(window.shown() && mark && mark->kind() == editor::StatusKind::failure && status &&
                   std::string(status->value()) == core::calibration_sampling_required,
               "an unsampled Apply is refused in place under the failure mark");
      });
      (void)editor::run_x11_calibration({}, std::move(*seed),
                                        [](const auto &) { return std::string("Not used"); });
    }
  }
  kit::set_body(calibration_body);
#endif
  app.main_window()->hide();
}
