#include "editor_pages.hpp"
#include "platform/product_text.hpp"
#include "accessible_widgets.hpp"
#include "editor_app.hpp"
#include "overlay_contrast.hpp"
#include "platform/hid_binding_capture.hpp"
#include "platform/services.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"
#include "layerc/platform/text.hpp"

#include "editor_color_chooser.hpp"
#include "editor_file_chooser.hpp"
#include "editor_tools.hpp"
#include "editor_popup.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/color_button.hpp"
#include "kit/layout.hpp"
#include "kit/number_field.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Output.H>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace layerc::editor {
namespace {

// In OverlayColorPart order.
constexpr std::array color_part_names{"Fill", "Background", "Border", "Text"};
constexpr std::array color_field_names{"Fill #RRGGBB", "Background", "Border", "Text color"};

// win-title (DesignSystem.md, Typography).
constexpr int title_size = 16;

// A button that issues its command through EditorApp, keeping the button's own
// guard messages for an unavailable action.
class CommandButton final : public Fl_Button {
public:
  CommandButton(int x, int y, int width, const char *label, EditorApp &app, EditorCommand action)
      : Fl_Button(x, y, width, kit::metric(kit::Metric::control_height), label), app_(app),
        action_(action) {
    callback(
        [](Fl_Widget *, void *data) {
          auto &self = *static_cast<CommandButton *>(data);
          self.app_.command(self.action_);
        },
        this);
  }

private:
  EditorApp &app_;
  EditorCommand action_;
};

// The Application field's text without surrounding spaces, tabs or quotes.
std::string application_text(const Fl_Input &field) {
  const std::string raw = field.value();
  const auto first = raw.find_first_not_of(" \t\"");
  return first == std::string::npos ? std::string{}
                                    : raw.substr(first, raw.find_last_not_of(" \t\"") - first + 1);
}

void describe_application(Fl_Input &field, const core::GameMatch &game) {
  const auto tip = !game.executable_path.empty() ? "Matches exactly " + game.executable_path
                   : !game.executable_name.empty()
                       ? "Matches any " + game.executable_name + " regardless of folder"
                       : std::string("No application chosen yet. ") +
                             (windows_editor_keys ? "Type app.exe, Browse, or choose a running app."
                                                  : "Type its file name or choose a running app.");
  if (!field.tooltip() || tip != field.tooltip()) accessibility::describe_with_tooltip(field, tip);
}

void show_error(EditorApp &app, kit::NumberField &field, const std::string_view message) {
  if (field.error(message)) app.relayout_main();
}

class DisabledReason final : public Fl_Box, public PaintedTextSource {
public:
  using Fl_Box::Fl_Box;
  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    // FLTK-dimmed labels belong to the deferred Disabled / Fill class.
    static constexpr std::array text{PaintedText{FixedInk::subtext, PaintedGround::beneath,
                                                 PaintedPurpose::disabled_reason, false}};
    return text;
  }

private:
  void draw() override {
    const auto ink = fixed_ink(current_editor_tokens(), painted_text().front().ink);
    labelcolor(fl_rgb_color(static_cast<uchar>(ink >> 16U), static_cast<uchar>(ink >> 8U),
                            static_cast<uchar>(ink)));
    // At the box's own edge, in line with the captions above it.
    draw_box();
    draw_label(x(), y(), w(), h());
  }
};

} // namespace

Fl_Box *make_disabled_reason(const int x, const int y, const int width, const int height) {
  auto *reason = new DisabledReason(x, y, width, height);
  reason->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  reason->labelsize(FL_NORMAL_SIZE);
  reason->hide();
  return reason;
}

void add_choice(Fl_Choice &choice, const std::string &name) {
  // FLTK menu paths interpret '/', '&' and '\'. Authored names are text.
  const auto ordinal = choice.size();
  const auto index = choice.add(("__layerc_item_" + std::to_string(ordinal)).c_str());
  const auto label = "[" + std::to_string(index + 1) + "] " + name;
  choice.replace(index, label.c_str());
}

Fl_Input *FormBuilder::input(int x, int y, int width, const char *label) {
  auto *field =
      new EditorField<Fl_Input>(x, y, width, kit::metric(kit::Metric::control_height), label);
  bind_input(*field);
  return field;
}

Fl_Input *FormBuilder::hinted_input(int x, int y, int width, const char *label, const char *hint) {
  auto *field = new HintedInput(x, y, width, kit::metric(kit::Metric::control_height), label);
  field->hint(hint, true);
  bind_input(*field);
  return field;
}

kit::NumberField *FormBuilder::number_input(int x, int y, int width, const char *label,
                                            NumberStep step) {
  const bool duration = step == NumberStep::duration;
  if (step == NumberStep::charges) {
    // The status area reports an invalid count, so the row reserves no error line.
    auto *field = new kit::NumberField(
        x, y, width, label,
        {core::min_cooldown_charges, core::max_cooldown_charges, 1, core::min_cooldown_charges},
        "Up / Down or the mouse wheel step 1 (Shift: 10)");
    bind_input(*field);
    return field;
  }
  const bool bar_width = step == NumberStep::bar_width;
  const auto minimum = bar_width ? core::min_bar_width : core::min_bar_height;
  const auto maximum = bar_width ? core::max_bar_width : core::max_bar_height;
  const auto domain =
      duration ? kit::NumberFieldDomain{1, core::max_cooldown_duration.count(), 100, 100, true}
               : kit::NumberFieldDomain{minimum, maximum, 1, minimum};
  auto *field =
      new kit::NumberField(x, y, width, label, domain,
                           duration ? "Up / Down or the mouse wheel step 0.1 s (Shift: 1 s)"
                                    : "Up / Down or the mouse wheel step 1 px (Shift: 10 px)");
  bind_input(*field);
  field->add_error_line();
  return field;
}

void FormBuilder::bind_input(Fl_Input &field) {
  field.align(FL_ALIGN_TOP_LEFT);
  field.when(FL_WHEN_CHANGED);
  field.callback(
      [](Fl_Widget *w, void *data) {
        auto &app = *static_cast<EditorApp *>(data);
        const bool stepped = Fl::callback_reason() == kit::NumberField::stepped;
        if (stepped) app.session.end_text_edit();
        app.field_changed(w);
        if (stepped) app.session.end_text_edit();
      },
      &app_);
}

Fl_Choice *FormBuilder::choice(int x, int y, int width, const char *label, const char *items) {
  auto *field = new EditorChoice(x, y, width, kit::metric(kit::Metric::combo_height), label);
  field->align(FL_ALIGN_TOP_LEFT);
  if (items) field->add(items);
  field->value(0);
  field->callback(
      [](Fl_Widget *w, void *data) { static_cast<EditorApp *>(data)->field_changed(w); }, &app_);
  return field;
}

Fl_Check_Button *FormBuilder::check(int x, int y, int width, const char *label) {
  auto *field = new kit::CheckBox(x, y, width, kit::metric(kit::Metric::control_height), label);
  field->callback(
      [](Fl_Widget *w, void *data) { static_cast<EditorApp *>(data)->field_changed(w); }, &app_);
  return field;
}

ContextBrowser *FormBuilder::browser(int x, int y, int width, int height, const char *label,
                                     EditorMenuContext context) {
  auto *field = new ContextBrowser(x, y, width, height, label, app_, context);
  // A section heading names the list on screen.
  field->labeltype(FL_NO_LABEL);
  field->align(FL_ALIGN_TOP_LEFT);
  field->format_char(0);
  field->callback(
      [](Fl_Widget *w, void *data) { static_cast<EditorApp *>(data)->selection_changed(w); },
      &app_);
  return field;
}

Fl_Button *FormBuilder::button(int x, int y, int width, const char *label, EditorCommand action) {
  return new CommandButton(x, y, width, label, app_, action);
}

void FormBuilder::caption(Fl_Widget &field, const char *text) {
  field.labeltype(FL_NO_LABEL);
  new kit::RowLabel(text, field);
}

Fl_Box *FormBuilder::heading(const char *text) { return new kit::Heading(text); }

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
  exact_path_ = builder.check(285, 190, 260, "Match e&xact path");
  exact_path_->callback(
      [](Fl_Widget *, void *data) { static_cast<ProfilePage *>(data)->exact_path_toggled(); },
      this);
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

void ProfilePage::show(const layerc::core::GameProfile &profile) {
  name_->value(profile.name.c_str());
  profile_id_->value(profile.id.c_str());
  application_->value(profile.game.executable_path.empty() ? profile.game.executable_name.c_str()
                                                           : profile.game.executable_path.c_str());
  exact_path_->value(profile.game.executable_path.empty() ? 0 : 1);
  accepted(profile.game);
  window_class_->value(profile.game.window_class.c_str());
  window_title_->value(profile.game.window_title.c_str());
}

void ProfilePage::show(const layerc::core::GameProfile *profile) {
  if (profile == nullptr) {
    title_->name("No profile");
    profile_id_->value("");
    exact_path_->value(0);
    describe_application(*application_, {});
    return;
  }
  show(*profile);
}

void ProfilePage::show_identity(const std::string &id) { profile_id_->value(id.c_str()); }

void ProfilePage::show_advanced(const bool shown) {
  advanced_->copy_label(shown ? "Hide advanced" : "Show advanced");
  for (Fl_Widget *widget :
       std::initializer_list<Fl_Widget *>{profile_id_, exact_path_, window_class_, window_title_}) {
    if (shown)
      widget->show();
    else
      widget->hide();
  }
}

void ProfilePage::focus_advanced() { (void)advanced_->take_focus(); }

void ProfilePage::exact_path_toggled() {
  const auto text = application_text(*application_);
  if (exact_path_->value()) {
    const bool path_like = text.find_first_of("\\/") != std::string::npos;
    const auto typed_path = platform::path_from_utf8(text);
    if (!path_like || !typed_path || !typed_path->is_absolute()) {
      exact_path_->value(0);
      app_.report(StatusKind::failure,
                  "Browse to the .exe or choose a running application to match its exact path.");
      return;
    }
  }
  app_.session.end_text_edit();
  if (app_.apply_fields()) app_.refresh();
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
  // Browse is an explicit match edit even when a global profile already
  // displays this path. Keep that intent until the whole form is accepted.
  accepted_application_.reset();
  app_.session.end_text_edit();
  application_->value(chosen->c_str());
  app_.field_changed(application_);
  if (app_.pending_fields()) return;
  app_.refresh();
  app_.report(StatusKind::information, "Application set to " + *name + ".");
}

void ProfilePage::accepted(const core::GameMatch &game) {
  accepted_application_ = application_->value();
  accepted_exact_ = exact_path_->value() != 0;
  title_->name(name_->size() > 0 ? name_->value() : "New profile");
  title_->redraw();
  describe_application(*application_, game);
}

std::optional<FieldBufferError> ProfilePage::read(core::GameProfile &candidate,
                                                  const bool replace_application) const {
  candidate.name = name_->value();
  if constexpr (windows_editor_keys) candidate.id = profile_id_->value();
  auto &game = candidate.game;
  game.window_class = window_class_->value();
  game.window_title = window_title_->value();
  // A single field cannot round-trip independent constraints or foreign paths.
  // Only interpret an explicit edit, never a Save of the displayed projection.
  const bool exact = exact_path_->value() != 0;
  if (replace_application ||
      (accepted_application_ == application_->value() && accepted_exact_ == exact))
    return std::nullopt;
  const auto text = application_text(*application_);
  const auto separator = text.find_last_of("\\/");
  const auto name = separator == std::string::npos ? text : text.substr(separator + 1);
  if (name.empty()) return FieldBufferError{"Enter an application name or a full file path."};
  if (exact) {
    const auto path = platform::path_from_utf8(text);
    if (!path || !path->is_absolute() || separator == std::string::npos)
      return FieldBufferError{"Choose an absolute application path or turn off Match exact path."};
  }
  set_application(game, name, exact ? text : std::string{});
  return std::nullopt;
}

void ProfilePage::focus_name() {
  name_->take_focus();
  name_->insert_position(name_->size(), 0);
}

bool ProfilePage::owns(const Fl_Widget *widget) const {
  return widget != nullptr &&
         (widget == profile_tab_ || widget == name_ || widget == application_ ||
          widget == exact_path_ || widget == choose_running_ || widget == window_class_ ||
          widget == window_title_ || widget == profile_id_ || widget == browse_);
}

void CooldownPage::build(FormBuilder &builder) {
  cooldown_tab_ = new Fl_Group(270, 45, 775, 405, "Cooldowns");
  cooldown_tab_->begin();
  heading_ = FormBuilder::heading("Cooldowns");
  cooldowns_ = builder.browser(285, 80, 230, 290, "Cooldowns", EditorMenuContext::cooldowns);
  add_button_ = builder.button(285, 390, 150, "Add coo&ldown", EditorCommand::add_cooldown);
  remove_ = builder.button(405, 390, 150, "Remove cooldo&wn", EditorCommand::delete_cooldown);
  remove_->deactivate();
  remove_reason_ = make_disabled_reason(cooldowns_->x(), remove_->y() + remove_->h(),
                                        cooldowns_->w(), kit::metric(kit::Metric::control_height));
  cooldown_fields_ = new Fl_Group(535, 65, 495, 380);
  cooldown_fields_->begin();
  timing_heading_ = FormBuilder::heading("Timing and key");
  cooldown_name_ = builder.input(545, 90, 470, "Cooldown name");
  FormBuilder::caption(*cooldown_name_, "Na&me");
  duration_ = builder.number_input(545, 150, 220, "Duration (seconds)", NumberStep::duration);
  FormBuilder::caption(*duration_, "D&uration (s)");
  active_duration_ = builder.input(795, 150, 220, "Active duration");
  accessibility::set_accessible_name(*active_duration_, "Active duration (seconds; 0 = off)");
  FormBuilder::caption(*active_duration_, "Active (s)");
  active_hint_ = make_disabled_reason(545, 180, 470, 0);
  active_hint_->copy_label("0 = off");
  active_hint_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  active_hint_->show();
  const auto output = [](const int x, const int y, const int width, const char *label) {
    auto *field =
        new EditorField<Fl_Output>(x, y, width, kit::metric(kit::Metric::control_height), label);
    field->align(FL_ALIGN_TOP_LEFT);
    return field;
  };
  binding_ = output(545, 210, 240, "Bindin&g");
  FormBuilder::caption(*binding_, "Bindin&g");
  capture_key_ = builder.button(795, 210, 105, "Capture &key", EditorCommand::capture_binding);
  const bool hid = hid_binding_capture_available();
  if (hid)
    capture_hid_ = builder.button(910, 210, 105, "&HID...", EditorCommand::capture_hid_binding);
  if (capture_hid_)
    accessibility::describe_with_tooltip(*capture_hid_, "Bind a control on a generic HID device");
  // The tooltip and the note are both the Capture key description
  // (DesignSystem.md, Screen readers).
  constexpr auto capture_tip = "Press the key or chord that starts this cooldown";
  capture_key_->tooltip(capture_tip);
  std::string capture_text = "Capture reads only events in its focused editor dialog.";
  if (!hid) capture_text += "\n" + std::string(focused_binding_hid_note());
  std::string capture_description = std::string(capture_tip) + ". " + capture_text;
  std::ranges::replace(capture_description, '\n', ' ');
  accessibility::set_accessible_description(*capture_key_, std::move(capture_description));
  cooldown_id_ = output(545, 270, 220, "Cooldown ID");
  FormBuilder::caption(*cooldown_id_, "ID");
  charges_ = builder.number_input(795, 270, 220, "Max charges", NumberStep::charges);
  FormBuilder::caption(*charges_, "Charges");
  retrigger_ = builder.choice(545, 330, 220, "Retrigger policy", "Ignore|Restart");
  FormBuilder::caption(*retrigger_, "Retrigger");
  recovery_ = builder.choice(795, 330, 220, "Recovery mode", "Single|Sequential|Parallel");
  FormBuilder::caption(*recovery_, "Recovery");
  groups_ = output(545, 390, 470, "Groups");
  FormBuilder::caption(*groups_, "Groups");
  cooldown_fields_->end();
  cooldown_tab_->end();
}

void CooldownPage::clear_list() {
  cooldowns_->clear();
  const bool was_shown = remove_reason_->visible() != 0;
  remove_reason_->hide();
  accessibility::describe_with_tooltip(*remove_, "");
  if (was_shown) app_.relayout_main();
}

void CooldownPage::fill_list(const layerc::core::GameProfile &profile,
                             const std::optional<std::size_t> selected) {
  cooldowns_->clear();
  for (const auto &item : profile.cooldowns)
    cooldowns_->add(cooldown_row_text(item, profile).c_str());
  if (selected) cooldowns_->value(static_cast<int>(*selected + 1));
  const char *reason = selected ? cooldown_removal_reason(profile.cooldowns.size()) : "";
  const bool last = *reason != '\0';
  if (selected && !last)
    remove_->activate();
  else
    remove_->deactivate();
  accessibility::describe_with_tooltip(*remove_, reason);
  remove_reason_->label(reason);
  const bool was_shown = remove_reason_->visible() != 0;
  if (last)
    remove_reason_->show();
  else
    remove_reason_->hide();
  if ((remove_reason_->visible() != 0) != was_shown) app_.relayout_main();
}

void CooldownPage::show(const layerc::core::GameProfile &profile,
                        const std::optional<std::size_t> index) {
  show_error(app_, *duration_, {});
  if (!index) {
    binding_->value("Select a cooldown");
    accessibility::describe_with_tooltip(*binding_, "");
    cooldown_id_->value("");
    groups_->value("");
    cooldown_fields_->deactivate();
    return;
  }
  cooldown_fields_->activate();
  const auto &item = profile.cooldowns[*index];
  cooldown_name_->value(item.name.c_str());
  duration_->value(format_seconds(item.duration).c_str());
  active_duration_->value(format_seconds(item.active_duration).c_str());
  charges_->value(std::to_string(item.max_charges).c_str());
  recovery_->value(static_cast<int>(item.recovery));
  retrigger_->value(static_cast<int>(item.retrigger));
  const auto bindings = bindings_label(profile, item.id);
  binding_->value(bindings.empty() ? "Unbound" : bindings.c_str());
  // The field names the keys; its tooltip carries their scan codes.
  accessibility::describe_with_tooltip(*binding_, binding_codes_text(profile, item.id));
  cooldown_id_->value(item.id.c_str());
  std::string groups;
  for (const auto &group : profile.cooldown_groups) {
    if (std::ranges::find(group.cooldown_ids, item.id) == group.cooldown_ids.end()) continue;
    if (!groups.empty()) groups += ", ";
    groups += group.name.empty() ? group.id : group.name;
    groups += group.mode == core::CooldownGroupMode::shared_pool ? " (shared pool)"
                                                                 : " (trigger propagation)";
  }
  groups_->value(groups.empty() ? "None" : groups.c_str());
}

void CooldownPage::show_advanced(const bool shown) {
  for (Fl_Widget *widget :
       {static_cast<Fl_Widget *>(charges_), static_cast<Fl_Widget *>(recovery_),
        static_cast<Fl_Widget *>(retrigger_), static_cast<Fl_Widget *>(cooldown_id_),
        static_cast<Fl_Widget *>(groups_)}) {
    if (shown)
      widget->show();
    else
      widget->hide();
  }
  if (capture_hid_) {
    if (shown)
      capture_hid_->show();
    else
      capture_hid_->hide();
  }
}

Fl_Input *CooldownPage::duration() const { return duration_; }

std::optional<FieldBufferError> CooldownPage::read(layerc::core::CooldownDefinition &item) const {
  const auto seconds = parse_duration_seconds(duration_->value());
  const auto count = parse_count(charges_->value(), layerc::core::min_cooldown_charges,
                                 layerc::core::max_cooldown_charges);
  if (!seconds) {
    const auto maximum = std::to_string(layerc::core::max_cooldown_duration.count() / 1000);
    show_error(app_, *duration_, "Use 0.001–" + maximum + " s.");
    return FieldBufferError{"Duration must be a positive number of seconds up to " + maximum + ".",
                            true};
  }
  show_error(app_, *duration_, {});
  if (!count)
    return FieldBufferError{"Max charges must be between " +
                            std::to_string(layerc::core::min_cooldown_charges) + " and " +
                            std::to_string(layerc::core::max_cooldown_charges) + "."};
  const std::string_view active_text = active_duration_->value();
  const auto active = active_text.empty() || active_text == "0"
                          ? std::optional<core::Milliseconds>(core::Milliseconds::zero())
                          : parse_duration_seconds(active_text);
  if (!active)
    return FieldBufferError{
        "Active duration must be 0 (off) or a valid positive number of seconds."};
  item.active_duration = *active;
  item.name = cooldown_name_->value();
  item.duration = *seconds;
  item.max_charges = *count;
  item.recovery = static_cast<layerc::core::RecoveryMode>(recovery_->value());
  item.retrigger = static_cast<layerc::core::RetriggerPolicy>(retrigger_->value());
  return std::nullopt;
}

void CooldownPage::focus_name() {
  app_.cooldown_selection_explicit();
  cooldown_name_->take_focus();
  cooldown_name_->insert_position(cooldown_name_->size(), 0);
}

bool CooldownPage::owns_list(const Fl_Widget *widget) const {
  return widget != nullptr && widget == cooldowns_;
}

bool CooldownPage::owns(const Fl_Widget *widget) const {
  return widget != nullptr &&
         (widget == cooldown_tab_ || widget == cooldown_fields_ || widget == cooldowns_ ||
          widget == cooldown_name_ || widget == duration_ || widget == active_duration_ ||
          widget == active_hint_ || widget == charges_ || widget == recovery_ ||
          widget == retrigger_ || widget == binding_ || widget == capture_key_ ||
          widget == capture_hid_ || widget == cooldown_id_ || widget == groups_);
}

void BindingPage::build(FormBuilder &builder) {
  binding_tab_ = new Fl_Group(270, 45, 775, 405, "Bindings");
  binding_tab_->begin();
  heading_ = FormBuilder::heading("Bindings");
  bindings_ =
      builder.browser(285, 80, 400, 240, "Bindings (unsupported device tokens are retained)",
                      EditorMenuContext::bindings);
  remove_button_ = builder.button(285, 350, 160, "Remove selected", EditorCommand::delete_binding);
  key_code_ = builder.input(710, 145, 155, "Physical scan code");
  FormBuilder::caption(*key_code_, "Scan code");
  key_code_->value("18");
  add_key_button_ = builder.button(880, 145, 150, "Add key", EditorCommand::add_keyboard);
  mouse_button_ = builder.choice(710, 210, 155, "Mouse input",
                                 "Left|Right|Middle|Back|Forward|Wheel up|Wheel down");
  FormBuilder::caption(*mouse_button_, "Mouse");
  add_mouse_button_ = builder.button(880, 210, 150, "Add mouse", EditorCommand::add_mouse);
  binding_tab_->end();
}

void BindingPage::clear_list() { bindings_->clear(); }

void BindingPage::fill_list(const layerc::core::GameProfile &profile, const int selected) {
  bindings_->clear();
  for (const auto &item : profile.bindings) {
    const auto found = std::ranges::find_if(
        profile.cooldowns, [&](const auto &c) { return c.id == item.cooldown_id; });
    const auto label = (found == profile.cooldowns.end() ? item.cooldown_id : found->name) + " — " +
                       chord_label(item.chord, profile);
    bindings_->add(label.c_str());
  }
  bindings_->value(selected + 1);
}

std::string BindingPage::key_code() const { return key_code_->value(); }

int BindingPage::mouse() const { return mouse_button_->value(); }

bool BindingPage::owns_list(const Fl_Widget *widget) const {
  return widget != nullptr && widget == bindings_;
}

bool BindingPage::owns(const Fl_Widget *widget) const {
  return widget != nullptr && (widget == binding_tab_ || widget == bindings_ ||
                               widget == key_code_ || widget == mouse_button_);
}

// Names only the surfaces the window shows: a narrow one has no preview. On
// Linux, Position on window is dragged in the preview too.
const char *PanelPage::drag_hint_text(const bool preview_shown) {
  if (on_window_edit_sessions())
    return preview_shown ? "Drag the bar in the preview, or nudge it with the arrow keys. "
                           "Direct drag works during Position on window."
                         : "Use Position on window to place the bar over its window. "
                           "Widen the editor to show the preview.";
  return preview_shown ? "Drag the bar in the preview, or nudge it with the arrow keys."
                       : "Widen the editor to show the preview, then drag the bar there.";
}

void PanelPage::build(FormBuilder &builder) {
  panel_tab_ = new Fl_Group(270, 45, 775, 405, "Panels");
  panel_tab_->begin();
  heading_ = FormBuilder::heading("Overlay bar");
  panels_ = builder.browser(285, 80, 190, 230, "Panels", EditorMenuContext::panels);
  // Under the slot's heading, so the list draws its own name.
  panels_->labeltype(FL_NORMAL_LABEL);
  add_button_ = builder.button(285, 325, 90, "Add panel", EditorCommand::add_panel);
  remove_button_ = builder.button(385, 325, 90, "Remove", EditorCommand::delete_panel);
  panel_fields_ = new Fl_Group(490, 60, 550, 380);
  panel_fields_->begin();
  panel_name_ = builder.input(500, 85, 260, "Panel name");
  FormBuilder::caption(*panel_name_, "Name");
  layout_ = builder.choice(780, 85, 120, "Layout", "Row|Column|Grid");
  FormBuilder::caption(*layout_, "Layout");
  style_ = builder.choice(915, 85, 115, "Style", "Card|Bar");
  FormBuilder::caption(*style_, "Style");
  anchor_x_ = builder.input(500, 145, 120, "X (0–1)");
  FormBuilder::caption(*anchor_x_, "X");
  anchor_y_ = builder.input(635, 145, 125, "Y (0–1)");
  FormBuilder::caption(*anchor_y_, "Y");
  bar_width_ = builder.number_input(780, 145, 120, "Bar width", NumberStep::bar_width);
  FormBuilder::caption(*bar_width_, "Width");
  bar_height_ = builder.number_input(915, 145, 115, "Bar height", NumberStep::bar_height);
  FormBuilder::caption(*bar_height_, "Height");
  // Each color button, then the field with its value.
  const std::array<Fl_Input **, 4> color_fields{&fill_, &background_, &border_, &text_color_};
  for (std::size_t part = 0; part < color_buttons_.size(); ++part) {
    auto *button =
        new kit::ColorButton(500 + static_cast<int>(part) * 90, 240, 86,
                             kit::metric(kit::Metric::control_height), color_part_names[part]);
    button->callback(
        [](Fl_Widget *widget, void *data) {
          auto &page = *static_cast<PanelPage *>(data);
          const auto found = std::ranges::find(page.color_buttons_, widget);
          page.choose_color_part(static_cast<std::size_t>(found - page.color_buttons_.begin()));
        },
        this);
    color_buttons_[part] = button;
    auto *field = builder.input(500, 205, 120, color_field_names[part]);
    field->labeltype(FL_NO_LABEL);
    *color_fields[part] = field;
  }
  show_swatches();
  show_text_ = builder.check(500, 280, 180, "&Show text");
  hide_ready_ = builder.check(780, 280, 250, "Hide when read&y");
  // DesignSystem.md, OverlayBar: the drag hint and the contrast line come
  // last in the look slot, after the checks row; creation order mirrors
  // PanelPage::place. The hint wraps at the slot width in place().
  drag_hint_ = make_disabled_reason(500, 300, 250, 36);
  drag_hint_->show();
  drag_hint_->copy_label(drag_hint_text(true));
  // DesignSystem.md, OverlayBar: one warning line under the colour fields
  // while a pair is below its Overlay minimum; hidden once every pair passes.
  contrast_mark_ = new EditorStatusMark(500, 237, 18, 36);
  contrast_line_ = new kit::WrappedText(518, 237, 512, 36);
  contrast_line_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  contrast_mark_->hide();
  contrast_line_->hide();
  items_.build();
  panel_fields_->end();
  if (on_window_edit_sessions()) {
    // Its own callback: the choice is session state, not a profile field.
    direct_drag_ = new kit::CheckBox(285, 400, 190, kit::metric(kit::Metric::control_height),
                                     "Direct drag in game");
    direct_drag_->callback(
        [](Fl_Widget *w, void *data) {
          static_cast<EditorApp *>(data)->direct_drag_changed(
              static_cast<Fl_Check_Button *>(w)->value() != 0);
        },
        &app_);
    accessibility::describe_with_tooltip(
        *direct_drag_, "While positioning, drag the bars on the game window itself");
    direct_drag_->deactivate();
  }
  position_button_ = builder.button(285, 365, 190, "&Position on window", EditorCommand::position);
  accessibility::describe_with_tooltip(*position_button_,
                                       "Place the bars directly on the running game window");
  panel_tab_->end();
}

void PanelPage::show_advanced(const bool shown) {
  for (Fl_Widget *widget : std::initializer_list<Fl_Widget *>{
           layout_, style_, anchor_x_, anchor_y_, fill_, background_, border_, text_color_}) {
    if (shown)
      widget->show();
    else
      widget->hide();
  }
  advanced_shown_ = shown;
  (void)show_panel_rows();
}

bool PanelPage::show_panel_rows() {
  const bool shown = advanced_shown_ || panel_count_ != 1;
  // Fl_Browser has its own visible(line).
  if ((panels_->Fl_Widget::visible() != 0) == shown) return false;
  const std::array<Fl_Widget *, 4> rows{panels_, add_button_, remove_button_, panel_name_};
  const bool had_focus = !shown && std::ranges::any_of(rows, [](const Fl_Widget *widget) {
    return widget->contains(Fl::focus()) != 0;
  });
  for (Fl_Widget *widget : rows) {
    if (shown)
      widget->show();
    else
      widget->hide();
  }
  // FLTK would give it to the window's first control, the profile list.
  if (had_focus) (void)bar_width_->take_focus();
  return true;
}

void PanelPage::clear_list() { panels_->clear(); }

void PanelPage::clear_items() {
  items_.clear();
  panel_count_ = 1;
  if (show_panel_rows()) app_.relayout_main();
}

void PanelPage::fill_list(const layerc::core::GameProfile &profile,
                          const std::optional<std::size_t> selected) {
  panels_->clear();
  for (const auto &item : profile.panels) panels_->add(panel_row_text(item, profile).c_str());
  if (selected) panels_->value(static_cast<int>(*selected + 1));
  panel_count_ = profile.panels.size();
  if (show_panel_rows()) app_.relayout_main();
  // A list-only refresh (typing, autosave) recomputes the item rows and
  // their reasons; it never touches the field buffers.
  items_.show(profile, selected);
}

void PanelPage::show(const layerc::core::GameProfile &profile,
                     const std::optional<std::size_t> selected) {
  items_.show(profile, selected);
  show_error(app_, *bar_width_, {});
  show_error(app_, *bar_height_, {});
  show_direct_drag(direct_drag_available_, direct_drag_enabled_);
  if (!selected) {
    set_contrast({}, {});
    panel_fields_->deactivate();
    return;
  }
  panel_fields_->activate();
  const auto &item = profile.panels[*selected];
  panel_name_->value(item.name.c_str());
  layout_->value(static_cast<int>(item.layout));
  style_->value(static_cast<int>(item.style));
  show_anchor(item.anchor_x, item.anchor_y);
  bar_width_->value(std::to_string(item.bar.width).c_str());
  bar_height_->value(std::to_string(item.bar.height).c_str());
  fill_->value(format_rgb(item.bar.fill_color).c_str());
  background_->value(format_rgb(item.bar.background_color).c_str());
  border_->value(format_rgb(item.bar.border_color).c_str());
  text_color_->value(format_rgb(item.bar.text_color).c_str());
  show_text_->value(item.bar.show_text ? 1 : 0);
  hide_ready_->value(item.bar.hide_when_ready ? 1 : 0);
  update_contrast();
}

// Read from the fields' own text so the line follows typing before the edit is
// accepted; while any colour field is unparsable the last line stays.
void PanelPage::update_contrast() {
  if (!panel_fields_->active()) return;
  show_swatches();
  const auto fill = parse_rgb(fill_->value());
  const auto background = parse_rgb(background_->value());
  const auto border = parse_rgb(border_->value());
  const auto text = parse_rgb(text_color_->value());
  if (!fill || !background || !border || !text) return;
  const auto line = [&](const bool show_text) {
    return overlay_contrast_line(*fill, *background, *border, *text, show_text);
  };
  set_contrast(line(show_text_->value() != 0), line(true));
}

void PanelPage::set_contrast(const std::string &line, const std::string &room) {
  if (line == contrast_text_ && room == contrast_room_) return;
  contrast_text_ = line;
  contrast_room_ = room;
  contrast_line_->copy_label(line.c_str());
  contrast_mark_->kind(line.empty() ? StatusKind::none : StatusKind::warning);
  if (line.empty()) {
    contrast_mark_->hide();
    contrast_line_->hide();
  } else {
    contrast_mark_->show();
    contrast_line_->show();
  }
  // The four fields carry the line for screen readers, cleared with it.
  for (Fl_Input *field : {fill_, background_, border_, text_color_})
    accessibility::set_accessible_description(*field, line);
  app_.relayout_main();
  panel_fields_->redraw();
}

std::optional<FieldBufferError> PanelPage::read(layerc::core::Panel &item) const {
  const auto x = parse_anchor(anchor_x_->value());
  const auto y = parse_anchor(anchor_y_->value());
  const auto width =
      parse_count(bar_width_->value(), layerc::core::min_bar_width, layerc::core::max_bar_width);
  const auto height =
      parse_count(bar_height_->value(), layerc::core::min_bar_height, layerc::core::max_bar_height);
  const auto size_error = [this](kit::NumberField &field, const char *name, bool valid,
                                 std::uint32_t minimum,
                                 std::uint32_t maximum) -> std::optional<FieldBufferError> {
    if (valid) {
      show_error(app_, field, {});
      return std::nullopt;
    }
    const auto low = std::to_string(minimum), high = std::to_string(maximum);
    show_error(app_, field, low + "–" + high + " px.");
    return FieldBufferError{std::string(name) + " must be between " + low + " and " + high + ".",
                            true};
  };
  auto width_error = size_error(*bar_width_, "Bar width", width.has_value(), core::min_bar_width,
                                core::max_bar_width);
  auto height_error = size_error(*bar_height_, "Bar height", height.has_value(),
                                 core::min_bar_height, core::max_bar_height);
  if (!x) return FieldBufferError{"Anchor X must be between 0 and 1."};
  if (!y) return FieldBufferError{"Anchor Y must be between 0 and 1."};
  if (width_error) return width_error;
  if (height_error) return height_error;
  PanelColorValues colors{};
  if (const auto color_error = read_colors(colors)) return color_error;
  item.name = panel_name_->value();
  item.anchor_x = *x;
  item.anchor_y = *y;
  item.layout = static_cast<layerc::core::PanelLayout>(layout_->value());
  item.style = static_cast<layerc::core::PanelStyle>(style_->value());
  item.bar.width = *width;
  item.bar.height = *height;
  item.bar.fill_color = colors.values[0];
  item.bar.background_color = colors.values[1];
  item.bar.border_color = colors.values[2];
  item.bar.text_color = colors.values[3];
  item.bar.show_text = show_text_->value() != 0;
  item.bar.hide_when_ready = hide_ready_->value() != 0;
  return std::nullopt;
}

std::optional<FieldBufferError> PanelPage::read_colors(PanelColorValues &values) const {
  static constexpr std::array<const char *, 4> names{"Fill", "Background", "Border", "Text color"};
  const std::array<Fl_Input *, 4> fields{fill_, background_, border_, text_color_};
  for (std::size_t i = 0; i < values.values.size(); ++i) {
    auto parsed = parse_rgb(fields[i]->value());
    if (!parsed) return FieldBufferError{std::string(names[i]) + " must be #RRGGBB."};
    values.values[i] = *parsed;
  }
  return std::nullopt;
}

std::optional<PanelPage::ColorTarget> PanelPage::color_target() const {
  if (!app_.session.has_document()) return std::nullopt;
  const auto index = app_.panel_index();
  if (!index) return std::nullopt;
  const auto &document = app_.session.document();
  return ColorTarget{document.path(), app_.session.edit_generation(),
                     document.profile().panels[*index].id};
}

bool PanelPage::still_open(const ColorTarget &target) {
  if (color_target() == target) return true;
  app_.report(StatusKind::failure, "Panel colors not applied: the document or panel changed "
                                   "while the chooser was open.");
  return false;
}

// A color still being typed shows the disabled ink, as in Panel colors.
void PanelPage::show_swatches() {
  const std::array<Fl_Input *, 4> fields{fill_, background_, border_, text_color_};
  for (std::size_t part = 0; part < fields.size(); ++part)
    kit::set_color_button(
        *color_buttons_[part], color_part_names[part],
        parse_rgb(fields[part]->value()).value_or(current_editor_tokens().disabled));
}

void PanelPage::choose_color_part(const std::size_t part) {
  const auto target = color_target();
  if (!target || part >= color_buttons_.size()) return;
  const auto &bar = app_.session.document().profile().panels[*app_.panel_index()].bar;
  const std::array<Fl_Input *, 4> fields{fill_, background_, border_, text_color_};
  std::array<std::uint32_t, 4> colors{bar.fill_color, bar.background_color, bar.border_color,
                                      bar.text_color};
  for (std::size_t i = 0; i < fields.size(); ++i)
    colors[i] = parse_rgb(fields[i]->value()).value_or(colors[i]);
  const auto chosen = choose_color(
      *color_buttons_[part],
      overlay_color_choice({colors[0], colors[1], colors[2], colors[3], show_text_->value() != 0},
                           static_cast<OverlayColorPart>(part), "panel " + target->panel_id));
  if (!chosen || chosen == parse_rgb(fields[part]->value()) || !still_open(*target)) return;
  fields[part]->value(format_rgb(*chosen).c_str());
  app_.field_changed(color_buttons_[part]);
}

void PanelPage::choose_colors() {
  const auto target = color_target();
  if (!target) return;
  PanelColorValues current{};
  if (const auto color_error = read_colors(current)) {
    app_.report(StatusKind::failure, color_error->message);
    return;
  }
  const auto chosen = edit_panel_colors(app_.window, current, "panel " + target->panel_id,
                                        show_text_->value() != 0);
  // Cancel and an unchanged OK are true no-ops: they must not replace a
  // pending field-error status with an information message.
  if (!chosen || chosen->values == current.values || !still_open(*target)) return;
  fill_->value(format_rgb(chosen->values[0]).c_str());
  background_->value(format_rgb(chosen->values[1]).c_str());
  border_->value(format_rgb(chosen->values[2]).c_str());
  text_color_->value(format_rgb(chosen->values[3]).c_str());
  app_.field_changed(color_buttons_.front());
}

bool PanelPage::owns_list(const Fl_Widget *widget) const {
  return widget != nullptr && widget == panels_;
}

bool PanelPage::owns(const Fl_Widget *widget) const {
  return widget != nullptr &&
         (widget == panel_tab_ || widget == panel_fields_ || widget == panels_ ||
          widget == panel_name_ || widget == anchor_x_ || widget == anchor_y_ ||
          widget == bar_width_ || widget == bar_height_ || widget == fill_ ||
          widget == background_ || widget == border_ || widget == text_color_ ||
          std::ranges::find(color_buttons_, widget) != color_buttons_.end() || widget == layout_ ||
          widget == style_ || items_.owns(widget) || widget == show_text_ ||
          widget == hide_ready_ || widget == position_button_ || widget == contrast_mark_ ||
          widget == contrast_line_ || widget == drag_hint_ ||
          (direct_drag_ != nullptr && widget == direct_drag_));
}

void PanelPage::show_position(const bool active) {
  if (!position_button_) return;
  position_button_->copy_label(active ? "End &positioning" : "&Position on window");
  position_button_->redraw();
}

void PanelPage::show_anchor(const double x, const double y) {
  anchor_x_->value(format_decimal(x).c_str());
  anchor_y_->value(format_decimal(y).c_str());
  // A dragged value can be longer than its field: show its first digits.
  for (Fl_Input *field : {anchor_x_, anchor_y_})
    if (field != Fl::focus()) field->insert_position(0);
}

void PanelPage::show_direct_drag(const bool available, const bool enabled) {
  direct_drag_available_ = available;
  direct_drag_enabled_ = enabled;
  if (!direct_drag_) return;
  direct_drag_->value(available && enabled ? 1 : 0);
  if (available)
    direct_drag_->activate();
  else
    direct_drag_->deactivate();
  direct_drag_->redraw();
}

bool PanelPage::direct_drag_enabled() const {
  return direct_drag_ && direct_drag_->active() && direct_drag_->value() != 0;
}

} // namespace layerc::editor
