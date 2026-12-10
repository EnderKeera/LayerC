#include "prompt_dialog.hpp"

#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "editor_style.hpp"
#include "literal_text.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

namespace layerc::editor {
namespace {

constexpr int preferred_logical_width = 420;
constexpr int minimum_logical_width = 240;
constexpr int widest_word_logical_width = 560;

// Widest unbreakable run, so a long path or name never draws past the edge.
int widest_word(std::string_view text) {
  int widest{};
  while (!text.empty()) {
    const auto end = text.find_first_of(" \n");
    const auto word = text.substr(0, end);
    if (!word.empty()) {
      const std::string piece(word);
      widest = std::max(widest, static_cast<int>(fl_width(piece.c_str())));
    }
    if (end == std::string_view::npos) break;
    text.remove_prefix(end + 1);
  }
  return widest;
}

class PromptContent final : public Fl_Group, public kit::DialogContent {
public:
  explicit PromptContent(const PromptRequest &request)
      : Fl_Group(0, 0, 0, 0), text_value_(request.text) {
    if (request.mark) {
      mark_ = new EditorStatusMark(0, 0, 0, 0);
      mark_->kind(*request.mark);
    }
    text_ = new kit::WrappedText(0, 0, 0, 0);
    text_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
    literal_label(*text_, request.text);
    if (request.input) {
      input_ = new EditorField<Fl_Input>(0, 0, 0, kit::metric(kit::Metric::control_height));
      input_->value(request.input->c_str());
      accessibility::set_accessible_name(*input_, request.title);
      accessibility::describe_with(*input_, *text_);
    }
    end();
  }

  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] Fl_Box &text() noexcept { return *text_; }
  [[nodiscard]] Fl_Input *input() noexcept { return input_; }

  [[nodiscard]] int minimum_width() const override {
    fl_font(FL_HELVETICA, kit::body());
    const int word = std::min(widest_word(text_value_), kit::scaled(widest_word_logical_width));
    return std::max(kit::scaled(minimum_logical_width), indent() + word);
  }

  [[nodiscard]] int height_for(const int width) const override {
    return place(0, 0, width, false);
  }

  void resize(const int x, const int y, const int w, const int h) override {
    Fl_Group::resize(x, y, w, h);
    (void)place(x, y, w, true);
  }

private:
  [[nodiscard]] int indent() const {
    return mark_ ? kit::metric(kit::Metric::status_glyph) + kit::metric(kit::Metric::gap_dialog)
                 : 0;
  }

  [[nodiscard]] int place(const int x, const int y, const int w, const bool apply) const {
    const int gap = kit::metric(kit::Metric::gap_dialog);
    const int glyph = kit::metric(kit::Metric::status_glyph);
    const int lead = indent();
    const int text_w = std::max(1, w - lead);
    int text_h = kit::wrapped_height(text_->label(), text_w);
    if (mark_) text_h = std::max(text_h, glyph);
    if (apply) {
      if (mark_) mark_->resize(x, y, glyph, glyph);
      text_->resize(x + lead, y, text_w, text_h);
    }
    int cy = y + text_h;
    if (input_) {
      const int control = kit::metric(kit::Metric::control_height);
      cy += gap;
      if (apply) input_->resize(x, cy, w, control);
      cy += control;
    }
    return cy - y;
  }

  std::string text_value_;
  EditorStatusMark *mark_{};
  kit::WrappedText *text_{};
  Fl_Input *input_{};
};

class PromptDialog final : public kit::DialogWindow {
public:
  PromptDialog(const PromptRequest &request, Fl_Window *owner)
      : kit::DialogWindow(1, 1, nullptr) {
    copy_label(request.title.c_str());
    begin();
    content_ = new PromptContent(request);
    auto &row = *new kit::ButtonRow;
    const int control = kit::metric(kit::Metric::control_height);
    std::vector<std::string> labels = request.buttons;
    if (labels.empty()) labels.emplace_back("OK");
    for (const auto &text : labels) {
      auto *button = new Fl_Button(0, 0, 0, control);
      literal_label(*button, text);
      button->callback(
          [](Fl_Widget *widget, void *self) {
            static_cast<PromptDialog *>(self)->choose(widget);
          },
          this);
      row.action(*button);
      buttons_.push_back(button);
    }
    row.end();
    end();
    const int last = static_cast<int>(buttons_.size()) - 1;
    cancel_ = request.cancel_index >= 0 && request.cancel_index <= last ? request.cancel_index
                                                                        : last;
    result_ = cancel_;
    primary_button(*buttons_.front());
    dialog_actions(*buttons_.front(), *buttons_[static_cast<std::size_t>(cancel_)]);
    accessibility::describe_with(*buttons_.front(), content_->text());
    callback(
        [](Fl_Widget *, void *self) {
          auto &dialog = *static_cast<PromptDialog *>(self);
          dialog.result_ = dialog.cancel_;
          dialog.hide();
        },
        this);
    set_modal();
    if (owner) {
      screen_num(owner->screen_num());
      position(owner->x(), owner->y());
    }
    frame_.emplace(*this, *content_, row, preferred_logical_width, 0, kit::DialogSizing::fixed);
    if (owner) position(owner->x() + (owner->w() - w()) / 2, owner->y() + (owner->h() - h()) / 2);
    frame_->place();
    apply_editor_window_appearance(*this);
  }

  [[nodiscard]] PromptResult run() {
    show();
    frame_->refit();
    if (auto *input = content_->input()) {
      input->take_focus();
      input->insert_position(input->size(), 0);
    } else {
      buttons_.front()->take_focus();
    }
    while (shown()) Fl::wait();
    PromptResult result{result_, {}};
    if (const auto *input = content_->input(); input && input->value()) result.input = input->value();
    return result;
  }

private:
  void choose(Fl_Widget *widget) {
    const auto found = std::find(buttons_.begin(), buttons_.end(), widget);
    if (found != buttons_.end()) result_ = static_cast<int>(found - buttons_.begin());
    hide();
  }

  PromptContent *content_{};
  std::vector<Fl_Button *> buttons_;
  int cancel_{};
  int result_{};
  std::optional<kit::DialogFrame> frame_;
};

} // namespace

PromptResult run_prompt(const PromptRequest &request) {
  Fl_Window *owner = request.owner;
  if (!owner) owner = Fl::modal();
  if (!owner) owner = Fl::first_window();
  PromptDialog dialog(request, owner);
  return dialog.run();
}

bool confirm_prompt(Fl_Window *owner, std::string title, std::string text, std::string action) {
  PromptRequest request;
  request.owner = owner;
  request.title = std::move(title);
  request.text = std::move(text);
  request.buttons = {std::move(action), "Cancel"};
  return run_prompt(request).button == 0;
}

void message_prompt(Fl_Window *owner, std::string title, std::string text, const StatusKind mark) {
  PromptRequest request;
  request.owner = owner;
  request.title = std::move(title);
  request.text = std::move(text);
  request.buttons = {"OK"};
  request.mark = mark;
  (void)run_prompt(request);
}

} // namespace layerc::editor
