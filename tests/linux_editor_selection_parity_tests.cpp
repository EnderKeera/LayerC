// Selection, list, title, preview and dialog behavior the replaced Win32 editor
// had. Events go straight to the widgets; no native dialog or pointer is used.
#include "linux_editor_widget_fixture.hpp"
#include "accessible_widgets.hpp"
#include "fltk_pixel_capture.hpp"
#include "kit/color_button.hpp"
#include "kit/metrics.hpp"
#include "profile_mutations.hpp"
#include "layerc/core/utf8.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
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

void editor_selection_parity_tests();

namespace {
using Access = editor::EditorAppTestAccess;
using Command = editor::EditorCommand;
using editor::kit::ColorButton;

const std::string dot = " \xC2\xB7 ";

// An editor whose autosave never comes due, so no save runs between two steps.
editor::EditorApp idle_app() {
  return Access::with_timer_scheduler(
      &editor::SteadyTimeout::Clock::now,
      {[](double, Fl_Timeout_Handler, void *) { return true; }, [](Fl_Timeout_Handler, void *) {}});
}

// Closes a dialog that its button left open, so a failure cannot hang the suite.
class Rescue final {
public:
  Rescue() { Fl::add_timeout(5.0, run, this); }
  ~Rescue() { Fl::remove_timeout(run, this); }
  Rescue(const Rescue &) = delete;
  Rescue &operator=(const Rescue &) = delete;
  [[nodiscard]] bool fired() const { return fired_; }

private:
  static void run(void *data) {
    static_cast<Rescue *>(data)->fired_ = true;
    if (auto *modal = Fl::modal()) modal->hide();
  }
  bool fired_{};
};

// A key without a modifier or text; an earlier event's text must not be typed.
class KeyEvent final {
public:
  explicit KeyEvent(const int key) {
    Fl::e_keysym = key;
    Fl::e_state = 0;
    Fl::e_text = none_;
    Fl::e_length = 0;
  }
  ~KeyEvent() {
    Fl::e_keysym = key_;
    Fl::e_state = state_;
    Fl::e_text = text_;
    Fl::e_length = length_;
  }
  KeyEvent(const KeyEvent &) = delete;
  KeyEvent &operator=(const KeyEvent &) = delete;

private:
  int key_{Fl::e_keysym}, state_{Fl::e_state}, length_{Fl::e_length};
  char *text_{Fl::e_text};
  char none_[1]{};
};

int press(Fl_Widget &widget, const int key) {
  Fl::focus(&widget);
  const KeyEvent event(key);
  return widget.handle(FL_KEYDOWN);
}

void choose(editor::EditorApp &app, Fl_Hold_Browser *list, const int row) {
  list->value(row);
  app.selection_changed(list);
}

void type(editor::EditorApp &app, Fl_Input *field, const std::string &text) {
  field->value(text.c_str());
  app.field_changed(field);
}

std::string status_of(editor::EditorApp &app) { return Access::status(app)->value(); }
std::string title_of(editor::EditorApp &app) { return Access::window(app).label(); }

std::string row_text(const Fl_Hold_Browser *list, const int row) {
  const char *text = row <= list->size() ? list->text(row) : nullptr;
  return text ? text : "";
}

core::InputToken key(const std::uint16_t code) { return {core::InputDevice::keyboard, code, 0}; }

// Four cooldowns: "First" shows Dash, "Second" shows Block and Roll, and
// nothing shows Spare.
core::GameProfile sample_profile() {
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  profile.cooldowns.clear();
  profile.bindings.clear();
  const auto add = [&](const char *id, const char *name, const int milliseconds,
                       const std::uint16_t code) {
    core::CooldownDefinition cooldown;
    cooldown.id = id;
    cooldown.name = name;
    cooldown.duration = core::Milliseconds(milliseconds);
    profile.cooldowns.push_back(cooldown);
    editor::add_binding(profile, id, core::InputChord{{key(code)}});
  };
  add("dash", "Dash", 6500, 0x12);
  add("block", "Block", 3000, 0x13);
  add("roll", "Roll", 1000, 0x14);
  add("spare", "Spare", 2000, 0x15);
  auto &first = profile.panels.front();
  first.id = "first";
  first.name = "First";
  first.cooldown_ids = {"dash"};
  auto second = first;
  second.id = "second";
  second.name = "Second";
  second.anchor_y = 0.25;
  second.cooldown_ids = {"block", "roll"};
  second.bar.fill_color = 0x224466;
  profile.panels.push_back(second);
  return profile;
}

// Declare it before the EditorApp, which reads the store as it is constructed.
class SampleFixture final {
public:
  SampleFixture() {
    expect(platform::write_profile_file(path, core::serialize_profile_json(sample_profile())).ok(),
           "store the private selection profile");
  }

private:
  Fixture files_;

public:
  const std::filesystem::path path{files_.path};
};

bool open_sample(editor::EditorApp &app) {
  show(app);
  return expect(app.session.has_document() && !app.session.is_draft() &&
                    app.session.document().profile().cooldowns.size() == 4,
                "open the private selection profile");
}

std::optional<core::GameProfile> profile_on_disk(const std::filesystem::path &path) {
  const auto bytes = layerc::test::read_file(path);
  if (!bytes) return std::nullopt;
  auto parsed = core::parse_profile_json(*bytes);
  if (auto *profile = std::get_if<core::GameProfile>(&parsed)) return std::move(*profile);
  return std::nullopt;
}

// Finding 1.
void escape_keeps_the_main_window() {
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  auto &window = Access::window(app);
  const auto disk = layerc::test::read_file(fixture.path);
  type(app, Access::name(app), "Edited");
  const auto escape = [&](Fl_Widget *focus) {
    Fl::focus(focus);
    Fl::belowmouse(nullptr); // not whatever the real pointer is over
    const KeyEvent event(FL_Escape);
    (void)Fl::handle(FL_KEYDOWN, &window);
    return window.shown() != 0;
  };
  const bool list = escape(Access::profiles(app));
  const bool field = escape(Access::name(app));
  const bool preview = escape(Access::preview(app));
  expect(list && field && preview, "Esc in a list, a field and the preview keeps the editor open");
  expect(app.session.has_unsaved_changes() && layerc::test::read_file(fixture.path) == disk &&
             app.session.document().profile().name == "Edited",
         "Esc neither saves nor drops the edit");
  (void)Fl::handle(FL_CLOSE, &window);
  expect(!window.shown(), "the title-bar button still closes the editor");
}

// Finding 2.
void cooldown_and_panel_selection_follow() {
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  auto *cooldowns = Access::cooldowns(app);
  auto *panels = Access::panels(app);
  const auto &profile = app.session.document().profile();
  const auto selected = [&](const std::string_view cooldown, const std::string_view panel) {
    const auto cooldown_row = app.cooldown_index(), panel_row = app.panel_index();
    return cooldown_row && panel_row && profile.cooldowns[*cooldown_row].id == cooldown &&
           profile.panels[*panel_row].id == panel &&
           cooldowns->value() == static_cast<int>(*cooldown_row) + 1 &&
           panels->value() == static_cast<int>(*panel_row) + 1 &&
           profile.cooldowns[*cooldown_row].name == Access::cooldown_name(app)->value() &&
           profile.panels[*panel_row].name == Access::panel_name(app)->value();
  };
  expect(selected("dash", "first"), "the first cooldown and its panel start selected");
  choose(app, cooldowns, 2);
  expect(selected("block", "second"), "choosing a cooldown selects the panel that shows it");
  choose(app, cooldowns, 3);
  expect(selected("roll", "second"), "a panel that shows the new cooldown stays selected");

  const auto first = profile.panels[0];
  type(app, Access::bar_width(app), "321");
  const auto anchor = profile.panels[1].anchor_x;
  (void)press(*Access::preview(app), FL_Right);
  expect(profile.panels[1].bar.width == 321 && profile.panels[1].anchor_x > anchor &&
             profile.panels[0] == first,
         "the width and the arrow keys act on the chosen cooldown's bar only");

  choose(app, panels, 2);
  expect(selected("roll", "second"), "a cooldown the chosen panel shows stays selected");
  choose(app, panels, 1);
  expect(selected("dash", "first"), "choosing a panel selects a cooldown it shows");
  choose(app, panels, 2);
  expect(selected("block", "second"), "a panel with several cooldowns selects its first one");
  choose(app, cooldowns, 4);
  expect(selected("spare", "second"), "a cooldown no panel shows leaves the panel alone");

  app.command(Command::add_cooldown);
  const auto shown_by_selected = [&] {
    const auto row = app.panel_index();
    return row && std::ranges::count(profile.panels[*row].cooldown_ids,
                                     Access::selected_cooldown_id(app)) == 1;
  };
  expect(Access::selected_cooldown_id(app) == "ability-1" && shown_by_selected() &&
             panels->value() == static_cast<int>(app.panel_index().value_or(0)) + 1,
         "Add cooldown selects the new cooldown and the panel that shows it");
  Access::window(app).hide();
}

// Finding 3.
void list_rows_describe_their_contents() {
  auto profile = sample_profile();
  const auto e = editor::token_label(key(0x12), profile);
  expect(editor::cooldown_row_text(profile.cooldowns[0], profile) ==
             "Dash" + dot + "6.5 s" + dot + e,
         "a cooldown row has the name, the duration and the key");
  profile.bindings.front().chord.tokens = {key(0x2A), key(0x2E)};
  editor::add_binding(profile, "dash", core::InputChord{{{core::InputDevice::mouse, 4, 0}}});
  expect(editor::cooldown_row_text(profile.cooldowns[0], profile) ==
             "Dash" + dot + "6.5 s" + dot + editor::token_label(key(0x2A), profile) + " + " +
                 editor::token_label(key(0x2E), profile) + " or Mouse button 4",
         "a cooldown row lists a chord and every other binding");
  std::erase_if(profile.bindings,
                [](const auto &binding) { return binding.cooldown_id == "dash"; });
  expect(editor::cooldown_row_text(profile.cooldowns[0], profile) == "Dash" + dot + "6.5 s",
         "an unbound cooldown shows no keys");

  auto panel = profile.panels[1];
  expect(editor::panel_row_text(panel, profile) == "Second" + dot + "Block, Roll",
         "a panel row lists every cooldown it shows");
  panel.cooldown_ids = {"missing", "roll"};
  expect(editor::panel_row_text(panel, profile) == "Second" + dot + "Roll",
         "a cooldown that no longer exists is left out");
  panel.name = "Roll";
  expect(editor::panel_row_text(panel, profile) == "Roll",
         "a panel named after its only cooldown says it once");
  core::OverlayItem counter, cooldown;
  counter.id = "counter";
  counter.content = core::CounterItem{};
  cooldown.id = "cooldown";
  cooldown.content = core::CooldownItem{"block"};
  panel.name = "Items";
  panel.cooldown_ids.clear();
  panel.items = std::vector{counter, cooldown};
  expect(editor::panel_row_text(panel, profile) == "Items" + dot + "Block",
         "a panel of items lists the cooldowns among them");
  panel.items = std::vector{counter};
  expect(editor::panel_row_text(panel, profile) == "Items",
         "a panel without cooldowns has its name");

  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  expect(row_text(Access::cooldowns(app), 1) == "Dash" + dot + "6.5 s" + dot + e &&
             row_text(Access::panels(app), 2) == "Second" + dot + "Block, Roll",
         "both lists show these rows");
  type(app, Access::duration(app), "8");
  type(app, Access::cooldown_name(app), "Leap");
  expect(row_text(Access::cooldowns(app), 1) == "Leap" + dot + "8 s" + dot + e &&
             row_text(Access::panels(app), 1) == "First" + dot + "Leap",
         "both lists follow typing");
  Access::window(app).hide();
}

#ifdef _WIN32
std::string native_key_name(const std::uint16_t code) {
  const LONG data =
      static_cast<LONG>((code & 0xFFU) << 16U) | ((code & 0xE000U) != 0 ? (1L << 24) : 0L);
  std::array<wchar_t, 128> name{};
  const int length = GetKeyNameTextW(data, name.data(), static_cast<int>(name.size()));
  if (length <= 0) return {};
  return core::try_wide_to_utf8(std::wstring(name.data(), static_cast<std::size_t>(length)))
      .value_or(std::string{});
}
#endif

// Finding 5.
void key_names_follow_the_layout() {
  const auto profile = sample_profile();
  const auto label = [&](const std::uint16_t code) {
    return editor::token_label(key(code), profile);
  };
  bool named = true, native = true, complete = true;
  for (unsigned low = 1; low < 0x80; ++low)
    for (const unsigned prefix : {0U, 0xE000U}) {
      const auto code = static_cast<std::uint16_t>(prefix | low);
      const auto name = editor::keyboard_key_name(code);
      named = named && (name.empty() || label(code) == name);
      complete = complete && !label(code).empty();
#ifdef _WIN32
      native = native && name == native_key_name(code);
#else
      native = native && name.empty();
#endif
    }
  expect(native, "key names come from the Windows layout, and Linux offers none");
  expect(named && complete, "a key has its layout name, or one from the editor's own table");
  if constexpr (editor::windows_editor_keys)
    expect(!label(0x47).starts_with("Key 0x"), "a keypad digit has a name");
  else
    expect(label(0x10) == "Q" && label(0x47) == "Keypad 7" && label(0xE047) == "Home" &&
               label(0x7B) == "Key 0x7B",
           "the editor's own table names the keys, and shows the code of an unknown one");

  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  expect(Access::binding_output(app)->value() == label(0x12),
         "the Binding field shows the same name");
  Access::window(app).hide();
}

// Finding 16.
void binding_tooltip_has_the_scan_codes() {
  constexpr std::string_view unbound = "Capture key records the key or chord.";
  auto profile = sample_profile();
  profile.bindings.front().chord.tokens = {
      key(0xE01D), key(0x2E), {core::InputDevice::mouse, 4, 0}};
  editor::add_binding(profile, "dash", core::InputChord{{key(0x12)}});
  const auto line = [&](const std::uint16_t code, const std::string &digits) {
    return editor::token_label(key(code), profile) + ": scan code " + digits;
  };
  expect(editor::binding_codes_text(profile, "dash") ==
             line(0xE01D, "0xE01D") + "\n" + line(0x2E, "0x002E") + "\n" + line(0x12, "0x0012"),
         "every bound key of the cooldown has a line with its scan code");
  std::erase_if(profile.bindings,
                [](const auto &binding) { return binding.cooldown_id == "dash"; });
  expect(editor::binding_codes_text(profile, "dash") == unbound,
         "an unbound cooldown says how to bind it");
  editor::add_binding(profile, "dash", core::InputChord{{{core::InputDevice::mouse, 4, 0}}});
  expect(editor::binding_codes_text(profile, "dash") == unbound, "a mouse button has no scan code");

  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  auto *binding = Access::binding_output(app);
  const auto tip = [&] { return std::string(binding->tooltip() ? binding->tooltip() : ""); };
  expect(tip() == line(0x12, "0x0012") &&
             editor::accessibility::accessible_description(*binding) == tip(),
         "the Binding field's tooltip and description have the scan code");
  choose(app, Access::cooldowns(app), 2);
  expect(tip() == line(0x13, "0x0013"), "the tooltip follows the chosen cooldown");
  Access::window(app).hide();
}

bool store_two_profiles() {
  auto profile = sample_profile();
  bool stored = true;
  for (const std::string name : {"Alpha", "Beta"}) {
    profile.id = name == "Alpha" ? "alpha" : "beta";
    profile.name = name;
    stored = platform::write_profile_file(platform::profile_directory() / (profile.id + ".json"),
                                          core::serialize_profile_json(profile))
                 .ok() &&
             stored;
  }
  return expect(stored, "store two private profiles");
}

// Finding 9.
void unsaved_draft_has_a_row_and_a_title() {
  Fixture fixture;
  if (!store_two_profiles()) return;
  editor::EditorApp app = idle_app();
  show(app);
  auto *list = Access::profiles(app);
  const auto marked = [](const std::string &text) {
    return text.find("(unsaved)") != std::string::npos;
  };
  const auto stored_title = title_of(app);
  expect(list->size() == 2 && !marked(row_text(list, 1)) && !marked(row_text(list, 2)) &&
             !marked(stored_title),
         "saved profiles are not marked as unsaved");
  // Each platform keeps its released order: Windows starts with the name.
  const auto named = [](const std::string &title, const std::string &name) {
    return editor::windows_editor_keys ? title.starts_with(name) : title.ends_with(name);
  };
  expect(named(stored_title, editor::windows_editor_keys ? "Alpha " : " Alpha"),
         "the title names the open profile: " + stored_title);

  app.command(Command::new_profile);
  expect(app.session.is_draft() && list->size() == 3 && list->value() == 3 &&
             row_text(list, 3) == "New Profile (unsaved)",
         "a new profile has a selected row of its own");
  const auto draft_title = title_of(app);
  expect(named(draft_title, "New Profile (unsaved)"),
         "the title names the new profile with its mark: " + draft_title);
  {
    Answer unexpected("Cancel");
    choose(app, list, 3);
    expect(!unexpected.delivered() && app.session.is_draft() && list->value() == 3,
           "choosing the open draft's row changes nothing");
  }

  type(app, Access::name(app), "Raid");
  type(app, Access::application(app), "draft.exe");
  const auto edited_title = title_of(app);
  expect(row_text(list, 3) == "Raid (unsaved)" && marked(edited_title) &&
             edited_title.find("Raid") != std::string::npos,
         "the row and the title follow the typed name: " + edited_title);
  expect(app.save() && !app.session.is_draft() && list->size() == 3 && !marked(title_of(app)),
         "saving removes the mark from the title");
  bool any = false;
  for (int row = 1; row <= list->size(); ++row) any = any || marked(row_text(list, row));
  expect(!any, "saving replaces the draft's row with a stored one");
  Access::window(app).hide();
}

// Finding 9. Only Windows has Delete in the lists; elsewhere the command does it.
void delete_in_the_list_discards_the_draft() {
  Fixture fixture;
  if (!store_two_profiles()) return;
  editor::EditorApp app = idle_app();
  show(app);
  auto *list = Access::profiles(app);
  const auto remove = [&] {
    if constexpr (editor::windows_editor_keys)
      (void)press(*list, FL_Delete);
    else
      app.command(Command::delete_profile);
  };
  const auto discarded = [&] {
    return app.session.has_document() && !app.session.is_draft() && list->size() == 2 &&
           list->value() == 1 && app.session.document().profile().name == "Alpha" &&
           status_of(app) == "Draft discarded.";
  };
  app.command(Command::new_profile);
  {
    Answer unexpected("Cancel");
    remove();
    expect(!unexpected.delivered() && discarded(), "an untouched draft goes without a question");
  }
  app.command(Command::new_profile);
  type(app, Access::application(app), "draft.exe");
  {
    Answer keep("Cancel");
    remove();
    expect(keep.delivered() && app.session.is_draft() && list->size() == 3,
           "Cancel keeps an edited draft and its row");
  }
  {
    Answer discard("Discard");
    remove();
    expect(discard.delivered() && discarded(), "Discard removes the draft's row");
  }
  expect(std::filesystem::exists(platform::profile_directory() / "alpha.json") &&
             std::filesystem::exists(platform::profile_directory() / "beta.json"),
         "no stored profile is deleted");
  Access::window(app).hide();
}

// Finding 12.
void remove_cooldown_selects_the_row_above() {
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  auto *list = Access::cooldowns(app);
  const auto remove_row = [&](const int row) {
    choose(app, list, row);
    Answer accept("Remove");
    app.command(Command::delete_cooldown);
    return accept.delivered();
  };
  expect(remove_row(3) && list->size() == 3 && list->value() == 2 &&
             Access::selected_cooldown_id(app) == "block" && app.selected_panel() == "second",
         "removing a middle cooldown selects the one above it");
  expect(remove_row(1) && list->size() == 2 && list->value() == 1 &&
             Access::selected_cooldown_id(app) == "block" && app.selected_panel() == "second",
         "removing the first cooldown selects the new first one and its panel");
  expect(remove_row(2) && list->size() == 1 && list->value() == 1 &&
             Access::selected_cooldown_id(app) == "block",
         "removing the last row selects the one above it");
  Access::window(app).hide();
}

// The right-most painted text column inside a field, or 0 for an empty one.
int ink_width(Fl_Input &field) {
  const layerc::test::fltk_pixels::Pixels pixels(field);
  const int inset = editor::kit::scaled(4);
  const auto ground = pixels.at(pixels.width() - inset - 1, pixels.height() / 2);
  int right = 0;
  for (int y = inset; y < pixels.height() - inset; ++y)
    for (int x = inset; x < pixels.width() - inset; ++x)
      if (pixels.at(x, y) != ground) right = std::max(right, x);
  return right;
}

// Finding 15.
void empty_application_field_shows_a_hint() {
  Fixture fixture;
  editor::EditorApp app = idle_app();
  show(app); // an empty store opens a new profile
  auto *application = Access::application(app);
  auto *name = Access::name(app);
  if (!expect(app.session.is_draft() && !*application->value() && application->active_r(),
              "a new profile has no application yet"))
    return;
  Fl::focus(Access::profiles(app)); // no caret or focus ring in the fields
  name->value("");
  const int blank = ink_width(*name);
  expect(blank == 0,
         "an ordinary empty field paints no text, not " + std::to_string(blank) + " px");
  const int empty = ink_width(*application);
  // Wide letters: a narrow one can lie inside the margin that ink_width skips.
  name->value("mm");
  application->value("mm");
  const int typed = ink_width(*application), plain = ink_width(*name);
  const auto measured = " (hint " + std::to_string(empty) + ", typed " + std::to_string(typed) +
                        ", ordinary field " + std::to_string(plain) + ", field widths " +
                        std::to_string(application->w()) + " and " + std::to_string(name->w()) +
                        ", text sizes " + std::to_string(application->textsize()) + " and " +
                        std::to_string(name->textsize()) + ")";
  expect(typed > 0 && typed == plain, "typed text is painted alone, without a hint" + measured);
  expect(empty > typed, "the empty Application field paints a hint" + measured);
  expect(app.session.document().profile().game.executable_name.empty(),
         "the hint is not taken for an application");
  Access::window(app).hide();
}

// Finding 20. An arrow key moves the bar by one pixel of the target window, so
// its step shows which shape the preview has.
void preview_takes_the_last_windows_shape() {
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  const auto steps_are = [&](const int width, const int height) {
    const auto at = [&] { return app.session.document().profile().panels.front(); };
    const auto before = at();
    (void)press(*Access::preview(app), FL_Right);
    (void)press(*Access::preview(app), FL_Down);
    const auto after = at();
    return std::abs(after.anchor_x - before.anchor_x - 1.0 / width) < 1e-9 &&
           std::abs(after.anchor_y - before.anchor_y - 1.0 / height) < 1e-9;
  };
  expect(!app.preview_target() && steps_are(1920, 1080),
         "without a known window the preview stands for 1920 x 1080");
  editor::TaskCandidate game;
  game.window = 101;
  game.title = "Game";
  game.executable_name = "game.exe";
  game.executable_path = editor::windows_editor_keys ? "C:\\Games\\game.exe" : "/opt/game.exe";
  game.width = 800;
  game.height = 600;
  Access::use_task(app, game);
  expect(app.preview_target() && app.preview_target()->window == 101 && steps_are(800, 600),
         "the preview takes the shape of the window chosen for the profile");
  const auto edit_game = [&](const auto &change) {
    const auto error = app.session.edit([&](core::GameProfile &profile) { change(profile.game); });
    app.refresh();
    return !error;
  };
  expect(edit_game([](core::GameMatch &match) {
           match.executable_name = "other.exe";
           match.executable_path.clear();
         }) &&
             !app.preview_target() && steps_are(1920, 1080),
         "a window that no longer matches the profile is not used");
  expect(edit_game([](core::GameMatch &match) { match.executable_name = "game.exe"; }) &&
             steps_are(800, 600),
         "the same window is used again once it matches");
  game.width = game.height = 0;
  Access::use_task(app, game);
  expect(!app.preview_target() && steps_are(1920, 1080), "a window without a size is not used");
  game.width = 800;
  game.height = 600;
  game.title.clear();
  game.hidden = true;
  Access::use_task(app, game);
  expect(app.preview_target() && steps_are(800, 600),
         "a window the user chose is used even if it is hidden and has no title");
  Access::window(app).hide();
}

// Every scan of Detected tasks updates the shape, before the list is filtered.
void preview_follows_every_scan() {
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  editor::TaskCandidate game;
  game.window = 101;
  game.title = "Game";
  game.executable_name = "fixture.exe";
  game.width = 800;
  game.height = 600;
  auto other = game;
  other.window = 102;
  other.executable_name = "other.exe";
  app.command(Command::tasks);
  auto *tasks = Access::tasks_window(app);
  if (!expect(tasks && !app.preview_target(), "no window of the profile is known yet")) return;
  auto hidden = game;
  hidden.hidden = true;
  editor::TasksWindowTestAccess::provide(*tasks, hidden);
  expect(!app.preview_target(), "a hidden window of the game gives no shape");
  auto untitled = game;
  untitled.title.clear();
  editor::TasksWindowTestAccess::provide(*tasks, untitled);
  expect(!app.preview_target(), "nor does one without a title");
  editor::TasksWindowTestAccess::provide(*tasks, game);
  expect(app.preview_target() && *app.preview_target() == game,
         "Refresh in Detected tasks gives the preview the window's shape");
  tasks->hide();

  const std::vector windows{game, other};
  std::vector<editor::TaskCandidate> seen;
  std::string fault;
  unsigned scans = 0;
  editor::TasksWindow::Actions actions;
  actions.scan = [&](std::string &error) {
    error = fault;
    return fault.empty() ? windows : std::vector<editor::TaskCandidate>{};
  };
  actions.game_match = [&] { return std::optional{app.session.document().profile().game}; };
  actions.scanned = [&](const std::vector<editor::TaskCandidate> &found) {
    seen = found;
    ++scans;
  };
  editor::TasksWindow chooser(std::move(actions));
  chooser.show("Several windows match", editor::TaskRequest::position);
  expect(scans == 1 && seen == windows,
         "a chooser that lists matches only still reports every window");
  fault = "no display";
  chooser.refresh();
  expect(scans == 1, "a failed scan does not forget the known windows");
  chooser.hide();
  Access::window(app).hide();
}

// The bar's own cooldown, so that the cooldown fields and the bar agree.
void new_panel_selection_brings_its_cooldown() {
  const auto shows_block = [](editor::EditorApp &app, const std::string_view panel) {
    return app.selected_panel() == panel && Access::selected_cooldown_id(app) == "block" &&
           Access::cooldowns(app)->value() == 2 &&
           std::string_view(Access::cooldown_name(app)->value()) == "Block";
  };
  {
    const SampleFixture fixture;
    editor::EditorApp app = idle_app();
    app.build(); // not shown: a small screen would hide the preview
    auto &window = Access::window(app);
    window.resize(window.x(), window.y(), editor::kit::scaled(1500), editor::kit::scaled(900));
    auto &preview = *Access::preview(app);
    if (!expect(app.session.has_document() && preview.visible() && preview.w() > 0 &&
                    app.selected_panel() == "first" && Access::selected_cooldown_id(app) == "dash",
                "a wide window shows the preview, with the first panel and its cooldown selected"))
      return;
    const auto frame =
        editor::preview_corner(preview.x(), preview.y(), preview.w(), preview.h(), 1920, 1080,
                               editor::kit::metric(editor::kit::Metric::margin),
                               Access::preview_strip_height(app))
            .frame;
    const auto &second = app.session.document().profile().panels[1];
    const auto centre = editor::placed_origin(frame, second.anchor_x, second.anchor_y, 0, 0);
    const int old_x = Fl::e_x, old_y = Fl::e_y;
    {
      const KeyEvent button(FL_Button + FL_LEFT_MOUSE);
      Fl::e_x = centre.x;
      Fl::e_y = centre.y;
      (void)preview.handle(FL_PUSH);
      (void)preview.handle(FL_RELEASE);
    }
    Fl::e_x = old_x;
    Fl::e_y = old_y;
    expect(shows_block(app, "second") && !app.session.can_undo(),
           "pressing a bar in the preview selects a cooldown it shows");
  }
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  app.command(Command::split_bars);
  expect(app.session.document().profile().panels.size() == 3 && shows_block(app, "second-block"),
         "splitting a bar selects the first new bar and its cooldown");
  Access::window(app).hide();
}

void empty_list_hint_goes_with_the_first_row() {
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  using Context = editor::EditorMenuContext;
  const std::array<std::pair<Fl_Hold_Browser *, Context>, 3> lists{
      {{Access::cooldowns(app), Context::cooldowns},
       {Access::panels(app), Context::panels},
       {Access::bindings(app), Context::bindings}}};
  const auto hints = [&](const bool expected) {
    return std::ranges::all_of(lists, [&](const auto &entry) {
      const char *tip = entry.first->tooltip();
      return expected
                 ? tip && std::string_view(tip) == editor::editor_empty_state(entry.second).hint
                 : tip == nullptr && entry.first->size() > 0;
    });
  };
  expect(hints(false) && !Access::profiles(app)->tooltip(),
         "a list with rows has no hint on filling it");
  app.session.close_document();
  app.refresh();
  expect(hints(true) && !Access::profiles(app)->tooltip(), "an emptied list says how to fill it");
  Access::window(app).hide();
}

// Finding 21.
void calibrate_saves_first() {
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  app.command(Command::visual_page);
  type(app, Access::duration(app), "7.5");
  const auto saved = [&] {
    const auto disk = profile_on_disk(fixture.path);
    return disk && disk->cooldowns.front().duration == core::Milliseconds(7500) &&
           !Access::autosave_pending(app) && !app.session.has_unsaved_changes();
  };
  if (!expect(Access::autosave_pending(app) && !saved(), "the typed duration waits for autosave"))
    return;
  auto &calibrate = visual_control<Fl_Button>(app, "Calibrate...");
  // Tried again while calibration waits for an answer.
  const auto second_start_refused = [&] {
    calibrate.do_callback();
    return status_of(app) == "LayerC Calibration is already open.";
  };
  bool refused = false;
#ifdef _WIN32
  // No window runs the fixture, so this ends at the choice of a target.
  calibrate.do_callback();
  expect(saved(), "Calibrate saves the owed edit before it looks for the game");
  auto *tasks = Access::tasks_window(app);
  if (!expect(tasks && tasks->shown(), "Calibrate asks for the window in Detected tasks")) return;
  editor::TaskCandidate closed;
  closed.window = 1; // never a window
  closed.executable_name = "fixture.exe";
  Access::visual(app)->calibrate_task(closed);
  expect(tasks->shown() && status_of(app).starts_with("That window has closed."),
         "Detected tasks comes back when the chosen window has closed");
  // Declining the capture notice ends it before the helper starts.
  Fl_Window game(240, 100, "Calibration target");
  game.end();
  game.show();
  auto running = closed;
  running.window = reinterpret_cast<std::uintptr_t>(fl_xid(&game));
  bool hidden = false;
  Answer decline("Cancel", [&] {
    hidden = !tasks->shown();
    refused = second_start_refused();
  });
  Access::visual(app)->calibrate_task(running);
  expect(decline.delivered() && hidden && refused,
         "Detected tasks is hidden before the capture, and a second start is refused");
  expect(tasks->shown() && status_of(app).starts_with("Calibration cancelled."),
         "Detected tasks comes back when calibration is declined");
#else
  bool saved_first = false;
  Answer cancel("&Cancel", [&] {
    saved_first = saved();
    refused = second_start_refused();
  });
  calibrate.do_callback();
  expect(cancel.delivered() && saved_first, "Calibrate saves the owed edit before it opens");
  expect(refused, "a second calibration is refused while one is open");
#endif
  Access::window(app).hide();
}

// Finding 24.
void reset_all_returns_to_the_default_preset() {
  Fixture fixture;
  Fl_Window root(400, 300);
  root.end();
  editor::EditorAppearance current;
  current.theme = editor::EditorTheme::plum;
  current.accent = 0x50BAC8;
  current.overrides[static_cast<std::size_t>(editor::EditorRole::edit)].fill = 0x232323;
  int preset = -1;
  const Rescue rescue;
  Answer accept("OK", [&] {
    auto *reset = find_button(*Fl::modal(), "Reset a&ll");
    if (!expect(reset != nullptr, "Appearance has Reset all")) return;
    reset->do_callback();
    const auto find = [](const auto &self, Fl_Group &group) -> Fl_Choice * {
      for (int index = 0; index < group.children(); ++index) {
        if (auto *choice = dynamic_cast<Fl_Choice *>(group.child(index))) return choice;
        if (auto *nested = group.child(index)->as_group())
          if (auto *choice = self(self, *nested)) return choice;
      }
      return nullptr;
    };
    if (const auto *choice = find(find, *Fl::modal())) preset = choice->value();
  });
  const auto result = editor::edit_editor_appearance(current, root, nullptr, nullptr);
  expect(accept.delivered() && preset == static_cast<int>(editor::EditorTheme::copper),
         "Reset all shows Graphite / Copper as the preset");
  expect(result && *result == editor::EditorAppearance{},
         "Reset all also drops the accent and every override");
  editor::apply_editor_appearance({}, root);
}

ColorButton *color_button(Fl_Group &group, const std::string_view label) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    if (auto *button = dynamic_cast<ColorButton *>(child); button && visible_text(*button) == label)
      return button;
    if (auto *nested = child->as_group())
      if (auto *button = color_button(*nested, label)) return button;
  }
  return nullptr;
}

Fl_Input *hex_field(Fl_Group &group) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    if (auto *input = dynamic_cast<Fl_Input *>(child)) {
      const auto *label = editor::accessibility::accessible_label(*input);
      if (label && visible_text(*label) == "Hex") return input;
    }
    if (auto *nested = child->as_group())
      if (auto *input = hex_field(*nested)) return input;
  }
  return nullptr;
}

// Finding 25.
void color_swatches_choose_one_color() {
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  constexpr std::array names{"Fill", "Background", "Border", "Text"};
  const std::array<Fl_Input *, 4> fields{Access::fill(app), Access::background(app),
                                         Access::border(app), Access::text_color(app)};
  std::array<ColorButton *, 4> buttons{};
  for (std::size_t part = 0; part < names.size(); ++part) {
    buttons[part] = color_button(*Access::panel_fields(app), names[part]);
    if (!expect(buttons[part] != nullptr, "the panel page has a swatch for each bar color")) return;
  }
  const auto swatches_match = [&] {
    for (std::size_t part = 0; part < fields.size(); ++part)
      if (editor::parse_rgb(fields[part]->value()) != std::optional{buttons[part]->swatch()})
        return false;
    return true;
  };
  expect(swatches_match(), "each swatch shows its field's color");
  choose(app, Access::panels(app), 2);
  expect(swatches_match() && buttons[0]->swatch() == 0x224466, "the swatches follow the panel");
  choose(app, Access::panels(app), 1);

  const auto &profile = app.session.document().profile();
  const auto before = profile;
  const auto enter = [](const char *text) {
    auto *hex = hex_field(*Fl::modal());
    if (!expect(hex != nullptr, "the swatch opens Choose color")) return;
    hex->value(text);
    hex->do_callback();
  };
  const auto generation = app.session.edit_generation();
  const auto unchanged = [&] {
    return profile == before && app.session.edit_generation() == generation &&
           !app.session.can_undo() && !app.session.has_unsaved_changes() && swatches_match();
  };
  {
    Answer cancel("Cancel", [&] { enter("#102030"); });
    buttons[1]->do_callback();
    expect(cancel.delivered() && unchanged(), "Cancel changes nothing");
  }
  {
    Answer accept("OK");
    buttons[1]->do_callback();
    expect(accept.delivered() && unchanged(), "accepting the same color changes nothing");
  }
  const std::array<std::uint32_t core::BarAppearance::*, 4> members{
      &core::BarAppearance::fill_color, &core::BarAppearance::background_color,
      &core::BarAppearance::border_color, &core::BarAppearance::text_color};
  for (std::size_t part = 0; part < members.size(); ++part) {
    auto expected = before;
    expected.panels.front().bar.*members[part] = 0x102030;
    Answer accept("OK", [&] { enter("#102030"); });
    buttons[part]->do_callback();
    const std::string name = names[part];
    expect(accept.delivered() && profile == expected && buttons[part]->swatch() == 0x102030 &&
               std::string_view(fields[part]->value()) == "#102030" && swatches_match(),
           name + ": choosing changes only that color, its field and its swatch");
    app.command(Command::undo);
    expect(profile == before && !app.session.can_undo() && swatches_match(),
           name + ": the choice is one undo step");
  }
  {
    Answer accept("OK", [&] {
      enter("#102030");
      choose(app, Access::panels(app), 2);
    });
    buttons[0]->do_callback();
    expect(accept.delivered() && app.selected_panel() == "second" && profile == before &&
               !app.session.can_undo(),
           "a color chosen for another panel is not applied");
    expect(Access::status_kind(app) == editor::StatusKind::failure &&
               status_of(app).find("not applied") != std::string::npos,
           "the refusal is reported");
  }
  Access::window(app).hide();
}

// Finding 28.
void about_copy_closes_and_reports() {
  constexpr std::string_view copied = "Version and diagnostics details copied.";
  const SampleFixture fixture;
  editor::EditorApp app = idle_app();
  if (!open_sample(app)) return;
  {
    Answer close("Close");
    app.command(Command::about);
    expect(close.delivered() && status_of(app) != copied, "Close reports no copy");
  }
  const Rescue rescue;
  Answer copy("&Copy details");
  app.command(Command::about);
  expect(copy.delivered() && copy.title() == "About LayerE" && !rescue.fired() && !Fl::modal(),
         "Copy details closes About");
  expect(status_of(app) == copied && Access::status_kind(app) == editor::StatusKind::information,
         "the status area says that the details were copied");
  Access::window(app).hide();
}
} // namespace

void editor_selection_parity_tests() {
  escape_keeps_the_main_window();
  cooldown_and_panel_selection_follow();
  list_rows_describe_their_contents();
  key_names_follow_the_layout();
  binding_tooltip_has_the_scan_codes();
  unsaved_draft_has_a_row_and_a_title();
  delete_in_the_list_discards_the_draft();
  remove_cooldown_selects_the_row_above();
  empty_application_field_shows_a_hint();
  preview_takes_the_last_windows_shape();
  preview_follows_every_scan();
  new_panel_selection_brings_its_cooldown();
  empty_list_hint_goes_with_the_first_row();
  calibrate_saves_first();
  reset_all_returns_to_the_default_preset();
  color_swatches_choose_one_color();
  about_copy_closes_and_reports();
}
