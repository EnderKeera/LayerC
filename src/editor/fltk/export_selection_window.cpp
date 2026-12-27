#include "export_selection_window.hpp"

#include "appearance_window.hpp"
#include "editor_accessibility.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "literal_text.hpp"
#include "kit/check_box.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace layerc::editor {
namespace {

using kit::metric;
using kit::Metric;
constexpr auto wrapped = FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP | FL_ALIGN_CLIP;
constexpr auto intro_hint =
    "Choose the saved profiles to include. Modules and assets travel with each profile.";
constexpr auto refusal_hint = "Select at least one saved profile.";
constexpr int preferred_width = 440;

Fl_Box &text_line(const char *text = nullptr) {
  auto &line = *new kit::WrappedText(0, 0, 0, 0, text);
  line.align(wrapped);
  return line;
}

} // namespace

struct ExportSelectionDialog::ExportRows final : Fl_Group, kit::DialogContent {
  ExportRows(const std::vector<std::string> &entries, const std::size_t selected,
             Fl_Callback *changed, void *data)
      : Fl_Group(0, 0, 0, 0), changed_(changed), data_(data) {
    const int control = metric(Metric::control_height);
    intro_ = &text_line(intro_hint);
    bulk_ = new kit::ButtonRow;
    const auto bulk_action = [&](const char *label, Fl_Callback *callback) {
      auto &button = *new Fl_Button(0, 0, 0, control, label);
      button.callback(callback, this);
      bulk_->leading(button);
    };
    bulk_action("Select &all",
                [](Fl_Widget *, void *self) { static_cast<ExportRows *>(self)->select(true); });
    bulk_action("Select &none",
                [](Fl_Widget *, void *self) { static_cast<ExportRows *>(self)->select(false); });
    bulk_->end();
    mark_ = new EditorStatusMark(0, 0, 0, 0);
    mark_->hide();
    status_ = &text_line();
    labels_.reserve(entries.size());
    checks_.reserve(entries.size());
    for (std::size_t i{}; i < entries.size(); ++i) {
      auto &text = labels_.emplace_back(review_text(entries[i]));
      auto *check = new kit::CheckBox(0, 0, 0, control);
      check->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_WRAP);
      literal_label(*check, text);
      check->value(i == selected);
      check->callback(changed, data);
      checks_.push_back(check);
    }
    end();
  }

  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override {
    int width = bulk_->width();
    // FLTK wraps between words but not inside them. A long profile name may
    // scroll horizontally rather than hiding any of it.
    fl_font(FL_HELVETICA, kit::body());
    for (const auto &label : labels_)
      width = std::max(width, check_inset() + longest_word(label) + kit::check_ring_margin());
    if (!status_text_.empty())
      width = std::max(width, metric(Metric::status_glyph) + metric(Metric::gap_dialog) +
                                  longest_word(status_text_));
    return width;
  }
  [[nodiscard]] int height_for(int width) const override { return place(0, 0, width, false); }
  [[nodiscard]] bool grows_vertically() const override { return true; }
  void resize(int x, int y, int w, int h) override {
    Fl_Widget::resize(x, y, w, h);
    (void)place(x, y, w, true);
  }

  [[nodiscard]] const std::vector<kit::CheckBox *> &checks() const { return checks_; }
  [[nodiscard]] Fl_Box &status() const { return *status_; }
  [[nodiscard]] const std::string &status_text() const { return status_text_; }
  [[nodiscard]] bool has_selection() const {
    return std::ranges::any_of(checks_,
                               [](const kit::CheckBox *check) { return check->value() != 0; });
  }
  void message(const std::string &text, bool failed) {
    status_text_ = text;
    literal_label(*status_, text);
    if (failed) {
      mark_->kind(StatusKind::failure);
      mark_->show();
    } else {
      mark_->hide();
    }
  }
  void focus_first() {
    if (!checks_.empty()) checks_.front()->take_focus();
  }

private:
  static int longest_word(std::string_view remaining) {
    int width = 0;
    while (!remaining.empty()) {
      const auto space = remaining.find(' ');
      const auto word = remaining.substr(0, space);
      width = std::max(
          width, static_cast<int>(std::ceil(fl_width(word.data(), static_cast<int>(word.size())))));
      if (space == std::string_view::npos) break;
      remaining.remove_prefix(space + 1);
    }
    return width;
  }

  static int check_inset() { return kit::check_label_offset(); }

  int place(int x, int y, int w, bool layout) const {
    const int gap = metric(Metric::gap_dialog), control = metric(Metric::control_height);
    int top = y;
    const auto size = [&](Fl_Widget &widget, int left, int width, int height) {
      if (!layout) return;
      widget.labelsize(kit::body());
      widget.resize(x + left, top, width, height);
    };
    const int intro_height = kit::wrapped_height(intro_hint, w);
    size(*intro_, 0, w, intro_height);
    top += intro_height + gap;
    size(*bulk_, 0, w, control);
    top += control;
    if (mark_->visible()) {
      const int status_left = metric(Metric::status_glyph) + gap;
      const int status_height = std::max(
          metric(Metric::status_glyph), kit::wrapped_height(status_text_.c_str(), w - status_left));
      top += gap;
      size(*mark_, 0, metric(Metric::status_glyph), status_height);
      size(*status_, status_left, w - status_left, status_height);
      top += status_height;
    }
    for (std::size_t i{}; i < checks_.size(); ++i) {
      top += gap;
      const int label_width = w - check_inset() - kit::check_ring_margin();
      const int check_height =
          std::max(control, kit::wrapped_height(labels_[i].c_str(), label_width));
      size(*checks_[i], 0, w, check_height);
      top += check_height;
    }
    return top - y;
  }
  void select(bool included) {
    for (auto *check : checks_) check->value(included);
    changed_(this, data_);
  }

  Fl_Box *intro_{}, *status_{};
  EditorStatusMark *mark_{};
  kit::ButtonRow *bulk_{};
  std::vector<std::string> labels_;
  std::vector<kit::CheckBox *> checks_;
  std::string status_text_{};
  Fl_Callback *changed_{};
  void *data_{};
};

void ExportSelectionDialog::build(const std::vector<std::string> &entries,
                                  const std::size_t selected, Fl_Window *owner,
                                  EditorAccessibility *a11y) {
  a11y_ = a11y;
  rows_ = new ExportRows(
      entries, selected,
      [](Fl_Widget *, void *self) { static_cast<ExportSelectionDialog *>(self)->changed(); }, this);
  for (auto *check : rows_->checks()) profiles.push_back(check);
  auto &buttons = *new kit::ButtonRow;
  const int control = metric(Metric::control_height);
  export_ = new Fl_Button(0, 0, 0, control, "&Export");
  auto &cancel = *new Fl_Button(0, 0, 0, control, "&Cancel");
  buttons.action(*export_);
  buttons.action(cancel);
  buttons.end();
  end();
  export_->callback(
      [](Fl_Widget *, void *self) { static_cast<ExportSelectionDialog *>(self)->apply(); }, this);
  cancel.callback([](Fl_Widget *button, void *) { button->window()->hide(); });
  callback([](Fl_Widget *window, void *) { window->hide(); });
  primary_button(*export_);
  dialog_actions(*export_, cancel);
  set_modal();
  if (owner) {
    screen_num(owner->screen_num());
    position(owner->x(), owner->y());
  }
  frame_.emplace(*this, *rows_, buttons, preferred_width, 0, kit::DialogSizing::resizable);
  if (owner) position(owner->x() + (owner->w() - w()) / 2, owner->y() + (owner->h() - h()) / 2);
  frame_->place();
  apply_editor_window_appearance(*this);
}

void ExportSelectionDialog::run() {
  show();
  frame_->refit();
  rows_->focus_first();
  while (shown()) Fl::wait();
}

void ExportSelectionDialog::changed() {
  if (!refused_ || !rows_->has_selection()) return;
  refused_ = false;
  rows_->message({}, false);
  frame_->refit();
  redraw();
}

void ExportSelectionDialog::apply() {
  std::vector<std::size_t> rows;
  for (std::size_t i{}; i < profiles.size(); ++i)
    if (profiles[i]->value()) rows.push_back(i);
  if (rows.empty()) {
    refuse();
    return;
  }
  refused_ = false;
  selection = std::move(rows);
  hide();
}

void ExportSelectionDialog::refuse() {
  refused_ = true;
  rows_->message(refusal_hint, true);
  frame_->refit();
  rows_->focus_first();
  if (auto *scroll = dynamic_cast<EditorScroll *>(rows_->group().parent()))
    scroll->reveal(rows_->status());
  redraw();
  if (a11y_) a11y_->announce(&rows_->status(), rows_->status_text());
}

} // namespace layerc::editor
