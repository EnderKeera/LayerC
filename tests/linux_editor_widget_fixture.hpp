#pragma once

#include "accessible_widgets.hpp"
#include "editor_app.hpp"
#include "editor_file_chooser.hpp"
#include "editor_style.hpp"
#include "profile_edit.hpp"
#include "calibration_window.hpp"
#include "cooldown_groups_window.hpp"
#include "export_selection_window.hpp"
#include "appearance_window.hpp"
#include "linux_editor_test_access.hpp"
#include "editor_test_environment.hpp"
#include "platform/calibration_service.hpp"
#ifdef _WIN32
#include "platform/win32/window_chrome.hpp"
#endif
#include "platform/services.hpp"
#include "layerc/core/profile.hpp"
#ifndef _WIN32
#include "layerc/core/calibration_readiness.hpp"
#endif
#include "layerc/platform/profile_store.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/fl_draw.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Multiline_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Window.H>
#ifdef _WIN32
#include <FL/platform.H>
#else
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <unistd.h>
#endif
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {
namespace editor = layerc::editor;
namespace core = layerc::core;
namespace platform = layerc::platform;
using layerc::test::expect;

class Fixture final {
public:
  Fixture()
      : temp_("layerc-editor-widget", layerc::test::EditorTestScope::widget,
              "fixture control namespace is private") {
    path = platform::profile_directory() / "fixture.json";
  }
  void store() {
    auto profile = editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
    expect(platform::write_profile_file(path, core::serialize_profile_json(profile)).ok(),
           "store only a private fixture");
  }
  std::filesystem::path path;

private:
  layerc::test::EditorTestEnvironment temp_;
};

struct Reply {
  std::string label;
  int attempts{};
  bool delivered{};
  std::function<void()> before;
  std::string title;
};
inline Fl_Button *find_button(Fl_Group &group, const std::string &label) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *button = dynamic_cast<Fl_Button *>(child);
        button && button->visible_r() && button->label() && label == button->label())
      return button;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *button = find_button(*nested, label)) return button;
  }
  return nullptr;
}
inline void reply(void *data) {
  auto &choice = *static_cast<Reply *>(data);
  if (auto *modal = Fl::modal()) {
    if (auto *button = find_button(*modal, choice.label)) {
      if (choice.before) choice.before();
      if (modal->label()) choice.title = modal->label();
      choice.delivered = true;
      button->do_callback();
      return;
    }
    if (++choice.attempts >= 100) {
      modal->hide();
      return;
    }
  } else if (++choice.attempts >= 100)
    return;
  Fl::add_timeout(.01, reply, data);
}
class Answer final {
public:
  explicit Answer(std::string label, std::function<void()> before = {})
      : choice_{std::move(label), 0, false, std::move(before), {}} {
    Fl::add_timeout(.01, reply, &choice_);
  }
  ~Answer() { Fl::remove_timeout(reply, &choice_); }
  [[nodiscard]] bool delivered() const { return choice_.delivered; }
  // Title of the modal that received the answer; confirmations name their action.
  [[nodiscard]] const std::string &title() const { return choice_.title; }

private:
  Reply choice_;
};
inline void show(editor::EditorApp &app) {
  app.build();
  editor::EditorAppTestAccess::window(app).show();
  Fl::check();
}
// Lets a due autosave finish before a modal that an FLTK timer answers. The
// autosave waits on the OS clock, so the two would otherwise race: a reply that
// closes the modal first lets the save run before the confirmation's guard.
inline void drain_autosave(editor::EditorApp &app) {
  for (int spin = 0; spin < 500 && editor::EditorAppTestAccess::autosave_pending(app); ++spin)
    Fl::wait(0.01);
  expect(!editor::EditorAppTestAccess::autosave_pending(app), "the pending autosave completes");
}
inline void tab(editor::EditorApp &app, Fl_Group *group) {
  editor::EditorAppTestAccess::show_page(app, group);
}

inline Fl_Widget *find_control(Fl_Group &group, const std::string_view label) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (child->label() && label == child->label()) return child;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *found = find_control(*nested, label)) return found;
  }
  return nullptr;
}
// A label as it is drawn: without the '&' of its access key.
inline std::string visible_text(const Fl_Widget &widget) {
  std::string text = widget.label() ? widget.label() : "";
  std::erase(text, '&');
  return text;
}
// Finds a button by the text it shows, and a field by its spoken name. A
// field's drawn label is a separate box with the same text.
template <typename Widget>
Widget *find_automation_control(Fl_Group &group, const std::string_view text) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *widget = dynamic_cast<Widget *>(child);
        widget && (visible_text(*widget) == text ||
                   editor::accessibility::accessible_name(*widget) == std::string(text)))
      return widget;
    if (auto *nested = child->as_group())
      if (auto *found = find_automation_control<Widget>(*nested, text)) return found;
  }
  return nullptr;
}
template <typename Widget>
Widget &automation_control(editor::EditorApp &app, const std::string_view text) {
  auto *widget =
      find_automation_control<Widget>(*editor::EditorAppTestAccess::automation(app)->group(), text);
  if (widget == nullptr)
    throw std::runtime_error("the automation page has no control named " + std::string(text));
  return *widget;
}
// Presses New automation for the Input cooldown preset, which is a sentence
// until its input is chosen, picks the profile's first bound input and applies.
inline void add_input_rule(editor::EditorApp &app) {
  automation_control<Fl_Choice>(app, "Starter preset").value(1);
  automation_control<Fl_Button>(app, "New automation").do_callback();
  auto &input = automation_control<Fl_Choice>(app, "Input");
  input.value(1);
  input.do_callback();
  automation_control<Fl_Button>(app, "Apply properties").do_callback();
}
// The rule's text fields instead of its sentence.
inline void show_text_fields(editor::EditorApp &app) {
  auto &fields = automation_control<Fl_Check_Button>(app, "Edit as text fields");
  fields.value(1);
  fields.do_callback();
}
template <typename Widget>
Widget &visual_control(editor::EditorApp &app, const std::string_view label) {
  auto *widget =
      find_automation_control<Widget>(*editor::EditorAppTestAccess::visual(app)->group(), label);
  expect(widget != nullptr, "the visual page owns the named control");
  if (widget == nullptr) {
    static Widget fallback(0, 0, 1, 1, "");
    return fallback;
  }
  return *widget;
}
} // namespace

void automation_window_measured_layout();
void list_reason_and_wide_strip();
void visual_text_fits_measured_heights();
void main_window_three_slots();
void strip_tooltip_follows_the_message();
void standing_warning_shows_above_the_strip();
void relayout_repaints_the_whole_window();
void field_errors_keep_a_shortened_window();
void field_errors_never_start_scrolling();
void show_advanced_grows_a_shortened_window();
void hiding_advanced_gives_the_height_back();
void hiding_advanced_keeps_what_the_user_changed();
void restored_window_fits_what_changed_while_maximized();
void stored_short_window_stays_short_after_a_minimized_start();
void saved_advanced_view_opens_over_the_first_height();
void text_size_cycles_return_the_window();
void text_size_cycle_returns_the_shortcuts_window();
void passing_messages_keep_the_minimum_width();
void binding_field_shows_its_keys_whole();
void hiding_the_bar_text_keeps_the_settings_row();
void plain_letters_are_not_access_keys();
void hidden_controls_pass_the_focus_on();
void refused_field_keeps_advanced_open();
void missing_application_lets_advanced_close();
void tooltips_survive_a_new_reason();
void saving_keeps_the_caret_in_a_position_field();
void sidebar_lists_stay_put_while_the_content_scrolls();
void main_captions_follow_the_labels_override();
void main_title_speaks_the_ampersand();
void scrolling_to_the_end_keeps_the_margin();
void a_stored_profile_opens_with_the_autosave_status();
void drag_hint_names_what_the_window_shows();
void parity_new_cooldown_commands();
void parity_charges_field_steps();
void parity_untouched_new_profile_is_clean();
void parity_edited_new_profile_asks();
void parity_check_box_toggles_a_closed_profile();
void parity_check_box_toggles_the_open_profile();
void parity_check_box_refuses_an_invalid_field();
void parity_check_box_keeps_the_list_scroll();
void parity_profile_name_click_opens();
void parity_profile_check_accessibility();
void parity_preview_click_only_selects();
void parity_preview_drag_steps();
void parity_preview_small_bar_grab_area();
void parity_preview_covered_panels();
void parity_main_minimum_on_window();
void parity_preview_drag_holds_autosave();
void parity_preview_focus_loss_ends_drag();
void parity_hidden_preview_ends_drag();
void parity_delete_opens_the_first_profile();
void parity_start_without_profiles();
void parity_delete_of_the_last_profile();
void parity_failed_bin_keeps_a_copy();
void parity_delete_command_on_a_draft();
void parity_main_minimum_width();
void parity_about_details();
void automation_history_and_invalid_properties();
void automation_empty_lists_transition();
void automation_invalid_module_empty_copy();
void automation_tool_window_lifecycle();
void automation_long_report_opens_at_its_caption();
void automation_json_and_simulator_lifetime();
void automation_autosave_keeps_the_typed_text();
void automation_trace_disconnect();
void editor_automation_sentence_tests();
void editor_file_chooser_routing();
void calibration_confirms_separate_window_only_when_exclusion_requested();
void visual_page_history_and_cancel();
void visual_remove_refuses_nested_selection_change();
void calibration_mask_coalesced_pointer_strokes();
void calibration_unavailable_and_owned_capture();
void positioning_without_x11_shows_its_reason();
