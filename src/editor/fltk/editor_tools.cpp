// Panel colors, editor appearance and opening the profiles folder.
#include "editor_tools.hpp"

#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "editor_app.hpp"
#include "editor_color_chooser.hpp"
#include "editor_style.hpp"
#include "kit/color_button.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "platform/editor_appearance_store.hpp"
#include "platform/product_text.hpp"
#include "profile_mutations.hpp"

#include "layerc/platform/text.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Input.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <utility>

namespace layerc::editor {
namespace {

using kit::metric;
using kit::Metric;
constexpr std::array color_names{"Fill", "Background", "Border", "Text"};

class PanelColorFields final : public Fl_Group, public kit::DialogContent {
public:
  PanelColorFields(const PanelColorValues &original, const std::string &location, bool show_text,
                   std::function<void()> refit)
      : Fl_Group(0, 0, 0, 0), original_(original), location_(location), show_text_(show_text),
        refit_(std::move(refit)) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      auto &row = rows_[i];
      row.index = i;
      row.field = new EditorField<Fl_Input>(0, 0, 0, metric(Metric::control_height));
      row.field->textfont(FL_COURIER);
      row.field->value(format_rgb(original.values[i]).c_str());
      row.label = new kit::RowLabel((std::string(color_names[i]) + " #RRGGBB").c_str(), *row.field);
      insert(*row.label, row.field);
      row.button = new kit::ColorButton(0, 0, 0, metric(Metric::control_height));
      row.button->copy_label(("Choose " + std::string(color_names[i]) + "...").c_str());
      row.field->when(FL_WHEN_CHANGED);
      row.field->callback(
          [](Fl_Widget *widget, void *data) {
            static_cast<PanelColorFields *>(widget->parent())->sync(*static_cast<Row *>(data));
          },
          &row);
      row.button->callback(
          [](Fl_Widget *widget, void *data) {
            static_cast<PanelColorFields *>(widget->parent())->pick(*static_cast<Row *>(data));
          },
          &row);
      sync(row);
    }
    mark_ = new EditorStatusMark(0, 0, 0, 0);
    mark_->kind(StatusKind::failure);
    mark_->hide();
    message_ = new kit::WrappedText(0, 0, 0, 0);
    message_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
    message_->hide();
    for (const auto &row : rows_) {
      accessibility::describe_with(*row.field, *message_);
      accessibility::describe_with(*row.button, *message_);
    }
    end();
  }

  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override {
    const auto [label, hex, button] = columns();
    return label + hex + button + 2 * metric(Metric::gap_dialog);
  }
  [[nodiscard]] int height_for(int width) const override {
    const int rows_height = metric(Metric::row_pitch) * (static_cast<int>(rows_.size()) - 1) +
                            metric(Metric::control_height);
    return error_ ? rows_height + metric(Metric::gap_dialog) +
                        std::max(metric(Metric::status_glyph),
                                 kit::wrapped_height(message_->label(), width - message_inset()))
                  : rows_height;
  }
  void resize(int x, int y, int w, int h) override {
    Fl_Widget::resize(x, y, w, h);
    const auto [label, hex, button] = columns();
    const int gap = metric(Metric::gap_dialog), control = metric(Metric::control_height);
    int top = y;
    for (const auto &row : rows_) {
      row.label->labelsize(kit::body());
      row.field->textsize(kit::body());
      row.button->labelsize(kit::body());
      row.label->resize(x, top, label, control);
      row.field->resize(x + label + gap, top, hex, control);
      row.button->resize(x + label + hex + 2 * gap, top, button, control);
      top += metric(Metric::row_pitch);
    }
    if (error_) {
      top = y + metric(Metric::row_pitch) * (static_cast<int>(rows_.size()) - 1) + control + gap;
      mark_->resize(x, top, metric(Metric::status_glyph), y + h - top);
      message_->labelsize(kit::body());
      message_->resize(x + message_inset(), top, w - message_inset(), y + h - top);
    }
  }

  [[nodiscard]] std::optional<PanelColorValues> accept() {
    PanelColorValues colors;
    for (const auto &row : rows_) {
      const auto color = parse_rgb(row.field->value());
      if (!color) {
        error_ = row.index;
        message_->copy_label(
            (std::string(color_names[row.index]) + " must be #RRGGBB; nothing was changed.")
                .c_str());
        mark_->show();
        message_->show();
        row.field->take_focus();
        refit_();
        return std::nullopt;
      }
      colors.values[row.index] = *color;
    }
    return colors;
  }

  void focus_first() { rows_.front().field->take_focus(); }

private:
  struct Row {
    std::size_t index{};
    Fl_Input *field{};
    kit::RowLabel *label{};
    kit::ColorButton *button{};
  };
  struct Columns {
    int label, hex, button;
  };

  [[nodiscard]] Columns columns() const {
    Columns widths{0, metric(Metric::color_hex_width), metric(Metric::button_min_width)};
    for (const auto &row : rows_) {
      widths.label = std::max(widths.label, kit::text_width(row.label->label()));
      const int text = kit::text_width(row.button->label());
      widths.button = std::max(
          widths.button, text + kit::color_button_label_padding(metric(Metric::control_height)));
    }
    const auto &field = *rows_.front().field;
    fl_font(field.textfont(), kit::body());
    const int hex = static_cast<int>(std::ceil(fl_width("#FFFFFF"))) + Fl::box_dw(field.box()) +
                    2 * metric(Metric::focus_width);
    widths.hex = std::max(widths.hex, hex);
    return widths;
  }
  [[nodiscard]] static int message_inset() {
    return metric(Metric::status_glyph) + metric(Metric::gap_dialog);
  }

  void sync(const Row &row) {
    const auto color = parse_rgb(row.field->value());
    kit::set_color_button(*row.button, color_names[row.index],
                          color.value_or(current_editor_tokens().disabled));
    if (color && error_ == row.index) {
      error_.reset();
      message_->label(nullptr);
      mark_->hide();
      message_->hide();
      refit_();
    }
  }
  void pick(const Row &row) {
    auto colors = original_.values;
    for (const auto &other : rows_)
      colors[other.index] =
          parse_rgb(other.field->value())
              .value_or(other.index == row.index ? current_editor_tokens().disabled
                                                 : colors[other.index]);
    const auto choice =
        overlay_color_choice({colors[0], colors[1], colors[2], colors[3], show_text_},
                             static_cast<OverlayColorPart>(row.index), location_);
    if (const auto color = choose_color(*row.button, choice)) {
      row.field->value(format_rgb(*color).c_str());
      sync(row);
    }
  }

  const PanelColorValues &original_;
  const std::string &location_;
  bool show_text_;
  std::function<void()> refit_;
  std::array<Row, color_names.size()> rows_{};
  EditorStatusMark *mark_{};
  Fl_Box *message_{};
  std::optional<std::size_t> error_;
};

} // namespace

std::optional<PanelColorValues> edit_panel_colors(Fl_Window &owner, const PanelColorValues &current,
                                                  std::string location, const bool show_text) {
  kit::DialogWindow dialog(1, 1, "Panel colors — LayerE");
  std::optional<kit::DialogFrame> frame;
  auto &fields = *new PanelColorFields(current, location, show_text, [&] {
    frame->refit();
    dialog.redraw();
  });
  auto &buttons = *new kit::ButtonRow;
  auto &ok = *new Fl_Button(0, 0, 0, metric(Metric::control_height), "OK");
  auto &cancel = *new Fl_Button(0, 0, 0, metric(Metric::control_height), "Cancel");
  buttons.action(ok);
  buttons.action(cancel);
  buttons.end();
  dialog.end();
  primary_button(ok);
  dialog.dialog_actions(ok, cancel);
  struct Accept {
    PanelColorFields &fields;
    std::optional<PanelColorValues> colors;
  } result{fields, {}};
  ok.callback(
      [](Fl_Widget *widget, void *data) {
        auto &state = *static_cast<Accept *>(data);
        if ((state.colors = state.fields.accept())) widget->window()->hide();
      },
      &result);
  cancel.callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
  dialog.callback([](Fl_Widget *widget, void *) { widget->hide(); });
  dialog.set_modal();
  dialog.screen_num(owner.screen_num());
  dialog.position(owner.x(), owner.y());
  frame.emplace(dialog, fields, buttons, 0, 0, kit::DialogSizing::fixed);
  dialog.position(owner.x() + (owner.w() - dialog.w()) / 2,
                  owner.y() + (owner.h() - dialog.h()) / 2);
  frame->place();
  apply_editor_window_appearance(dialog);
  dialog.show();
  frame->refit();
  fields.focus_first();
  while (dialog.shown()) Fl::wait();
  return result.colors;
}

void EditorApp::load_appearance(std::optional<AppearanceLoad> startup_appearance) {
  auto loaded = startup_appearance ? std::move(*startup_appearance) : load_platform_appearance();
  appearance_ = loaded.appearance;
  appearance_error_ = std::move(loaded.error);
  // The default is a preset too, so it is always applied.
  apply_editor_appearance(appearance_, window, profiles, preview);
  fit_main();
}

void EditorApp::refresh_desktop_appearance() {
  reapply_editor_desktop_appearance(window, profiles, preview);
}

void EditorApp::open_profiles_folder() {
  const auto directory = session.directory();
  if (directory.empty()) {
    report(StatusKind::failure, profile_directory_unavailable_reason());
    return;
  }
  if (opener_.running()) {
    report(StatusKind::information, "The file manager is still starting.");
    return;
  }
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
  if (!exit) {
    opener_timer_.start(std::chrono::milliseconds{100});
    return;
  }
  if (exit->accepted_without_process)
    report(StatusKind::information,
           std::string(folder_opener_name()) +
               " accepted the folder request, but no process exit status is available: " +
               opener_path_);
  else if (!exit->code || *exit->code != 0)
    report(
        StatusKind::failure,
        std::string(folder_opener_name()) + " could not open the profiles folder (" +
            (exit->code ? "exit " + std::to_string(*exit->code) : std::string("no exit status")) +
            "); it is " + opener_path_);
  else
    report(StatusKind::success, "Opened the profiles folder: " + opener_path_);
}

void EditorApp::stop_opener() {
  opener_timer_.cancel();
  opener_.stop();
}

} // namespace layerc::editor
