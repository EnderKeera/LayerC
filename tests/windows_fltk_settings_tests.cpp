#include "windows_fltk_settings_fixture.hpp"

#include <FL/Fl_Multiline_Output.H>
#include <FL/fl_draw.H>

#include <algorithm>

namespace layerc::editor {
DaemonHub &product_daemon_hub() {
  static DaemonHub hub(DaemonHubEnvironment{
      .pipe_name = L"\\\\.\\pipe\\LayerC.FltkSettingsTests." +
                   std::to_wstring(GetCurrentProcessId()) + L"." +
                   std::to_wstring(GetTickCount64()),
      .expected_server_process_id = GetCurrentProcessId(),
      .start_daemon = {},
      .signal_reload = {},
  });
  return hub;
}
} // namespace layerc::editor

using layerc::test::settings_fixture::count_reload;
using layerc::test::settings_fixture::reloads;

namespace {
void appearance_mapping() {
  for (const auto theme :
       {editor::EditorTheme::copper, editor::EditorTheme::teal, editor::EditorTheme::plum,
        editor::EditorTheme::system, editor::EditorTheme::dark}) {
    editor::EditorAppearance source;
    source.theme = theme;
    for (const auto accent :
         {std::optional<std::uint32_t>{}, std::optional<std::uint32_t>{0x876543U}}) {
      source.accent = accent;
      for (std::size_t i = 0; i < source.overrides.size(); ++i) {
        const auto n = static_cast<std::uint32_t>(i);
        source.overrides[i] = {.fill = n,
                               .text = n + 10U,
                               .border = n + 20U,
                               .hover = n + 30U,
                               .selection = n + 40U,
                               .disabled = n + 50U};
      }
      const auto native = editor::merge_editor_appearance(source, {});
      expect(native.theme == static_cast<platform::EditorTheme>(theme) &&
                 native.accent == accent.value_or(0),
             "theme and preset/explicit accent map");
      for (const auto &role : native.overrides)
        expect(role.fields == (platform::editor_fill | platform::editor_text |
                               platform::editor_border | platform::editor_hover |
                               platform::editor_selection | platform::editor_disabled),
               "all six parts map to their shared role bits");
      expect(editor::to_editor_appearance(native) == source,
             "appearance round trips for each theme");
    }
  }
  editor::EditorAppearance black;
  black.accent = 0;
  expect(editor::merge_editor_appearance(black, {}).accent == 0x010101U,
         "explicit black does not become the preset accent");
}

void shared_appearance_record() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  platform::EditorAppearanceSettings native;
  for (auto &role : native.overrides) {
    role.fields = platform::editor_fill | platform::editor_border | platform::editor_hover |
                  platform::editor_disabled;
    role.fill = 7;
    role.border = 1;
    role.hover = 2;
    role.disabled = 0x808080U;
  }
  if (!expect(static_cast<bool>(platform::write_editor_appearance(native)),
              "seed Win32 appearance"))
    return;
  const auto loaded = editor::load_platform_appearance();
  if (!expect(loaded.error.empty() && loaded.appearance == editor::to_editor_appearance(native),
              "FLTK loads the shared appearance record"))
    return;
  auto choice = loaded.appearance;
  choice.theme = editor::EditorTheme::plum;
  choice.overrides.front().border.reset();
  choice.overrides.front().selection = 0;
  for (auto &part : choice.overrides) part.fill.reset();
  expect(!editor::save_platform_appearance(choice, false),
         "save through the FLTK appearance store");
  const auto saved = platform::read_editor_appearance();
  if (!expect(saved.value.has_value(), "Win32 reads FLTK's save")) return;
  for (std::size_t i = 0; i < saved.value->overrides.size(); ++i) {
    const auto &role = saved.value->overrides[i];
    constexpr auto preserved = platform::editor_hover | platform::editor_disabled;
    const auto fields = preserved | (i == 0 ? platform::editor_selection : platform::editor_border);
    expect(role.fields == fields && role.fill == 0 && role.border == (i == 0 ? 0U : 1U) &&
               role.hover == 2 && role.disabled == 0x808080U,
           "the save clears unset parts and preserves the mapped role parts");
  }
  expect(editor::load_platform_appearance().appearance == choice, "FLTK reads its saved choice");
}

int shortcut(Fl_Window &window, const int key, const int modifiers, char *text) {
  const auto prior_key = Fl::e_keysym;
  const auto prior_state = Fl::e_state;
  auto *const prior_text = Fl::e_text;
  const auto prior_length = Fl::e_length;
  Fl::e_keysym = key;
  Fl::e_state = modifiers;
  Fl::e_text = text;
  Fl::e_length = 1;
  const int handled = Fl::handle(FL_SHORTCUT, &window);
  Fl::e_keysym = prior_key;
  Fl::e_state = prior_state;
  Fl::e_text = prior_text;
  Fl::e_length = prior_length;
  return handled;
}

void unreadable_appearance_record_requires_consent() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  constexpr auto buttons = static_cast<std::size_t>(editor::EditorRole::button);
  platform::EditorAppearanceSettings native;
  native.overrides[buttons].fields = platform::editor_hover;
  native.overrides[buttons].hover = 0x101010U;
  if (!expect(static_cast<bool>(platform::write_editor_appearance(native)) &&
                  platform::read_editor_appearance().value.has_value(),
              "the retained hover starts in a readable record"))
    return;
  if (!expect(invalidate_appearance(), "seed an invalid structured record")) return;
  for (const auto &loaded :
       {editor::load_platform_appearance(), editor::load_startup_appearance().editor})
    expect(loaded.appearance == editor::EditorAppearance{} &&
               loaded.error ==
                   "The editor appearance settings could not be read; defaults are in use.",
           "invalid record or failed migration reports defaults");

  editor::EditorAppearance choice;
  choice.theme = editor::EditorTheme::plum;
  const auto before = platform::read_layerc_registry_binary(L"EditorAppearance", 1024);
  const auto refused = editor::save_platform_appearance(choice, false);
  const auto after = platform::read_layerc_registry_binary(L"EditorAppearance", 1024);
  expect(refused && refused->unreadable && refused->text == unreadable_appearance_text,
         "a failed merge read is refused without consent");
  expect(before.value && before.value == after.value,
         "refusing an unreadable merge writes no bytes");

  if (!expect(static_cast<bool>(platform::write_editor_appearance(native)),
              "restore a readable record"))
    return;
  expect(!editor::save_platform_appearance(choice, false),
         "retry merges the readable record without consent");
  const auto merged = platform::read_editor_appearance();
  expect(merged.value && merged.value->overrides[buttons].fields == 0 &&
             editor::to_editor_appearance(*merged.value) == choice,
         "the saved choice clears the fresh record's Hover when unset");

  if (!expect(invalidate_appearance(), "the merge read fails again")) return;
  expect(!editor::save_platform_appearance(choice, true), "consent replaces the unreadable record");
  const auto replaced = platform::read_editor_appearance();
  expect(replaced.value && replaced.value->overrides[buttons].fields == 0 &&
             editor::to_editor_appearance(*replaced.value) == choice,
         "replacement writes a valid record starting from defaults");
}

void startup_migrates_legacy_appearance() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  expect(static_cast<bool>(platform::write_layerc_registry_dword(L"EditorTheme", 1)),
         "seed legacy Teal");
  expect(static_cast<bool>(platform::write_layerc_registry_dword(L"EditorAccent", 0x123456U)),
         "seed legacy accent");
  expect(platform::read_editor_appearance().missing(), "structured record absent before startup");
  const auto loaded = editor::load_startup_appearance();
  expect(loaded.editor.error.empty() &&
             loaded.editor.appearance.theme == editor::EditorTheme::teal &&
             loaded.editor.appearance.accent == 0x123456U,
         "startup migration runs before the first FLTK read");
  expect(platform::read_editor_appearance().value.has_value(),
         "startup migration persisted a shared record");
}

void options_store() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  expect(editor::editor_options_supported(), "Windows supports interactive Options");
  const auto defaults = editor::load_editor_options(false);
  expect(
      defaults.warning.empty() && defaults.options.visual_recognition &&
          defaults.options.overlay_capture_exclusion &&
          !defaults.options.editor_capture_exclusion && !defaults.options.launcher_updates &&
          platform::read_editor_text_scale().missing(),
      "missing settings default to visual/overlays on and editor/updates off without seeding View");
  reloads = 0;
  expect(!editor::commit_editor_options({false, false, true, true}, count_reload),
         "commit the four settings together");
  using platform::BoolSetting;
  expect(platform::read_bool_setting(BoolSetting::visual_recognition).value == false &&
             platform::read_bool_setting(BoolSetting::capture_exclusion).value == false &&
             platform::read_bool_setting(BoolSetting::editor_capture_exclusion).value == true &&
             platform::read_bool_setting(BoolSetting::launcher_updates).value == true &&
             platform::read_editor_text_scale().missing() && reloads == 1,
         "all four read back, View text size stays absent and the commit requested one reload");
  using platform::SettingsCommitState;
  expect(!editor::options_commit_error(SettingsCommitState::committed),
         "successful commit has no error text");
  expect(editor::options_commit_error(SettingsCommitState::unchanged) ==
             "Could not save the selected options. Windows refused a setting, so no option was "
             "changed. "
             "Choose Apply to try again.",
         "unchanged failure matches the Win32 warning");
  expect(
      editor::options_commit_error(SettingsCommitState::partial) ==
          "Could not save the selected options. Windows refused a setting, and some options it had "
          "already saved could not be restored. Choose Apply again to save them all.",
      "partial failure matches the Win32 warning");
}

void options_dialog_actions_and_descriptions() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  unsigned commits = 0, applied = 0, failures = 0;
  bool refuse = true;
  editor::OptionsWindow dialog(
      {.cue_audio = platform::CueAudioSettings{42, false}}, {}, 640,
      [&](const editor::EditorOptions &options) -> std::optional<std::string_view> {
        ++commits;
        if (refuse) return editor::options_commit_error(platform::SettingsCommitState::unchanged);
        return editor::commit_editor_options(options, count_reload);
      },
      [&](const editor::EditorOptions &) { ++applied; }, [&](std::string_view) { ++failures; });
  constexpr std::array hints{
      std::pair{"Enable &visual recognition",
                "Watches configured screen regions only while a profile needs visual matching."},
      std::pair{"Hide cooldown &overlays from screen capture and streams",
                "Screenshots, screen sharing and Magnifier cannot see a hidden window."},
      std::pair{"Hide the &editor from screen capture", expected_capture_hint},
      std::pair{"Install &updates when LayerC starts",
                "The launcher checks GitHub for a signed release before it starts LayerD."},
  };
  for (const auto &[label, hint] : hints) {
    const auto *widget = child(dialog, label);
    expect(widget && editor::accessibility::accessible_description(*widget) == hint,
           "each hint describes its control in the accessibility tree");
  }
  auto *visual = dynamic_cast<Fl_Check_Button *>(child(dialog, hints.front().first));
  auto *apply = child(dialog, "&Apply");
  auto *ok = child(dialog, "OK");
  auto *cancel = child(dialog, "Cancel");
  if (!expect(visual && apply && ok && cancel, "dialog has the check box and all actions")) return;
  auto *mute = dynamic_cast<Fl_Check_Button *>(child(dialog, "&Mute sound cues"));
  if (!expect(mute && !mute->value() &&
                  editor::accessibility::accessible_description(*mute) ==
                      "Applies to all profiles on this computer.",
              "mute explains its scope"))
    return;
  expect(!apply->active(), "Apply starts disabled");
  mute->value(1);
  mute->do_callback();
  expect(apply->active(), "changing mute alone enables Apply");
  visual->value(0);
  visual->do_callback();
  expect(apply->active(), "changing a row enables Apply");
  dialog.show();
  ok->do_callback();
  expect(dialog.shown() && apply->active() && failures == 1 && applied == 0,
         "OK stays open and Apply stays enabled when the commit fails");
  expect(!platform::read_cue_audio_settings().value.muted, "failed apply leaves sound alone");
  refuse = false;
  apply->do_callback();
  expect(platform::read_cue_audio_settings().value == platform::CueAudioSettings{42, true},
         "retry saves mute without rounding the selected volume");
  expect(dialog.shown() && !apply->active() && commits == 2 && applied == 1 &&
             platform::read_bool_setting(platform::BoolSetting::visual_recognition).value == false,
         "Apply commits and disables itself without closing");
  ok->do_callback();
  expect(!dialog.shown() && commits == 2, "OK with no changes closes without another write");
  dialog.show();
  visual->value(1);
  visual->do_callback();
  cancel->do_callback();
  expect(!dialog.shown() && commits == 2 &&
             platform::read_bool_setting(platform::BoolSetting::visual_recognition).value == false,
         "Cancel closes without writing the edited row");
}

void winget_copy_keeps_the_update_choice() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  expect(!editor::editor_updated_by_winget(), "a build folder is not a winget package");
  std::optional<editor::EditorOptions> committed;
  editor::OptionsWindow dialog(
      {.launcher_updates = true}, {}, 640,
      [&](const editor::EditorOptions &options) -> std::optional<std::string_view> {
        committed = options;
        return std::nullopt;
      },
      {}, {}, true, nullptr, true);
  auto *updates =
      dynamic_cast<Fl_Check_Button *>(child(dialog, "Install &updates when LayerC starts"));
  auto *visual = dynamic_cast<Fl_Check_Button *>(child(dialog, "Enable &visual recognition"));
  auto *apply = child(dialog, "&Apply");
  if (!expect(updates && visual && apply, "a winget copy still lists every option")) return;
  expect(!updates->active() && updates->value() == 0,
         "a winget copy shows its own updates as off and unavailable");
  expect(editor::accessibility::accessible_description(*updates) ==
             "winget manages this copy; run winget upgrade to update it.",
         "the disabled check box says why");
  expect(!apply->active(), "the stored update choice is not an unsaved change");
  visual->value(0);
  visual->do_callback();
  apply->do_callback();
  expect(committed && !committed->visual_recognition && committed->launcher_updates,
         "saving another option keeps the stored update choice");
}

void text_scale_startup_and_keys() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  std::vector<float> baseline;
  for (int i = 0; i < Fl::screen_count(); ++i) baseline.push_back(Fl::screen_scale(i));
  const auto matches_scale = [&](const float ratio) {
    for (int i = 0; i < Fl::screen_count(); ++i)
      if (std::abs(Fl::screen_scale(i) - baseline[static_cast<std::size_t>(i)] * ratio) >= 1e-3F)
        return false;
    return true;
  };
  expect(static_cast<bool>(platform::write_editor_text_scale(130)), "seed a stored text size");
  editor::load_startup_text_scale();
  expect(editor::current_editor_text_scale() == 130 && matches_scale(1.3F),
         "startup scales all monitors before showing a window");

  Fl_Double_Window window(220, 100, "Text size fixture");
  window.end();
  window.show();
  std::string status;
  char plus[] = "+", minus[] = "-", zero[] = "0", equals[] = "=";
  {
    const editor::WindowsTextScaleShortcuts keys(
        [&](editor::StatusKind, std::string text) { status = text; });
    expect(static_cast<bool>(platform::write_editor_text_scale(115)),
           "seed a sentinel for a clamped write");
    expect(shortcut(window, '=', FL_CTRL | FL_SHIFT, plus) &&
               platform::read_editor_text_scale().value == 115 && matches_scale(1.3F) &&
               status.empty(),
           "Ctrl+Plus at the upper end is consumed without a write or another zoom");
    expect(shortcut(window, '0', FL_CTRL, zero) &&
               platform::read_editor_text_scale().value == 100 && matches_scale(1.0F) &&
               status == "Text size 100 %.",
           "Ctrl+0 persists 100 and restores the full baseline");
    expect(shortcut(window, '-', FL_CTRL, minus) &&
               platform::read_editor_text_scale().value == 90 && matches_scale(0.9F) &&
               status == "Text size 90 %.",
           "Ctrl+Minus reaches 90 percent from the default");
    expect(static_cast<bool>(platform::write_editor_text_scale(115)), "seed a second sentinel");
    expect(shortcut(window, '-', FL_CTRL, minus) &&
               platform::read_editor_text_scale().value == 115 && matches_scale(0.9F),
           "Ctrl+Minus at the lower end is consumed without a write");
    expect(shortcut(window, '0', FL_CTRL, zero) && matches_scale(1.0F),
           "reset returns to 100, not 90");
    expect(shortcut(window, '=', FL_CTRL | FL_SHIFT, plus) &&
               platform::read_editor_text_scale().value == 115 && matches_scale(1.15F) &&
               status == "Text size 115 %.",
           "Ctrl+Plus uses the persistent discrete scale, not FLTK zoom");
    const bool simple = Fl::option(Fl::OPTION_SIMPLE_ZOOM_SHORTCUT);
    Fl::option(Fl::OPTION_SIMPLE_ZOOM_SHORTCUT, true);
    expect(shortcut(window, '=', FL_CTRL, equals) &&
               platform::read_editor_text_scale().value == 130 && matches_scale(1.3F),
           "Ctrl+= advances when the FLTK simple zoom option is on");
    Fl::option(Fl::OPTION_SIMPLE_ZOOM_SHORTCUT, simple);
  }
  expect(!shortcut(window, '0', FL_CTRL, zero) && matches_scale(1.3F),
         "the owned shortcut handler is gone and FLTK's own zoom handler is not active");
  expect(static_cast<bool>(platform::write_layerc_registry_dword(L"EditorTextScale", 123)),
         "seed an unknown stored text size");
  editor::load_startup_text_scale();
  expect(editor::current_editor_text_scale() == 100 && matches_scale(1.0F),
         "an unsupported stored text size normalizes to 100 percent");
  for (const int percent : {115, 130, 115, 100, 90, 130, 100})
    editor::kit::apply_text_scale(percent);
  bool exact = true;
  for (int i = 0; i < Fl::screen_count(); ++i)
    exact = exact && Fl::screen_scale(i) == baseline[static_cast<std::size_t>(i)];
  expect(exact, "100 percent is the screen's own scale again, without a rounding error");
}

// The vendored Fl_Input_ measures whole words at a fractional scale.
void wrapped_text_stays_inside_its_field() {
  struct Output final : Fl_Multiline_Output {
    using Fl_Multiline_Output::Fl_Multiline_Output;
    [[nodiscard]] int end_of_line(const int at) const { return line_end(at); }
  };
  const int previous = editor::current_editor_text_scale();
  std::string text;
  for (int i = 0; i < 60; ++i) text += "LayerE sends it on to a game. ";
  for (const int percent : editor::text_scale_choices) {
    editor::kit::apply_text_scale(percent);
    Fl_Double_Window window(700, 300, "Wrapped text fixture");
    Output output(0, 0, 600, 300);
    output.wrap(1);
    output.value(text.c_str());
    window.end();
    window.show();
    Fl::check();
    window.make_current();
    fl_font(output.textfont(), output.textsize());
    const int room = output.w() - Fl::box_dw(output.box()) - 2;
    double widest{};
    int lines{};
    for (int from = 0; from < output.size(); ++lines) {
      const int to = output.end_of_line(from);
      if (!expect(to > from, "every wrapped line holds a word")) break;
      widest = std::max(widest, fl_width(output.value() + from, to - from));
      from = to + 1;
    }
    expect(lines > 5 && widest <= room,
           "wrapped lines fit their field at " + std::to_string(percent) +
               " percent: " + std::to_string(widest) + " of " + std::to_string(room));
  }
  editor::kit::apply_text_scale(previous);
}

void options_and_shortcuts_share_text_scale() {
  const SettingsFixture fixture;
  if (!expect(fixture.ready(), "isolate Options writes from real settings")) return;
  struct RestoreScale {
    int previous = editor::current_editor_text_scale();
    ~RestoreScale() { editor::kit::apply_text_scale(previous); }
  } restore;
  if (!expect(static_cast<bool>(platform::write_editor_text_scale(115)), "seed Options text size"))
    return;
  editor::load_startup_text_scale();
  const editor::WindowsTextScaleShortcuts keys([](editor::StatusKind, std::string) {});
  const auto initial = editor::load_editor_options(false).options;
  editor::OptionsWindow options(
      initial, {}, 0,
      [](const editor::EditorOptions &value) {
        return editor::commit_editor_options(value, count_reload);
      },
      [](const editor::EditorOptions &) {},
      [](std::string_view) { expect(false, "fixture Options write should succeed"); });
  options.show();
  Fl::check();
  auto *visual = dynamic_cast<Fl_Check_Button *>(child(options, "Enable &visual recognition"));
  auto *apply = child(options, "&Apply");
  auto *cancel = child(options, "Cancel");
  auto *scale = dynamic_cast<Fl_Choice *>(child(options, "&Text size"));
  if (!expect(visual && apply && cancel && scale && scale->value() == 2,
              "mapped Options selects the current 115 percent size"))
    return;
  const auto scales_are = [](int live, int persisted) {
    return editor::current_editor_text_scale() == live &&
           platform::read_editor_text_scale().value == static_cast<std::uint32_t>(persisted);
  };
  char plus[] = "+", zero[] = "0";
  expect(shortcut(options, '=', FL_CTRL | FL_SHIFT, plus) && scales_are(115, 115),
         "Ctrl+Plus inside modal Options is consumed without a live or persisted change");
  expect(static_cast<bool>(platform::write_editor_text_scale(130)),
         "seed an external persisted text size sentinel");
  visual->value(0);
  visual->do_callback();
  apply->do_callback();
  expect(scales_are(115, 130) &&
             platform::read_bool_setting(platform::BoolSetting::visual_recognition).value == false,
         "Apply commits visual off without rewriting the active or persisted text size");
  expect(shortcut(options, '0', FL_CTRL, zero) && scales_are(115, 130),
         "Ctrl+0 inside modal Options is consumed without a live or persisted change");
  visual->value(1);
  visual->do_callback();
  cancel->do_callback();
  expect(!options.shown() && scales_are(115, 130) &&
             platform::read_bool_setting(platform::BoolSetting::visual_recognition).value == false,
         "Cancel discards staged visual on and leaves both text sizes and stored visual off");

  options.show();
  scale->value(0);
  scale->do_callback();
  expect(apply->active() && scales_are(115, 130),
         "choosing 90 percent stages it without changing the desktop");
  apply->do_callback();
  expect(options.shown() && !apply->active() && scales_are(90, 90),
         "Apply saves and previews 90 percent");
  scale->value(3);
  scale->do_callback();
  cancel->do_callback();
  expect(!options.shown() && scales_are(90, 90) && scale->value() == 0,
         "Cancel keeps the last applied size");

  Fl_Double_Window document(220, 100, "Text size after Options");
  document.end();
  document.show();
  Fl::check();
  expect(shortcut(document, '0', FL_CTRL, zero) && scales_are(100, 100),
         "Ctrl+0 after Options closes resets live and persisted text size to 100");
}

} // namespace

// An owned renderer fixture, not a shipping option. No capture preference is
// written and the refusal path does not change real desktop settings.
static int show_capture_options_evidence(const bool refuse) {
  const SettingsFixture fixture;
  if (!fixture.ready()) return 2;
  Fl::keyboard_screen_scaling(0);
  fl_open_display();
  editor::install_editor_style();
  editor::EditorApp app;
  editor::WindowsWindowDecorator decorator(+[](HWND, bool hide) { return !hide; });
  app.build();
  decorator.set_warning_reporter(
      [&app](std::string_view warning) { app.set_capture_exclusion_warning(warning); });
  editor::set_editor_capture_exclusion(refuse);
  app.show();
  Fl::add_timeout(
      0.0,
      [](void *data) {
        auto &owner = *static_cast<editor::EditorApp *>(data);
        editor::show_options_dialog(owner);
        owner.close_window();
      },
      &app);
  return Fl::run();
}

int main(const int argc, char **argv) {
  if (argc == 2 && std::string_view(argv[1]) == "--evidence-capture-refused")
    return show_capture_options_evidence(true);
  if (argc == 2 && std::string_view(argv[1]) == "--evidence-capture-off")
    return show_capture_options_evidence(false);
  if (argc == 2 && (std::string_view(argv[1]) == "--evidence-contrast" ||
                    std::string_view(argv[1]) == "--evidence-tooltip")) {
    if (GetEnvironmentVariableW(L"LAYERC_PROFILE_DIR", nullptr, 0) <= 1 ||
        GetEnvironmentVariableW(L"LAYERC_SETTINGS_KEY", nullptr, 0) <= 1)
      return 2;
    if (std::string_view(argv[1]) == "--evidence-contrast")
      platform::set_native_high_contrast_override(true);
    else
      Fl::add_timeout(0.25, show_evidence_tooltip);
    return editor::run_windows_editor(GetModuleHandleW(nullptr), L"");
  }
  layerc::test::disable_ime_off_input_desktop();
  Fl::keyboard_screen_scaling(0);
  fl_open_display();
  return layerc::test::run({
      LAYERC_TEST_CASE(appearance_mapping),
      LAYERC_TEST_CASE(shared_appearance_record),
      LAYERC_TEST_CASE(unreadable_appearance_record_requires_consent),
      LAYERC_TEST_CASE(appearance_command_retries_after_failed_merge_read),
      LAYERC_TEST_CASE(startup_migrates_legacy_appearance),
      LAYERC_TEST_CASE(options_store),
      LAYERC_TEST_CASE(options_dialog_actions_and_descriptions),
      LAYERC_TEST_CASE(winget_copy_keeps_the_update_choice),
      LAYERC_TEST_CASE(capture_exclusion_on_existing_and_new_windows),
      LAYERC_TEST_CASE(capture_exclusion_failure_and_recovery),
      LAYERC_TEST_CASE(text_scale_startup_and_keys),
      LAYERC_TEST_CASE(wrapped_text_stays_inside_its_field),
      LAYERC_TEST_CASE(options_and_shortcuts_share_text_scale),
      LAYERC_TEST_CASE(contrast_mapping_and_desktop_listener),
      LAYERC_TEST_CASE(appearance_contrast_theme_sets_floors_aside),
      LAYERC_TEST_CASE(appearance_contrast_theme_sets_fixed_ink_aside),
      LAYERC_TEST_CASE(appearance_shared_record_floors),
      LAYERC_TEST_CASE(appearance_primary_button_and_system_floors),
      LAYERC_TEST_CASE(fltk_uses_native_monospace_face),
      LAYERC_TEST_CASE(fltk_uses_native_desktop_font),
      LAYERC_TEST_CASE(caption_decoration_and_pruning),
      LAYERC_TEST_CASE(dpi_changes_keep_text_scale),
      LAYERC_TEST_CASE(editor_tooltips_keys_and_menu),
      LAYERC_TEST_CASE(stepped_fields_and_preview_nudge),
      {"file_prompt_and_capture_lifetime_contracts",
       [] {
         const SettingsFixture fixture;
         if (expect(fixture.ready(), "isolate registry and profile store"))
           file_prompt_and_capture_lifetime_contracts();
       }},
  });
}
