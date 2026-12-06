// Tools and file commands beyond the core edit loop: Save As, the profiles
// folder, Split grouped bars, panel colours, Options and editor Appearance.
#include "editor_tools.hpp"
#include "accessible_widgets.hpp"
#include "editor_app.hpp"
#include "platform/editor_appearance_store.hpp"
#include "platform/product_text.hpp"
#include "appearance_window.hpp"
#include "editor_color_chooser.hpp"
#include "cooldown_groups_window.hpp"
#include "diagnostics_window.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"

#include "editor_style.hpp"
#include "kit/color_button.hpp"

#include "layerc/platform/text.hpp"

#include <FL/Fl.H>
#include <FL/fl_draw.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include "kit/dialog_keys.hpp"
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>
#include <FL/fl_ask.H>

#include <algorithm>
#include <array>
#include <utility>

namespace layerc::editor {
namespace {

constexpr std::array<const char *, 4> color_names{"Fill", "Background", "Border", "Text"};
constexpr int input_width = 140;
constexpr int min_button_width = 155;

std::string chooser_label(const char *name) {
  return "Choose " + std::string(name) + "...";
}

} // namespace

std::optional<PanelColorValues> edit_panel_colors(Fl_Window &owner, const PanelColorValues &current,
                                                 std::string location, const bool show_text) {
  const auto layout = panel_colors_layout();
  kit::DialogWindow dialog(layout.window_width, 250, "Panel colors — LayerE");
  std::array<Fl_Input *, 4> fields{};
  std::array<kit::ColorButton *, 4> buttons{};
  struct Pick {
    const std::array<Fl_Input *, 4> &fields;
    const PanelColorValues &original;
    const std::string &location;
    std::size_t index;
    kit::ColorButton &button;
    bool show_text;
    void sync() const {
      const auto color = parse_rgb(fields[index]->value()).value_or(current_editor_tokens().disabled);
      kit::set_color_button(button, color_names[index], color);
    }
    void open() const {
      auto colors = original.values;
      for (std::size_t i = 0; i < colors.size(); ++i)
        colors[i] = parse_rgb(fields[i]->value()).value_or(
            i == index ? current_editor_tokens().disabled : colors[i]);
      const auto choice = overlay_color_choice(
          {colors[0], colors[1], colors[2], colors[3], show_text},
          static_cast<OverlayColorPart>(index), location);
      if (const auto color = choose_color(button, choice)) {
        fields[index]->value(format_rgb(*color).c_str());
        sync();
      }
    }
  };
  std::array<std::optional<Pick>, 4> picks;
  for (std::size_t index = 0; index < fields.size(); ++index) {
    const int y = 15 + static_cast<int>(index) * 40;
    fields[index] = new EditorField<Fl_Input>(layout.input_x, y, input_width, kit::metric(kit::Metric::control_height), nullptr);
    fields[index]->copy_label((std::string(color_names[index]) + " #RRGGBB").c_str());
    fields[index]->value(format_rgb(current.values[index]).c_str());
    auto *choose = new kit::ColorButton(layout.button_x, y, layout.button_width,
                                         kit::metric(kit::Metric::control_height), nullptr);
    buttons[index] = choose;
    choose->copy_label(chooser_label(color_names[index]).c_str());
    auto &pick = picks[index].emplace(fields, current, location, index, *choose, show_text);
    pick.sync();
    fields[index]->when(FL_WHEN_CHANGED);
    fields[index]->callback([](Fl_Widget *, void *data) {
      static_cast<const Pick *>(data)->sync();
    }, &pick);
    choose->callback([](Fl_Widget *, void *data) {
      static_cast<const Pick *>(data)->open();
    }, &pick);
  }
  auto *message = new Fl_Box(15, 170, layout.window_width - 30, 28);
  message->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_WRAP);
  for (std::size_t index = 0; index < fields.size(); ++index) {
    accessibility::describe_with(*fields[index], *message);
    accessibility::describe_with(*buttons[index], *message);
  }
  bool accepted = false;
  auto *cancel = new Fl_Button(layout.window_width - 250, 205, 110, kit::metric(kit::Metric::control_height), "Cancel");
  cancel->callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
  struct Accept { bool *accepted; std::array<Fl_Input *, 4> *fields; Fl_Box *message; };
  Accept accept_state{&accepted, &fields, message};
  auto *ok = new Fl_Button(layout.window_width - 125, 205, 110, kit::metric(kit::Metric::control_height), "OK");
  ok->callback([](Fl_Widget *widget, void *data) {
    auto &state = *static_cast<Accept *>(data);
    for (std::size_t index = 0; index < state.fields->size(); ++index)
      if (!parse_rgb((*state.fields)[index]->value())) {
        state.message->copy_label((std::string(color_names[index]) +
                                   " must be #RRGGBB; nothing was changed.").c_str());
        state.message->redraw();
        return;
      }
    *state.accepted = true;
    widget->window()->hide();
  }, &accept_state);
  dialog.dialog_actions(*ok, *cancel);
  dialog.end();
  dialog.set_modal();
  dialog.screen_num(owner.screen_num());
  dialog.position(owner.x() + (owner.w() - dialog.w()) / 2,
                  owner.y() + (owner.h() - dialog.h()) / 2);
  dialog.show();
  while (dialog.shown()) Fl::wait();
  if (!accepted) return std::nullopt;
  PanelColorValues result;
  for (std::size_t index = 0; index < fields.size(); ++index)
    result.values[index] = *parse_rgb(fields[index]->value());
  return result;
}

const char *options_text() { return editor_options_text(); }

PanelColorsLayout panel_colors_layout() {
  fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
  int label_width{}, chooser_width{};
  for (const auto *name : color_names) {
    const auto label = std::string(name) + " #RRGGBB";
    label_width = std::max(label_width, static_cast<int>(fl_width(label.c_str())));
    int width = 0, height = 0;
    fl_measure(chooser_label(name).c_str(), width, height);
    chooser_width = std::max(chooser_width, width);
  }
  PanelColorsLayout layout;
  layout.label_width = label_width;
  layout.input_x = 15 + label_width + 12;
  layout.button_x = layout.input_x + input_width + 10;
  const int padding = kit::color_button_label_padding(kit::metric(kit::Metric::control_height));
  layout.button_width = std::max(min_button_width, chooser_width + padding);
  layout.window_width = layout.button_x + layout.button_width + 15;
  return layout;
}

void EditorApp::load_appearance(std::optional<AppearanceLoad> startup_appearance) {
  auto loaded = startup_appearance ? std::move(*startup_appearance) : load_platform_appearance();
  appearance_ = loaded.appearance;
  appearance_error_ = std::move(loaded.error);
  // The default is a preset too, so it is always applied.
  apply_editor_appearance(appearance_, window, profiles, preview);
}


void EditorApp::refresh_desktop_appearance() {
  reapply_editor_desktop_appearance(window, profiles, preview);
}

void EditorApp::open_profiles_folder() {
  const auto directory = session.directory();
  if (directory.empty()) { report(StatusKind::failure, profile_directory_unavailable_reason()); return; }
  if (opener_.running()) { report(StatusKind::information, "The file manager is still starting."); return; }
  const auto path = platform::path_to_utf8(directory).value_or("(path unavailable)");
  if (!(start_folder_for_test_ ? start_folder_for_test_(directory) : opener_.start(directory))) {
    report(StatusKind::failure, "Could not start " + std::string(folder_opener_name()) +
           "; the profiles folder is " + path);
    return;
  }
  opener_path_ = path;
  report(StatusKind::information, "Opening the profiles folder: " + path);
  opener_timer_.start(std::chrono::milliseconds{100});
}

void EditorApp::opener_tick() {
  if (!opener_.running()) return;
  const auto exit = opener_.poll();
  if (!exit) { opener_timer_.start(std::chrono::milliseconds{100}); return; }
  if (exit->accepted_without_process)
    report(StatusKind::information, std::string(folder_opener_name()) +
           " accepted the folder request, but no process exit status is available: " + opener_path_);
  else if (!exit->code || *exit->code != 0)
    report(StatusKind::failure, std::string(folder_opener_name()) +
           " could not open the profiles folder (" +
           (exit->code ? "exit " + std::to_string(*exit->code)
                       : std::string("no exit status")) +
           "); it is " + opener_path_);
  else
    report(StatusKind::success, "Opened the profiles folder: " + opener_path_);
}

void EditorApp::stop_opener() {
  opener_timer_.cancel();
  opener_.stop();
}

} // namespace layerc::editor
