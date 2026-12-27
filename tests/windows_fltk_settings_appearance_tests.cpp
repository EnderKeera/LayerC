#include "windows_fltk_settings_fixture.hpp"
#include "kit/list_browser.hpp"
#include "platform/services.hpp"
#include <FL/fl_draw.H>
#include <FL/platform.H>

struct ContrastOverride {
  ~ContrastOverride() { platform::set_native_high_contrast_override(std::nullopt); }
};

std::uint32_t system_rgb(const int index) { return platform::native_rgb_value(GetSysColor(index)); }

void contrast_mapping_and_desktop_listener() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  const ContrastOverride reset;
  platform::set_native_high_contrast_override(false);
  expect(!editor::platform_contrast_palette(), "contrast forced off supplies no override");
  editor::EditorAppearance appearance;
  appearance.theme = editor::EditorTheme::plum;
  const auto role = static_cast<std::size_t>(editor::EditorRole::window);
  const auto button = static_cast<std::size_t>(editor::EditorRole::button);
  appearance.overrides[role].fill =
      editor::theme_role_colors(appearance, editor::EditorRole::window)->text;
  const auto saved = appearance;
  Fl_Double_Window window(220, 100, "Contrast fixture");
  window.end();
  window.show();
  editor::apply_editor_appearance(appearance, window);
  const auto normal_tokens = editor::current_editor_tokens();
  unsigned reapplies{};
  const HINSTANCE instance = GetModuleHandleW(nullptr);
  const auto reapply = [&] {
    ++reapplies;
    editor::reapply_editor_desktop_appearance(window);
  };
  std::optional<editor::WindowsDesktopListener> registrar(std::in_place, instance, reapply);
  std::optional<editor::WindowsDesktopListener> second(std::in_place, instance, reapply);
  const HWND target = registrar->native_handle();
  const HWND surviving = second->native_handle();
  if (!expect(surviving && surviving != target,
              "another listener creates a separate window using the same class"))
    return;
  if (!expect(target && !IsWindowVisible(target) && !GetWindow(target, GW_OWNER) &&
                  (GetWindowLongPtrW(target, GWL_STYLE) & WS_POPUP) &&
                  (GetWindowLongPtrW(target, GWL_EXSTYLE) & WS_EX_TOOLWINDOW),
              "desktop listener is an invisible, unowned top-level tool window"))
    return;
  platform::set_native_high_contrast_override(true);
  const auto palette = editor::platform_contrast_palette();
  if (!expect(palette.has_value(), "contrast forced on supplies the palette")) return;
  const auto fill = system_rgb(COLOR_WINDOW), text = system_rgb(COLOR_WINDOWTEXT);
  const auto face = system_rgb(COLOR_BTNFACE), button_text = system_rgb(COLOR_BTNTEXT);
  const auto gray = system_rgb(COLOR_GRAYTEXT), selection = system_rgb(COLOR_HIGHLIGHT);
  const auto on_selection = system_rgb(COLOR_HIGHLIGHTTEXT);
  for (std::size_t i = 0; i < palette->roles.size(); ++i) {
    const editor::RoleColors expected{i == button ? face : fill, i == button ? button_text : text,
                                      selection};
    expect(palette->roles[i] == expected, "each contrast role maps to its Windows system colors");
  }
  const editor::EditorTokens tokens{.background = fill,
                                    .panel = face,
                                    .input = fill,
                                    .border = text,
                                    .divider = gray,
                                    .text = text,
                                    .secondary = text,
                                    .subtext = text,
                                    .verbose = text,
                                    .disabled = gray,
                                    .button_hover = face,
                                    .row_hover = fill,
                                    .pressed = face,
                                    .accent = selection,
                                    .selection = selection,
                                    .on_accent = on_selection,
                                    .yes = text,
                                    .no = text,
                                    .warning = text,
                                    .accent_2 = text,
                                    .on_status = fill};
  expect(palette->tokens == tokens, "every contrast token maps to the DesignSystem table");
  Fl_Double_Window other(220, 100, "Second contrast fixture");
  other.end();
  other.show();
  SendMessageW(target, WM_SYSCOLORCHANGE, 0, 0);
  SendMessageW(target, WM_SETTINGCHANGE, SPI_SETHIGHCONTRAST, 0);
  SendMessageW(target, WM_THEMECHANGED, 0, 0);
  expect(!reapplies, "sent messages never repaint synchronously");
  expect(wait_for([&] { return reapplies == 1; }),
         "desktop notifications coalesce into one reapply");
  expect(editor::current_editor_tokens() == tokens &&
             Fl::get_color(window.color()) == (fill << 8U) &&
             Fl::get_color(other.color()) == (fill << 8U) &&
             Fl::get_color(FL_FOREGROUND_COLOR) == (text << 8U) &&
             Fl::get_color(Fl_Tooltip::color()) == (fill << 8U) &&
             Fl::get_color(Fl_Tooltip::textcolor()) == (text << 8U) &&
             Fl_Tooltip::size() == FL_NORMAL_SIZE &&
             Fl_Tooltip::wrap_width() + 2 * Fl_Tooltip::margin_width() ==
                 editor::kit::metric(editor::kit::Metric::tooltip_max),
         "all shown windows, global palette, draw tokens and tooltips switch together");
  platform::set_native_high_contrast_override(false);
  SendMessageW(target, WM_SETTINGCHANGE, SPI_SETHIGHCONTRAST, 0);
  expect(wait_for([&] { return reapplies == 2; }) &&
             editor::current_editor_tokens() == normal_tokens && appearance == saved &&
             Fl::get_color(window.color()) == (*saved.overrides[role].fill << 8U),
         "disabling contrast restores the preset and retained override");

  constexpr wchar_t listener_class[] = L"LayerC.LayerE.FLTK.Desktop";
  WNDCLASSW definition{};
  registrar.reset();
  expect(IsWindow(target) == FALSE && IsWindow(surviving) != FALSE &&
             GetClassInfoW(instance, listener_class, &definition) != FALSE,
         "destroying the registrar leaves the other listener and its class alive");
  const auto before = reapplies;
  SendMessageW(surviving, WM_SYSCOLORCHANGE, 0, 0);
  expect(wait_for([&] { return reapplies == before + 1; }),
         "the last surviving listener still reapplies on a system color change");
  second.reset();
  expect(GetClassInfoW(instance, listener_class, &definition) == FALSE,
         "destroying the last listener unregisters the class");
  const editor::WindowsDesktopListener fresh(instance, [] {});
  expect(fresh.native_handle() && IsWindow(fresh.native_handle()) != FALSE,
         "a new listener registers the class and creates a window again");
}

// DesignSystem.md, Roles: a contrast theme sets the overrides aside, so an
// unreadable override neither warns nor refuses while it is on.
// The status mark and the line after it, through nested content groups.
std::pair<std::string, bool> appearance_status_line(Fl_Group &group) {
  for (int i = 0; i < group.children(); ++i) {
    auto *widget = group.child(i);
    if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(widget)) {
      const auto *line = i + 1 < group.children() ? group.child(i + 1) : nullptr;
      return {line && line->label() ? line->label() : "", mark->kind() != editor::StatusKind::none};
    }
    if (auto *nested = widget->as_group()) {
      auto found = appearance_status_line(*nested);
      if (found.first != "<no mark>") return found;
    }
  }
  return {"<no mark>", false};
}

// The role band is progressive disclosure: open it before editing a role.
void show_advanced_colors(Fl_Window &modal) {
  auto *role = child(modal, "Control &role");
  auto *toggle = child(modal, "Show &advanced colors");
  if (!expect(role && toggle && !role->visible_r(),
              "Role starts hidden behind Show advanced colors"))
    return;
  child(modal, "Show &advanced colors")->do_callback();
  expect(role->visible_r() && toggle->label() &&
             std::string_view(toggle->label()) == "Hide &advanced colors",
         "Show advanced colors reveals Role as Hide advanced colors");
}

void appearance_contrast_theme_sets_floors_aside() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  const ContrastOverride reset;
  platform::set_native_high_contrast_override(true);
  Fl_Double_Window root(220, 100, "Appearance contrast fixture");
  root.end();
  root.show();
  struct Drive {
    bool delivered{}, quiet{};
    int attempts{};
  } drive;
  struct Step {
    static void tick(void *data) {
      auto &state = *static_cast<Drive *>(data);
      auto *modal = Fl::modal();
      if (!modal) {
        if (++state.attempts < 200) Fl::repeat_timeout(0.01, &Step::tick, data);
        return;
      }
      state.delivered = true;
      auto *role = dynamic_cast<editor::kit::ListBrowser *>(child(*modal, "Control &role"));
      auto *text = dynamic_cast<Fl_Input *>(child(*modal, "Role text"));
      auto *apply = child(*modal, "OK");
      if (!role || !text || !apply) {
        modal->hide();
        return;
      }
      show_advanced_colors(*modal);
      role->value(static_cast<int>(editor::EditorRole::list) + 1);
      role->do_callback();
      text->value("#000000");
      text->do_callback();
      const auto [line, warning] = appearance_status_line(*modal);
      state.quiet = !warning && line == "A contrast theme is on, so Windows colors are in use.";
      apply->do_callback();
      if (modal->shown()) modal->hide();
    }
  };
  Fl::add_timeout(0.01, &Step::tick, &drive);
  const auto result = editor::edit_editor_appearance({}, root, nullptr, nullptr);
  Fl::remove_timeout(&Step::tick, &drive);
  expect(drive.delivered && drive.quiet,
         "the contrast notice replaces the warning line and shows no warning glyph");
  expect(result && result->overrides[static_cast<std::size_t>(editor::EditorRole::list)].text == 0U,
         "Apply keeps the set-aside override while a contrast theme is on");
  platform::set_native_high_contrast_override(false);
  editor::apply_editor_appearance({}, root);
}

using ModalAction = std::function<void(Fl_Window &)>;

bool drive_appearance_dialogs(const std::function<void()> &run,
                              const std::initializer_list<ModalAction> actions) {
  struct Drive {
    const ModalAction *next, *end;
    int attempts{};
    static void tick(void *data) {
      auto &self = *static_cast<Drive *>(data);
      if (auto *modal = Fl::modal()) {
        (*self.next++)(*modal);
        if (modal->shown()) modal->hide();
      }
      if (self.next != self.end && ++self.attempts < 200)
        Fl::repeat_timeout(0.01, &Drive::tick, data);
    }
    ~Drive() { Fl::remove_timeout(&Drive::tick, this); }
  } drive{actions.begin(), actions.end()};
  if (drive.next != drive.end) Fl::add_timeout(0.01, &Drive::tick, &drive);
  run();
  return drive.next == drive.end;
}

// Runs `action` on the Appearance dialog once FLTK has mapped it.
std::optional<editor::EditorAppearance>
drive_appearance(Fl_Window &root, ModalAction action, bool &delivered,
                 const editor::EditorAppearance &initial = {}) {
  std::optional<editor::EditorAppearance> result;
  delivered = drive_appearance_dialogs(
      [&] { result = editor::edit_editor_appearance(initial, root, nullptr, nullptr); },
      {std::move(action)});
  return result;
}

void appearance_contrast_theme_sets_fixed_ink_aside() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  const ContrastOverride reset;
  platform::set_native_high_contrast_override(false);
  editor::EditorApp app;
  app.build();
  using Access = editor::EditorAppTestAccess;
  auto &root = Access::window(app);
  auto *profiles = Access::profiles(app);
  auto *preview = Access::preview(app);
  root.show();
  Fl::check();

  editor::EditorAppearance draft;
  constexpr auto role = editor::EditorRole::sidebar;
  constexpr auto index = static_cast<std::size_t>(role);
  draft.overrides[index].fill = 0x444444;
  draft.overrides[index].text = 0xFFFFFF;
  draft.overrides[index].disabled = 0xABABAB;
  const auto pairs = editor::painted_text_pairs(root, profiles, preview, true);
  const auto failure =
      editor::first_role_contrast_failure(draft, editor::SystemRoleColors{}, pairs);
  expect(failure && failure->purpose == editor::PaintedPurpose::empty_list_hint &&
             failure->ground == role,
         "this would be a Profile list fixed-ink failure without a contrast theme");

  platform::set_native_high_contrast_override(true);
  std::optional<editor::EditorAppearance> result;
  const auto delivered = drive_appearance_dialogs(
      [&] { result = editor::edit_editor_appearance(draft, root, profiles, preview); },
      {[](Fl_Window &modal) {
        auto *apply = child(modal, "OK");
        const auto [line, warning] = appearance_status_line(modal);
        expect(!warning && line == "A contrast theme is on, so Windows colors are in use.",
               "the contrast notice replaces the fixed-ink warning");
        if (expect(apply, "Appearance has an Apply action")) apply->do_callback();
      }});
  expect(delivered && result == draft,
         "the contrast theme sets aside the fixed-ink floor without losing the draft");
  platform::set_native_high_contrast_override(false);
  editor::apply_editor_appearance({}, root, profiles, preview);
}

void appearance_command_retries_after_failed_merge_read() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  const ContrastOverride reset;
  platform::set_native_high_contrast_override(false);
  platform::EditorAppearanceSettings saved;
  saved.theme = platform::EditorTheme::plum;
  if (!expect(static_cast<bool>(platform::write_editor_appearance(saved)),
              "seed a readable startup appearance"))
    return;
  editor::EditorApp app;
  app.build();
  app.show();
  expect(app.appearance().theme == editor::EditorTheme::plum,
         "the editor loads the readable startup record");
  const auto run = [&] { app.command(editor::EditorCommand::options); };
  expect(
      drive_appearance_dialogs(
          run, {[&](Fl_Window &modal) {
            auto *customize = child(modal, "&Customize colors...");
            auto *theme = dynamic_cast<Fl_Choice *>(child(modal, "Theme &preset"));
            auto *apply = child(modal, "OK");
            if (!expect(customize && theme && apply, "Options offers presets and the role editor"))
              return;
            expect(drive_appearance_dialogs(
                       [&] { customize->do_callback(); }, {[](Fl_Window &colors) {
                         auto *preset = dynamic_cast<Fl_Choice *>(child(colors, "&Preset"));
                         auto *ok = child(colors, "OK");
                         if (!expect(preset && ok, "Customize colors opens the role editor"))
                           return;
                         preset->value(static_cast<int>(editor::EditorTheme::teal));
                         preset->do_callback();
                         ok->do_callback();
                       }}),
                   "the nested role editor ran");
            const auto unchanged = platform::read_editor_appearance();
            expect(theme->value() == 1 && app.appearance().theme == editor::EditorTheme::plum &&
                       unchanged.value && unchanged.value->theme == saved.theme,
                   "the nested choice updates only the Options draft");
            auto *advanced =
                dynamic_cast<Fl_Check_Button *>(child(modal, "&Show advanced settings"));
            if (!expect(advanced && !advanced->value(), "Options starts from the live basic view"))
              return;
            advanced->value(1);
            advanced->do_callback();
            if (!expect(invalidate_appearance(),
                        "the saved record becomes unreadable before Apply"))
              return;
            expect(drive_appearance_dialogs([&] { apply->do_callback(); }, {[](Fl_Window &prompt) {
                                              expect(child(prompt, unreadable_appearance_text),
                                                     "the refusal explains the unreadable record");
                                            }}) &&
                       modal.shown(),
                   "the refused save keeps Options open");
          }}),
      "the first Options dialog ran");
  using Access = editor::EditorAppTestAccess;
  expect(Access::status_kind(app) == editor::StatusKind::warning && !app.advanced_shown() &&
             !editor::load_editor_advanced_view() &&
             app.appearance().theme == editor::EditorTheme::plum &&
             platform::read_editor_appearance().failed(),
         "a failed write restores the applied theme without replacing the unreadable record");

  app.command(editor::EditorCommand::advanced_view);
  expect(
      drive_appearance_dialogs(
          run, {[](Fl_Window &modal) {
            auto *advanced =
                dynamic_cast<Fl_Check_Button *>(child(modal, "&Show advanced settings"));
            if (!expect(advanced && advanced->value(),
                        "Options reflects the advanced keyboard command"))
              return;
            advanced->value(0);
            advanced->do_callback();
            auto *theme = dynamic_cast<Fl_Choice *>(child(modal, "Theme &preset"));
            auto *ok = child(modal, "OK");
            if (!expect(theme && ok, "Options can retry a direct preset change")) return;
            theme->value(1);
            theme->do_callback();
            expect(
                drive_appearance_dialogs(
                    [&] { ok->do_callback(); }, {[](Fl_Window &prompt) {
                      auto *proceed = child(prompt, "Continue");
                      if (expect(
                              proceed &&
                                  child(prompt,
                                        std::string(unreadable_appearance_text) +
                                            "\nApplying a new choice replaces the saved settings."),
                              "retry explains the failure and asks for replacement consent"))
                        proceed->do_callback();
                    }}),
                "the consent prompt ran");
          }}),
      "the second Options dialog ran");
  const auto replaced = platform::read_editor_appearance();
  expect(Access::status_kind(app) == editor::StatusKind::success && !app.advanced_shown() &&
             !editor::load_editor_advanced_view() && replaced.value &&
             app.appearance().theme == editor::EditorTheme::teal &&
             editor::to_editor_appearance(*replaced.value) == app.appearance(),
         "after consent the command saves a valid replacement");
}

// The warning line after the dialog's status mark, and whether it warns.
std::pair<std::string, bool> appearance_line(Fl_Window &modal) {
  return appearance_status_line(modal);
}

// review layer55 F-01: FLTK's Appearance measures the record it shares with Win32.
void appearance_shared_record_floors() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  const ContrastOverride reset;
  platform::set_native_high_contrast_override(false);
  constexpr auto buttons = static_cast<std::size_t>(editor::EditorRole::button);
  const auto seed = [](const std::uint32_t hover) {
    platform::EditorAppearanceSettings native;
    native.overrides[buttons].fields = platform::editor_hover;
    native.overrides[buttons].hover = hover;
    return static_cast<bool>(platform::write_editor_appearance(native));
  };
  if (!expect(seed(0x101010U), "seed a dark Buttons hover")) return;
  auto white_text = editor::load_platform_appearance().appearance;
  white_text.overrides[buttons].text = 0xFFFFFFU;
  expect(!editor::shared_appearance_failure(white_text),
         "white text reads on the loaded dark hover of the shared record");
  if (!expect(seed(0xFFFFFFU), "seed a white Buttons hover")) return;
  const auto initial = editor::load_platform_appearance().appearance;
  white_text = initial;
  white_text.overrides[buttons].text = 0xFFFFFFU;
  const std::string refusal =
      "Buttons: Text / Hover contrast is 1.0:1; at least 4.5:1 is required.";
  const auto failure = editor::shared_appearance_failure(white_text);
  expect(failure && failure->role == editor::EditorRole::button &&
             failure->pair == editor::ContrastPairKind::text_hover && !failure->ground &&
             editor::role_contrast_failure_text(*failure) == refusal,
         "white text on the loaded white hover refuses in the shared words");
  expect(!editor::shared_appearance_failure({}),
         "an unset FLTK hover is not reintroduced from the shared record");

  Fl_Double_Window root(220, 100, "Appearance shared record fixture");
  root.end();
  root.show();
  bool delivered{}, warned{}, described{}, refused{};
  const auto refused_result = drive_appearance(
      root,
      [&](Fl_Window &modal) {
        auto *role = dynamic_cast<editor::kit::ListBrowser *>(child(modal, "Control &role"));
        auto *text = dynamic_cast<Fl_Input *>(child(modal, "Role text"));
        auto *apply = child(modal, "OK");
        if (!role || !text || !apply) return;
        show_advanced_colors(modal);
        role->value(static_cast<int>(buttons) + 1);
        role->do_callback();
        text->value("#FFFFFF");
        text->do_callback();
        const auto [line, warning] = appearance_line(modal);
        warned = line == refusal && warning;
        described = editor::accessibility::accessible_description(*text) == refusal;
        role->value(1);
        role->do_callback();
        if (auto *toggle = child(modal, "Hide &advanced colors")) toggle->do_callback();
        expect(!role->visible_r(), "hiding advanced colors hides Role again");
        apply->do_callback();
        refused = modal.shown() && role->value() == static_cast<int>(buttons) + 1 &&
                  role->visible_r() && Fl::focus() == text &&
                  appearance_line(modal).first == refusal;
      },
      delivered, initial);
  expect(delivered && warned, "the dialog warns with the shared record's refusal");
  expect(described, "the role text field is described by the warning line");
  expect(refused, "Apply refuses the loaded pair, selects Buttons and focuses its text");
  expect(!refused_result, "the unreadable loaded hover draft was not applied");
  const auto kept = platform::read_editor_appearance();
  expect(kept.value && kept.value->overrides[buttons].fields == platform::editor_hover &&
             kept.value->overrides[buttons].hover == 0xFFFFFFU,
         "the refused draft leaves the shared record unchanged");

  const auto default_hover_result = drive_appearance(
      root,
      [&](Fl_Window &modal) {
        auto *role = dynamic_cast<editor::kit::ListBrowser *>(child(modal, "Control &role"));
        auto *text = dynamic_cast<Fl_Input *>(child(modal, "Role text"));
        auto *apply = child(modal, "OK");
        auto *selection = dynamic_cast<Fl_Input *>(child(modal, "Role selection"));
        if (!expect(role && text && apply && selection,
                    "the dialog owns the Buttons color controls"))
          return;
        show_advanced_colors(modal);
        role->value(static_cast<int>(buttons) + 1);
        role->do_callback();
        const std::string hover_refusal =
            "Buttons: Text / Hover contrast is 4.3:1; at least 4.5:1 is required.";
        selection->value("#1F1F1F");
        text->value("#9D9D9D");
        text->do_callback();
        const auto [hover_line, hover_warning] = appearance_line(modal);
        expect(hover_warning && hover_line == hover_refusal,
               "the dialog warns on the painted Buttons hover fill");
        expect(editor::accessibility::accessible_description(*text) == hover_refusal,
               "the Buttons text field is described by the hover warning");
        expect(selection->take_focus(), "move focus away from Buttons text before Apply");
        apply->do_callback();
        expect(modal.shown() && Fl::focus() == text &&
                   appearance_line(modal).first == hover_refusal,
               "Apply refuses the painted hover pair and focuses Buttons text");
      },
      delivered);
  expect(delivered && !default_hover_result, "the unreadable default hover draft was not applied");

  // A contrast theme sets every floor aside, the shared record's included.
  platform::set_native_high_contrast_override(true);
  bool quiet{};
  const auto contrast_result = drive_appearance(
      root,
      [&](Fl_Window &modal) {
        auto *role = dynamic_cast<editor::kit::ListBrowser *>(child(modal, "Control &role"));
        auto *text = dynamic_cast<Fl_Input *>(child(modal, "Role text"));
        auto *apply = child(modal, "OK");
        if (!role || !text || !apply) return;
        show_advanced_colors(modal);
        role->value(static_cast<int>(buttons) + 1);
        role->do_callback();
        text->value("#FFFFFF");
        text->do_callback();
        const auto [line, warning] = appearance_line(modal);
        quiet = !warning && line == "A contrast theme is on, so Windows colors are in use.";
        apply->do_callback();
      },
      delivered, initial);
  expect(delivered && quiet, "a contrast theme shows its notice instead of the shared refusal");
  expect(contrast_result && contrast_result->overrides[buttons].text == 0xFFFFFFU &&
             contrast_result->overrides[buttons].hover == 0xFFFFFFU,
         "Apply keeps the loaded hover and edited text while a contrast theme is on");
  platform::set_native_high_contrast_override(false);
  const auto six_parts = drive_appearance(
      root,
      [](Fl_Window &modal) {
        auto *role = dynamic_cast<editor::kit::ListBrowser *>(child(modal, "Control &role"));
        auto *apply = child(modal, "OK");
        if (!expect(role && apply, "Appearance owns Role and Apply")) return;
        show_advanced_colors(modal);
        role->value(static_cast<int>(buttons) + 1);
        role->do_callback();
        const std::pair<const char *, const char *> edits[]{
            {"Role fill", "#303030"},  {"Role text", "#F0F0F0"},      {"Role border", "#303030"},
            {"Role hover", "#454545"}, {"Role selection", "#3C434B"}, {"Role disabled", "#91B7D1"}};
        for (const auto &[label, value] : edits) {
          auto *field = dynamic_cast<Fl_Input *>(child(modal, label));
          if (!expect(field, label)) return;
          field->value(value);
        }
        apply->do_callback();
      },
      delivered);
  if (expect(delivered && six_parts, "Apply accepts all six edited parts and a 1:1 border") &&
      expect(!editor::save_platform_appearance(*six_parts, false),
             "save the edited Windows record")) {
    const auto record = platform::read_editor_appearance();
    const auto fields = platform::editor_fill | platform::editor_text | platform::editor_border |
                        platform::editor_hover | platform::editor_selection |
                        platform::editor_disabled;
    expect(record.value && record.value->overrides[buttons].fields == fields &&
               record.value->overrides[buttons].border == 0x303030U &&
               record.value->overrides[buttons].hover == 0x454545U &&
               record.value->overrides[buttons].disabled == 0x91B7D1U,
           "the Windows record stores all six edited bits and the new colors");
  }
  editor::apply_editor_appearance({}, root);
}

void fltk_uses_native_monospace_face() {
  editor::install_editor_style();
  const std::wstring_view native_face(platform::native_monospace_face());
  const std::string_view fltk_face(Fl::get_font_name(FL_COURIER));
  expect((native_face == L"Cascadia Mono" && fltk_face == "Cascadia Mono") ||
             (native_face == L"Consolas" && fltk_face == "Consolas"),
         "FLTK uses the same installed mono face as the native editor");
}

void fltk_uses_native_desktop_font() {
  editor::install_editor_style();
  const auto font = editor::desktop_font();
  if (!expect(font.has_value() && font->pixels.has_value() && *font->pixels > 0,
              "the desktop publishes a proportional font with a pixel size"))
    return;
  static constexpr std::array<Fl_Font, 4> faces{FL_HELVETICA, FL_HELVETICA_BOLD,
                                                FL_HELVETICA_ITALIC, FL_HELVETICA_BOLD_ITALIC};
  static constexpr std::array<const char *, 4> prefixes{" ", "B", "I", "P"};
  bool raw_names = !font->family.empty();
  for (std::size_t index = 0; index < faces.size(); ++index) {
    const std::string expected = prefixes[index] + font->family;
    raw_names = raw_names && std::string_view(Fl::get_font(faces[index])) == expected;
  }
  expect(raw_names, "FLTK's four proportional faces raw-name the prefixed native family");
  Fl_Double_Window window(320, 180, "Desktop font fixture");
  window.end();
  window.show();
  window.make_current();
  fl_font(FL_HELVETICA, *font->pixels);
  fl_draw("LayerC", 10, 20);
  std::array<wchar_t, 64> face{};
  const int copied = GetTextFaceW(fl_win32_gc(), 64, face.data());
  Fl::check();
  const auto wide = layerc::core::try_utf8_to_wide(font->family);
  expect(copied > 0 && wide && std::wstring_view(face.data()) == *wide,
         "GDI maps the FLTK proportional face to the native desktop family");
}

void appearance_primary_button_and_system_floors() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  const ContrastOverride reset;
  platform::set_native_high_contrast_override(false);
  editor::install_editor_style();
  Fl_Double_Window root(260, 160, "Appearance primary fixture");
  root.end();
  root.show();

  const auto ratio = [](Fl_Color a, Fl_Color b) {
    return editor::rgb_contrast_ratio(Fl::get_color(a) >> 8U, Fl::get_color(b) >> 8U);
  };
  bool delivered{};
  const auto fixed = drive_appearance(
      root,
      [&](Fl_Window &modal) {
        auto *accent = dynamic_cast<Fl_Input *>(child(modal, "Accent #RRGGBB"));
        auto *apply = dynamic_cast<Fl_Button *>(child(modal, "OK"));
        if (!expect(accent && apply, "Appearance owns the accent field and primary Apply")) return;
        accent->value("#888888");
        accent->do_callback();
        const auto [line, warning] = appearance_line(modal);
        expect(ratio(apply->labelcolor(), apply->color()) < 4.5 && warning &&
                   line.find("on the primary button accent") != std::string::npos &&
                   editor::accessibility::accessible_description(*accent) == line,
               "actual 3.54:1 primary ink triggers the visible and accessible refusal");
        apply->do_callback();
        expect(modal.shown() && Fl::focus() == accent &&
                   platform::read_editor_appearance().missing(),
               "refusing an unreadable accent focuses its field and leaves the registry alone");
        accent->value("#909090");
        accent->do_callback();
        const auto [pressed_line, pressed_warning] = appearance_line(modal);
        expect(ratio(apply->labelcolor(), apply->color()) >= 4.5 &&
                   ratio(apply->labelcolor(), apply->selection_color()) < 4.5 && pressed_warning &&
                   pressed_line.find("primary button pressed fill") != std::string::npos,
               "a readable idle color can still refuse the pressed button pair");
        accent->value("");
        accent->do_callback();
        expect(appearance_line(modal).first.empty() &&
                   ratio(apply->labelcolor(), apply->color()) >= 4.5 &&
                   ratio(apply->labelcolor(), apply->selection_color()) >= 4.5 &&
                   ratio(fl_contrast(apply->labelcolor(), apply->selection_color()),
                         apply->selection_color()) >= 4.5,
               "the restored preset paints readable idle and both pressed inks");
        apply->do_callback();
      },
      delivered);
  expect(delivered && fixed == editor::EditorAppearance{}, "reset accent allows Apply");

  // Every published preset passes the primary floors in the editor and in the
  // shared record. System follows the Windows accent, which this fixture does
  // not control.
  bool presets_readable{};
  (void)drive_appearance(
      root,
      [&](Fl_Window &modal) {
        auto *theme = dynamic_cast<Fl_Choice *>(child(modal, "&Preset"));
        auto *apply = dynamic_cast<Fl_Button *>(child(modal, "OK"));
        auto *cancel = child(modal, "Cancel");
        if (!expect(theme && apply && cancel, "Appearance owns Preset, OK and Cancel")) return;
        presets_readable = true;
        for (int index = 0; index < static_cast<int>(editor::EditorTheme::count); ++index) {
          theme->value(index);
          theme->do_callback();
          editor::EditorAppearance preset;
          preset.theme = static_cast<editor::EditorTheme>(index);
          const bool system_theme = preset.theme == editor::EditorTheme::system;
          const auto pressed = apply->selection_color();
          const bool readable =
              appearance_line(modal).first.empty() && !editor::shared_appearance_failure(preset) &&
              (system_theme || (ratio(apply->labelcolor(), apply->color()) >= 4.5 &&
                                ratio(apply->labelcolor(), pressed) >= 4.5 &&
                                ratio(fl_contrast(apply->labelcolor(), pressed), pressed) >= 4.5));
          const std::string name = theme->text() ? theme->text() : "?";
          presets_readable =
              expect(readable, (name + " clears the primary floors").c_str()) && presets_readable;
        }
        cancel->do_callback();
      },
      delivered);
  expect(delivered && presets_readable, "no published preset refuses its own primary Apply");

  editor::EditorAppearance system;
  system.theme = editor::EditorTheme::system;
  expect(!editor::shared_appearance_failure(system), "untouched System colors never refuse");
  system.accent = 0x888888U;
  const auto native_accent = editor::shared_appearance_failure(system);
  expect(native_accent && native_accent->primary_button &&
             native_accent->pair == editor::ContrastPairKind::text_fill,
         "an explicit System accent checks the same native primary pair");
  system.accent.reset();
  expect(!editor::save_platform_appearance(system, false), "save the untouched System palette");

  constexpr auto buttons = static_cast<std::size_t>(editor::EditorRole::button);
  platform::EditorAppearanceSettings later;
  later.theme = platform::EditorTheme::system;
  later.accent = 0xD88E4BU;
  later.overrides.front().fields = platform::editor_border;
  later.overrides[buttons].fields = platform::editor_hover;
  later.overrides[buttons].hover = 0xF3F3F3U;
  if (!expect(static_cast<bool>(platform::write_editor_appearance(later)),
              "a later registry record carries an unreadable hover"))
    return;
  const auto loaded = editor::load_platform_appearance();
  const auto hover = editor::shared_appearance_failure(loaded.appearance);
  expect(loaded.error.empty() && hover && hover->role == editor::EditorRole::button &&
             hover->pair == editor::ContrastPairKind::text_hover && !hover->primary_button,
         "a loaded System hover checks its pair even with an unrelated border override");
  const auto refused = editor::save_platform_appearance(loaded.appearance, false);
  const auto kept = platform::read_editor_appearance();
  expect(refused && !refused->unreadable &&
             refused->text.find("Buttons: Text / Hover contrast is 1.0:1") != std::string::npos &&
             kept.value && kept.value->accent == later.accent &&
             kept.value->overrides[buttons].hover == 0xF3F3F3U,
         "persistence rechecks the merged record without replacing it on refusal");
  editor::apply_editor_appearance({}, root);
}

void caption_decoration_and_pruning() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  const ContrastOverride reset;
  platform::set_native_high_contrast_override(false);
  editor::WindowsWindowDecorator decorator;
  Fl_Double_Window first(220, 100, "Caption fixture");
  first.end();
  first.show();
  editor::EditorAppearance dark;
  dark.theme = editor::EditorTheme::dark;
  editor::apply_editor_appearance(dark, first);
  const auto check_frame = [](Fl_Window &window) {
    const auto toolbar = editor::current_editor_toolbar_colors();
    const std::array attributes{35UL, 34UL, 36UL}; // Caption, border, text (Windows 11).
    const std::array expected{platform::native_color_ref(toolbar.fill),
                              platform::native_color_ref(editor::current_editor_tokens().divider),
                              platform::native_color_ref(toolbar.text)};
    for (std::size_t i = 0; i < attributes.size(); ++i) {
      COLORREF actual{};
      const auto result =
          DwmGetWindowAttribute(fl_xid(&window), attributes[i], &actual, sizeof(actual));
      if (result == E_INVALIDARG || result == E_NOTIMPL) {
        std::puts("[skip] DWM does not read caption colours back on this Windows version.");
        return;
      }
      expect(SUCCEEDED(result) && actual == expected[i], "DWM reads back the current role color");
    }
  };
  expect(decorator.decorated_window_count() == 1, "appearance refresh decorates the shown window");
  check_frame(first);
  Fl_Double_Window later(220, 100, "Later caption fixture");
  later.end();
  later.show();
  expect(wait_for([&] { return decorator.decorated_window_count() == 2; }),
         "first paint decorates a later captioned window");
  check_frame(later);
  platform::set_native_high_contrast_override(true);
  editor::reapply_editor_desktop_appearance(first);
  check_frame(first);
  check_frame(later);
  const HWND old = fl_xid(&later);
  later.hide();
  decorator.refresh();
  expect(!IsWindow(old) && decorator.decorated_window_count() == 1, "destroyed HWND is pruned");
}

void dpi_changes_keep_text_scale() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  editor::WindowsWindowDecorator decorator;
  constexpr float desktop = 1.15F, stored = 1.30F;
  editor::kit::set_desktop_text_scale(desktop);
  expect(static_cast<bool>(platform::write_editor_text_scale(130)), "seed editor text size");
  editor::load_startup_text_scale();
  Fl_Double_Window window(220, 100, "DPI fixture");
  window.end();
  window.show();
  window.wait_for_expose();
  const auto native = fl_xid(&window);
  const int screen = window.screen_num();
  float dpi{}, vertical{};
  Fl::screen_dpi(dpi, vertical, screen);
  RECT position{};
  if (!expect(native && GetWindowRect(native, &position) && dpi > 0,
              "shown editor window and initial DPI"))
    return;
  const auto different = static_cast<WORD>(dpi == 144.0F ? dpi - 24.0F : dpi + 24.0F);
  SendMessageW(native, WM_DPICHANGED, MAKEWPARAM(different, different),
               reinterpret_cast<LPARAM>(&position));
  const float raw = static_cast<float>(different) / 96.0F;
  expect(std::abs(Fl::screen_scale(screen) - raw) < 1e-3F,
         "FLTK drops the multiplier on a sent same-screen DPI change");
  InvalidateRect(native, nullptr, FALSE);
  expect(
      wait_for([&] { return std::abs(Fl::screen_scale(screen) - raw * desktop * stored) < 1e-3F; }),
      "next paint restores both multipliers once for the changed screen");
  if (Fl::screen_count() > 1) {
    const int destination = (screen + 1) % Fl::screen_count();
    int x{}, y{}, width{}, height{};
    Fl::screen_xywh(x, y, width, height, destination);
    const float scale = Fl::screen_scale(destination);
    const LONG left = static_cast<LONG>(std::lround(static_cast<float>(x + width / 2) * scale));
    const LONG top = static_cast<LONG>(std::lround(static_cast<float>(y + height / 2) * scale));
    RECT suggested{left - 100, top - 50, left + 100, top + 50};
    float destination_dpi{};
    Fl::screen_dpi(destination_dpi, vertical, destination);
    const auto message_dpi = static_cast<WORD>(destination_dpi);
    SendMessageW(native, WM_DPICHANGED, MAKEWPARAM(message_dpi, message_dpi),
                 reinterpret_cast<LPARAM>(&suggested));
    InvalidateRect(native, nullptr, FALSE);
    Fl::check();
    expect(window.screen_num() == destination &&
               std::abs(Fl::screen_scale(destination) - scale) < 1e-3F,
           "a cross-screen move retains the destination's already-composed scale");
    SendMessageW(native, WM_DPICHANGED, MAKEWPARAM(different, different),
                 reinterpret_cast<LPARAM>(&position));
  } else {
    std::puts("[skip] Synthetic cross-screen WM_DPICHANGED needs a second logical display.");
  }
  const auto original = static_cast<WORD>(dpi);
  SendMessageW(native, WM_DPICHANGED, MAKEWPARAM(original, original),
               reinterpret_cast<LPARAM>(&position));
  InvalidateRect(native, nullptr, FALSE);
  Fl::check();
  editor::kit::set_desktop_text_scale(1.0F);
  expect(static_cast<bool>(platform::write_editor_text_scale(100)), "reset test text size");
  editor::load_startup_text_scale();
}
