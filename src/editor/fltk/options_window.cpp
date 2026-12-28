#include "options_window.hpp"

#include "appearance_window.hpp"
#include "editor_app.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "platform/editor_appearance_store.hpp"
#include "prompt_dialog.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace layerc::editor {
namespace {

using kit::Metric;
using kit::metric;
constexpr int preferred_width = 480;
constexpr auto title = "Options — LayerE";
constexpr auto sound_settings_title = "Sound settings — LayerE";
constexpr auto customize_label = "&Customize colors...";
constexpr auto visual_label = "Enable &visual recognition";
constexpr auto overlays_label = "Hide cooldown &overlays from screen capture and streams";
constexpr auto editor_label = "Hide the &editor from screen capture";
constexpr auto updates_label = "Install &updates when LayerC starts";
constexpr auto visual_hint =
    "Watches configured screen regions only while a profile needs visual matching.";
constexpr auto overlays_hint =
    "Screenshots, screen sharing and Magnifier cannot see a hidden window.";
constexpr auto capture_hint =
    "Hides the editor's own windows, but not the Windows file dialog, calibration, File Explorer "
    "or input-method candidate windows.";
constexpr auto updates_hint =
    "The launcher checks GitHub for a signed release before it starts LayerD.";
constexpr auto winget_updates_hint = "winget manages this copy; run winget upgrade to update it.";

std::string capture_hint_with_warning(const std::string_view warning) {
  if (warning.empty()) return capture_hint;
  return std::string(capture_hint) + "\n" + std::string(warning);
}

// The stored enum predates Slate; show the four presets together, then System.
constexpr std::array themes{EditorTheme::copper, EditorTheme::teal, EditorTheme::plum,
                            EditorTheme::dark, EditorTheme::system};
constexpr std::array theme_names{"Copper", "Teal", "Plum", "Slate", "System"};
static_assert(themes.size() == static_cast<std::size_t>(EditorTheme::count));

} // namespace

class OptionsWindow::Content final : public Fl_Group, public kit::DialogContent {
public:
  Content(OptionsWindow &owner, const bool behavior, const bool winget_copy)
      : Fl_Group(0, 0, 0, 0) {
    const int height = metric(Metric::control_height);
    const auto changed =
        +[](Fl_Widget *, void *data) { static_cast<OptionsWindow *>(data)->changed_option(); };
    const auto choice = [&](const char *label, kit::RowLabel *&side) {
      auto *control = new EditorChoice(0, 0, 0, metric(Metric::combo_height));
      side = new kit::RowLabel(label, *control);
      insert(*side, control);
      control->callback(changed, &owner);
      return control;
    };
    const auto check = [&](kit::Form &form, const char *label) {
      auto *control = new kit::CheckBox(0, 0, 0, height, label);
      form.check_row(*control);
      control->callback(changed, &owner);
      return control;
    };
    interface_ = new kit::Heading("Interface");
    scale = choice("&Text size", scale_label_);
    for (const int percent : text_scale_choices)
      scale->add((std::to_string(percent) + " %").c_str());
    theme = choice("Theme &preset", theme_label_);
    for (const auto *name : theme_names) theme->add(name);
    customize_ = new Fl_Button(0, 0, 0, height, customize_label);
    customize_->callback(
        [](Fl_Widget *, void *data) { static_cast<OptionsWindow *>(data)->customize(); }, &owner);
    view_ = new kit::Form;
    advanced = check(*view_, "&Show advanced settings");
    view_->hint(*advanced, "Ctrl+Shift+A also shows or hides advanced settings.");
    if (owner.saved_options_.cue_audio) {
      volume = new EditorChoice(0, 0, 0, metric(Metric::combo_height));
      for (unsigned i = 0; i <= platform::CueAudioSettings::max_volume_percent; ++i)
        volume->add((std::to_string(i) + " %").c_str());
      view_->field_row("Sound vo&lume", *volume);
      volume->callback(changed, &owner);
      mute = check(*view_, "&Mute sound cues");
      view_->hint(*mute, "Applies to all profiles on this computer.");
    }
    view_->end();
    if (behavior) {
      behavior_heading_ = new kit::Heading;
      behavior_heading_->name("Behavior & capture");
      behavior_ = new kit::Form;
      visual = check(*behavior_, visual_label);
      behavior_->hint(*visual, visual_hint);
      overlays = check(*behavior_, overlays_label);
      behavior_->hint(*overlays, overlays_hint);
      editor = check(*behavior_, editor_label);
      capture_hint_line =
          &behavior_->hint(*editor, capture_hint,
                           {capture_hint_with_warning(capture_exclusion_incomplete),
                            capture_hint_with_warning(capture_exclusion_not_cleared)});
      updates = check(*behavior_, updates_label);
      behavior_->hint(*updates, winget_copy ? winget_updates_hint : updates_hint);
      if (winget_copy) updates->deactivate();
      behavior_->end();
    }
    end();
  }

  Fl_Group &group() override { return *this; }
  void finish() override {
    view_->finish();
    if (behavior_) behavior_->finish();
  }
  int minimum_width() const override {
    return std::max(column() + choice_width(), kit::button_width(customize_label));
  }
  int natural_width() const override {
    return std::max({view_->natural_width(), behavior_ ? behavior_->natural_width() : 0,
                     column() + choice_width() + metric(Metric::gap_dialog) +
                         kit::button_width(customize_label)});
  }
  int height_for(const int width) const override {
    const int rows = stacked(width) ? 3 : 2;
    int height =
        metric(Metric::heading_pitch) + rows * metric(Metric::row_pitch) + view_->height_for(width);
    if (behavior_)
      height += metric(Metric::section_gap) + metric(Metric::heading_pitch) +
                behavior_->height_for(width);
    return height;
  }
  void resize(const int x, const int y, const int w, const int h) override {
    Fl_Widget::resize(x, y, w, h);
    const int heading = metric(Metric::heading_pitch), pitch = metric(Metric::row_pitch);
    const int control = metric(Metric::control_height), combo = metric(Metric::combo_height);
    const int label = column(), button = kit::button_width(customize_label);
    const int field = w - label - (stacked(w) ? 0 : button + metric(Metric::gap_dialog));
    interface_->resize(x, y, w, heading);
    int top = y + heading;
    const auto place = [&](kit::RowLabel &caption, EditorChoice &choice) {
      caption.resize(x, top, label, control);
      choice.resize(x + label, top + (control - combo) / 2, field, combo);
    };
    place(*scale_label_, *scale);
    top += pitch;
    place(*theme_label_, *theme);
    if (stacked(w)) top += pitch;
    customize_->resize(x + w - button, top, button, control);
    top += pitch;
    view_->resize(x, top, w, view_->height_for(w));
    if (behavior_) {
      top += view_->h() + metric(Metric::section_gap);
      behavior_heading_->resize(x, top, w, heading);
      behavior_->resize(x, top + heading, w, behavior_->height_for(w));
    }
  }

  void select_theme(const EditorTheme value) {
    theme->value(static_cast<int>(std::ranges::find(themes, value) - themes.begin()));
  }
  [[nodiscard]] int percent() const {
    return text_scale_choices[static_cast<std::size_t>(scale->value())];
  }
  // A winget copy shows updates as off but keeps the stored choice, which an
  // installed copy of the same user shares.
  [[nodiscard]] EditorOptions options(const EditorOptions &saved) const {
    auto result = saved;
    if (visual) {
      result.visual_recognition = visual->value() != 0;
      result.overlay_capture_exclusion = overlays->value() != 0;
      result.editor_capture_exclusion = editor->value() != 0;
      if (updates->active()) result.launcher_updates = updates->value() != 0;
    }
    if (volume)
      result.cue_audio = platform::CueAudioSettings{static_cast<std::uint32_t>(volume->value()),
                                                    mute->value() != 0};
    return result;
  }

  EditorChoice *scale{}, *theme{}, *volume{};
  Fl_Check_Button *mute{};
  Fl_Check_Button *advanced{}, *visual{}, *overlays{}, *editor{}, *updates{};
  Fl_Box *capture_hint_line{};

private:
  int column() const {
    return std::max(kit::text_width(scale_label_->label()),
                    kit::text_width(theme_label_->label())) +
           metric(Metric::gap_dialog);
  }
  static int choice_width() {
    return std::max(kit::text_width("130 %"), kit::text_width("Copper")) +
           metric(Metric::chevron_zone) + metric(Metric::margin);
  }
  bool stacked(const int width) const {
    return width < column() + choice_width() + metric(Metric::gap_dialog) +
                       kit::button_width(customize_label);
  }
  kit::Heading *interface_{}, *behavior_heading_{};
  kit::RowLabel *scale_label_{}, *theme_label_{};
  Fl_Button *customize_{};
  kit::Form *view_{}, *behavior_{};
};

OptionsWindow::OptionsWindow(const EditorOptions &initial, const EditorAppearance &appearance,
                             const int work_width, Commit commit, Applied applied, Failed failed,
                             const bool behavior, EditorApp *app, const bool winget_copy)
    : DialogWindow(1, 1, title), app_(app), saved_options_(initial), saved_appearance_(appearance),
      saved_scale_(current_editor_text_scale()), saved_advanced_(app && app->advanced_shown()),
      commit_(std::move(commit)), applied_(std::move(applied)), failed_(std::move(failed)) {
  content_ = new Content(*this, behavior, winget_copy);
  refresh_capture_warning();
  auto &buttons = *new kit::ButtonRow;
  const auto action = [&](const char *label, Fl_Callback *callback) {
    auto *button = new Fl_Button(0, 0, 0, metric(Metric::control_height), label);
    button->callback(callback, this);
    buttons.action(*button);
    return button;
  };
  ok_ = action("OK", [](Fl_Widget *, void *data) {
    auto &dialog = *static_cast<OptionsWindow *>(data);
    if (dialog.apply()) dialog.hide();
  });
  primary_button(*ok_);
  auto *cancel =
      action("Cancel", [](Fl_Widget *, void *data) { static_cast<OptionsWindow *>(data)->hide(); });
  dialog_actions(*ok_, *cancel);
  apply_ = action(
      "&Apply", [](Fl_Widget *, void *data) { (void)static_cast<OptionsWindow *>(data)->apply(); });
  reset_draft();
  buttons.end();
  end();
  frame_.emplace(*this, *content_, buttons, preferred_width, work_width, kit::DialogSizing::fixed);
  set_modal();
  apply_editor_appearance(appearance, *this);
}

void OptionsWindow::show() {
  if (!pause_zoom_) pause_zoom_.emplace();
  Fl_Double_Window::show();
  frame_->refit();
}

void OptionsWindow::hide() {
  Fl_Double_Window::hide();
  pause_zoom_.reset();
  reset_draft();
}

void OptionsWindow::refresh_capture_warning() {
  if (!content_->capture_hint_line) return;
  const auto warning = editor_capture_exclusion_warning();
  if (capture_warning_ == warning) return;
  capture_warning_ = warning;
  content_->capture_hint_line->copy_label(capture_hint_with_warning(warning).c_str());
}

void OptionsWindow::reset_draft() {
  draft_ = saved_appearance_;
  content_->select_theme(draft_.theme);
  content_->scale->value(static_cast<int>(std::ranges::find(text_scale_choices, saved_scale_) -
                                          text_scale_choices.begin()));
  content_->advanced->value(saved_advanced_);
  if (content_->volume) {
    content_->volume->value(static_cast<int>(saved_options_.cue_audio->volume_percent));
    content_->mute->value(saved_options_.cue_audio->muted);
  }
  if (content_->visual) {
    content_->visual->value(saved_options_.visual_recognition);
    content_->overlays->value(saved_options_.overlay_capture_exclusion);
    content_->editor->value(saved_options_.editor_capture_exclusion);
    content_->updates->value(content_->updates->active() && saved_options_.launcher_updates);
  }
  apply_->deactivate();
}

void OptionsWindow::changed_option() {
  draft_.theme = themes[static_cast<std::size_t>(content_->theme->value())];
  if (draft_ != saved_appearance_ || saved_scale_ != content_->percent() ||
      saved_advanced_ != (content_->advanced->value() != 0) ||
      saved_options_ != content_->options(saved_options_))
    apply_->activate();
  else
    apply_->deactivate();
}

void OptionsWindow::customize() {
  const auto chosen = edit_options_colors(
      draft_, *this, app_ ? *app_->main_window() : *this, app_ ? app_->profiles : nullptr,
      app_ ? app_->preview : nullptr, app_ ? app_->accessibility_ptr() : nullptr);
  if (!chosen) return;
  draft_ = *chosen;
  content_->select_theme(draft_.theme);
  changed_option();
}

bool OptionsWindow::apply() {
  if (applying_) return false;
  if (!apply_->active()) return true;
  const bool advanced = content_->advanced->value() != 0;
  const int scale = content_->percent();
  const auto options = content_->options(saved_options_);
  const bool colors = draft_ != saved_appearance_;
  const bool replace = colors && app_ && !app_->appearance_error_.empty();
  if (replace &&
      !confirm_prompt(this, "Editor appearance",
                      app_->appearance_error_ + "\n" + appearance_replacement_prompt(), "Continue"))
    return false;
  if (advanced != saved_advanced_ && app_ && !app_->can_set_advanced_shown(advanced)) {
    message_prompt(this, title, app_->status_text_, StatusKind::failure);
    return false;
  }

  auto &root = app_ ? *app_->main_window() : *this;
  const auto *sidebar = app_ ? app_->profiles : nullptr;
  const auto *preview = app_ ? app_->preview : nullptr;
  bool wrote_view = false, wrote_scale = false, wrote_options = false;
  const auto fail = [&](std::string error) {
    // The platform stores are separate. Undo preceding groups before offering
    // Retry; the live values and the user's draft have not been committed.
    bool restored = true;
    if (wrote_options && commit_(saved_options_)) restored = false;
    if (wrote_view && !save_editor_advanced_view(saved_advanced_)) restored = false;
    if (wrote_scale && !save_platform_text_scale(saved_scale_)) restored = false;
    if (colors) {
      apply_editor_appearance(saved_appearance_, root, sidebar, preview);
      reapply_editor_desktop_appearance(root, sidebar, preview);
    }
    if (!restored)
      error += " Some saved settings could not be restored. Check Options after restarting LayerE.";
    if (failed_) failed_(error);
    return false;
  };
  if (colors) {
    if (const auto failure =
            preview_options_appearance(draft_, *this, *ok_, root, sidebar, preview))
      return fail(role_contrast_failure_text(*failure));
  }
  if (advanced != saved_advanced_) {
    if (!save_editor_advanced_view(advanced))
      return fail("Could not save the advanced-settings view preference.");
    wrote_view = true;
  }
  if (scale != saved_scale_) {
    if (!save_platform_text_scale(scale)) return fail("Could not save the text size.");
    wrote_scale = true;
  }
  if (options != saved_options_) {
    if (const auto error = commit_(options)) return fail(std::string(*error));
    wrote_options = true;
  }
  if (colors) {
    if (const auto error = save_platform_appearance(draft_, replace)) {
      if (app_ && error->unreadable) app_->appearance_error_ = error->text;
      return fail(error->text);
    }
    saved_appearance_ = draft_;
    if (app_) {
      app_->appearance_ = draft_;
      app_->appearance_error_.clear();
    }
  }
  saved_options_ = options;
  saved_advanced_ = advanced;
  saved_scale_ = scale;
  apply_->deactivate();
  // FLTK can dispatch events as it resizes windows on each screen.
  applying_ = true;
  if (wrote_scale) kit::apply_text_scale(scale);
  if (wrote_view && app_) app_->apply_advanced_shown(advanced);
  if ((colors || wrote_scale) && app_) app_->relayout_main();
  if (wrote_options && applied_) applied_(options);
  if (app_) app_->report(StatusKind::success, "Options saved.");
  refresh_capture_warning();
  applying_ = false;
  return true;
}

bool store_cue_audio_settings(const platform::CueAudioSettings &settings) {
  if (!platform::write_cue_audio_settings(settings)) return false;
  notify_editor_options_reload();
  return true;
}

std::optional<platform::CueAudioSettings>
usable_cue_audio_settings(Fl_Window &owner, const platform::CueAudioSettingsRead &read,
                          const std::function<bool(const platform::CueAudioSettings &)> &store) {
  if (read.fault.empty()) return read.value;
  const auto in_use = std::to_string(read.value.volume_percent) + " %";
  PromptRequest request;
  request.owner = &owner;
  request.title = sound_settings_title;
  request.text =
      "Could not use the saved sound settings because " + read.fault + ". LayerC " +
      (read.value.muted ? "keeps sound cues muted, with the volume at " + in_use
                        : "plays sound cues at " + in_use) +
      " instead. Repair settings saves these values, and nothing changes until you choose it.";
  request.buttons = {"Repair settings", "Cancel"};
  request.mark = StatusKind::warning;
  if (run_prompt(request).button != 0) return std::nullopt;
  if (store(read.value)) return read.value;
  message_prompt(&owner, sound_settings_title,
                 "Could not repair the sound settings because they could not be saved. Check that "
                 "you can change your LayerC settings, then try again.",
                 StatusKind::failure);
  return std::nullopt;
}

void show_options_dialog(EditorApp &app) {
  const bool behavior = editor_options_supported();
  auto loaded =
      behavior ? load_editor_options(editor_capture_exclusion_requested()) : EditorOptionsLoad{};
  auto &owner = *app.main_window();
#ifdef LAYERC_EDITOR_SOUND_CUES
  loaded.options.cue_audio = usable_cue_audio_settings(owner, platform::read_cue_audio_settings());
#endif
  int x = 0, y = 0, w = 0, h = 0;
  Fl::screen_work_area(x, y, w, h, owner.screen_num());
  OptionsWindow dialog(
      loaded.options, app.appearance(), 0,
      [](const EditorOptions &options) { return commit_editor_options(options); },
      apply_editor_options_live,
      [&app, &dialog](const std::string_view error) {
        app.report(StatusKind::warning, "Could not save the selected options.");
        message_prompt(&dialog, title, std::string(error), StatusKind::failure);
      },
      behavior, &app);
  dialog.screen_num(owner.screen_num());
  dialog.position(
      std::clamp(owner.x() + (owner.w() - dialog.w()) / 2, x, std::max(x, x + w - dialog.w())),
      std::clamp(owner.y() + (owner.h() - dialog.h()) / 2, y, std::max(y, y + h - dialog.h())));
  dialog.show();
  if (!loaded.warning.empty())
    message_prompt(&dialog, title, std::string(loaded.warning), StatusKind::warning);
  while (dialog.shown()) {
    Fl::wait();
    dialog.refresh_capture_warning();
  }
}

} // namespace layerc::editor
