#include "fltk_kit_gallery_fixture.hpp"
#ifdef _WIN32
#include "options_window.hpp"
#endif

namespace layerc::test::gallery {
struct GalleryHidCapture final : editor::HidBindingCapture {
  [[nodiscard]] std::vector<std::string> scan(const bool) override {
    return {"Fixture HID device"};
  }
  [[nodiscard]] editor::HidDeviceRows rescan(const bool include_system,
                                             std::optional<std::size_t> selected) override {
    return {scan(include_system), selected};
  }
  void watch(std::function<void()>) override {}
  [[nodiscard]] std::optional<std::string> start(const std::size_t, Update next) override {
    layerc::core::HidControlBinding binding;
    binding.device.vendor_id = 1;
    binding.device.product_id = 2;
    binding.device.usage_page = 1;
    binding.device.usage = 4;
    binding.device.descriptor_hash.assign(64, 'a');
    binding.usage_page = 1;
    binding.usage = 0x30;
    binding.activation = layerc::core::HidActivationMode::axis_positive;
    binding.threshold = 0.55;
    binding.hysteresis = 0.1;
    next({false, binding, "Captured fixture axis."});
    return std::nullopt;
  }
  void stop() noexcept override {}
  [[nodiscard]] std::optional<std::string> assign_slot(const layerc::core::HidDeviceSelector &,
                                                       const bool) override {
    return std::nullopt;
  }
};

void dialog_and_preview(const Gallery &gallery, Fl_Window &owner, const editor::EditorAppearance &appearance) {
  struct Capture {
    const Gallery &gallery;
    const char *name, *states;
    bool captured{};
    const char *action{};
    const char *prepare{};
    static Fl_Button *button(Fl_Group &group, std::string_view label) {
      for (int i = 0; i < group.children(); ++i) {
        auto *child = group.child(i);
        if (auto *candidate = dynamic_cast<Fl_Button *>(child);
            candidate && candidate->label() && candidate->label() == label)
          return candidate;
        if (auto *nested = child->as_group())
          if (auto *match = button(*nested, label)) return match;
      }
      return nullptr;
    }
    static void modal(void *data) {
      auto &self = *static_cast<Capture *>(data);
      if (auto *dialog = Fl::modal()) {
        struct Close { Fl_Window &window; ~Close() { window.hide(); } } close{*dialog};
        if (self.prepare) {
          auto *first = button(*dialog, self.prepare);
          if (!expect(first && first->active_r(), "gallery dialog has its preparation action"))
            return;
          first->do_callback();
        }
        if (self.action) {
          auto *action = button(*dialog, self.action);
          if (!expect(action && action->active_r(), "gallery dialog has its review action")) return;
          action->do_callback();
        }
        self.gallery.page(self.name, self.states, dialog->w(), dialog->h(),
                          [&](auto &surface) { surface.draw(dialog); });
        self.captured = true;
      }
    }
  } capture{gallery, "AppearanceRoles", "six role parts,theme and accent"};
  // AppearanceRoles is specified with advanced colors shown.
  capture.prepare = "Show &advanced colors";
  Fl::add_timeout(0, Capture::modal, &capture);
  (void)editor::edit_editor_appearance(appearance, owner, nullptr, nullptr);
  Fl::remove_timeout(Capture::modal, &capture);
  expect(capture.captured, "gallery captured the real Appearance role editor");
  Capture failure{gallery, "AppearanceFailure", "a failed save kept the dialog open", false, "OK"};
  Fl::add_timeout(0, Capture::modal, &failure);
  (void)editor::edit_editor_appearance(
      appearance, owner, nullptr, nullptr, nullptr,
      [](const editor::EditorAppearance &) -> std::optional<std::string> {
        return std::string{"Could not save the appearance (gallery fixture)."};
      });
  Fl::remove_timeout(Capture::modal, &failure);
  expect(failure.captured, "gallery captured the real Appearance save failure");
  Capture shortcuts{gallery, "ShortcutsDialog", "production grouped key chips"};
  Fl::add_timeout(0, Capture::modal, &shortcuts);
  editor::show_shortcuts_dialog(owner);
  Fl::remove_timeout(Capture::modal, &shortcuts);
  expect(shortcuts.captured, "gallery captured the real Keyboard shortcuts dialog");
  Capture about{gallery, "About", "production About with build details action"};
  Fl::add_timeout(0, Capture::modal, &about);
  editor::show_about_dialog(owner, "LayerD offline", "Accessibility fixture");
  Fl::remove_timeout(Capture::modal, &about);
  expect(about.captured, "gallery captured the real About dialog");
  {
    Capture confirm{gallery, "PromptConfirm", "Unsaved changes: Save primary, Discard, Cancel"};
    Fl::add_timeout(0, Capture::modal, &confirm);
    editor::PromptRequest request;
    request.owner = &owner;
    request.title = "Unsaved changes";
    request.text = "This profile has unsaved changes.";
    request.buttons = {"Save", "Discard", "Cancel"};
    (void)editor::run_prompt(request);
    Fl::remove_timeout(Capture::modal, &confirm);
    expect(confirm.captured, "gallery captured the shared confirmation prompt");
    Capture input{gallery, "PromptInput", "Save profile as with its focused name input"};
    Fl::add_timeout(0, Capture::modal, &input);
    request.title = "Save profile as";
    request.text = "Save the open profile, with its modules, as a new profile named:";
    request.buttons = {"OK", "Cancel"};
    request.input = "Gallery profile (copy)";
    (void)editor::run_prompt(request);
    Fl::remove_timeout(Capture::modal, &input);
    expect(input.captured, "gallery captured the shared input prompt");
  }
  GalleryHidCapture hid_capture;
  Capture hid_binding{gallery, "HidBinding", "fixture device captured, save ready", false,
                      "Capture"};
  Fl::add_timeout(0, Capture::modal, &hid_binding);
  (void)editor::capture_hid_binding(hid_capture, appearance, &owner,
                                     [](const auto &, bool) { return std::nullopt; });
  Fl::remove_timeout(Capture::modal, &hid_binding);
  expect(hid_binding.captured, "gallery captured the real HID binding dialog");
  Capture hid_failure{gallery, "HidBindingFailure", "a refused save kept the dialog open", false,
                      "Use binding", "Capture"};
  Fl::add_timeout(0, Capture::modal, &hid_failure);
  (void)editor::capture_hid_binding(hid_capture, appearance, &owner,
                                     [](const auto &, bool) {
                                       return std::optional<std::string>{
                                           "This slot belongs to another device. Choose a "
                                           "different slot."};
                                     });
  Fl::remove_timeout(Capture::modal, &hid_failure);
  expect(hid_failure.captured, "gallery captured the real HID binding refusal");
  {
    layerc::core::GameProfile profile;
    layerc::core::CooldownDefinition cooldown;
    cooldown.id = "gallery-cooldown";
    cooldown.name = "Gallery cooldown";
    // The preview presents through CooldownEngine, which needs a valid
    // definition, like a validated profile's.
    cooldown.duration = layerc::core::Milliseconds{5000};
    profile.cooldowns.push_back(cooldown);
    // Panel item previews are still there: force motion off.
    editor::set_preview_motion_override_for_testing(false);
    Capture item_add{gallery, "PanelItemAdd", "add overlay item, live preview"};
    layerc::core::Panel add_panel;
    auto add_dialog = std::make_unique<editor::PanelItemDialog>(
        profile, std::nullopt, std::nullopt,
        [](const auto &) { return std::optional<std::string>{}; }, &owner,
        "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row", add_panel);
    Fl::add_timeout(0, Capture::modal, &item_add);
    add_dialog->show();
    while (add_dialog->shown() && !item_add.captured) Fl::wait();
    Fl::remove_timeout(Capture::modal, &item_add);
    add_dialog->hide();
    expect(item_add.captured, "gallery captured the real Add overlay item dialog");
    layerc::core::OverlayItem current;
    current.content = layerc::core::CooldownItem{"gallery-cooldown"};
    Capture item_edit{gallery, "PanelItemEdit", "edit overlay item, live preview"};
    layerc::core::Panel edit_panel;
    edit_panel.items = std::vector<layerc::core::OverlayItem>{current};
    auto edit_dialog = std::make_unique<editor::PanelItemDialog>(
        profile, std::nullopt, current,
        [](const auto &) { return std::optional<std::string>{}; }, &owner,
        "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row", edit_panel);
    Fl::add_timeout(0, Capture::modal, &item_edit);
    edit_dialog->show();
    while (edit_dialog->shown() && !item_edit.captured) Fl::wait();
    Fl::remove_timeout(Capture::modal, &item_edit);
    edit_dialog->hide();
    expect(item_edit.captured, "gallery captured the real Edit overlay item dialog");
    {
      layerc::core::AutomationVariable count;
      count.id = "count";
      count.type = layerc::core::AutomationValueType::integer;
      count.default_value = layerc::core::AutomationValue(std::int64_t{0});
      layerc::core::AutomationProfile counter_automation;
      counter_automation.variables.push_back(count);
      layerc::core::CounterItem counter_content;
      counter_content.variable = "count";
      counter_content.max = 8.0;
      counter_content.display = layerc::core::CounterDisplay::pips;
      layerc::core::OverlayItem counter_item;
      counter_item.content = counter_content;
      layerc::core::Panel counter_panel;
      counter_panel.items = std::vector<layerc::core::OverlayItem>{counter_item};
      Capture item_counter{gallery, "PanelItemCounter", "edit counter item, live preview"};
      auto counter_dialog = std::make_unique<editor::PanelItemDialog>(
          profile, counter_automation, counter_item,
          [](const auto &) { return std::optional<std::string>{}; }, &owner,
          "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row", counter_panel);
      Fl::add_timeout(0, Capture::modal, &item_counter);
      counter_dialog->show();
      while (counter_dialog->shown() && !item_counter.captured) Fl::wait();
      Fl::remove_timeout(Capture::modal, &item_counter);
      counter_dialog->hide();
      expect(item_counter.captured, "gallery captured the real Edit counter item dialog");
    }
    {
      const auto find_choice = [](Fl_Widget &root, const char *label) {
        Fl_Choice *found = nullptr;
        const std::function<void(Fl_Group &)> visit = [&](Fl_Group &group) {
          for (int i = 0; i < group.children() && !found; ++i) {
            auto *child = group.child(i);
            if (auto *choice = dynamic_cast<Fl_Choice *>(child);
                choice && choice->label() &&
                ::strcmp(label, choice->label()) == 0)
              found = choice;
            else if (auto *nested = child->as_group())
              visit(*nested);
          }
        };
        if (auto *group = root.as_group()) visit(*group);
        return found;
      };
      {
        auto cooling_dialog = std::make_unique<editor::PanelItemDialog>(
            profile, std::nullopt, current,
            [](const auto &) { return std::optional<std::string>{}; }, &owner,
            "Panel “@Gallery & Co” · card · row", edit_panel);
        Capture item_cooling{gallery, "PanelItemCooling",
                             "edit overlay item, Cooling shown"};
        Fl::add_timeout(0, Capture::modal, &item_cooling);
        cooling_dialog->show();
        if (auto *show = find_choice(*cooling_dialog, "Show")) {
          show->value(1);
          show->do_callback();
        }
        while (cooling_dialog->shown() && !item_cooling.captured) Fl::wait();
        Fl::remove_timeout(Capture::modal, &item_cooling);
        cooling_dialog->hide();
        expect(item_cooling.captured,
               "gallery captured the real Edit overlay item dialog (Cooling)");
      }
      {
        auto bright_dialog = std::make_unique<editor::PanelItemDialog>(
            profile, std::nullopt, current,
            [](const auto &) { return std::optional<std::string>{}; }, &owner,
            "Panel “@Gallery & Co” · card · row", edit_panel);
        Capture item_bright{gallery, "PanelItemBright",
                            "edit overlay item, Bright backdrop"};
        Fl::add_timeout(0, Capture::modal, &item_bright);
        bright_dialog->show();
        if (auto *backdrop = find_choice(*bright_dialog, "Backdrop")) {
          backdrop->value(1);
          backdrop->do_callback();
        }
        while (bright_dialog->shown() && !item_bright.captured) Fl::wait();
        Fl::remove_timeout(Capture::modal, &item_bright);
        bright_dialog->hide();
        expect(item_bright.captured,
               "gallery captured the real Edit overlay item dialog (Bright)");
      }
    }
    {
      // The README example's pale text on its teal fill: the dialog paints
      // the explicit panel, so the gallery profile needs no panel of its own.
      layerc::core::Panel readability_panel;
      readability_panel.style = layerc::core::PanelStyle::bar;
      readability_panel.bar.text_color = 0xF1F5F7U;
      readability_panel.bar.fill_color = 0x50BAC8U;
      readability_panel.items =
          std::vector<layerc::core::OverlayItem>{current};
      Capture item_readability{gallery, "PanelItemReadability",
                               "edit overlay item, readability lines"};
      auto readability_dialog = std::make_unique<editor::PanelItemDialog>(
          profile, std::nullopt, current,
          [](const auto &) { return std::optional<std::string>{}; }, &owner,
          "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row",
          readability_panel);
      Fl::add_timeout(0, Capture::modal, &item_readability);
      readability_dialog->show();
      while (readability_dialog->shown() && !item_readability.captured)
        Fl::wait();
      Fl::remove_timeout(Capture::modal, &item_readability);
      readability_dialog->hide();
      expect(item_readability.captured,
             "gallery captured the real Edit overlay item dialog "
             "(readability)");
    }
    layerc::core::OverlayItem indicator;
    indicator.content = layerc::core::IndicatorItem{"flag", 1.0};
    Capture item_failure{gallery, "PanelItemFailure", "a refused edit kept the dialog open", false, "&Save item"};
    layerc::core::AutomationProfile item_automation;
    layerc::core::AutomationVariable flag;
    flag.id = "flag";
    flag.type = layerc::core::AutomationValueType::boolean;
    item_automation.variables.push_back(flag);
    layerc::core::Panel failure_panel;
    failure_panel.items = std::vector<layerc::core::OverlayItem>{indicator};
    auto failure_dialog = std::make_unique<editor::PanelItemDialog>(
        profile, item_automation, indicator,
        [](const auto &) { return std::optional<std::string>{}; }, &owner,
        "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row", failure_panel);
    std::function<void(Fl_Group &)> find_flash = [&](Fl_Group &group) {
      for (int i = 0; i < group.children(); ++i) {
        auto *child = group.child(i);
        if (auto *input = dynamic_cast<Fl_Input *>(child);
            input && input->label() && std::string_view(input->label()) == "Flash Hz (0 = off)")
          input->value("9");
        if (auto *nested = child->as_group()) find_flash(*nested);
      }
    };
    find_flash(*failure_dialog);
    Fl::add_timeout(0, Capture::modal, &item_failure);
    failure_dialog->show();
    while (failure_dialog->shown() && !item_failure.captured) Fl::wait();
    Fl::remove_timeout(Capture::modal, &item_failure);
    failure_dialog->hide();
    expect(item_failure.captured, "gallery captured the real overlay item refusal");
  }
#ifndef _WIN32
  Capture options{gallery, "OptionsUnavailable", "Linux restrictions with no editable options"};
  Fl::add_timeout(0, Capture::modal, &options);
  editor::show_text_dialog(owner, "Options — LayerE", editor::options_text());
  Fl::remove_timeout(Capture::modal, &options);
  expect(options.captured, "gallery captured the Linux Options information");
#else
  {
    editor::OptionsWindow options({}, appearance, 0, {}, {}, {});
    options.show();
    if (expect(options.shown(), "gallery opened the Windows Options dialog"))
      gallery.page("Options", "production Windows options and hints with Apply initially disabled",
                   options.w(), options.h(), [&](auto &surface) { surface.draw(&options); });
    options.hide();
  }
#endif

  editor::EditorApp app;
  // The isolated preview needs a draft, not the shell's autosave/status wiring.
  app.session.set_change_listener({});
  const auto input = app.session.directory().parent_path() / "gallery.json";
  if (expect(app.session.export_json(input, 0).ok, "export a copy of the disposable gallery profile")) {
    auto review = app.session.plan_import(input);
    if (auto *plan = std::get_if<editor::ImportPlan>(&review);
        expect(plan && plan->rows.size() == 1 && plan->rows[0].collides, "gallery import has a collision")) {
      Capture imported{gallery, "ImportReview", "reviewed copy destination, original preserved", false, "&Review"};
      Fl::add_timeout(0, Capture::modal, &imported);
      const bool accepted = editor::review_profile_import(owner, app.session, *plan, nullptr);
      Fl::remove_timeout(Capture::modal, &imported);
      expect(imported.captured && !accepted, "gallery captures and cancels the real import review");
    }
  }
#ifdef _WIN32
  app.build();
  {
    const auto existing =
        std::filesystem::temp_directory_path() / "layerc-filepath-gallery.json";
    std::ofstream(existing, std::ios::binary) << "{}\n";
    const auto existing_text =
        layerc::platform::path_to_utf8(existing).value_or(std::string{});
    editor::EditorFileRequest request{app, editor::EditorFileRequest::Mode::save, "Save profile",
                                      "Save", "LayerC profile", {"json"}};
    editor::set_native_file_presenter_for_test(
        [](const auto &, const std::string &) { return std::nullopt; });
    struct AffinityProbe {
      static bool &allowed() {
        static bool value{};
        return value;
      }
      static bool set(const HWND window, const bool enabled) {
        return allowed() && layerc::platform::apply_capture_exclusion(window, enabled);
      }
      static BOOL WINAPI read(const HWND window, LPDWORD out) {
        return GetWindowDisplayAffinity(window, out);
      }
    };
    editor::WindowsWindowDecorator decorator(AffinityProbe::set, AffinityProbe::read);
    AffinityProbe::allowed() = true;
    const auto capture_page = [&](const char *name, const char *state,
                                  const editor::FilePromptView &view) {
      Fl::check();
      gallery.page(name, state, view.window.w(), view.window.h(),
                   [&](auto &surface) { surface.draw(&view.window); });
    };
    bool verified_shot{}, refused_shot{}, invalid_shot{}, replace_shot{};
    editor::set_editor_capture_exclusion(true);
    editor::set_file_prompt_observer_for_test(
        [&](const editor::FilePromptView &view, const editor::FilePromptStage stage) {
          if (stage == editor::FilePromptStage::shown_and_verified) {
            capture_page("FilePathVerified", "verified, empty path", view);
            verified_shot = true;
            view.input.value("x");
            view.primary.do_callback();
            if (view.window.shown()) view.cancel.do_callback();
          } else if (stage == editor::FilePromptStage::error) {
            capture_page("FilePathInvalid", "typed path refused inline", view);
            invalid_shot = true;
            if (view.window.shown()) view.cancel.do_callback();
          }
        });
    (void)editor::choose_editor_file(request);
    AffinityProbe::allowed() = false;
    editor::set_file_prompt_observer_for_test(
        [&](const editor::FilePromptView &view, const editor::FilePromptStage stage) {
          if (stage != editor::FilePromptStage::shown_and_verified) return;
          capture_page("FilePathRefused", "capture exclusion refused, Cancel focused", view);
          refused_shot = true;
          view.cancel.do_callback();
        });
    (void)editor::choose_editor_file(request);
    AffinityProbe::allowed() = true;
    editor::set_file_prompt_observer_for_test(
        [&](const editor::FilePromptView &view, const editor::FilePromptStage stage) {
          if (stage == editor::FilePromptStage::shown_and_verified) {
            view.input.value(existing_text.c_str());
            view.primary.do_callback();
            if (view.window.shown()) view.cancel.do_callback();
          } else if (stage == editor::FilePromptStage::confirm_replace) {
            capture_page("FilePathReplace", "existing file, Replace confirmation", view);
            replace_shot = true;
            view.primary.do_callback();
          }
        });
    (void)editor::choose_editor_file(request);
    editor::set_file_prompt_observer_for_test({});
    editor::set_native_file_presenter_for_test({});
    editor::set_editor_capture_exclusion(false);
    std::filesystem::remove(existing);
    expect(verified_shot && refused_shot && invalid_shot && replace_shot,
           "gallery captured the real file prompt states");
  }
#endif
  {
    std::vector<layerc::platform::StoredProfile> entries(3);
    entries[0].profile.name = "Weekend raids";
    entries[0].profile.id = "weekend-raids";
    entries[1].profile.name = "Farm @ home & away";
    entries[1].profile.id = "farm-away";
    entries[2].profile.name = "Long-distance tournament practice evenings";
    entries[2].profile.id = "tournament-practice";
    auto dialog = std::make_unique<editor::ExportSelectionDialog>(entries, 1, &owner);
    dialog->show(); Fl::check();
    gallery.page("ExportChecklist", "production checklist, selected profile checked and literal '@' and '&' names",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    for (auto *profile : dialog->profiles) profile->value(0);
    if (auto *export_button = Capture::button(*dialog, "&Export")) export_button->do_callback();
    expect(dialog->shown(), "gallery export refusal keeps the production dialog open");
    gallery.page("ExportChecklistRefusal", "empty selection refused in place with its reason",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    dialog->hide();
  }
  {
    app.session.new_profile();
    auto dialog = std::make_unique<editor::CooldownGroupsDialog>(app.session, &owner);
    dialog->show(); Fl::check();
    gallery.page("CooldownGroups", "production groups dialog as opened",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    if (auto *add_button = Capture::button(*dialog, "&Add group")) add_button->do_callback();
    dialog->mode->value(1); dialog->mode->do_callback();
    dialog->name->value("Gallery pool");
    gallery.page("CooldownGroupsSharedPool", "shared pool fields enabled with the subtext hint",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    dialog->duration->value("nan");
    if (auto *save_button = Capture::button(*dialog, "&Save groups")) save_button->do_callback();
    expect(dialog->shown(), "gallery groups refusal keeps the production dialog open");
    gallery.page("CooldownGroupsRefusal", "invalid seconds refused in place with its field focused",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    dialog->hide();
  }
  {
    struct BindingCapture {
      const Gallery &gallery;
      bool captured{};
      static void drive(void *data) {
        auto &self = *static_cast<BindingCapture *>(data);
        auto *dialog = Fl::modal();
        if (!dialog) return;
        const auto shot = [&](const char *name, const char *state) {
          self.gallery.page(name, state, dialog->w(), dialog->h(),
                            [&](auto &surface) { surface.draw(dialog); });
        };
        shot("BindingCapture", "initial capture instruction with the mouse area ready");
        editor::binding_capture_record_gallery_key(*dialog);
        Fl::check();
        shot("BindingCaptureCaptured", "captured chord enables Use chord");
        editor::binding_capture_refuse_gallery_pointer(*dialog);
        Fl::check();
        expect(dialog->shown(), "gallery binding refusal keeps the production dialog open");
        shot("BindingCaptureRefusal", "uncodable pointer button refused in place with its reason");
        self.captured = true;
        dialog->hide();
      }
    } driver{gallery};
    Fl::add_timeout(0, BindingCapture::drive, &driver);
    (void)editor::capture_focused_binding(&owner);
    Fl::remove_timeout(BindingCapture::drive, &driver);
    expect(driver.captured, "gallery captured the real binding capture dialog");
  }
  {
    auto find_window = [] {
      for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
        if (window->label() != nullptr &&
            std::string_view(window->label()) == "Detected tasks \u2014 LayerE")
          return window;
      return static_cast<Fl_Window *>(nullptr);
    };
    auto find_rows = [](auto &&self, Fl_Group &group) -> Fl_Hold_Browser * {
      for (int index = 0; index < group.children(); ++index) {
        auto *child = group.child(index);
        if (auto *rows = dynamic_cast<Fl_Hold_Browser *>(child)) return rows;
        if (auto *nested = child->as_group())
          if (auto *rows = self(self, *nested)) return rows;
      }
      return nullptr;
    };
    {
      editor::TasksWindow::Actions actions;
      actions.scan = [](std::string &) {
        editor::TaskCandidate game;
        game.window = 101; game.title = "Fixture game";
        game.executable_name = "fixture.exe"; game.executable_path = "/opt/games/fixture.exe";
        game.pid = 4242; game.width = 1920; game.height = 1080; game.active = true;
        auto storm = game;
        storm.window = 102; storm.title = "@b storm\ttab";
        storm.executable_name = "storm"; storm.pid = 4243; storm.active = false;
        return std::vector{game, storm};
      };
      auto tasks = std::make_unique<editor::TasksWindow>(std::move(actions));
      tasks->show();
      Fl::check();
      if (auto *window = find_window()) {
        if (auto *rows = find_rows(find_rows, *window)) { rows->value(1); rows->do_callback(); }
        Fl::check();
        gallery.page("DetectedTasks", "production chooser with scanned windows and the selected detail",
                     window->w(), window->h(), [&](auto &surface) { surface.draw(window); });
        if (auto *rows = find_rows(find_rows, *window)) rows->deselect();
        if (auto *calibrate = Capture::button(*window, "&Calibrate...")) calibrate->do_callback();
        Fl::check();
        expect(window->shown(), "gallery tasks refusal keeps the production chooser open");
        gallery.page("DetectedTasksRefusal", "acting with no selection refused under the failure mark",
                     window->w(), window->h(), [&](auto &surface) { surface.draw(window); });
      }
      tasks->hide();
    }
    {
      editor::TasksWindow::Actions actions;
      actions.scan = [](std::string &) { return std::vector<editor::TaskCandidate>{}; };
      auto tasks = std::make_unique<editor::TasksWindow>(std::move(actions));
      tasks->show();
      Fl::check();
      if (auto *window = find_window())
        gallery.page("DetectedTasksEmpty", "no eligible windows detected",
                     window->w(), window->h(), [&](auto &surface) { surface.draw(window); });
      tasks->hide();
    }
  }
#ifndef _WIN32
  {
    struct CalibrationCapture {
      const Gallery &gallery;
      bool captured{};
      static void drive(void *data) {
        auto &self = *static_cast<CalibrationCapture *>(data);
        auto *dialog = Fl::modal();
        if (!dialog) return;
        const auto shot = [&](const char *name, const char *state) {
          self.gallery.page(name, state, dialog->w(), dialog->h(),
                            [&](auto &surface) { surface.draw(dialog); });
        };
        shot("VisualCalibration", "production calibration dialog as opened, no capture session");
        if (auto *apply = Capture::button(*dialog, "&Apply calibration")) apply->do_callback();
        Fl::check();
        expect(dialog->shown(), "gallery calibration refusal keeps the production dialog open");
        shot("VisualCalibrationRefusal", "unsampled Apply refused in place under the failure mark");
        self.captured = true;
        dialog->hide();
      }
    } driver{gallery};
    const auto &profile = app.session.document().profile();
    auto seed = editor::CalibrationModel::open(profile, profile.cooldowns.front().id, std::nullopt);
    if (expect(seed.has_value(), "gallery calibration has a selected cooldown")) {
      Fl::add_timeout(0, CalibrationCapture::drive, &driver);
      (void)editor::run_x11_calibration({}, std::move(*seed),
                                        [](const auto &) { return std::string("Not used"); }, {}, &owner);
      Fl::remove_timeout(CalibrationCapture::drive, &driver);
      expect(driver.captured, "gallery captured the real visual calibration dialog");
    }
  }
#endif
  app.session.new_profile();
  const int w = kit::scaled(320), h = kit::scaled(120);
  owner.begin();
  editor::PanelPreview preview(0, 0, w, h, app);
  owner.end();
  gallery.page("OverlayPreview", "default draft panel", w, h, [&](auto &surface) { surface.draw(&preview); });
}
} // namespace layerc::test::gallery
