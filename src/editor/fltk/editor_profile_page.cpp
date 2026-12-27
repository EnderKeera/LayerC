// The Profile page: identity, and which windows the profile runs on. A stored
// exact path can only be kept or removed here; Folder contains is how a match
// is narrowed.
#include "editor_pages.hpp"
#include "accessible_widgets.hpp"
#include "editor_app.hpp"
#include "editor_file_chooser.hpp"
#include "editor_style.hpp"
#include "kit/field_error.hpp"
#include "kit/layout.hpp"
#include "literal_text.hpp"
#include "platform/product_text.hpp"
#include "platform/services.hpp"
#include "layerc/core/game_match.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/platform/text.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Output.H>

#include <algorithm>
#include <string_view>
#include <utility>

namespace layerc::editor {
namespace {

// win-title (DesignSystem.md, Typography).
constexpr int title_size = 16;

constexpr auto folder_example = "steamapps/common/Foo";

// The Application field's text without surrounding spaces, tabs or quotes.
std::string application_text(const Fl_Input &field) {
  const std::string raw = field.value();
  const auto first = raw.find_first_not_of(" \t\"");
  return first == std::string::npos ? std::string{}
                                    : raw.substr(first, raw.find_last_not_of(" \t\"") - first + 1);
}

// The name a profile shows for its application: a profile that stores only a
// path is known by that path's file name.
std::string application_name(const core::GameMatch &game) {
  return game.executable_name.empty() ? std::string(core::program_file_name(game.executable_path))
                                      : game.executable_name;
}

bool same_text(const std::string_view left, const std::string_view right) {
  const auto a = core::try_casefold_utf8(left), b = core::try_casefold_utf8(right);
  return a && a == b;
}

// Whether `text`, a file name or a full path, is the program at `path`.
bool names_program(const std::string_view text, const std::string_view path) {
  const auto name = core::program_file_name(text);
  return name.size() == text.size() ? same_text(name, core::program_file_name(path))
                                    : same_text(text, path);
}

// Whether the program at `path` satisfies the folder part of a match.
bool under_folder(const std::string &name, const std::string &path, const std::string &folder) {
  core::MatchCandidate program;
  program.executable_name = name;
  program.executable_path = path;
  core::GameMatch match;
  match.executable_name = name;
  match.executable_path_contains = folder;
  core::GameMatchSelection selection;
  selection.exact_path = !windows_editor_keys;
  return core::resolve_game_match({program}, match, selection).has_value();
}

void describe_application(Fl_Input &field, const core::GameMatch &game) {
  const auto name = application_name(game);
  const auto &folder = game.executable_path_contains;
  std::string tip;
  if (!game.executable_path.empty())
    tip = "Matches exactly " + game.executable_path +
          (folder.empty() ? std::string{} : ", only under " + folder);
  else if (name.empty())
    tip = std::string("No application chosen yet. ") +
          (windows_editor_keys ? "Type app.exe, Browse, or choose a running app."
                               : "Type its file name or choose a running app.");
  else
    tip = folder.empty() ? "Matches any " + name + " regardless of folder"
                         : "Matches " + name + " only under " + folder;
  if (!field.tooltip() || tip != field.tooltip()) accessibility::describe_with_tooltip(field, tip);
}

// Why normalize_path_fragment refuses this text, and what to do about it.
std::string folder_problem(const std::string_view text) {
  if (std::ranges::any_of(text, [](const char byte) {
        const auto value = static_cast<unsigned char>(byte);
        return value < 0x20U || value == 0x7FU;
      }))
    return "Remove tabs and line breaks from the folder names.";
  if (text.find_first_not_of(" /") == std::string_view::npos)
    return std::string("Enter a folder name, such as ") + folder_example + ".";
  return "Use folder names only, without . or .. between the slashes.";
}

void set_shown(Fl_Widget &widget, const bool shown) {
  if (shown)
    widget.show();
  else
    widget.hide();
}

} // namespace

void ProfilePage::build(FormBuilder &builder) {
  profile_tab_ = new Fl_Group(270, 45, 775, 405, "Profile");
  profile_tab_->begin();
  title_ = new kit::Heading(nullptr, title_size);
  name_ = builder.input(285, 80, 340, "Profile name");
  FormBuilder::caption(*name_, "Profile &name");
  accessibility::set_accessible_description(
      *name_,
      std::string("Changes autosave and ask LayerD to reload; a new profile needs Save once. ") +
          visual_tab_note());
  if constexpr (windows_editor_keys) {
    profile_id_ = builder.input(660, 80, 370, "Profile ID");
  } else {
    profile_id_ = new EditorField<Fl_Output>(660, 80, 370, kit::metric(kit::Metric::control_height),
                                             "Profile ID (read-only)");
  }
  FormBuilder::caption(*profile_id_, "Profile &ID");
  application_ =
      builder.hinted_input(285, 145, windows_editor_keys ? 485 : 610, "&Application",
                           windows_editor_keys ? "Type app.exe, Browse, or choose a running app"
                                               : "Type its file name or choose a running app");
  FormBuilder::caption(*application_, "&Application");
  if constexpr (windows_editor_keys) {
    browse_ = new Fl_Button(785, 145, 115, kit::metric(kit::Metric::control_height), "&Browse...");
    browse_->labelsize(FL_NORMAL_SIZE);
    browse_->callback(
        [](Fl_Widget *, void *data) { static_cast<ProfilePage *>(data)->browse_application(); },
        this);
    accessibility::describe_with_tooltip(*browse_, "Choose the game's .exe file");
  }
  choose_running_ = builder.button(910, 145, 120, "Choose &running...", EditorCommand::tasks);
  accessibility::describe_with_tooltip(*choose_running_, "Choose a running application");
  describe_application(*application_, {});
  // Only a profile that already stores an exact path shows these two.
  exact_path_ = builder.check(285, 190, 260, "Match e&xact path");
  exact_path_->callback(
      [](Fl_Widget *, void *data) { static_cast<ProfilePage *>(data)->exact_path_toggled(); },
      this);
  accessibility::describe_with_tooltip(
      *exact_path_, "Turn off to remove the stored path. It can't be set again; use Folder "
                    "contains instead.");
  exact_path_->hide();
  exact_value_ =
      new EditorField<Fl_Output>(560, 190, 370, kit::metric(kit::Metric::control_height));
  accessibility::set_accessible_name(*exact_value_, "Stored exact path");
  exact_value_->hide();
  folder_note_ = make_disabled_reason(285, 220, 610, 0);
  folder_ = builder.hinted_input(285, 220, 340, "Folder contains (optional)",
                                 "Such as steamapps/common/Foo");
  folder_->callback(
      [](Fl_Widget *, void *data) { static_cast<ProfilePage *>(data)->folder_typed(); }, this);
  FormBuilder::caption(*folder_, "F&older contains");
  accessibility::describe_with_tooltip(
      *folder_, "Folder names in a row above the application, such as steamapps/common/Foo. Whole "
                "names only; empty matches any folder.");
  window_class_ = builder.input(285, 245, 340, "Window class (optional)");
  FormBuilder::caption(*window_class_, "Window class");
  window_title_ = builder.input(660, 245, 370, "Window title (optional)");
  FormBuilder::caption(*window_title_, "Window title");
  // Last, so that Focus profile and Tab reach the name first.
  advanced_ = builder.button(910, 45, 132, "Show advanced", EditorCommand::advanced_view);
  accessibility::describe_with_tooltip(
      *advanced_, "Profile ID, window match, bindings and exact values (Ctrl+Shift+A)");
  profile_tab_->end();
}

Fl_Input *ProfilePage::application() const { return application_; }
Fl_Input *ProfilePage::folder() const { return folder_; }

void ProfilePage::show(const layerc::core::GameProfile &profile) {
  name_->value(profile.name.c_str());
  profile_id_->value(profile.id.c_str());
  application_->value(application_name(profile.game).c_str());
  folder_->value(profile.game.executable_path_contains.c_str());
  exact_path_->value(profile.game.executable_path.empty() ? 0 : 1);
  accepted(profile.game);
  window_class_->value(profile.game.window_class.c_str());
  window_title_->value(profile.game.window_title.c_str());
}

void ProfilePage::show(const layerc::core::GameProfile *profile) {
  if (profile == nullptr) {
    title_->name("No profile");
    profile_id_->value("");
    folder_->value("");
    exact_path_->value(0);
    stored_path_.clear();
    stored_folder_.clear();
    if (show_constraints()) app_.relayout_main();
    describe_application(*application_, {});
    return;
  }
  show(*profile);
}

void ProfilePage::show_identity(const std::string &id) { profile_id_->value(id.c_str()); }

void ProfilePage::show_advanced(const bool shown) {
  advanced_->copy_label(shown ? "Hide advanced" : "Show advanced");
  advanced_shown_ = shown;
  for (Fl_Widget *widget :
       std::initializer_list<Fl_Widget *>{profile_id_, folder_, window_class_, window_title_})
    set_shown(*widget, shown);
  (void)show_constraints(); // the caller lays the window out
}

void ProfilePage::focus_advanced() { (void)advanced_->take_focus(); }

bool ProfilePage::show_constraints() {
  const bool path = !stored_path_.empty(), folder = !advanced_shown_ && !stored_folder_.empty();
  const bool moved =
      (exact_path_->visible() != 0) != path || (folder_note_->visible() != 0) != folder;
  if (exact_value_->value() != stored_path_) exact_value_->value(stored_path_.c_str());
  // FLTK would move the focus on to the window's first control.
  const auto *focus = Fl::focus();
  if (!path && (focus == exact_path_ || focus == exact_value_)) (void)application_->take_focus();
  set_shown(*exact_path_, path);
  set_shown(*exact_value_, path);
  const auto note =
      folder ? "Only under " + stored_folder_ + ". Show advanced to change it." : std::string{};
  // Another folder can wrap to another height.
  const bool reworded = folder && accessibility::accessible_name(*folder_note_) != note;
  literal_label(*folder_note_, note);
  set_shown(*folder_note_, folder);
  return moved || reworded;
}

void ProfilePage::exact_path_toggled() {
  const bool removing = !stored_path_.empty() && exact_path_->value() == 0;
  app_.session.end_text_edit();
  if (!app_.apply_fields()) return;
  app_.refresh();
  if (removing) app_.report(StatusKind::information, "Exact path removed — Undo restores it.");
}

void ProfilePage::folder_typed() {
  // A path copied from a Windows file manager; profiles store "/".
  std::string text = folder_->value();
  if (text.find('\\') != std::string::npos) {
    const int position = folder_->insert_position(), mark = folder_->mark();
    std::ranges::replace(text, '\\', '/');
    folder_->value(text.c_str());
    folder_->insert_position(position, mark);
  }
  app_.field_changed(folder_);
}

void ProfilePage::browse_application() {
  std::optional<std::filesystem::path> path;
  if (choose_application_) {
    if (const auto chosen = choose_application_()) path = platform::path_from_utf8(*chosen);
  } else {
    path = choose_editor_file({app_,
                               EditorFileRequest::Mode::open,
                               "Choose the game application",
                               "Set application",
                               "Applications",
                               {"exe"}});
  }
  if (!path) return;
  const auto chosen = platform::path_to_utf8(*path);
  if (!chosen) return;
  std::error_code file_error;
  if (!std::filesystem::is_regular_file(*path, file_error)) return;
  const auto name = platform::path_to_utf8(path->filename());
  if (!name || name->empty()) return;
  // What narrowed the match to another program would leave the chosen one
  // without a match, so it goes, and the status says so.
  std::string outcome = "Application set to " + *name + ".";
  if (!stored_path_.empty() && !same_text(*chosen, stored_path_)) {
    exact_path_->value(0);
    outcome += " The stored exact path was removed.";
  }
  if (!stored_folder_.empty() && accepted_folder_ == folder_->value() &&
      !under_folder(*name, *chosen, stored_folder_)) {
    folder_->value("");
    outcome += " Folder contains was cleared because the file is not under " + stored_folder_ + ".";
  }
  // Browse is an explicit match edit even when a global profile already
  // names this application. Keep that intent until the whole form is accepted.
  accepted_application_.reset();
  app_.session.end_text_edit();
  application_->value(name->c_str());
  app_.field_changed(application_);
  if (app_.pending_fields()) return;
  app_.refresh();
  app_.report(StatusKind::information, outcome);
}

void ProfilePage::accepted(const core::GameMatch &game) {
  accepted_application_ = application_->value();
  accepted_folder_ = folder_->value();
  accepted_exact_ = exact_path_->value() != 0;
  stored_path_ = game.executable_path;
  stored_folder_ = game.global ? std::string{} : game.executable_path_contains;
  title_->name(name_->size() > 0 ? name_->value() : "New profile");
  title_->redraw();
  describe_application(*application_, game);
  show_error(app_, *application_, {});
  show_error(app_, *folder_, {});
  if (show_constraints()) app_.relayout_main();
}

std::string ProfilePage::read_application(core::GameMatch &game) const {
  const bool path_removed = accepted_exact_ && exact_path_->value() == 0;
  const bool edited = accepted_application_ != application_->value();
  if (edited || (path_removed && game.executable_name.empty())) {
    const auto text = application_text(*application_);
    const auto name = core::program_file_name(text);
    if (name.empty()) return "Enter an application name or a full file path.";
    // Both must match, so another name beside the stored path matches nothing.
    if (!path_removed && !game.executable_path.empty() &&
        !names_program(text, game.executable_path))
      return "Turn off Match exact path to use another application.";
    game.executable_name = name;
    if (edited) game.global = false;
  }
  if (path_removed) game.executable_path.clear();
  return {};
}

std::string ProfilePage::read_folder(core::GameMatch &game, const bool application_valid) const {
  if (accepted_folder_ == folder_->value()) return {};
  const std::string text = folder_->value();
  if (text.find_first_not_of(' ') == std::string::npos) {
    game.executable_path_contains.clear();
    return {};
  }
  const auto folder = core::normalize_path_fragment(text);
  if (!folder) return folder_problem(text);
  // The Application field reports its own problem.
  if (!application_valid) return {};
  const auto name = application_name(game);
  if (name.empty()) return "Enter the application name first. A folder can't match alone.";
  // A pasted file path: the file itself is not one of the folders above it.
  const auto last = core::program_file_name(*folder);
  if (last.size() > 4 && same_text(last.substr(last.size() - 4), ".exe") && same_text(last, name))
    return "Leave out " + name + " and keep only the folders above it.";
  game.executable_name = name;
  game.executable_path_contains = *folder;
  game.global = false;
  return {};
}

std::optional<FieldBufferError> ProfilePage::read(core::GameProfile &candidate,
                                                  const bool replace_application) const {
  candidate.name = name_->value();
  if constexpr (windows_editor_keys) candidate.id = profile_id_->value();
  auto &game = candidate.game;
  game.window_class = window_class_->value();
  game.window_title = window_title_->value();
  // Only interpret an explicit edit, never a Save of what the fields display.
  if (replace_application) return std::nullopt;
  auto problem = read_application(game);
  auto folder = read_folder(game, problem.empty());
  show_error(app_, *application_, problem);
  show_error(app_, *folder_, folder);
  if (problem.empty()) problem = std::move(folder);
  if (problem.empty()) return std::nullopt;
  return FieldBufferError{.message = std::move(problem), .inline_error = true};
}

void ProfilePage::focus_name() {
  name_->take_focus();
  name_->insert_position(name_->size(), 0);
}

bool ProfilePage::owns(const Fl_Widget *widget) const {
  return widget != nullptr &&
         (widget == profile_tab_ || widget == name_ || widget == application_ ||
          widget == exact_path_ || widget == exact_value_ || widget == folder_note_ ||
          widget == folder_ || widget == choose_running_ || widget == window_class_ ||
          widget == window_title_ || widget == profile_id_ || widget == browse_);
}

} // namespace layerc::editor
