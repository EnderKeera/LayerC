#include "linux_editor_visual_fixture.hpp"
#include "a11y/fltk_semantics.hpp"
#include "editor_popup.hpp"
#include "layerc/core/version.hpp"

// Native sampling dialog on Windows: layerc_windows_fltk_calibration_tests.
#ifndef _WIN32
void linux_editor_calibration_layout_contracts() {
  layerc::test::ScopedEnvironment backend("FLTK_BACKEND", std::filesystem::path("x11"));
  layerc::test::require_editor_window();
  auto profile = editor::make_new_profile();
  auto seed = editor::CalibrationModel::open(profile, profile.cooldowns.front().id, std::nullopt);
  if (!expect(seed.has_value(), "the layout contract seeds from the selected cooldown")) return;
  const core::NormalizedRegion region{1.0 / 13.0, 2.0 / 13.0, 10.0 / 13.0, 9.0 / 13.0};

  bool inspected{};
  ModalAction action([&](Fl_Window &modal) {
    auto *x = dynamic_cast<Fl_Input *>(control(modal, "Region X (0–1)"));
    auto *y = dynamic_cast<Fl_Input *>(control(modal, "Region Y (0–1)"));
    auto *width = dynamic_cast<Fl_Input *>(control(modal, "Region width"));
    auto *height = dynamic_cast<Fl_Input *>(control(modal, "Region height"));
    auto *preview =
        dynamic_cast<editor::CalibrationPreview *>(control(modal, "Calibration preview"));
    if (!x || !y || !width || !height || !preview || !preview->selected) {
      expect(false, "the calibration modal owns the four region fields and the preview");
      modal.hide();
      return;
    }
    preview->selected(region);
    expect(std::string(x->value()) == editor::format_decimal(region.x) &&
               std::string(y->value()) == editor::format_decimal(region.y) &&
               std::string(width->value()) == editor::format_decimal(region.width) &&
               std::string(height->value()) == editor::format_decimal(region.height),
           "each region field keeps the exact full-precision decimal string");
    for (Fl_Input *field : {x, y, width, height}) {
      fl_font(field->textfont(), field->textsize());
      expect(fl_width(field->value()) + 12 <= field->w(),
             "a full-precision region value fits its field without clipping");
    }
    for (const char *label : {"Sample selection color", "Capture reference",
                              "Import PNG reference...", "Clear references"}) {
      auto *button = dynamic_cast<Fl_Button *>(control(modal, label));
      if (!button) {
        expect(false, "each calibration action keeps its exact label");
        modal.hide();
        return;
      }
      int label_width = 0, label_height = 0;
      button->measure_label(label_width, label_height);
      expect(label_width + 12 <= button->w(), "each calibration action label fits its button");
    }
    auto *references = dynamic_cast<Fl_Output *>(control(modal, "Template references"));
    auto *import = dynamic_cast<Fl_Button *>(control(modal, "Import PNG reference..."));
    auto *clear = dynamic_cast<Fl_Button *>(control(modal, "Clear references"));
    if (!references || !import || !clear) {
      expect(false, "the calibration modal owns the references output and its neighbours");
      modal.hide();
      return;
    }
    int references_label_width = 0, references_label = 0;
    references->measure_label(references_label_width, references_label);
    expect(references->y() - references_label >=
               std::max(import->y() + import->h(), clear->y() + clear->h()) + 4,
           "the references label owns a row clear of the action buttons");
    auto *outcome =
        dynamic_cast<Fl_Multiline_Output *>(control(modal, "Capture / live match status"));
    auto *semantics = dynamic_cast<Fl_Multiline_Output *>(control(modal, "Calibration semantics"));
    auto *tool = control(modal, "Preview tool");
    auto *notice = control(modal, "I acknowledge passive capture of the selected game window");
    auto *timeout = control(modal, "Input timeout (50–5000 ms)");
    auto *unavailable = control(modal, "Capture unavailable");
    if (!outcome || !semantics || !tool || !notice || !timeout || !unavailable) {
      expect(false, "the calibration modal owns the wrapped outputs and spacing controls");
      modal.hide();
      return;
    }
    expect(outcome->wrap() != 0 && semantics->wrap() != 0,
           "calibration status outputs wrap their text");
    int tool_label_width = 0, tool_label = 0;
    tool->measure_label(tool_label_width, tool_label);
    expect(tool->y() - tool_label >= notice->y() + notice->h(),
           "the preview-tool label clears the acknowledgement row");
    int semantics_label_width = 0, semantics_label = 0;
    semantics->measure_label(semantics_label_width, semantics_label);
    expect(semantics->y() - semantics_label >=
               std::max(timeout->y() + timeout->h(), unavailable->y() + unavailable->h()) + 4,
           "the semantics label clears the timeout row");
    int region_label_width = 0, width_label = 0, height_label = 0;
    width->measure_label(region_label_width, width_label);
    // measure_label treats the incoming width as a wrap limit; measure each
    // label unwrapped so the reported height is the real one-line label.
    region_label_width = 0;
    height->measure_label(region_label_width, height_label);
    const int previous_row = std::max(x->y() + x->h(), y->y() + y->h());
    expect(width->y() - width_label >= previous_row + 4 &&
               height->y() - height_label >= previous_row + 4,
           "the region width/height row keeps its labels clear of the row above");
    modal.size(640, 480);
    modal.redraw();
    Fl::check();
    Fl_Scroll *scroll = nullptr;
    for (int index = 0; index < modal.children(); ++index)
      if (auto *candidate = dynamic_cast<Fl_Scroll *>(modal.child(index))) scroll = candidate;
    if (!scroll) {
      expect(false, "the calibration body is a scroll group");
      modal.hide();
      return;
    }
    expect(scroll->scrollbar.visible() || modal.h() > 480,
           "a 640x480 request either scrolls or keeps the whole form at its natural height");
    const auto move_axis = [](Fl_Scrollbar &bar, bool far_edge) {
      bar.value(far_edge ? bar.maximum() : bar.minimum());
      bar.do_callback();
      Fl::check();
    };
    move_axis(scroll->hscrollbar, true);
    move_axis(scroll->scrollbar, true);
    move_axis(scroll->hscrollbar, false);
    move_axis(scroll->scrollbar, false);
    expect(scroll->hscrollbar.minimum() == 0 && scroll->scrollbar.minimum() == 0,
           "scrolling back reaches the complete canvas origin, not the first widget");
    auto *target = control(modal, "Calibration target window");
    auto *predicate = control(modal, "Calibration predicate");
    if (!target || !predicate) {
      expect(false, "both first-row calibration controls remain present");
      modal.hide();
      return;
    }
    for (Fl_Widget *field : {target, predicate}) {
      int label_width = 0, label_height = 0;
      field->measure_label(label_width, label_height);
      expect(field->y() - label_height >= 4,
             "returning to the top preserves the complete first-row label");
    }
    expect(target->x() >= 4, "returning to the left preserves the form margin");
    move_axis(scroll->hscrollbar, true);
    move_axis(scroll->scrollbar, true);
    for (const char *label : {"&Apply calibration", "&Cancel"}) {
      auto *button = control(modal, label);
      if (!button) {
        expect(false, "both calibration completion controls remain present");
        modal.hide();
        return;
      }
      expect(button->visible_r() && button->x() >= 0 && button->x() + button->w() <= modal.w() &&
                 button->y() >= 0 && button->y() + button->h() <= modal.h(),
             "the fixed footer keeps Apply and Cancel visible at the far scroll edge");
    }
    inspected = true;
    modal.hide();
  });
  const editor::CalibrationAccept accept =
      [](const editor::CalibrationDraft &) -> editor::CalibrationAcceptance {
    return std::string("unexpected apply");
  };
  const auto result = editor::run_x11_calibration({}, std::move(*seed), accept);
  expect(action.delivered() && inspected && !result,
         "the inspected calibration modal is dismissed without a draft");
}
#endif

void linux_editor_fixed_painters_in_real_tree() {
  using namespace layerc::editor;
  PrivateStore store;
  EditorApp app;
  app.build();
  auto &window = EditorAppTestAccess::window(app);
  auto *profiles = EditorAppTestAccess::profiles(app);
  auto *cooldowns = EditorAppTestAccess::cooldowns(app);
  auto *preview = EditorAppTestAccess::preview(app);
  auto *reason = EditorAppTestAccess::remove_cooldown_reason(app);
  const auto contract = [](EditorRole role, FixedInk ink, PaintedPurpose purpose,
                           bool dimmed = false) {
    return PaintedTextPair{role, TextInk::role_text, {role}, ink, purpose, dimmed};
  };
  const auto reason_pair =
      contract(EditorRole::window, FixedInk::subtext, PaintedPurpose::disabled_reason);
  const auto tree_contract = [&] {
    const auto pairs = painted_text_pairs(window, profiles, preview, true);
    std::vector<PaintedTextPair> expected{
        reason_pair,
        contract(EditorRole::window, FixedInk::secondary, PaintedPurpose::visual_state),
        contract(EditorRole::window, FixedInk::subtext, PaintedPurpose::visual_hint)};
    for (const auto role : {EditorRole::sidebar, EditorRole::list})
      for (const bool dimmed : {false, true}) {
        expected.push_back(
            contract(role, FixedInk::secondary, PaintedPurpose::empty_list_title, dimmed));
        expected.push_back(
            contract(role, FixedInk::subtext, PaintedPurpose::empty_list_hint, dimmed));
      }
    std::vector<PaintedTextPair> fixed;
    std::copy_if(pairs.begin(), pairs.end(), std::back_inserter(fixed),
                 [](const auto &pair) { return pair.fixed.has_value(); });
    expect(std::is_permutation(fixed.begin(), fixed.end(), expected.begin(), expected.end()),
           "the real tree collects both named empty inks and both variants, the reason and the "
           "visual trigger's text");
    return pairs;
  };
  expect(profiles->size() > 0 && cooldowns->size() > 0 && !cooldowns->visible_r() &&
             reason->label() && *reason->label(),
         "finding painters does not depend on an empty browser or a visible tab");
  const auto painted = tree_contract();
  const auto on_window = measured_role_contrasts({}, SystemRoleColors{}, painted,
                                                 {EditorRole::window, &RoleOverride::fill});
  for (const auto purpose : {PaintedPurpose::visual_state, PaintedPurpose::visual_hint})
    expect(std::any_of(on_window.begin(), on_window.end(),
                       [&](const auto &check) {
                         return check.purpose == purpose && check.ground == EditorRole::window;
                       }),
           "the visual trigger's state and hint are measured on the Window fill");
  const auto count_disabled = [&](EditorRole role, PaintedSurface ground) {
    return std::count(painted.begin(), painted.end(),
                      PaintedTextPair{role, TextInk::disabled, ground});
  };
  expect(count_disabled(EditorRole::label, {EditorRole::window}) == 1 &&
             count_disabled(EditorRole::button, {EditorRole::button}) == 1 &&
             count_disabled(EditorRole::checkbox, {EditorRole::window}) == 1,
         "the main tree collects deduplicated disabled Labels, Buttons and Check boxes on their "
         "surfaces");
  expect(count_disabled(EditorRole::edit, {EditorRole::window}) == 1 &&
             count_disabled(EditorRole::edit, {EditorRole::edit, true}) == 1 &&
             count_disabled(EditorRole::edit, {EditorRole::status, true}) == 1,
         "the main tree collects disabled choices on Window and disabled field values on their own "
         "fills");
  expect(std::none_of(painted.begin(), painted.end(),
                      [](const auto &pair) {
                        return pair.ink == TextInk::disabled &&
                               pair.ground.part == SurfacePart::selection;
                      }),
         "tab selection grounds do not contribute disabled pairs");
  expect(painted_text_pairs(*reason, nullptr, nullptr, true) == std::vector{reason_pair},
         "a labelled reason contributes its fixed ink only, not a generic Labels pair");
  const PaintedTextPair caption{EditorRole::label, TextInk::role_text, {EditorRole::window}};
  auto *panels = EditorAppTestAccess::panels(app);
  for (const auto &[browser, captioned] :
       {std::pair<Fl_Widget *, bool>{panels, true}, std::pair<Fl_Widget *, bool>{profiles, false},
        std::pair<Fl_Widget *, bool>{cooldowns, false}}) {
    const auto own = painted_text_pairs(*browser, profiles, preview, true);
    expect(browser->label() && *browser->label() &&
               (std::find(own.begin(), own.end(), caption) != own.end()) == captioned,
           "only a browser without a section heading paints its own caption, on the ground beneath "
           "it");
  }

  app.session.close_document();
  app.refresh();
  profiles->clear();
  expect(cooldowns->size() == 0 && profiles->size() == 0, "both browser roles are empty");
  reason->label("");
  expect(!reason->visible() &&
             painted_text_pairs(*reason, nullptr, nullptr, true) == std::vector{reason_pair},
         "a hidden reason with an empty label still contributes its declaration");
  EditorAppearance copper;
  auto &parts = copper.overrides[static_cast<std::size_t>(EditorRole::sidebar)];
  parts.fill = 0x444444;
  parts.disabled = 0xABABAB;
  const auto failure = first_role_contrast_failure(copper, SystemRoleColors{}, tree_contract());
  expect(failure && failure->purpose == PaintedPurpose::empty_list_hint &&
             failure->ground == EditorRole::sidebar && !failure->dimmed,
         "the contrast model finds the sidebar hint refusal from pairs collected in the real tree");

  OptionsWindow options({}, {}, 1000, {}, {}, {});
  std::vector<PaintedTextPair> pinned;
  for (const auto &text : options_painted_text) {
    pinned.push_back(contract(EditorRole::window, text.ink, text.purpose));
    expect(text.ground == PaintedGround::beneath && !text.dimmed_variant,
           "Options declares only fixed, active text on the ground beneath it");
  }
  auto options_pairs = painted_text_pairs(options, nullptr, nullptr, true);
  std::erase_if(options_pairs, [](const auto &pair) { return !pair.fixed; });
  expect(options_pairs == pinned, "the real Options window and its pinned fixed pairs agree");
  int sources{};
  visit(options, [&](Fl_Widget &widget) {
    if (dynamic_cast<PaintedTextSource *>(&widget)) {
      ++sources;
      expect(painted_text_pairs(widget, nullptr, nullptr, true) == pinned,
             "an Options hint contributes no generic Labels pair");
    }
  });
  expect(sources > 0, "Options contains real hint painters");
}

void linux_editor_fixed_ink_appearance_dialog() {
#ifdef _WIN32
  const struct ContrastOverride {
    ~ContrastOverride() { layerc::platform::set_native_high_contrast_override(std::nullopt); }
  } reset;
  layerc::platform::set_native_high_contrast_override(false);
#else
  if (editor::platform_contrast_palette()) {
    std::cout << "Not applicable: a desktop contrast theme sets the overrides aside\n";
    return;
  }
#endif
  using namespace layerc::editor;
  layerc::test::EditorTestEnvironment store("layerc-editor-fixed-ink",
                                            layerc::test::EditorTestScope::widget,
                                            "fixture control namespace is private");
  EditorApp app;
  app.build();
  auto &window = EditorAppTestAccess::window(app);
  auto *profiles = EditorAppTestAccess::profiles(app);
  auto *preview = EditorAppTestAccess::preview(app);
  window.show();
  Fl::check();
  EditorAppearance copper;
  // An empty store opens a draft, which has a row; the hint needs no rows.
  app.session.close_document();
  app.refresh();
  expect(profiles->size() == 0, "the private Copper Profiles list is empty without a draft");
  constexpr auto sidebar = static_cast<int>(EditorRole::sidebar);
  copper.overrides[sidebar].disabled = 0xABABAB;
  const std::string refusal =
      "Profile list: empty-list hint contrast is " +
      contrast_ratio_label(rgb_contrast_ratio(editor_tokens(copper).subtext, 0x444444)) +
      " on the fill; at least 4.5:1 is required.";
  ModalAction drive([&](Fl_Window &modal) {
    auto *role = dynamic_cast<editor::kit::ListBrowser *>(control(modal, "Control &role"));
    auto *fill = dynamic_cast<Fl_Input *>(control(modal, "Role fill"));
    auto *text = dynamic_cast<Fl_Input *>(control(modal, "Role text"));
    auto *apply = control(modal, "OK");
    Fl_Widget *status = status_line_widget(modal);
    auto *mark = status_mark(modal);
    if (!expect(role && fill && text && apply && status && mark,
                "Appearance owns its fields and warning line")) {
      modal.hide();
      return;
    }
    expect(mark->y() == status->y() && mark->h() == status->h() &&
               status->x() + status->w() == modal.w() - mark->x(),
           "the warning line shares its mark's row between equal margins");
    fl_font(status->labelfont(), FL_NORMAL_SIZE);
    for (std::size_t i = 0; i < editor_role_count; ++i) {
      const auto ground = static_cast<EditorRole>(i);
      for (const auto purpose : {PaintedPurpose::empty_list_title, PaintedPurpose::empty_list_hint,
                                 PaintedPurpose::disabled_reason, PaintedPurpose::options_hint})
        for (const bool dimmed : {false, true}) {
          const auto message =
              role_contrast_failure_text({ground, ContrastPairKind::text_fill, 4.499, ground,
                                          SurfacePart::fill, false, purpose, dimmed});
          int width = status->w(), height = 0;
          fl_measure(message.c_str(), width, height, 0);
          expect(width <= status->w() && height <= status->h(),
                 "the generated refusal fits: " + message);
        }
    }

    role->value(sidebar + 1);
    role->do_callback();
    text->value("#FFFFFF");
    text->do_callback();
    fill->value("#444444");
    fill->do_callback();
    expect(status->label() && refusal == status->label() &&
               accessibility::accessible_description(*fill) == refusal &&
               accessibility::accessible_description(*text) == refusal,
           "the live warning and field descriptions use the exact fixed-ink refusal");
    role->value(static_cast<int>(EditorRole::window) + 1);
    role->do_callback();
    apply->do_callback();
    const bool still_open = modal.shown();
    expect(
        still_open && role->value() == sidebar + 1 && Fl::focus() == fill && status->label() &&
            refusal == status->label(),
        "Apply refuses and focuses Profile list Fill even with an explicit passing Text override");
    if (!still_open) return;
    fill->value("#171717");
    fill->do_callback();
    expect((!status->label() || !*status->label()) &&
               accessibility::accessible_description(*fill).empty(),
           "repairing the fill clears the warning and its accessible description");
    apply->do_callback();
    if (modal.shown()) modal.hide();
  });
  const auto result = edit_editor_appearance(copper, window, profiles, preview);
  expect(drive.delivered() && result && result->overrides[sidebar].fill == 0x171717 &&
             result->overrides[sidebar].text == 0xFFFFFF,
         "repaired Copper draft applies with the Text override intact");
  apply_editor_appearance(copper, window, profiles, preview);
  window.hide();
}

void linux_editor_main_window_text_and_tab_labels() {
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  editor::EditorAppTestAccess::window(app).show();
  Fl::check();
  expect(app.session.has_document(), "the private store opens its only profile");
  // Check startup geometry before navigating to lower groups scrolls the viewport.
  auto *content = editor::EditorAppTestAccess::content(app);
  auto *first_page = editor::EditorAppTestAccess::profile_tab(app);
  expect(first_page && first_page->visible() && first_page->x() >= content->x() &&
             first_page->y() >= content->y() &&
             first_page->x() + first_page->w() <= content->x() + content->w(),
         "the first page group lies inside the content");
  for (const auto command :
       {editor::EditorCommand::profile_page, editor::EditorCommand::cooldown_page,
        editor::EditorCommand::binding_page, editor::EditorCommand::panel_page,
        editor::EditorCommand::automation, editor::EditorCommand::visual_page}) {
    app.command(command);
    Fl::check();
  }
  int outputs = 0;
  std::set<std::string> wrapped_labels, strip_labels;
  const auto count_output = [&](Fl_Widget &widget) {
    auto *output = dynamic_cast<Fl_Multiline_Output *>(&widget);
    if (!output) return;
    ++outputs;
    if (dynamic_cast<editor::StripStatus *>(output)) {
      strip_labels.insert(output->label());
      return;
    }
    if (!expect(output->wrap() != 0, "every multiline output wraps its text")) return;
    if (const auto name = editor::accessibility::accessible_name(*output))
      wrapped_labels.insert(*name);
    else if (output->label())
      wrapped_labels.insert(output->label());
  };
  visit(editor::EditorAppTestAccess::window(app), count_output);
  // Tools > Automation... hosts its outputs in its own tool window.
  if (auto *automation = editor::EditorAppTestAccess::automation(app)->group())
    visit(*automation, count_output);
  expect(outputs >= 7, "the main window owns its multiline outputs");
  const auto *id = editor::EditorAppTestAccess::profile_id(app);
  expect(id && id->input_type() == FL_NORMAL_INPUT &&
             (id->readonly() != 0) != editor::windows_editor_keys,
         "the Profile ID is one line like its neighbours, and read-only on Linux");
  for (const char *label :
       {"Preservation / module faults", "Visual assignment", "Visual availability / preservation"})
    expect(wrapped_labels.count(label) == 1, "the named multiline output is present and wrapped");
  expect(strip_labels ==
             std::set<std::string>{"Save / reload outcome", "LayerD status and capability faults"},
         "the status strip holds its two one-line reports");
  for (int index = 0; index < content->children(); ++index) {
    auto *page = content->child(index)->as_group();
    if (!page) continue;
    visit(*page, [&](Fl_Widget &widget) {
      if (!widget.visible_r()) return;
      if (widget.label() == nullptr || *widget.label() == '\0') return;
      if ((widget.align() & FL_ALIGN_TOP) == 0 || (widget.align() & FL_ALIGN_INSIDE) != 0) return;
      int label_width = 0, label_height = 0;
      widget.measure_label(label_width, label_height);
      if (!expect(widget.y() - label_height >= page->y(),
                  "a page label is not hidden above its page group"))
        std::cerr << "page label offender: \"" << widget.label() << "\" y " << widget.y()
                  << " label height " << label_height << "\n";
    });
  }
  editor::EditorAppTestAccess::window(app).hide();
}

void linux_editor_text_views_fit_content() {
  layerc::test::ScopedEnvironment backend("FLTK_BACKEND", std::filesystem::path("x11"));
  layerc::test::require_editor_window();
  editor::install_editor_style();
  Fl_Double_Window owner(560, 400);
  owner.end();
  owner.show();
  Fl::check();
  const auto verify_fit = [&](const std::string &value, bool full_text_fits) {
    ModalAction verify([&](Fl_Window &window) {
      auto *text = dynamic_cast<Fl_Multiline_Output *>(control(window, "Text fixture"));
      auto *close = control(window, "Close");
      if (expect(text && close && text->readonly() && value == text->value(),
                 "the modal retains the whole selectable read-only value")) {
        fl_font(text->textfont(), text->textsize());
        int width = text->w() - Fl::box_dw(text->box()) - 2, height = 0;
        fl_measure(value.c_str(), width, height, 0);
        expect((height + Fl::box_dh(text->box()) <= text->h()) == full_text_fits,
               "the fitted text shows the whole wrapped value when the work area allows it");
        expect(close->y() >= text->y() + text->h() && close->y() + close->h() <= window.h(),
               "Close stays reachable below the text, including with overflow");
        int area_x = 0, area_y = 0, area_w = 0, area_h = 0;
        Fl::screen_work_area(area_x, area_y, area_w, area_h, window.screen_num());
        expect(window.decorated_w() <= area_w && window.decorated_h() <= area_h,
               "the fitted window including decorations stays inside the work area");
        text->take_focus();
        text->insert_position(text->size());
        expect(text->insert_position() == text->size(),
               "read-only overflow permits caret navigation to the end");
      }
      if (close)
        close->do_callback();
      else
        window.hide();
    });
    editor::show_text_dialog(owner, "Text fixture", value);
    expect(verify.delivered(), "the production text dialog was inspected");
  };
  const std::string paragraph =
      "The editor shows the complete text even when words wrap onto another line. ";
  std::string normal;
  for (int i = 0; i < 8; ++i) normal += paragraph;
  verify_fit(normal, true);
  std::string overflow;
  for (int i = 0; i < 180; ++i) overflow += paragraph + '\n';
  verify_fit(overflow, false);
  owner.hide();
}

void linux_editor_empty_automation_simulator_ready() {
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  editor::EditorAppTestAccess::window(app).show();
  Fl::check();
  expect(app.session.has_document(), "the private store opens its only profile");
  app.command(editor::EditorCommand::automation);
  Fl::check();
  const std::string status = editor::EditorAppTestAccess::status(app)->value();
  if (!expect(status.find("Simulator unavailable") == std::string::npos,
              "an empty automation module still resets the simulator"))
    std::cerr << "status: " << status << "\n";
  auto *json = dynamic_cast<Fl_Multiline_Input *>(
      control(*editor::EditorAppTestAccess::automation(app)->group(), "Advanced automation JSON"));
  expect(json != nullptr, "the automation page owns the JSON editor");
  if (json) {
    const std::string value = json->value();
    expect(value.find("\"profileId\": \"" + app.session.document().profile().id + "\"") !=
               std::string::npos,
           "the empty-module template names the base profile");
  }
  auto *state = dynamic_cast<Fl_Multiline_Output *>(
      control(*editor::EditorAppTestAccess::automation(app)->group(), "Simulator state"));
  expect(state != nullptr && std::string(state->value()).starts_with("Events: 0/1"),
         "a fresh profile simulator keeps its single starter root");
  expect(!app.session.document().automation(),
         "opening the page does not invent an automation module");
  expect(!app.session.document().dirty(), "opening the automation page leaves the document clean");
  editor::EditorAppTestAccess::window(app).hide();
}

void save_as_shortcut_saves_separate_named_profile() {
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  app.main_window()->show();
  if (!expect(app.session.has_document(), "the starting profile is open")) return;
  const auto original = app.session.document().profile();
  const auto path = app.session.document().path();
  const auto bytes = layerc::test::read_file(path);
  ModalAction answer([](Fl_Window &modal) {
    Fl_Input *input = nullptr;
    visit(modal, [&](Fl_Widget &widget) {
      if (!input && widget.visible_r()) input = dynamic_cast<Fl_Input *>(&widget);
    });
    auto *ok = control(modal, "OK");
    if (!expect(input && ok && modal.label() &&
                    std::string_view(modal.label()) == "Save profile as",
                "Save As opens its name prompt")) {
      modal.hide();
      return;
    }
    input->value("Saved copy");
    ok->do_callback();
  });
  expect(editor::EditorAppTestAccess::menus(app)->shortcut('s', FL_CTRL | FL_SHIFT) &&
             answer.delivered(),
         "Ctrl+Shift+S invokes the actual Save As prompt");
  const auto &copy = app.session.document();
  expect(!app.session.is_draft() && !copy.dirty() && copy.path() != path &&
             copy.profile().id != original.id && copy.profile().name == "Saved copy" &&
             copy.profile().cooldowns == original.cooldowns &&
             layerc::test::read_file(copy.path()).value_or("").find("Saved copy") !=
                 std::string::npos,
         "the copy has a separate identity and saved file with the chosen name");
  expect(bytes.has_value() && layerc::test::read_file(path) == bytes,
         "Save As does not overwrite the original");
}

void duplicate_cooldown_menu_context_and_shortcut() {
  PrivateStore store;
  auto fixture = editor::make_new_profile();
  fixture.game.executable_name = "fixture.exe";
  // Every timing field differs from the defaults of a new cooldown.
  auto &timing = fixture.cooldowns.front();
  timing.duration = core::Milliseconds(7'250);
  timing.active_duration = core::Milliseconds(1'500);
  timing.max_charges = 3;
  timing.retrigger = core::RetriggerPolicy::restart;
  timing.recovery = core::RecoveryMode::parallel;
  if (!expect(platform::write_profile_file(platform::profile_directory() / "fixture.json",
                                           core::serialize_profile_json(fixture))
                  .ok(),
              "store a cooldown with distinct timing fields"))
    return;
  editor::EditorApp app;
  app.build();
  app.main_window()->show();
  if (!expect(app.session.has_document(), "the starting profile is open")) return;
  app.command(editor::EditorCommand::cooldown_page);
  const auto original = app.session.document().profile();
  if (!expect(original.cooldowns == fixture.cooldowns, "the distinct timing fields load")) return;
  const auto path = app.session.document().path();
  auto *menus = editor::EditorAppTestAccess::menus(app);
  auto &bar = menus->bar();
  Fl_Menu_Button context(0, 0, 0, 0);
  menus->configure_context(context, editor::EditorMenuContext::cooldowns, true);
  const auto *item = bar.find_item("&Edit/Duplicate &cooldown");
  const auto *profile_item = bar.find_item("&File/&Duplicate profile");
  const auto *context_item = context.find_item("Dupli&cate");
  if (!expect(item && item->active() && profile_item && context_item && context_item->active(),
              "the menu bar and cooldown context offer their correct commands"))
    return;
  const int key = FL_CTRL | 'd';
  const int cooldown_key = editor::windows_editor_keys ? key : 0;
  expect(item->shortcut() == cooldown_key && context_item->shortcut() == cooldown_key &&
             profile_item->shortcut() == (editor::windows_editor_keys ? 0 : key),
         "menus advertise the same platform-specific Ctrl+D assignment");
  const auto verify_duplicate = [&] {
    const auto &profile = app.session.document().profile();
    if (expect(
            profile.id == original.id && app.session.document().path() == path &&
                !app.session.is_draft() &&
                profile.cooldowns.size() == original.cooldowns.size() + 1 &&
                profile.bindings.size() == original.bindings.size() + 1 &&
                std::ranges::equal(original.bindings,
                                   std::span(profile.bindings).first(original.bindings.size())) &&
                profile.bindings.back().cooldown_id == profile.cooldowns.back().id &&
                std::ranges::none_of(original.bindings,
                                     [&](const auto &binding) {
                                       return binding.chord == profile.bindings.back().chord;
                                     }) &&
                app.session.can_undo(),
            "duplication adds a cooldown with an unused key, in the same document")) {
      const auto &copy = profile.cooldowns.back();
      const auto &source = original.cooldowns.front();
      expect(copy.id != source.id && copy.name == source.name + " copy",
             "the selected cooldown is copied under its own identity");
      expect(copy.duration == source.duration && copy.active_duration == source.active_duration &&
                 copy.max_charges == source.max_charges && copy.retrigger == source.retrigger &&
                 copy.recovery == source.recovery,
             "the copy keeps the duration, active duration, charges, retrigger and recovery");
    }
    app.command(editor::EditorCommand::undo);
    expect(app.session.document().profile() == original && !app.session.can_undo(),
           "one Undo removes the copy with no extra edit");
  };
  const auto bar_action = *item;
  const auto context_action = *context_item;
  bar_action.do_callback(&bar);
  verify_duplicate();
  context_action.do_callback(&context);
  verify_duplicate();
  expect(menus->shortcut('d', FL_CTRL), "Ctrl+D is handled by the command registry");
  if constexpr (editor::windows_editor_keys) {
    verify_duplicate();
  } else {
    expect(app.session.is_draft() && app.session.document().profile().id != original.id &&
               app.session.document().profile().cooldowns == original.cooldowns,
           "Linux keeps Ctrl+D as duplicate profile, not duplicate cooldown");
  }
}

void hide_when_ready_updates_panel_and_keeps_edit_preview_visible() {
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  app.main_window()->show();
  app.command(editor::EditorCommand::panel_page);
  if (!expect(app.session.has_document(), "the starting profile is open")) return;
  const auto original = app.session.document().profile().panels.front();
  auto *check = editor::EditorAppTestAccess::hide_ready(app);
  if (!expect(check && check->active_r() && std::string_view(check->label()) == "Hide when read&y",
              "the selected panel offers the Hide when ready control"))
    return;
  check->value(1);
  check->do_callback();
  const auto &panel = app.session.document().profile().panels.front();
  const auto preview = editor::EditorAppTestAccess::preview_panel(app, panel);
  expect(panel.bar.hide_when_ready && preview.panel.bar.hide_when_ready &&
             preview.presentation.visible && !preview.presentation.items.empty(),
         "the option reaches the preview, which still shows ready bars in edit mode");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile().panels.front() == original && !app.session.can_undo(),
         "one Undo restores the original panel");
}

// F9: Panel > Choose colors edits copies of the live buffers. Cancel and
// an unchanged OK change nothing; accepted values stage into the buffers
// pending until the next field change applies them; an invalid buffer
// refuses before the modal opens and keeps its pending error.
void panel_colors_command_pending_contracts() {
  const auto drive_modal = [](Fl_Window &modal, const char *button_label, std::string_view staged) {
    Fl_Input *first{};
    visit(modal, [&](Fl_Widget &widget) {
      if (first == nullptr)
        if (auto *input = dynamic_cast<Fl_Input *>(&widget)) first = input;
    });
    auto *button = dynamic_cast<Fl_Button *>(control(modal, button_label));
    if (first == nullptr || button == nullptr) {
      expect(false, "Panel colors modal owns a colour field and the expected button");
      modal.hide();
      return;
    }
    if (!staged.empty()) {
      first->value(std::string(staged).c_str());
      first->do_callback();
    }
    button->do_callback();
  };
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  editor::EditorAppTestAccess::window(app).show();
  Fl::check();
  if (!expect(app.session.has_document(), "the private store opens its only profile")) return;
  auto *fill = editor::EditorAppTestAccess::fill(app);
  auto *application = editor::EditorAppTestAccess::application(app);
  auto *status = editor::EditorAppTestAccess::status(app);
  if (!expect(fill && application && status, "panel colour and Application fields exist")) return;
  const auto status_text = [&] { return std::string(status->value() ? status->value() : ""); };
  const auto original = app.session.document().profile();
  const std::string original_fill = editor::format_rgb(original.panels.front().bar.fill_color);
  const std::string original_exe = original.game.executable_name;
  const bool undo_before = app.session.document().history().can_undo();
  // An empty Application makes the main draft invalid and pending: the
  // state Cancel and an unchanged OK must both preserve exactly.
  application->value("");
  application->do_callback();
  Fl::check();
  const std::string paused_status = status_text();
  expect(editor::EditorAppTestAccess::pending(app) &&
             app.session.document().profile() == original &&
             app.session.document().history().can_undo() == undo_before,
         "clearing Application leaves a pending invalid draft without an edit");
  {
    ModalAction action([&](Fl_Window &modal) { drive_modal(modal, "Cancel", "#445566"); });
    app.command(editor::EditorCommand::panel_colors);
    expect(action.delivered() && std::string_view(fill->value()) == original_fill &&
               editor::EditorAppTestAccess::pending(app) && status_text() == paused_status &&
               app.session.document().profile() == original &&
               app.session.document().history().can_undo() == undo_before,
           "cancelling Panel colors preserves buffers, status, pending draft and history");
  }
  {
    ModalAction action([&](Fl_Window &modal) { drive_modal(modal, "OK", ""); });
    app.command(editor::EditorCommand::panel_colors);
    expect(action.delivered() && std::string_view(fill->value()) == original_fill &&
               editor::EditorAppTestAccess::pending(app) && status_text() == paused_status &&
               app.session.document().profile() == original &&
               app.session.document().history().can_undo() == undo_before,
           "an unchanged OK is a silent no-op preserving status, pending draft and history");
  }
  {
    ModalAction action([&](Fl_Window &modal) { drive_modal(modal, "OK", "#445566"); });
    app.command(editor::EditorCommand::panel_colors);
    expect(action.delivered() && std::string_view(fill->value()) == "#445566" &&
               editor::EditorAppTestAccess::pending(app) && status_text() == paused_status &&
               app.session.document().profile() == original &&
               app.session.document().history().can_undo() == undo_before,
           "a changed OK stages the buffers while preserving the pending draft");
  }
  application->value(original_exe.c_str());
  application->do_callback();
  Fl::check();
  expect(!editor::EditorAppTestAccess::pending(app) &&
             app.session.document().profile().panels.front().bar.fill_color == 0x445566U &&
             app.session.document().profile().game.executable_name == original_exe,
         "restoring Application applies the staged colour with the restored field");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile() == original,
         "one Undo reverts the restored Application and staged colour together");
  app.command(editor::EditorCommand::new_profile);
  Fl::check();
  if (expect(app.session.has_document(), "a fresh draft opens")) {
    fill = editor::EditorAppTestAccess::fill(app);
    application = editor::EditorAppTestAccess::application(app);
    status = editor::EditorAppTestAccess::status(app);
    const auto draft = app.session.document().profile();
    const std::string draft_fill = editor::format_rgb(draft.panels.front().bar.fill_color);
    const bool draft_undo = app.session.document().history().can_undo();
    expect(std::string_view(application->value() ? application->value() : "").empty() &&
               !editor::EditorAppTestAccess::pending(app) &&
               app.session.document().history().can_undo() == draft_undo,
           "the fresh draft starts clean with an empty Application");
    {
      ModalAction action([&](Fl_Window &modal) { drive_modal(modal, "Cancel", ""); });
      app.command(editor::EditorCommand::panel_colors);
      expect(action.delivered() && !editor::EditorAppTestAccess::pending(app) &&
                 app.session.document().history().can_undo() == draft_undo &&
                 app.session.document().profile() == draft,
             "cancelling Panel colors on the clean draft needs no pending edit or Undo");
    }
    fill->value("#GGGGGG");
    {
      ModalAction action([](Fl_Window &modal) { modal.hide(); });
      app.command(editor::EditorCommand::panel_colors);
      expect(!action.delivered() && std::string_view(fill->value()) == "#GGGGGG" &&
                 status_text().find("Fill must be #RRGGBB") != std::string::npos &&
                 app.session.document().profile() == draft,
             "a malformed colour buffer refuses Panel colors and keeps the raw buffer");
    }
    fill->value(draft_fill.c_str());
    application->value("draft.exe");
    {
      ModalAction action([&](Fl_Window &modal) { drive_modal(modal, "OK", "#667788"); });
      app.command(editor::EditorCommand::panel_colors);
      expect(action.delivered() && std::string_view(fill->value()) == "#667788" &&
                 app.session.document().profile().panels.front().bar.fill_color == 0x667788U &&
                 app.session.document().profile().game.executable_name == "draft.exe",
             "Panel colors applies immediately on a valid draft");
    }
  }
  editor::EditorAppTestAccess::window(app).hide();
}

void split_grouped_bars_creates_independent_panels_in_one_edit() {
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  app.main_window()->show();
  if (!expect(app.session.has_document(), "the starting profile is open")) return;
  expect(!app.command_enabled(editor::EditorCommand::split_bars),
         "an ungrouped bar cannot be split");
  const auto original = app.session.document().profile();
  if (!expect(!app.session.edit([](auto &profile) {
        auto second = profile.cooldowns.front();
        second.id = "other";
        second.name = "Other ability";
        profile.cooldowns.push_back(std::move(second));
        profile.panels.front().cooldown_ids.emplace_back("other");
      }),
              "seed one bar with two cooldowns"))
    return;
  app.refresh();
  const auto grouped = app.session.document().profile();
  expect(app.command_enabled(editor::EditorCommand::split_bars),
         "a grouped bar enables Split grouped bars");
  app.command(editor::EditorCommand::split_bars);
  const auto &panels = app.session.document().profile().panels;
  const std::string_view status = editor::EditorAppTestAccess::status(app)->value();
  expect(panels.size() == 2 && panels[0].cooldown_ids == std::vector{grouped.cooldowns[0].id} &&
             panels[1].cooldown_ids == std::vector{grouped.cooldowns[1].id} &&
             panels[0].id != panels[1].id && panels[0].anchor_y < panels[1].anchor_y &&
             status.starts_with("Split grouped bars into independently positioned cooldown bars."),
         "Split grouped bars separates cooldowns, positions their panels and reports success");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile() == grouped,
         "one Undo restores the complete grouped panel");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile() == original && !app.session.can_undo(),
         "only the earlier seed edit precedes the split");
  // Typed all-cooldown panels split through the same command.
  if (expect(!app.session.edit([](auto &profile) {
        auto second = profile.cooldowns.front();
        second.id = "other";
        second.name = "Other ability";
        profile.cooldowns.push_back(std::move(second));
        profile.panels.front().items = std::vector<core::OverlayItem>{
            {.id = "row-a", .content = core::CooldownItem{"ability"}},
            {.id = "row-b", .content = core::CooldownItem{"other"}}};
      }),
             "seed one typed bar with two cooldown items")) {
    app.refresh();
    const auto typed = app.session.document().profile();
    expect(app.command_enabled(editor::EditorCommand::split_bars),
           "a typed grouped bar enables Split grouped bars");
    app.command(editor::EditorCommand::split_bars);
    const auto &typed_panels = app.session.document().profile().panels;
    expect(typed_panels.size() == 2 && typed_panels[0].items &&
               typed_panels[0].items->size() == 1 && typed_panels[0].items->front().id == "row-a" &&
               typed_panels[1].items && typed_panels[1].items->size() == 1 &&
               typed_panels[1].items->front().id == "row-b" &&
               typed_panels[0].cooldown_ids.empty() &&
               typed_panels[0].anchor_y < typed_panels[1].anchor_y,
           "Split grouped bars separates typed cooldown items with their metadata");
    app.command(editor::EditorCommand::undo);
    expect(app.session.document().profile() == typed,
           "one Undo restores the complete grouped typed panel");
  }
  app.session.close_document();
  app.refresh();
  expect(!app.command_enabled(editor::EditorCommand::split_bars),
         "no document disables Split grouped bars");
}

void split_disabled_reason_contracts() {
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  app.main_window()->show();
  if (!expect(app.session.has_document(), "the starting profile is open")) return;
  auto &menus = *editor::EditorAppTestAccess::menus(app);
  auto &bar = menus.bar();
  auto *menu_bar = dynamic_cast<editor::EditorMenuBar *>(&bar);
  if (!expect(menu_bar != nullptr, "the editor bar carries disabled reasons")) return;
  const int split =
      bar.find_index(editor::command_spec(editor::EditorCommand::split_bars).menu_path);
  const int undo = bar.find_index(editor::command_spec(editor::EditorCommand::undo).menu_path);
  if (!expect(split >= 0 && undo >= 0, "Split grouped bars and Undo are in the bar")) return;
  const std::string_view ungrouped = "Needs a bar with multiple cooldowns only.";
  const std::string_view no_profile = "Open a profile first.";
  const auto check = [&](const char *state, const std::string_view reason, const bool enabled) {
    menus.update();
    const editor::a11y::Target target{&bar, editor::a11y::TargetKind::menu_item, split};
    const std::string description = editor::a11y::description(target);
    const std::string undo_description =
        editor::a11y::description({&bar, editor::a11y::TargetKind::menu_item, undo});
    expect((bar.menu()[split].active() != 0) == enabled &&
               app.command_enabled(editor::EditorCommand::split_bars) == enabled &&
               editor::a11y::name(target) == "Split grouped bars" &&
               description == std::string(reason) &&
               undo_description.find(ungrouped) == std::string::npos &&
               undo_description.find(no_profile) == std::string::npos,
           state);
    if (!enabled && app.session.has_document()) {
      const auto before = app.session.document().profile();
      bar.menu()[split].do_callback(&bar);
      expect(app.session.document().profile() == before &&
                 !app.command_enabled(editor::EditorCommand::split_bars),
             std::string(state) + " activating the disabled item does nothing");
    }
  };
  check("an ungrouped bar names why Split grouped bars is disabled", ungrouped, false);
  // Identity, not index: another action's token at Split's index is ignored,
  // while Split's own token carries the reason at that same index.
  const editor::a11y::Target split_target{&bar, editor::a11y::TargetKind::menu_item, split};
  menu_bar->set_item_description(bar.menu()[undo].user_data(), "Bogus reason.");
  expect(editor::a11y::description(split_target).find("Bogus") == std::string::npos &&
             menu_bar->menu_item_description(split) == ungrouped,
         "another action's reason cannot replace Split's own reason");
  menu_bar->set_item_description(bar.menu()[undo].user_data(), {});
  menu_bar->set_item_description(bar.menu()[split].user_data(), ungrouped);
  expect(editor::a11y::description(split_target) == std::string(ungrouped),
         "Split's own action token carries its reason");
  const auto before = app.session.document().profile();
  check("reading the reason again keeps the same disabled state", ungrouped, false);
  expect(app.session.document().profile() == before, "describing a disabled item never edits");
  if (expect(!app.session.edit([](auto &profile) {
        auto second = profile.cooldowns.front();
        second.id = "other";
        second.name = "Other ability";
        profile.cooldowns.push_back(std::move(second));
        profile.panels.front().cooldown_ids.emplace_back("other");
      }),
             "seed one bar with two cooldowns")) {
    check("an enabled Split grouped bars carries no reason", "", true);
    app.command(editor::EditorCommand::split_bars);
    check("after splitting, bars are single again and the reason returns", ungrouped, false);
  }
  app.session.close_document();
  check("with no document the reason asks for a profile", no_profile, false);
}

void runtime_diagnostics_copies_unformatted_json_and_closes() {
  PrivateStore store;
  editor::DaemonStatus status;
  status.payload_json = R"({"fixture":"clipboard"})";
  editor::DiagnosticsWindow diagnostics([&] { return status; },
                                        [] { return editor::DaemonCommandResult{}; });
  diagnostics.show();
  auto *window = Fl::first_window();
  if (!expect(window && window->label() &&
                  std::string_view(window->label()) == "Runtime diagnostics — LayerE",
              "the diagnostics window is shown"))
    return;
  auto *copy = control(*window, "&Copy raw JSON");
  auto *close = control(*window, "Close");
  if (!expect(copy && copy->active_r() && close, "the snapshot enables Copy and Close")) return;
  copy->do_callback();
  expect(read_clipboard() == status.payload_json,
         "Copy raw JSON pastes the original snapshot bytes");
  close->do_callback();
  expect(!diagnostics.shown() && diagnostics.raw_json().empty(),
         "the Close button hides runtime diagnostics and discards the raw snapshot");
}

void about_shows_product_and_copies_build_details() {
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  app.main_window()->show();
  ModalAction verify([](Fl_Window &modal) {
    auto *body = dynamic_cast<Fl_Multiline_Output *>(control(modal, "About LayerE"));
    auto *copy = control(modal, "&Copy details");
    auto *close = control(modal, "Close");
    if (expect(body && copy && close && modal.label() &&
                   std::string_view(modal.label()) == "About LayerE",
               "Help > About displays its text and copy action")) {
      const std::string_view text = body->value();
      expect(text.starts_with("LayerE " + std::string(layerc::core::release_name) + " ") &&
                 text.find("Creates and edits cooldown overlay profiles.") !=
                     std::string_view::npos,
             "About describes LayerE and its purpose");
#ifdef _WIN32
      constexpr std::string_view promise =
          "LayerC reads input passively and never changes or sends it. Only two editor modes "
          "that you start yourself take mouse input. Pick window captures the mouse for your "
          "next left click; cancelling it, losing mouse capture or the end of the edit ends "
          "the pick. Direct drag, "
          "once you agree, lets LayerD's visible panels take the clicks that land on them while "
          "you position them on the game window. The editor never accesses the network.";
#else
      constexpr std::string_view promise =
          "LayerC reads input passively: it never blocks, changes or sends input, and the editor "
          "never accesses the network.";
#endif
      expect(text.find(promise) != std::string_view::npos,
             "About states this platform's input exceptions and the no-network promise");
      copy->do_callback();
      auto details = read_clipboard();
      expect(details.starts_with("LayerE ") &&
                 details.find(" build), FLTK " + std::to_string(Fl::api_version())) !=
                     std::string::npos &&
                 details.find(", display scale ") != std::string::npos && details != text,
             "Copy details pastes version, build, toolkit and scale rather than the About body");
    }
    if (close)
      close->do_callback();
    else
      modal.hide();
  });
  app.command(editor::EditorCommand::about);
  expect(verify.delivered(), "the About modal was shown and dismissed");
}

void linux_editor_empty_template_apply_is_not_an_edit() {
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  editor::EditorAppTestAccess::window(app).show();
  Fl::check();
  expect(app.session.has_document(), "the private store opens its only profile");
  app.command(editor::EditorCommand::automation);
  Fl::check();
  const bool undo_before = app.session.document().history().can_undo();
  auto *apply =
      control(*editor::EditorAppTestAccess::automation(app)->group(), "Validate / Appl&y JSON");
  expect(apply != nullptr, "the automation page owns the JSON apply button");
  if (apply) apply->do_callback();
  Fl::check();
  expect(!app.session.document().automation(),
         "applying the untouched empty template creates no automation module");
  expect(!app.session.document().dirty(),
         "applying the untouched empty template leaves the document clean");
  expect(app.session.document().history().can_undo() == undo_before,
         "applying the untouched empty template adds no undo step");
  const std::string status = editor::EditorAppTestAccess::status(app)->value();
  expect(status.find("Invalid automation JSON") == std::string::npos &&
             status.find("Simulator unavailable") == std::string::npos,
         "applying the untouched empty template reports neither invalid JSON nor an unavailable "
         "simulator");
  editor::EditorAppTestAccess::window(app).hide();
}
