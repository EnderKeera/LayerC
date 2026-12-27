// Features the replaced Win32 editor had, checked on the FLTK editor for both
// platforms. Events go straight to the widgets; nothing here is native input.
#include "linux_editor_widget_fixture.hpp"
#include "editor_layout_rules.hpp"
#include "a11y/fltk_actions.hpp"
#include "a11y/fltk_semantics.hpp"
#include "kit/layout.hpp"
#include "kit/metrics.hpp"
#include "kit/number_field.hpp"
#include "platform/editor_options.hpp"
#include "platform/product_text.hpp"
#include "profile_mutations.hpp"
#include "layerc/core/panel_geometry.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <span>
#include <variant>

namespace {
using namespace std::chrono_literals;
using Access = editor::EditorAppTestAccess;
using Command = editor::EditorCommand;
using editor::kit::Metric;

std::string status_of(editor::EditorApp &app) { return Access::status(app)->value(); }

std::optional<core::GameProfile> profile_on_disk(const std::filesystem::path &path) {
  const auto bytes = layerc::test::read_file(path);
  if (!bytes) return std::nullopt;
  auto parsed = core::parse_profile_json(*bytes);
  if (auto *profile = std::get_if<core::GameProfile>(&parsed)) return std::move(*profile);
  return std::nullopt;
}

struct TwoProfiles {
  std::filesystem::path a, b;
};

TwoProfiles store_two() {
  const TwoProfiles paths{platform::profile_directory() / "a.json",
                          platform::profile_directory() / "b.json"};
  auto profile = editor::make_new_profile();
  profile.id = "a-first";
  profile.name = "A first";
  profile.game.executable_name = "first.exe";
  const bool first =
      platform::write_profile_file(paths.a, core::serialize_profile_json(profile)).ok();
  profile.id = "b-second";
  profile.name = "B second";
  profile.game.executable_name = "second.exe";
  expect(first && platform::write_profile_file(paths.b, core::serialize_profile_json(profile)).ok(),
         "store two private profiles");
  return paths;
}

// The 1-based list row of a stored profile, or 0.
int row_of(editor::EditorApp &app, const std::filesystem::path &path) {
  const auto &rows = app.session.profiles().profiles;
  for (std::size_t index = 0; index < rows.size(); ++index)
    if (rows[index].path == path) return static_cast<int>(index) + 1;
  return 0;
}

void choose_profile(editor::EditorApp &app, const std::filesystem::path &path) {
  auto *list = Access::profiles(app);
  list->value(row_of(app, path));
  app.selection_changed(list);
}

bool is_open(const editor::EditorApp &app, const std::filesystem::path &path) {
  return app.session.has_document() && app.session.document().path() == path;
}

int send(Fl_Widget &widget, const int event, const int x, const int y,
         const int key = FL_Button + FL_LEFT_MOUSE, const int state = 0) {
  const int old_x = Fl::e_x, old_y = Fl::e_y, old_key = Fl::e_keysym, old_state = Fl::e_state;
  Fl::e_x = x;
  Fl::e_y = y;
  Fl::e_keysym = key;
  Fl::e_state = state;
  const int handled = widget.handle(event);
  Fl::e_x = old_x;
  Fl::e_y = old_y;
  Fl::e_keysym = old_key;
  Fl::e_state = old_state;
  return handled;
}

int send_key(Fl_Widget &widget, const int key, const int state = 0) {
  return send(widget, FL_KEYDOWN, Fl::e_x, Fl::e_y, key, state);
}

// Inside a profile row's check box cell, and on the name to its right.
struct RowPoints {
  int check_x{}, name_x{}, y{};
};

std::optional<RowPoints> row_points(const editor::ContextBrowser &list, const int row) {
  const auto box = list.row_bounds(row);
  if (!expect(box.has_value(), "the profile row is visible")) return std::nullopt;
  const int check = box->x + editor::kit::metric(Metric::accent_rail) +
                    editor::kit::metric(Metric::list_text_inset);
  return RowPoints{check + editor::kit::metric(Metric::checkbox) / 2,
                   check + editor::kit::check_label_offset() + 4, box->y + box->height / 2};
}

std::string dialog_text(const Fl_Group &group) {
  std::string text;
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (child->label()) text += std::string(child->label()) + "\n";
    if (const auto *nested = child->as_group()) text += dialog_text(*nested);
  }
  return text;
}

// The next test fixture installs the recording stand-in again. Until then the
// folder is only removed, so the real Recycle Bin stays out of reach.
class BinReplacement final {
public:
  explicit BinReplacement(editor::RecycleFiles recycle) {
    editor::set_recycle_files_for_testing(std::move(recycle));
  }
  ~BinReplacement() {
    editor::set_recycle_files_for_testing([](const std::span<const std::filesystem::path> files) {
      return std::ranges::all_of(files, [](const auto &file) {
        std::error_code error;
        return std::filesystem::remove_all(file, error) != 0 && !error;
      });
    });
  }
  BinReplacement(const BinReplacement &) = delete;
  BinReplacement &operator=(const BinReplacement &) = delete;
};

// The preview without a target window frames a 1920 x 1080 game.
editor::PlacementFrame preview_frame(editor::EditorApp &app) {
  const auto &preview = *Access::preview(app);
  return editor::preview_corner(preview.x(), preview.y(), preview.w(), preview.h(), 1920, 1080,
                                editor::kit::metric(Metric::margin),
                                Access::preview_strip_height(app))
      .frame;
}

const core::Panel &panel_of(const editor::EditorApp &app, const std::size_t index = 0) {
  return app.session.document().profile().panels[index];
}

editor::PreviewPoint panel_centre(editor::EditorApp &app, const std::size_t index = 0) {
  const auto &panel = panel_of(app, index);
  return editor::placed_origin(preview_frame(app), panel.anchor_x, panel.anchor_y, 0, 0);
}

bool widen(editor::EditorApp &app) {
  auto &window = Access::window(app);
  window.resize(window.x(), window.y(), editor::kit::scaled(1500), editor::kit::scaled(900));
  const auto *preview = Access::preview(app);
  return expect(app.session.has_document() && preview->visible() && preview->w() > 0 &&
                    preview->h() > 0,
                "a wide window shows the preview of the open profile");
}

int drag_event(editor::EditorApp &app, const int event, const int x, const int y) {
  return send(*Access::preview(app), event, x, y, FL_Button + FL_LEFT_MOUSE,
              event == FL_RELEASE ? 0 : FL_BUTTON1);
}

core::GameProfile preview_profile() {
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  // Not on a preview pixel, so rounding an anchor would show.
  profile.panels.front().anchor_x = 0.50137;
  profile.panels.front().anchor_y = 0.70219;
  return profile;
}

void store_profile(const Fixture &fixture, const core::GameProfile &profile) {
  expect(platform::write_profile_file(fixture.path, core::serialize_profile_json(profile)).ok(),
         "store the private preview profile");
}

// Holds the autosave timeout so that a test decides when it comes due.
class HeldTimer final {
public:
  HeldTimer() {
    now_ = {};
    handler_ = nullptr;
    data_ = nullptr;
  }
  static editor::SteadyTimeout::Clock::time_point now() { return now_; }
  static editor::SteadyTimeout::Scheduler scheduler() { return {add, remove}; }
  [[nodiscard]] static bool waiting() { return handler_ != nullptr; }
  static void fire() {
    now_ += 500ms;
    const auto handler = std::exchange(handler_, nullptr);
    if (expect(handler != nullptr, "an autosave is waiting")) handler(data_);
  }

private:
  static bool add(double, const Fl_Timeout_Handler handler, void *data) {
    handler_ = handler;
    data_ = data;
    return true;
  }
  static void remove(const Fl_Timeout_Handler handler, void *data) {
    if (handler_ == handler && data_ == data) handler_ = nullptr;
  }
  static inline editor::SteadyTimeout::Clock::time_point now_{};
  static inline Fl_Timeout_Handler handler_{};
  static inline void *data_{};
};

class ClipboardReader final : public Fl_Widget {
public:
  ClipboardReader() : Fl_Widget(0, 0, 0, 0) {}
  void draw() override {}
  int handle(const int event) override {
    if (event != FL_PASTE) return Fl_Widget::handle(event);
    text.assign(Fl::event_text(), static_cast<std::size_t>(Fl::event_length()));
    received = true;
    return 1;
  }
  std::string text;
  bool received{};
};

std::string clipboard_text() {
  auto *group = Fl_Group::current();
  Fl_Group::current(nullptr);
  ClipboardReader reader;
  Fl_Group::current(group);
  Fl::paste(reader, 1);
  for (int spin = 0; spin < 100 && !reader.received; ++spin) Fl::wait(.01);
  expect(reader.received, "FLTK delivers the copied text");
  return reader.text;
}
} // namespace

void parity_new_cooldown_commands() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  if (!expect(app.session.has_document(), "open the profile to add cooldowns")) return;
  const auto original = app.session.document().profile();
  app.command(Command::add_cooldown);
  const auto &profile = app.session.document().profile();
  expect(profile.cooldowns.size() == original.cooldowns.size() + 1 &&
             profile.bindings.size() == original.bindings.size() + 1 &&
             profile.cooldowns.back().name == "Ability 1" &&
             Access::selected_cooldown_id(app) == "ability-1",
         "Add cooldown adds and selects a bound Ability 1");
  expect(status_of(app) ==
             "Cooldown added with an unused keyboard binding; Capture key can change it.",
         "the status says the new cooldown already has a key");
  app.command(Command::undo);
  expect(app.session.document().profile() == original && !app.session.can_undo(),
         "one Undo removes the new cooldown and its binding");

  app.command(Command::duplicate_cooldown);
  expect(app.session.document().profile().cooldowns.back().name ==
                 original.cooldowns.front().name + " copy" &&
             status_of(app) == "Cooldown duplicated with an unused key; Capture key can change it.",
         "the status says the copy has a key of its own");
  app.command(Command::undo);
  expect(app.session.document().profile() == original && !app.session.can_undo(),
         "one Undo removes the copy and its binding");
  Access::window(app).hide();
}

void parity_charges_field_steps() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  auto *field = dynamic_cast<editor::kit::NumberField *>(Access::charges(app));
  if (!expect(field && app.session.has_document(), "Max charges is a number field")) return;
  const auto charges = [&] {
    return app.session.document().profile().cooldowns.front().max_charges;
  };
  Fl::focus(field);
  const auto start = charges();
  if (!expect(start == core::min_cooldown_charges, "the cooldown starts at the minimum")) return;
  (void)send_key(*field, FL_Up);
  expect(charges() == start + 1 && std::string_view(field->value()) == "2", "Up adds one charge");
  app.command(Command::undo);
  expect(charges() == start && !app.session.can_undo(), "a step is one undo step");
  Fl::focus(field);
  (void)send_key(*field, FL_Up, FL_SHIFT);
  expect(charges() == start + 10, "Shift+Up adds ten charges");
  (void)send_key(*field, FL_Down);
  expect(charges() == start + 9, "Down removes one charge");
  (void)send_key(*field, FL_Down, FL_SHIFT);
  expect(charges() == core::min_cooldown_charges, "Shift+Down stops at the minimum");
  field->value("95");
  app.field_changed(field);
  (void)send_key(*field, FL_Up, FL_SHIFT);
  expect(charges() == core::max_cooldown_charges, "Shift+Up stops at the maximum");

  field->value("100");
  app.field_changed(field);
  constexpr std::string_view reason = "Max charges must be between 1 and 99.";
  expect(Access::pending(app) && charges() == core::max_cooldown_charges &&
             Access::status_kind(app) == editor::StatusKind::failure &&
             status_of(app).find(reason) != std::string::npos,
         "typing too many charges is refused in the status area");
  const auto before = layerc::test::read_file(fixture.path);
  expect(!app.save() && status_of(app).find(reason) != std::string::npos &&
             layerc::test::read_file(fixture.path) == before &&
             std::string_view(field->value()) == "100",
         "Save refuses the count, keeps the text and writes nothing");
  Access::window(app).hide();
}

void parity_untouched_new_profile_is_clean() {
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  Answer prompt("Cancel");
  app.command(Command::new_profile);
  const std::string title = Access::window(app).label();
  expect(app.session.is_draft() && title.find('*') == std::string::npos,
         "a new profile starts unmarked");
  choose_profile(app, stored.b);
  expect(is_open(app, stored.b), "another profile opens over an untouched new one");
  app.command(Command::new_profile);
  app.command(Command::new_profile);
  expect(app.session.is_draft(), "New replaces an untouched new profile");
  app.close_window();
  expect(!Access::window(app).shown() && !prompt.delivered(),
         "none of these asks to save, and the window closes");
  expect(app.session.profiles().profiles.size() == 2, "no untouched profile was saved");
}

void parity_edited_new_profile_asks() {
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  app.command(Command::new_profile);
  auto *application = Access::application(app);
  application->value("draft.exe");
  app.field_changed(application);
  const auto kept = [&] {
    return app.session.is_draft() &&
           app.session.document().profile().game.executable_name == "draft.exe";
  };
  {
    Answer cancel("Cancel");
    choose_profile(app, stored.b);
    expect(cancel.delivered() && cancel.title() == "Unsaved changes" && kept(),
           "opening another profile asks after one edit, and Cancel keeps the new profile");
  }
  {
    Answer cancel("Cancel");
    app.close_window();
    expect(cancel.delivered() && Access::window(app).shown() && kept(),
           "closing asks after one edit, and Cancel keeps the window open");
  }
  Access::window(app).hide();
}

void parity_check_box_toggles_a_closed_profile() {
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  choose_profile(app, stored.a);
  auto *list = dynamic_cast<editor::ContextBrowser *>(Access::profiles(app));
  const int row = row_of(app, stored.b);
  if (!expect(list && is_open(app, stored.a) && row > 0, "the first profile is open")) return;
  auto *name = Access::name(app);
  name->value("Typed name");
  app.field_changed(name);
  auto *duration = Access::duration(app);
  duration->value("unfinished");
  app.field_changed(duration);
  const auto undisturbed = [&] {
    return is_open(app, stored.a) && list->value() == row_of(app, stored.a) &&
           Access::pending(app) && std::string_view(name->value()) == "Typed name" &&
           std::string_view(duration->value()) == "unfinished" && app.session.can_undo() &&
           app.session.document().profile().name == "Typed name";
  };
  Answer prompt("Cancel");
  const auto points = row_points(*list, row);
  if (!points) return;
  expect(send(*list, FL_PUSH, points->check_x, points->y) == 1, "the check box takes the press");
  // The press already flipped the box; the rest of it must select nothing.
  (void)send(*list, FL_DRAG, points->name_x, points->y, FL_Button + FL_LEFT_MOUSE, FL_BUTTON1);
  (void)send(*list, FL_RELEASE, points->name_x, points->y);
  auto disk = profile_on_disk(stored.b);
  expect(disk && !disk->enabled && list->row_checked(row) == false && undisturbed(),
         "the check box turns the profile off on disk and leaves the open profile alone");
  expect(status_of(app).starts_with("Profile disabled."), "the status reports the change");

  list->value(row);
  Fl::focus(list);
  expect(send_key(*list, ' ') == 1, "Space reaches the row's check box");
  disk = profile_on_disk(stored.b);
  expect(disk && disk->enabled && list->row_checked(row) == true && undisturbed(),
         "Space turns the profile on again without opening it");
  expect(!prompt.delivered(), "neither way asks about the open profile's edits");
  Access::window(app).hide();
}

void parity_check_box_toggles_the_open_profile() {
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  choose_profile(app, stored.a);
  auto *list = dynamic_cast<editor::ContextBrowser *>(Access::profiles(app));
  if (!expect(list && is_open(app, stored.a), "the first profile is open")) return;
  auto *name = Access::name(app);
  name->value("Renamed");
  app.field_changed(name);
  Answer prompt("Cancel");
  const auto points = row_points(*list, row_of(app, stored.a));
  if (!points) return;
  (void)send(*list, FL_PUSH, points->check_x, points->y);
  (void)send(*list, FL_RELEASE, points->check_x, points->y);
  const auto &document = app.session.document();
  const auto disk = profile_on_disk(stored.a);
  expect(is_open(app, stored.a) && !document.profile().enabled &&
             document.profile().name == "Renamed" && !app.session.has_unsaved_changes() && disk &&
             !disk->enabled && list->row_checked(row_of(app, stored.a)) == false &&
             !prompt.delivered(),
         "the open profile is turned off, saved and stays open");
  app.command(Command::undo);
  expect(document.profile().enabled && document.profile().name == "Renamed",
         "the first Undo only turns the profile on again");
  app.command(Command::undo);
  expect(document.profile().name == "A first" && !app.session.can_undo(),
         "the edit made before the toggle can still be undone");
  Access::window(app).hide();
}

void parity_check_box_refuses_an_invalid_field() {
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  choose_profile(app, stored.a);
  auto *list = dynamic_cast<editor::ContextBrowser *>(Access::profiles(app));
  if (!expect(list && is_open(app, stored.a), "the first profile is open")) return;
  auto *duration = Access::duration(app);
  duration->value("unfinished");
  app.field_changed(duration);
  Answer prompt("Cancel");
  const auto points = row_points(*list, row_of(app, stored.a));
  if (!points) return;
  (void)send(*list, FL_PUSH, points->check_x, points->y);
  (void)send(*list, FL_RELEASE, points->check_x, points->y);
  const auto disk = profile_on_disk(stored.a);
  expect(!prompt.delivered() && disk && disk->enabled &&
             list->row_checked(row_of(app, stored.a)) == true &&
             std::string_view(duration->value()) == "unfinished" &&
             status_of(app) == "Finish the invalid field before turning the profile on or off.",
         "an invalid field stops the toggle without a question and keeps the text");
  Access::window(app).hide();
}

void parity_check_box_keeps_the_list_scroll() {
  Fixture fixture;
  auto profile = editor::make_new_profile();
  const auto path_of = [](const int index) {
    return platform::profile_directory() / ("p" + std::to_string(100 + index) + ".json");
  };
  constexpr int count = 60;
  bool stored = true;
  for (int index = 0; index < count; ++index) {
    profile.id = "p" + std::to_string(100 + index);
    profile.name = "Profile " + std::to_string(100 + index);
    profile.game.executable_name = profile.id + ".exe";
    stored =
        platform::write_profile_file(path_of(index), core::serialize_profile_json(profile)).ok() &&
        stored;
  }
  editor::EditorApp app;
  show(app);
  auto *list = dynamic_cast<editor::ContextBrowser *>(Access::profiles(app));
  const auto first = path_of(0), last = path_of(count - 1);
  if (!expect(stored && list && list->size() == count, "the list holds every profile")) return;
  choose_profile(app, first);
  const auto toggle_after_scrolling = [&](const std::string_view what) {
    list->bottomline(row_of(app, last));
    Fl::flush();
    const int scrolled = list->vposition();
    const auto points = row_points(*list, row_of(app, last));
    if (!points) return;
    for (const bool enabled : {false, true}) {
      (void)send(*list, FL_PUSH, points->check_x, points->y);
      (void)send(*list, FL_RELEASE, points->check_x, points->y);
      const auto disk = profile_on_disk(last);
      expect(scrolled > 0 && list->vposition() == scrolled && disk && disk->enabled == enabled,
             std::string(what) + ": a second click at the same place meets the same check box");
    }
  };
  toggle_after_scrolling("a closed profile");
  choose_profile(app, last);
  toggle_after_scrolling("the open profile");

  choose_profile(app, first);
  list->bottomline(row_of(app, last));
  Fl::flush();
  const auto points = row_points(*list, row_of(app, last));
  std::error_code error;
  for (int index = 1; index < count; ++index) (void)std::filesystem::remove(path_of(index), error);
  if (!points) return;
  (void)send(*list, FL_PUSH, points->check_x, points->y);
  (void)send(*list, FL_RELEASE, points->check_x, points->y);
  expect(list->size() == 1 && list->vposition() == 0,
         "a list that became shorter does not stay scrolled past its end");
  Access::window(app).hide();
}

void parity_profile_name_click_opens() {
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  choose_profile(app, stored.a);
  auto *list = dynamic_cast<editor::ContextBrowser *>(Access::profiles(app));
  if (!expect(list && is_open(app, stored.a), "the first profile is open")) return;
  const auto before = layerc::test::read_file(stored.b);
  const auto points = row_points(*list, row_of(app, stored.b));
  if (!points) return;
  (void)send(*list, FL_PUSH, points->name_x, points->y);
  (void)send(*list, FL_RELEASE, points->name_x, points->y);
  expect(is_open(app, stored.b) && app.session.document().profile().enabled &&
             layerc::test::read_file(stored.b) == before,
         "a click on the name opens the profile and does not toggle it");
  Access::window(app).hide();
}

void parity_profile_check_accessibility() {
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  choose_profile(app, stored.a);
  auto *list = Access::profiles(app);
  using editor::a11y::TargetKind;
  const editor::a11y::Target target{list, TargetKind::row, row_of(app, stored.b)};
  expect(editor::a11y::checked(target) && editor::a11y::states(target).checkable &&
             editor::a11y::action_names(target) == std::vector<std::string>{"select", "toggle"},
         "a profile row reports its check box and a toggle action");
  if (expect(editor::a11y::toggle(target), "a reader can toggle the row")) {
    for (int spin = 0; spin < 200 && editor::a11y::checked(target); ++spin) Fl::wait(.01);
    const auto disk = profile_on_disk(stored.b);
    expect(!editor::a11y::checked(target) && disk && !disk->enabled && is_open(app, stored.a),
           "the reader's toggle turns the profile off without opening it");
  }
  for (Fl_Hold_Browser *other : {static_cast<Fl_Hold_Browser *>(Access::cooldowns(app)),
                                 static_cast<Fl_Hold_Browser *>(Access::panels(app)),
                                 static_cast<Fl_Hold_Browser *>(Access::bindings(app))}) {
    const editor::a11y::Target row{other, TargetKind::row, 1};
    const auto *rows = dynamic_cast<const editor::a11y::RowGeometry *>(other);
    if (!other || !rows) {
      expect(false, "the other lists report their rows");
      continue;
    }
    expect(other->size() > 0 && !rows->row_checked(1) && !editor::a11y::states(row).checkable &&
               !editor::a11y::toggle(row) &&
               editor::a11y::action_names(row) == std::vector<std::string>{"select"},
           "rows of the other lists have no check box");
  }
  Access::window(app).hide();
}

void parity_preview_click_only_selects() {
  Fixture fixture;
  auto profile = preview_profile();
  auto second = profile.panels.front();
  second.id = "second";
  second.name = "Second";
  second.anchor_x = 0.25113;
  second.anchor_y = 0.25271;
  profile.panels.push_back(second);
  store_profile(fixture, profile);
  editor::EditorApp app;
  app.build();
  if (!widen(app)) return;
  const auto before = app.session.document().profile();
  const auto generation = app.session.edit_generation();
  if (!expect(app.selected_panel() == before.panels.front().id, "the first panel starts selected"))
    return;
  const auto centre = panel_centre(app, 1);
  (void)drag_event(app, FL_PUSH, centre.x + 6, centre.y + 2);
  expect(app.selected_panel() == "second", "a press selects the panel under it");
  (void)drag_event(app, FL_RELEASE, centre.x + 6, centre.y + 2);
  expect(!Access::preview(app)->dragging() && app.session.document().profile() == before &&
             app.session.edit_generation() == generation && !app.session.can_undo(),
         "a click without motion changes no anchor and adds no undo step");
}

void parity_preview_drag_steps() {
  Fixture fixture;
  store_profile(fixture, preview_profile());
  editor::EditorApp app;
  app.build();
  if (!widen(app)) return;
  const auto original = panel_of(app);
  const auto frame = preview_frame(app);
  const auto start = panel_centre(app);
  const int x = frame.x + frame.width / 3, y = frame.y + frame.height / 2;

  (void)drag_event(app, FL_PUSH, start.x + 6, start.y + 2);
  (void)drag_event(app, FL_DRAG, x + 6, y + 2);
  const auto moved = panel_centre(app);
  expect(moved.x == x && moved.y == y, "the pressed point stays under the pointer");
  (void)drag_event(app, FL_DRAG, start.x + 6, start.y + 2);
  (void)drag_event(app, FL_RELEASE, start.x + 6, start.y + 2);
  expect(panel_of(app).anchor_x == original.anchor_x &&
             panel_of(app).anchor_y == original.anchor_y && !app.session.can_undo() &&
             !app.session.has_unsaved_changes(),
         "a drag back to its start restores the exact anchor and leaves no undo step");

  (void)drag_event(app, FL_PUSH, start.x + 6, start.y + 2);
  (void)drag_event(app, FL_DRAG, x + 6, y + 2);
  expect(panel_of(app).anchor_x != original.anchor_x, "the drag to cancel has moved the panel");
  expect(send(*Access::preview(app), FL_KEYDOWN, x + 6, y + 2, FL_Escape, FL_BUTTON1) == 1 &&
             !Access::preview(app)->dragging(),
         "Esc ends a preview drag");
  (void)drag_event(app, FL_DRAG, x + 20, y + 5);
  (void)drag_event(app, FL_RELEASE, x + 20, y + 5);
  expect(panel_of(app) == original && !app.session.can_undo() && !app.session.has_unsaved_changes(),
         "a drag cancelled by Esc puts the panel back, and the release leaves it there");

  (void)drag_event(app, FL_PUSH, start.x, start.y);
  (void)drag_event(app, FL_DRAG, x + 20, y + 5);
  (void)drag_event(app, FL_RELEASE, x, y);
  const auto first = panel_of(app);
  (void)drag_event(app, FL_PUSH, x, y);
  (void)drag_event(app, FL_DRAG, x + 15, y + 5);
  (void)drag_event(app, FL_RELEASE, x + 30, y + 10);
  const auto last = panel_centre(app);
  expect(last.x == x + 30 && last.y == y + 10, "the release point is the final place");
  app.command(Command::undo);
  expect(panel_of(app) == first, "Undo takes back only the second drag");
  app.command(Command::undo);
  expect(panel_of(app) == original && !app.session.can_undo(), "each drag is one undo step");
}

void parity_preview_small_bar_grab_area() {
  Fixture fixture;
  auto profile = preview_profile();
  profile.panels.front().bar.width = core::min_bar_width;
  profile.panels.front().bar.height = core::min_bar_height;
  store_profile(fixture, profile);
  editor::EditorApp app;
  app.build();
  if (!widen(app)) return;
  const auto frame = preview_frame(app);
  const auto view = Access::preview_panel(app, panel_of(app));
  const auto size = core::panel_geometry(view.panel, view.presentation.items.size()).size;
  const int width = editor::kit::scaled(28), height = editor::kit::scaled(14);
  if (!expect(size.width * frame.scale < width - 6 && size.height * frame.scale < height - 4,
              "the bar is drawn smaller than its grab area"))
    return;
  const auto centre = panel_centre(app);
  const auto grabs = [&](const int dx, const int dy) {
    (void)drag_event(app, FL_PUSH, centre.x + dx, centre.y + dy);
    const bool taken = Access::preview(app)->dragging();
    (void)drag_event(app, FL_RELEASE, centre.x + dx, centre.y + dy);
    return taken;
  };
  const int in_x = width / 2 - 2, in_y = height / 2 - 2;
  expect(grabs(-in_x, 0) && grabs(in_x, 0) && grabs(0, -in_y) && grabs(0, in_y),
         "a tiny bar can be grabbed anywhere in a 28 by 14 area");
  const int out_x = width / 2 + 3, out_y = height / 2 + 3;
  expect(!grabs(-out_x, 0) && !grabs(out_x, 0) && !grabs(0, -out_y) && !grabs(0, out_y),
         "a press outside that area takes nothing");
}

void parity_preview_covered_panels() {
  Fixture fixture;
  auto profile = preview_profile();
  profile.panels.front().anchor_x = 0.2;
  profile.panels.front().anchor_y = 0.2;
  auto below = profile.panels.front();
  below.id = "below";
  below.anchor_x = below.anchor_y = 0.6;
  below.bar.width = core::max_bar_width;
  auto tiny = below;
  tiny.id = "tiny";
  tiny.bar.width = core::min_bar_width;
  tiny.bar.height = core::min_bar_height;
  const auto first = profile.panels.front().id;
  profile.panels.push_back(below);
  profile.panels.push_back(tiny);
  store_profile(fixture, profile);
  editor::EditorApp app;
  app.build();
  if (!widen(app) || !expect(app.session.has_document(), "open the stacked panels")) return;
  const auto scale = preview_frame(app).scale;
  const auto size_of = [&](const std::size_t index) {
    const auto view = Access::preview_panel(app, panel_of(app, index));
    return core::panel_geometry(view.panel, view.presentation.items.size()).size;
  };
  const auto centre = panel_centre(app, 2);
  // On the lower panel, and only in the grab area of the tiny one above it.
  const int beside = editor::kit::scaled(28) / 2 - 2;
  if (!expect(
          size_of(2).width * scale / 2 < beside - 1 && size_of(1).width * scale / 2 > beside + 1 &&
              std::abs(panel_centre(app, 1).x - centre.x) <= 1 &&
              std::abs(panel_centre(app, 1).y - centre.y) <= 1,
          "a tiny bar covers the middle of a larger one: half widths " +
              std::to_string(size_of(2).width * scale / 2) + " and " +
              std::to_string(size_of(1).width * scale / 2) + " around " + std::to_string(beside)))
    return;
  auto *list = Access::panels(app);
  const auto taken = [&](const int row, const int dx) {
    list->value(row);
    app.selection_changed(list);
    (void)drag_event(app, FL_PUSH, centre.x + dx, centre.y);
    (void)drag_event(app, FL_RELEASE, centre.x + dx, centre.y);
    return app.selected_panel();
  };
  expect(taken(1, 0) == "tiny", "a press takes the panel drawn on top");
  expect(taken(1, beside) == "below",
         "a panel under the pointer beats the grab area of a tiny one");
  expect(taken(2, 0) == "below", "the selected panel can be dragged where another covers it");
  expect(taken(3, beside) == "tiny", "the selected tiny panel keeps its whole grab area");
  expect(panel_of(app).id == first && !app.session.has_unsaved_changes(),
         "clicks alone change no panel");
}

void parity_preview_drag_holds_autosave() {
  Fixture fixture;
  store_profile(fixture, preview_profile());
  const HeldTimer timer;
  auto app = Access::with_timer_scheduler(HeldTimer::now, HeldTimer::scheduler());
  show(app);
  if (!widen(app)) return;
  const auto original = panel_of(app);
  const auto before = layerc::test::read_file(fixture.path);
  const auto start = panel_centre(app);
  (void)drag_event(app, FL_PUSH, start.x, start.y);
  (void)drag_event(app, FL_DRAG, start.x - 20, start.y - 10);
  HeldTimer::fire();
  expect(Access::preview(app)->dragging() && HeldTimer::waiting() &&
             layerc::test::read_file(fixture.path) == before && app.session.has_unsaved_changes(),
         "a due autosave waits while the drag is held");
  (void)drag_event(app, FL_DRAG, start.x - 30, start.y - 12);
  (void)drag_event(app, FL_RELEASE, start.x - 30, start.y - 12);
  HeldTimer::fire();
  const auto disk = profile_on_disk(fixture.path);
  expect(disk && disk->panels.front().anchor_x == panel_of(app).anchor_x &&
             disk->panels.front().anchor_x != original.anchor_x &&
             !app.session.has_unsaved_changes(),
         "the finished drag is saved");
  app.command(Command::undo);
  expect(panel_of(app) == original && !app.session.can_undo(),
         "the wait did not split the drag into two undo steps");
  Access::window(app).hide();
}

void parity_preview_focus_loss_ends_drag() {
  Fixture fixture;
  store_profile(fixture, preview_profile());
  editor::EditorApp app;
  app.build();
  if (!widen(app)) return;
  const auto original = panel_of(app);
  const auto start = panel_centre(app);
  (void)drag_event(app, FL_PUSH, start.x, start.y);
  (void)drag_event(app, FL_DRAG, start.x - 20, start.y - 10);
  const auto moved = panel_of(app);
  (void)Access::preview(app)->handle(FL_UNFOCUS);
  expect(!Access::preview(app)->dragging() && moved != original, "losing the focus ends the drag");
  (void)drag_event(app, FL_DRAG, start.x - 60, start.y - 30);
  (void)drag_event(app, FL_RELEASE, start.x - 60, start.y - 30);
  expect(panel_of(app) == moved, "later motion of the same press moves nothing");
  app.command(Command::undo);
  expect(panel_of(app) == original && !app.session.can_undo(), "the ended drag is one undo step");
}

void parity_hidden_preview_ends_drag() {
  Fixture fixture;
  store_profile(fixture, preview_profile());
  editor::EditorApp app;
  app.build();
  if (!widen(app)) return;
  // Hiding a widget is announced only inside a visible window. A real one could
  // be too wide for a small screen.
  auto &window = Access::window(app);
  window.set_visible();
  const auto original = panel_of(app);
  const auto start = panel_centre(app);
  (void)drag_event(app, FL_PUSH, start.x, start.y);
  (void)drag_event(app, FL_DRAG, start.x - 20, start.y - 10);
  const auto moved = panel_of(app);
  expect(Access::preview(app)->dragging() && moved != original, "the drag moves the panel");
  window.resize(window.x(), window.y(), editor::kit::scaled(editor::main_client_min_width),
                window.h());
  window.clear_visible();
  expect(!Access::preview(app)->visible() && !Access::preview(app)->dragging() &&
             panel_of(app) == moved,
         "a window that hides the preview ends the drag where it was");
  app.command(Command::undo);
  expect(panel_of(app) == original && !app.session.can_undo(), "the ended drag is one undo step");
}

void parity_delete_opens_the_first_profile() {
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  choose_profile(app, stored.b);
  if (!expect(is_open(app, stored.b), "the second profile is open")) return;
  std::string question;
  {
    Answer remove("Delete", [&] { question = dialog_text(*Fl::modal()); });
    app.command(Command::delete_profile);
    expect(remove.delivered(), "Delete asks first");
  }
  const bool bin = editor::recycle_bin_supported();
  expect(question.find(bin ? "Move 'B second' to the Recycle Bin?"
                           : "Delete this profile, all modules and recovery copies?") !=
             std::string::npos,
         "the question says what happens to the files");
  expect(!std::filesystem::exists(stored.b) && is_open(app, stored.a) &&
             Access::profiles(app)->value() == row_of(app, stored.a),
         "the first saved profile is open after a delete");
  expect(status_of(app).starts_with(bin ? "Profile moved to the Recycle Bin." : "Profile deleted."),
         "the status says where the profile went");
  Access::window(app).hide();
}

void parity_start_without_profiles() {
  Fixture fixture;
  editor::EditorApp app;
  show(app);
  expect(app.session.is_draft() && !app.session.has_unsaved_changes() &&
             Access::name(app)->active() && app.session.profiles().profiles.empty() &&
             !std::filesystem::exists(fixture.path) &&
             status_of(app) == editor::new_profile_status &&
             Access::status_kind(app) == editor::StatusKind::information,
         "an empty store starts with a new profile, which is not saved yet");
  app.close_window();
  expect(!Access::window(app).shown(), "closing an untouched new profile asks nothing");
}

void parity_delete_of_the_last_profile() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  {
    Answer remove("Delete");
    app.command(Command::delete_profile);
    expect(remove.delivered() && !std::filesystem::exists(fixture.path) && app.session.is_draft() &&
               !app.session.has_unsaved_changes() && Access::name(app)->active() &&
               status_of(app).starts_with("Profile "),
           "deleting the last profile starts a new one");
  }
  Answer prompt("Cancel");
  app.command(Command::delete_profile);
  expect(!prompt.delivered() && app.session.is_draft(), "an untouched draft gives way to another");
  Access::window(app).hide();
}

void parity_failed_bin_keeps_a_copy() {
  if (!editor::recycle_bin_supported()) return;
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  choose_profile(app, stored.b);
  const auto before = layerc::test::read_file(stored.b);
  const auto copy = stored.b.parent_path() / "_deleted" / "B second-1" / stored.b.filename();
  const BinReplacement failing([](std::span<const std::filesystem::path>) { return false; });
  Answer remove("Delete");
  app.command(Command::delete_profile);
  expect(remove.delivered() && is_open(app, stored.a) && !std::filesystem::exists(stored.b) &&
             layerc::test::read_file(copy) == before &&
             status_of(app).starts_with(
                 "Profile deleted, but its copy could not be moved to the Recycle Bin. "
                 "The copy is kept in ") &&
             Access::status_kind(app) != editor::StatusKind::success,
         "a failing Recycle Bin leaves a copy and the status names it");
  Access::window(app).hide();
}

void parity_delete_command_on_a_draft() {
  Fixture fixture;
  const auto stored = store_two();
  editor::EditorApp app;
  show(app);
  choose_profile(app, stored.b);
  const auto edit_draft = [&] {
    app.command(Command::new_profile);
    auto *application = Access::application(app);
    application->value("draft.exe");
    app.field_changed(application);
  };
  const auto first = [&] {
    const auto &rows = app.session.profiles().profiles;
    return rows.size() == 2 && is_open(app, rows.front().path) &&
           status_of(app) == "Draft discarded.";
  };
  {
    Answer prompt("Cancel");
    app.command(Command::new_profile);
    app.command(Command::delete_profile);
    expect(!prompt.delivered() && first(), "an untouched draft goes without a question");
  }
  edit_draft();
  {
    Answer cancel("Cancel");
    app.command(Command::delete_profile);
    expect(cancel.delivered() && app.session.is_draft(), "Cancel keeps the edited draft");
  }
  {
    Answer discard("Discard");
    app.command(Command::delete_profile);
    expect(discard.delivered() && first(), "Discard opens the first saved profile");
  }
  edit_draft();
  {
    Answer keep("Save");
    app.command(Command::delete_profile);
    expect(keep.delivered() && !app.session.is_draft() && app.session.has_document() &&
               app.session.document().profile().game.executable_name == "draft.exe" &&
               std::filesystem::exists(app.session.document().path()) &&
               app.session.profiles().profiles.size() == 3 && std::filesystem::exists(stored.a) &&
               std::filesystem::exists(stored.b),
           "Save keeps the draft as a profile and deletes nothing");
  }
  Access::window(app).hide();
}

void parity_main_minimum_width() {
  using editor::main_minimum_width;
  expect(main_minimum_width(880, 700, 1200, 1920, 1000) == 880 &&
             main_minimum_width(880, 1000, 1200, 1920, 1000) == 880,
         "stacked rows that fit the height allow the narrow width");
  expect(main_minimum_width(880, 1001, 1200, 1920, 1000) == 1200,
         "stacked rows that are too tall keep the three slots");
  expect(main_minimum_width(880, 1001, 1200, 1024, 1000) == 1024 &&
             main_minimum_width(880, 700, 1200, 800, 1000) == 800,
         "the minimum is never wider than the screen allows");

  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  app.build();
  if (!widen(app)) return;
  auto &window = Access::window(app);
  const int wide = window.stacked_height();
  window.resize(window.x(), window.y(), editor::kit::scaled(editor::main_client_min_width),
                editor::kit::scaled(editor::main_client_min_height));
  expect(wide > 0 && window.stacked_height() == wide,
         "a wide window already knows how tall its stacked rows would be");
}

void parity_main_minimum_on_window() {
  Fixture fixture;
  fixture.store();
  editor::EditorApp app;
  show(app);
  auto &window = Access::window(app);
  // Large text needs the wide minimum from the start; begin without it.
  window.set_stacked_height(1);
  Fl::check();
  constexpr int too_tall = 100'000;
  const int narrow = editor::kit::scaled(editor::main_client_min_width);
  window.size(narrow, window.h());
  Fl::check();
  window.set_stacked_height(too_tall);
  Fl::check();
  expect(window.w() > narrow, "a window too narrow for content that cannot stack is widened");

  // As when it is spread over two screens.
  int x{}, y{}, w{}, h{};
  Fl::screen_work_area(x, y, w, h, window.screen_num());
  window.size(w + editor::kit::scaled(100), window.h());
  Fl::check();
  const int spread = window.w();
  if (!expect(spread > w - std::max(0, window.decorated_w() - spread),
              "the window is wider than its screen has room for"))
    return;
  for (const int height : {1, too_tall}) {
    window.set_stacked_height(height);
    Fl::check();
    expect(window.w() == spread, "new content leaves a window wider than one screen alone");
  }
  window.hide();
}

void parity_about_details() {
  Fixture fixture;
  editor::EditorApp app;
  show(app);
  std::string details;
  Answer close("Close", [&] {
    auto *copy = find_button(*Fl::modal(), "&Copy details");
    if (!expect(copy != nullptr, "About has a Copy details button")) return;
    copy->do_callback();
    details = clipboard_text();
  });
  app.command(Command::about);
  const auto system = editor::editor_system_details();
  expect(close.delivered() &&
             details.find(", text size " + std::to_string(editor::current_editor_text_scale()) +
                          " %") != std::string::npos,
         "the copied details name the text size");
  expect(system.empty() || details.find("\n" + system + "\n") != std::string::npos,
         "the copied details name the system version where there is one");
  Access::window(app).hide();
}
