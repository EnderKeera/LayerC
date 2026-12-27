#include "linux_editor_visual_fixture.hpp"
#include "kit/layout.hpp"

#include <FL/Fl_Scroll.H>

void linux_editor_black_accent_dialog_contracts() {
  layerc::test::ScopedEnvironment backend("FLTK_BACKEND", std::filesystem::path("x11"));
  layerc::test::require_editor_window();
  Fl_Window root(400, 300);
  auto *list = new Fl_Hold_Browser(10, 10, 380, 280);
  root.end();
  editor::EditorAppearance initial;
  initial.theme = editor::EditorTheme::teal;

  bool painted_black{};
  ModalAction apply_black([&](Fl_Window &modal) {
    auto *accent = dynamic_cast<Fl_Input *>(control(modal, "Accent #RRGGBB"));
    auto *apply = dynamic_cast<Fl_Button *>(control(modal, "OK"));
    auto *apply_button = dynamic_cast<Fl_Button *>(control(modal, "Appl&y"));
    if (!accent || !apply || !apply_button) {
      expect(false, "the appearance dialog owns the accent field and Apply");
      modal.hide();
      return;
    }
    accent->value("invalid");
    accent->do_callback();
    expect(apply_button->take_focus(), "move focus to Apply before activating it");
    apply_button->do_callback();
    expect(modal.shown() && Fl::focus() == accent && control(modal, "Show &advanced colors") &&
               std::string(accent->value()) == "invalid",
           "malformed accent refuses Apply, focuses Accent and keeps the role band collapsed");
    accent->value("#000000");
    accent->do_callback();
    painted_black = selection_rgb(*list) == Fl::get_color(fl_rgb_color(24, 24, 24));
    apply->do_callback();
  });
  const auto black = editor::edit_editor_appearance(initial, root, nullptr, nullptr);
  if (!expect(apply_black.delivered() && black && black->accent && *black->accent == 0U,
              "Apply returns an explicit black accent, not an absent one")) {
    editor::apply_editor_appearance({}, root);
    return;
  }
  expect(painted_black, "explicit black, not the teal preset, paints the list selection");

  bool reopened_black{}, preset_preview{};
  ModalAction cancel_clear([&](Fl_Window &modal) {
    auto *accent = dynamic_cast<Fl_Input *>(control(modal, "Accent #RRGGBB"));
    auto *cancel = dynamic_cast<Fl_Button *>(control(modal, "Cancel"));
    if (!accent || !cancel) {
      expect(false, "the reopened dialog owns the accent field and Cancel");
      modal.hide();
      return;
    }
    reopened_black = std::string(accent->value()) == "#000000";
    accent->value("");
    accent->do_callback();
    preset_preview = selection_rgb(*list) == Fl::get_color(fl_rgb_color(0x2C, 0x42, 0x3F));
    cancel->do_callback();
  });
  const auto cancelled = editor::edit_editor_appearance(*black, root, nullptr, nullptr);
  expect(cancel_clear.delivered() && !cancelled, "Cancel returns no appearance choice");
  expect(reopened_black, "reopening shows the durable explicit black accent");
  expect(preset_preview, "clearing the field previews the preset accent again");
  expect(selection_rgb(*list) == Fl::get_color(fl_rgb_color(24, 24, 24)),
         "Cancel restores the applied black accent on the root window");

  bool reset_empty{};
  ModalAction reset([&](Fl_Window &modal) {
    auto *reset_all = dynamic_cast<Fl_Button *>(control(modal, "Reset a&ll"));
    auto *apply = dynamic_cast<Fl_Button *>(control(modal, "OK"));
    if (!reset_all || !apply) {
      expect(false, "the reopened dialog owns Reset all and OK");
      modal.hide();
      return;
    }
    reset_all->do_callback();
    auto *accent = dynamic_cast<Fl_Input *>(control(modal, "Accent #RRGGBB"));
    reset_empty = accent != nullptr && std::string(accent->value()).empty();
    apply->do_callback();
  });
  const auto reset_appearance = editor::edit_editor_appearance(*black, root, nullptr, nullptr);
  expect(reset.delivered() && reset_appearance && !reset_appearance->accent && reset_empty &&
             reset_appearance->theme == editor::EditorTheme::copper,
         "Reset all returns the default preset with its accent as an absent choice");
  expect(selection_rgb(*list) == Fl::get_color(fl_rgb_color(0x4A, 0x39, 0x29)),
         "the reset appearance previews the Copper palette");

  // Apply saves and keeps the dialog open; Cancel afterwards keeps what
  // Apply saved and drops only the later, unsaved edits.
  bool stayed_open{};
  ModalAction apply_then_cancel([&](Fl_Window &modal) {
    auto *accent = dynamic_cast<Fl_Input *>(control(modal, "Accent #RRGGBB"));
    auto *apply = dynamic_cast<Fl_Button *>(control(modal, "Appl&y"));
    auto *cancel = dynamic_cast<Fl_Button *>(control(modal, "Cancel"));
    if (!accent || !apply || !cancel) {
      expect(false, "the appearance dialog owns Apply and Cancel");
      modal.hide();
      return;
    }
    accent->value("#000000");
    accent->do_callback();
    apply->do_callback();
    stayed_open = modal.shown() != 0;
    accent->value("#FFFFFF");
    accent->do_callback();
    cancel->do_callback();
  });
  const auto applied = editor::edit_editor_appearance(initial, root, nullptr, nullptr);
  expect(apply_then_cancel.delivered() && stayed_open, "Apply keeps the appearance dialog open");
  expect(applied && applied->accent && *applied->accent == 0U,
         "Cancel after Apply returns the applied black accent, not the later edit");
  expect(selection_rgb(*list) == Fl::get_color(fl_rgb_color(24, 24, 24)),
         "Cancel after Apply repaints the applied appearance");
  editor::apply_editor_appearance({}, root);
}

namespace {

void appearance_preserves_role_parts(Fl_Window &root) {
  constexpr auto edit = static_cast<std::size_t>(editor::EditorRole::edit);
  constexpr auto list = static_cast<std::size_t>(editor::EditorRole::list);
  const layerc::test::EditorTestEnvironment store("layerc-role-parts",
                                                  layerc::test::EditorTestScope::widget);
  editor::EditorAppearance initial;
  initial.overrides[edit] = {0x232323, 0xF3F3F3, 0x525252, 0x383838, 0x123456, 0xABABAB};
  initial.overrides[list] = {0x242424, 0xFFFFFF, 0x606060, 0x3A3A3A, 0x234567, 0xA0A0A0};
  if (!expect(!editor::save_platform_appearance(initial, false),
              "seed two roles in the private appearance store"))
    return;
  const auto loaded = editor::load_platform_appearance();
  if (!expect(loaded.error.empty() && loaded.appearance == initial,
              "load all the saved role parts"))
    return;
  const auto apply = [&](const bool reset, const editor::EditorAppearance &current) {
    ModalAction action([&](Fl_Window &modal) {
      auto *role = dynamic_cast<editor::kit::ListBrowser *>(control(modal, "Control &role"));
      auto *fill = dynamic_cast<Fl_Input *>(control(modal, "Role fill"));
      auto *reset_role = control(modal, "Reset s&elected");
      auto *apply_button = control(modal, "OK");
      if (expect(role && fill && reset_role && apply_button,
                 "Appearance owns the role and apply controls")) {
        role->value(static_cast<int>(edit) + 1);
        role->do_callback();
        if (reset) {
          reset_role->do_callback();
        } else {
          fill->value("#282828");
          fill->do_callback();
        }
        apply_button->do_callback();
      }
      if (modal.shown()) modal.hide();
    });
    const auto result = editor::edit_editor_appearance(current, root, nullptr, nullptr);
    if (!expect(action.delivered() && result, "apply the role changes in Appearance")) return false;
    return expect(!editor::save_platform_appearance(*result, false),
                  "save the resulting role changes");
  };

  if (!apply(false, loaded.appearance)) return;
  auto expected = initial;
  expected.overrides[edit].fill = 0x282828;
  const auto changed = editor::load_platform_appearance();
  expect(changed.error.empty() && changed.appearance == expected,
         "Apply preserves Border, Hover and Disabled for both the edited and untouched roles");
  if (!apply(true, changed.appearance)) return;
  expected.overrides[edit] = {};
  const auto reset = editor::load_platform_appearance();
  expect(reset.error.empty() && reset.appearance == expected,
         "Reset selected clears all six parts only for the selected role");
}

void appearance_edits_role_parts() {
  namespace kit = editor::kit;
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  using Access = editor::EditorAppTestAccess;
  auto &root = Access::window(app);
  root.show();
  // The staged role colours are painted into a real editor button: the Load
  // trace... button of the Automation tool window.
  app.command(editor::EditorCommand::automation);
  Fl::check();
  auto *page = Access::automation(app)->group();
  auto *button = page ? dynamic_cast<Fl_Button *>(control(*page, "Load trace...")) : nullptr;
  if (!expect(button && button->visible_r() && button->active_r(),
              "the Automation window has an active Load trace button"))
    return;
  auto &painted = *button->window();
  // On a 1024 x 768 runner the Automation window scrolls; bring the button
  // into its viewport so the painted capture contains it.
  for (auto *parent = button->parent(); parent; parent = parent->parent())
    if (auto *scroll = dynamic_cast<Fl_Scroll *>(parent)) {
      const int below = button->y() + button->h() - (scroll->y() + scroll->h());
      if (below > 0) scroll->scroll_to(scroll->xposition(), scroll->yposition() + below);
    }
  Fl::check();

  constexpr auto role_index = static_cast<std::size_t>(editor::EditorRole::button);
  const editor::RoleOverride colors{0x303030, 0xF0F0F0, 0x303030, 0x454545, 0x3C434B, 0x91B7D1};
  const auto paint = [&]() -> std::unique_ptr<Fl_RGB_Image> {
    Fl_Image_Surface surface(painted.w(), painted.h());
    surface.draw(&painted);
    return std::unique_ptr<Fl_RGB_Image>{surface.image()};
  };
  const auto rgb = [](const Fl_RGB_Image &image, const int x, const int y) -> std::uint32_t {
    // A small work area scrolls the window; never read outside the capture.
    if (!expect(x >= 0 && y >= 0 && x < image.data_w() && y < image.data_h(),
                "the sampled pixel lies inside the captured window"))
      return 0xFFFFFFFFU;
    const int stride = image.ld() ? image.ld() : image.data_w() * image.d();
    const auto *p = image.array + y * stride + x * image.d();
    return (static_cast<std::uint32_t>(p[0]) << 16U) | (static_cast<std::uint32_t>(p[1]) << 8U) |
           p[2];
  };
  const auto image_ok = [&](const std::unique_ptr<Fl_RGB_Image> &image) {
    return expect(image && image->data_w() == painted.w() && image->data_h() == painted.h() &&
                      image->d() == 3,
                  "Appearance preview yields Automation-window RGB pixels");
  };
  ModalAction drive([&](Fl_Window &modal) {
    auto *role = dynamic_cast<editor::kit::ListBrowser *>(control(modal, "Control &role"));
    auto *apply = control(modal, "OK");
    std::array<Fl_Input *, 6> fields{};
    const std::array names{"Role fill",  "Role text",      "Role border",
                           "Role hover", "Role selection", "Role disabled"};
    const std::array values{colors.fill,  colors.text,      colors.border,
                            colors.hover, colors.selection, colors.disabled};
    for (std::size_t i = 0; i < names.size(); ++i)
      fields[i] = dynamic_cast<Fl_Input *>(control(modal, names[i]));
    if (!expect(role && apply &&
                    std::ranges::all_of(fields, [](auto *field) { return field != nullptr; }),
                "Appearance exposes all six role fields")) {
      modal.hide();
      return;
    }
    if (auto *toggle = dynamic_cast<Fl_Button *>(control(modal, "Show &advanced colors")))
      toggle->do_callback();
    role->value(static_cast<int>(role_index) + 1);
    role->do_callback();
    for (std::size_t i = 0; i < fields.size(); ++i)
      fields[i]->value(editor::format_rgb(*values[i]).c_str());
    fields.back()->do_callback();
    kit::set_pointer_state_for_test(button, nullptr);
    const auto hot = paint();
    const int x = button->x(), y = button->y() + button->h() / 2;
    const bool hot_ok = image_ok(hot);
    if (hot_ok) {
      expect(rgb(*hot, x, y) == colors.border, "the button paints the staged border");
      expect(rgb(*hot, x + 3, y) == colors.hover, "the button paints the staged hover fill");
    }
    kit::clear_pointer_state_for_test();
    button->deactivate();
    const auto dim = paint();
    button->activate();
    if (hot_ok && image_ok(dim)) {
      bool label_ink{};
      for (int iy = button->y() + 2; iy < button->y() + button->h() - 2; ++iy)
        for (int ix = x + 2; ix < x + button->w() - 2; ++ix)
          label_ink |= rgb(*hot, ix, iy) == colors.text && rgb(*dim, ix, iy) == colors.disabled;
      expect(label_ink, "the disabled button label paints the staged Disabled ink");
    }

    auto &disabled = *fields.back();
    disabled.value("invalid");
    fields[3]->value("#FEFEFE");
    disabled.do_callback();
    expect(editor::accessibility::accessible_description(disabled) ==
               "Role disabled must be #RRGGBB or empty; the last valid colors stay previewed.",
           "invalid disabled input names the field and describes the retained draft");
    const auto buttons_row = static_cast<int>(role_index) + 1;
    role->value(0);
    role->do_callback();
    expect(role->value() == buttons_row, "clearing the selection restores the edited role");
    role->value(role->size());
    role->do_callback();
    expect(role->value() == buttons_row && Fl::focus() == &disabled &&
               std::string_view(disabled.value()) == "invalid" &&
               std::string_view(fields[3]->value()) == "#FEFEFE",
           "role navigation cannot discard a malformed draft or move it to another role");
    kit::set_pointer_state_for_test(button, nullptr);
    if (const auto retained = paint(); image_ok(retained))
      expect(rgb(*retained, x + 3, y) == colors.hover,
             "invalid disabled input keeps the last valid preview");
    kit::clear_pointer_state_for_test();
    if (auto *toggle = dynamic_cast<Fl_Button *>(control(modal, "Hide &advanced colors")))
      toggle->do_callback();
    expect(!disabled.visible_r(), "Hide advanced colors collapses the role band");
    apply->do_callback();
    expect(modal.shown() && disabled.visible_r() && Fl::focus() == &disabled &&
               std::string(disabled.value()) == "invalid" &&
               editor::accessibility::accessible_description(disabled) ==
                   "Role disabled must be #RRGGBB or empty; the last valid colors stay previewed.",
           "OK reopens the role band on the invalid disabled field");
    fields[3]->value(editor::format_rgb(*colors.hover).c_str());
    disabled.value(editor::format_rgb(*colors.disabled).c_str());
    disabled.do_callback();
    apply->do_callback();
    if (modal.shown()) modal.hide();
  });
  const auto draft =
      editor::edit_editor_appearance({}, root, Access::profiles(app), Access::preview(app));
  if (!expect(drive.delivered() && draft && draft->overrides[role_index] == colors,
              "Apply keeps all six edited parts, even a border at 1:1"))
    return;
  if (!expect(!editor::save_platform_appearance(*draft, false) &&
                  editor::load_platform_appearance().appearance == *draft,
              "all six edited parts survive platform persistence"))
    return;
#ifndef _WIN32
  std::ifstream file(editor::editor_appearance_path(), std::ios::binary);
  const std::string json{std::istreambuf_iterator<char>{file}, {}};
  expect(
      json.find(
          R"("button":{"fill":"#303030","text":"#F0F0F0","border":"#303030","hover":"#454545","selection":"#3C434B","disabled":"#91B7D1"})") !=
          std::string::npos,
      "Linux writes the six edited parts in Fill, Text, Border, Hover, Selection, Disabled order");
#endif
}

} // namespace

// DesignSystem.md, Roles: Appearance names the first role below a floor with
// the warning glyph and Apply refuses until the colours are readable again.
void linux_editor_appearance_contrast_floor_dialog() {
  layerc::test::ScopedEnvironment backend("FLTK_BACKEND", std::filesystem::path("x11"));
  layerc::test::require_editor_window();
  Fl_Window root(400, 300);
  root.end();
  const editor::EditorAppearance initial;
  if (editor::platform_contrast_palette()) {
    std::cout << "Not applicable: a desktop contrast theme sets the overrides aside\n";
    return;
  }
  appearance_preserves_role_parts(root);
  appearance_edits_role_parts();
  constexpr auto list_role = static_cast<int>(editor::EditorRole::list);
  const std::string refusal = "Lists: Text / Fill contrast is 1.1:1; at least 4.5:1 is required.";
  struct Dialog {
    editor::kit::ListBrowser *role{};
    Fl_Input *text{};
    Fl_Button *apply{}, *reset_role{};
    editor::EditorStatusMark *mark{};
  };
  const auto find = [](Fl_Window &modal) {
    Dialog dialog{dynamic_cast<editor::kit::ListBrowser *>(control(modal, "Control &role")),
                  dynamic_cast<Fl_Input *>(control(modal, "Role text")),
                  dynamic_cast<Fl_Button *>(control(modal, "OK")),
                  dynamic_cast<Fl_Button *>(control(modal, "Reset s&elected")), nullptr};
    visit(modal, [&](Fl_Widget &widget) {
      if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(&widget)) dialog.mark = mark;
    });
    return dialog;
  };
  // The status line follows its mark: the box the colour fields are
  // described with.
  const auto status_label = [&find](Fl_Window &modal) {
    const auto dialog = find(modal);
    if (!dialog.mark) return std::string("<no mark>");
    const auto *line = status_line_widget(modal);
    return line && line->label() ? std::string(line->label()) : std::string{};
  };

  bool warned{}, refused{}, cleared{};
  ModalAction fix([&](Fl_Window &modal) {
    const auto dialog = find(modal);
    if (!dialog.role || !dialog.text || !dialog.apply || !dialog.mark) {
      expect(false, "the appearance dialog owns Role, Role text, Apply and the warning mark");
      modal.hide();
      return;
    }
    expect(dialog.mark->kind() == editor::StatusKind::none && status_label(modal).empty(),
           "the preset starts without a contrast line");
    dialog.role->value(list_role + 1);
    dialog.role->do_callback();
    dialog.text->value("#000000");
    dialog.text->do_callback();
    warned = status_label(modal) == refusal && dialog.mark->kind() == editor::StatusKind::warning;
    dialog.role->value(1);
    dialog.role->do_callback();
    dialog.apply->do_callback();
    refused = modal.shown() && dialog.role->value() == list_role + 1 &&
              Fl::focus() == dialog.text && std::string(dialog.text->value()) == "#000000" &&
              status_label(modal) == refusal;
    dialog.text->value("#FFFFFF");
    dialog.text->do_callback();
    cleared = status_label(modal).empty() && dialog.mark->kind() == editor::StatusKind::none;
    dialog.apply->do_callback();
    if (modal.shown()) modal.hide();
  });
  const auto fixed = editor::edit_editor_appearance(initial, root, nullptr, nullptr);
  expect(fix.delivered() && warned,
         "black list text shows the refusal's words with the warning glyph");
  expect(refused, "Apply refuses, selects the failing role and focuses its text");
  expect(cleared, "readable list text clears the line and the glyph");
  expect(fixed && fixed->overrides[static_cast<std::size_t>(list_role)].text == 0xFFFFFFU,
         "Apply succeeds once the role clears its floors");

  bool reset_refused{}, reset_cleared{};
  ModalAction reset([&](Fl_Window &modal) {
    const auto dialog = find(modal);
    if (!dialog.role || !dialog.text || !dialog.apply || !dialog.reset_role || !dialog.mark) {
      expect(false, "the appearance dialog owns Reset selected");
      modal.hide();
      return;
    }
    dialog.role->value(list_role + 1);
    dialog.role->do_callback();
    dialog.text->value("#000000");
    dialog.text->do_callback();
    dialog.apply->do_callback();
    reset_refused = modal.shown() && status_label(modal) == refusal;
    dialog.reset_role->do_callback();
    reset_cleared = status_label(modal).empty() &&
                    dialog.mark->kind() == editor::StatusKind::none &&
                    std::string(dialog.text->value()).empty();
    dialog.apply->do_callback();
    if (modal.shown()) modal.hide();
  });
  const auto restored = editor::edit_editor_appearance(initial, root, nullptr, nullptr);
  expect(reset.delivered() && reset_refused, "a second unreadable draft refuses again");
  expect(reset_cleared, "Reset selected clears the line and the glyph");
  expect(restored && *restored == initial, "Apply after Reset selected returns the preset");

#ifndef _WIN32
  constexpr auto buttons = static_cast<int>(editor::EditorRole::button);
  const std::string hover_refusal =
      "Buttons: Text / Hover contrast is 4.3:1; at least 4.5:1 is required.";
  ModalAction hover([&](Fl_Window &modal) {
    const auto dialog = find(modal);
    auto *selection = dynamic_cast<Fl_Input *>(control(modal, "Role selection"));
    if (!expect(dialog.role && dialog.text && dialog.apply && dialog.mark && selection,
                "Appearance owns the button color controls and warning mark")) {
      modal.hide();
      return;
    }
    dialog.role->value(buttons + 1);
    dialog.role->do_callback();
    selection->value("#1F1F1F");
    selection->do_callback();
    dialog.text->value("#9D9D9D");
    dialog.text->do_callback();
    expect(dialog.mark->kind() == editor::StatusKind::warning &&
               status_label(modal) == hover_refusal,
           "the dialog warns on the painted Buttons hover fill");
    expect(editor::accessibility::accessible_description(*dialog.text) == hover_refusal,
           "the Buttons text field is described by the hover warning");
    dialog.role->value(1);
    dialog.role->do_callback();
    dialog.apply->do_callback();
    expect(modal.shown() && dialog.role->value() == buttons + 1 && Fl::focus() == dialog.text &&
               status_label(modal) == hover_refusal,
           "Apply refuses the painted hover pair and focuses Buttons text");
    if (modal.shown()) modal.hide();
  });
  const auto hover_result = editor::edit_editor_appearance(initial, root, nullptr, nullptr);
  expect(hover.delivered() && !hover_result, "the unreadable painted hover draft was not applied");
#endif

  editor::apply_editor_appearance({}, root);
}

// review layer55 F-01: Appearance measures what FLTK paints in the real main
// window, a role's text on the surface beneath it, and refuses like the
// role's own pairs.
void linux_editor_appearance_painted_pairs_dialog() {
  if (editor::platform_contrast_palette()) {
    std::cout << "Not applicable: a desktop contrast theme sets the overrides aside\n";
    return;
  }
  using editor::EditorRole;
  using editor::PaintedTextPair;
  using editor::SurfacePart;
  using editor::TextInk;
  PrivateStore store;
  editor::EditorApp app;
  app.build();
  auto &window = editor::EditorAppTestAccess::window(app);
  window.show();
  Fl::check();
  for (const auto command :
       {editor::EditorCommand::profile_page, editor::EditorCommand::cooldown_page,
        editor::EditorCommand::binding_page, editor::EditorCommand::panel_page,
        editor::EditorCommand::automation, editor::EditorCommand::visual_page}) {
    app.command(command);
    Fl::check();
  }
  auto *profiles = editor::EditorAppTestAccess::profiles(app);
  const Fl_Widget *preview = editor::EditorAppTestAccess::preview(app);

  const auto pairs = editor::painted_text_pairs(window, profiles, preview, true);
  const auto has = [&pairs](const PaintedTextPair &pair) {
    return std::find(pairs.begin(), pairs.end(), pair) != pairs.end();
  };
  std::map<std::string, int> counts;
  for (const auto &pair : pairs) {
    std::string key(editor::role_label(pair.text));
    key += pair.ink == TextInk::disabled  ? " (disabled) -> "
           : pair.ink == TextInk::verbose ? " (verbose) -> "
                                          : " -> ";
    key += editor::role_label(pair.ground.role);
    key += pair.ground.input_field ? " field" : "";
    key += pair.ground.part == SurfacePart::selection ? " selection" : " fill";
    ++counts[key];
  }
  for (const auto &[key, count] : counts) std::cerr << "painted pair " << key << "\n";
  expect(
      has({EditorRole::label, TextInk::role_text, {EditorRole::window, false, SurfacePart::fill}}),
      "Labels text is painted on the window fill");
  expect(has({EditorRole::checkbox,
              TextInk::role_text,
              {EditorRole::window, false, SurfacePart::fill}}),
         "check box text is painted on the window fill beneath it");
  expect(std::any_of(pairs.begin(), pairs.end(),
                     [](const PaintedTextPair &pair) {
                       return pair.text == EditorRole::edit &&
                              pair.ground.role == EditorRole::edit && !pair.ground.input_field;
                     }),
         "a choice's text is painted on its non-field fill");
  expect(
      has({EditorRole::button, TextInk::role_text, {EditorRole::button, false, SurfacePart::fill}}),
      "page-button labels are painted on the unselected page button");
  expect(std::none_of(pairs.begin(), pairs.end(),
                      [](const PaintedTextPair &pair) {
                        return (pair.text == EditorRole::list ||
                                pair.text == EditorRole::sidebar) &&
                               pair.ground.role != pair.text;
                      }),
         "a browser paints its own fill: FLTK draws one without a box as a down box");

  constexpr auto labels = static_cast<int>(EditorRole::label);
  constexpr auto lists = static_cast<int>(EditorRole::list);
  const std::string labels_refusal =
      "Labels: Text / Fill contrast is " +
      editor::contrast_ratio_label(editor::rgb_contrast_ratio(0x000000, 0x1F1F1F)) +
      " on the Window fill; at least 4.5:1 is required.";
  const std::string lists_refusal =
      "Lists: Text / Selection contrast is 1.0:1; at least 4.5:1 is required.";
  const auto status_line = [](Fl_Window &modal) {
    if (auto *mark = status_mark(modal)) {
      const auto *line = status_line_widget(modal);
      return std::pair<std::string, editor::StatusKind>{line && line->label() ? line->label() : "",
                                                        mark->kind()};
    }
    return std::pair<std::string, editor::StatusKind>{"<no mark>", editor::StatusKind::none};
  };
  constexpr auto buttons = static_cast<int>(EditorRole::button);
  bool warned{}, described{}, refused{}, selection_warned{}, selection_refused{}, repaired{},
      row_lines{};
  ModalAction drive([&](Fl_Window &modal) {
    auto *role = dynamic_cast<editor::kit::ListBrowser *>(control(modal, "Control &role"));
    auto *fill = dynamic_cast<Fl_Input *>(control(modal, "Role fill"));
    auto *text = dynamic_cast<Fl_Input *>(control(modal, "Role text"));
    auto *selection = dynamic_cast<Fl_Input *>(control(modal, "Role selection"));
    auto *apply = dynamic_cast<Fl_Button *>(control(modal, "OK"));
    if (!role || !fill || !text || !selection || !apply) {
      expect(false, "the appearance dialog owns Role, its colour fields and Apply");
      modal.hide();
      return;
    }
    expect(status_line(modal).first.empty(), "the Copper preset paints readable pairs");
    // Readable on the Labels fill, painted on the Copper window.
    role->value(labels + 1);
    role->do_callback();
    fill->value("#FFFFFF");
    fill->do_callback();
    text->value("#000000");
    text->do_callback();
    warned = status_line(modal) == std::pair<std::string, editor::StatusKind>{
                                       labels_refusal, editor::StatusKind::warning};
    described = editor::accessibility::accessible_description(*text) == labels_refusal;
    role->value(1);
    role->do_callback();
    apply->do_callback();
    refused = modal.shown() && role->value() == labels + 1 && Fl::focus() == text &&
              status_line(modal).first == labels_refusal;
    fill->value("");
    fill->do_callback();
    text->value("#FFFFFF");
    text->do_callback();
    // A list selection under the list text.
    role->value(lists + 1);
    role->do_callback();
    selection->value("#F0F0F0");
    selection->do_callback();
    selection_warned = status_line(modal) == std::pair<std::string, editor::StatusKind>{
                                                 lists_refusal, editor::StatusKind::warning};
    apply->do_callback();
    selection_refused = modal.shown() && role->value() == lists + 1 && Fl::focus() == selection &&
                        status_line(modal).first == lists_refusal;
    selection->value("");
    selection->do_callback();
    repaired = status_line(modal) ==
               std::pair<std::string, editor::StatusKind>{"", editor::StatusKind::none};
    // DesignSystem.md, AppearanceRoles: each row names its nearest check as
    // "14.8:1 on fill", the ratio and the surface only.
    role->value(buttons + 1);
    role->do_callback();
    std::vector<std::string> rows;
    visit(modal, [&rows](Fl_Widget &widget) {
      if (dynamic_cast<editor::kit::WrappedText *>(&widget) && widget.label())
        rows.emplace_back(widget.label());
    });
    const auto row_reads = [&rows](const std::string_view surface) {
      return std::any_of(rows.begin(), rows.end(), [surface](const std::string &row) {
        const auto at = row.find(":1 on ");
        return at != std::string::npos && at > 0 && row.substr(at + 6) == surface &&
               row.find_first_not_of("0123456789.") == at;
      });
    };
    row_lines = row_reads("fill") && row_reads("hover") &&
                std::none_of(rows.begin(), rows.end(),
                             [](const std::string &row) { return row.find("Text / ") == 0; });
    apply->do_callback();
    if (modal.shown()) modal.hide();
  });
  const auto applied = editor::edit_editor_appearance({}, window, profiles, preview);
  expect(drive.delivered() && warned,
         "black Labels text on the window shows the refusal naming the Window fill");
  expect(described, "the role text field is described by the warning line");
  expect(refused, "Apply refuses, selects Labels and focuses its text");
  expect(selection_warned && selection_refused,
         "a list selection under the list text warns and refuses on Text / Selection");
  expect(repaired, "readable colours clear the line and the glyph");
  expect(row_lines, "the Buttons rows read \"<ratio>:1 on fill\" and \"<ratio>:1 on hover\"");
  const auto &label_override =
      applied ? applied->overrides[static_cast<std::size_t>(labels)] : editor::RoleOverride{};
  expect(applied && label_override.text == 0xFFFFFFU && !label_override.fill &&
             applied->overrides[static_cast<std::size_t>(lists)] == editor::RoleOverride{},
         "Apply succeeds once every painted pair clears its floor");
  editor::apply_editor_appearance({}, window, profiles, preview);
  window.hide();
}

void linux_editor_appearance_preview_hit_map() {
  layerc::test::ScopedEnvironment backend("FLTK_BACKEND", std::filesystem::path("x11"));
  layerc::test::require_editor_window();
  const int height = editor::AppearancePreview::preferred_height();
  expect(height > 0 && height <= 300, "the preview's preferred height fits a dialog band");
  Fl_Window root(480, 300);
  editor::AppearancePreview preview(0, 0, 480, height);
  root.end();
  root.show();

  const auto parts = preview.parts();
  const editor::EditorBounds whole{preview.x(), preview.y(), preview.w(), preview.h()};
  expect(!parts.empty() && parts.front().role == editor::EditorRole::window &&
             parts.front().bounds.x == whole.x && parts.front().bounds.y == whole.y &&
             parts.front().bounds.width == whole.width &&
             parts.front().bounds.height == whole.height,
         "the preview's first part is the window behind every other part");
  for (const auto role :
       {editor::EditorRole::window, editor::EditorRole::toolbar, editor::EditorRole::sidebar,
        editor::EditorRole::label, editor::EditorRole::edit, editor::EditorRole::button,
        editor::EditorRole::checkbox, editor::EditorRole::status})
    expect(std::any_of(
               parts.begin(), parts.end(),
               [role](const editor::AppearancePreview::Part &part) { return part.role == role; }),
           "the preview shows every role a click can pick");
  for (const auto &part : parts) {
    const auto &box = part.bounds;
    const bool inside = box.x >= whole.x && box.y >= whole.y &&
                        box.x + box.width <= whole.x + whole.width &&
                        box.y + box.height <= whole.y + whole.height;
    const std::string detail =
        "every preview part lies inside the preview: role=" +
        std::to_string(static_cast<int>(part.role)) + " box=" + std::to_string(box.x) + "," +
        std::to_string(box.y) + " " + std::to_string(box.width) + "x" + std::to_string(box.height) +
        " preview=" + std::to_string(whole.width) + "x" + std::to_string(whole.height);
    expect(inside, inside ? std::string_view("every preview part lies inside the preview")
                          : std::string_view(detail));
    if (part.role == editor::EditorRole::window) continue;
    expect(box.width > 0 && box.height > 0, "every preview part has an area to click");
    const int cx = box.x + box.width / 2, cy = box.y + box.height / 2;
    expect(preview.role_at(cx, cy) == part.role,
           "clicking a part's centre picks that part's role, not one painted over it");
  }
  expect(!preview.role_at(-1, -1), "a point outside the preview picks no role");

  std::optional<editor::EditorRole> picked;
  int picks{};
  preview.on_pick([&](const editor::EditorRole role) {
    picked = role;
    ++picks;
  });
  const auto toolbar = std::find_if(parts.begin(), parts.end(), [](const auto &part) {
    return part.role == editor::EditorRole::toolbar;
  });
  if (expect(toolbar != parts.end(), "the preview has a menu bar part")) {
    const auto old_x = Fl::e_x, old_y = Fl::e_y;
    Fl::e_x = toolbar->bounds.x + toolbar->bounds.width / 2;
    Fl::e_y = toolbar->bounds.y + toolbar->bounds.height / 2;
    expect(preview.handle(FL_PUSH) == 1 && picked == editor::EditorRole::toolbar && picks == 1,
           "pressing the menu bar part picks the toolbar role");
    preview.deactivate();
    expect(preview.handle(FL_PUSH) == 0 && picks == 1, "an inactive preview picks nothing");
    preview.activate();
    Fl::e_x = old_x;
    Fl::e_y = old_y;
  }
  expect(preview.visible_focus() == 0,
         "the preview takes no focus; the Role choice is the keyboard path");

  for (const auto theme : {editor::EditorTheme::system, editor::EditorTheme::dark}) {
    editor::EditorAppearance appearance;
    appearance.theme = theme;
    editor::apply_editor_appearance(appearance, root);
    root.redraw();
    Fl::flush();
  }
  editor::apply_editor_appearance({}, root);
  root.hide();
}
