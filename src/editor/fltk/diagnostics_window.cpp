#include "diagnostics_window.hpp"
#include "appearance_window.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "kit/status.hpp"
#include "editor_promise_text.hpp"
#include "platform/editor_options.hpp"
#include "platform/product_text.hpp"
#include "runtime_diagnostics_view.hpp"
#include "layerc/core/version.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/fl_draw.H>

#include "layerc/core/json.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace layerc::editor {
namespace {
using kit::Metric;
using kit::metric;

constexpr auto empty_title = "No snapshot yet.";
constexpr auto empty_hint = "LayerD reports one while it runs.";
constexpr Fl_Align wrapped_left = FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_INSIDE | FL_ALIGN_WRAP;

class DiagnosticLabel final : public Fl_Box, public PaintedTextSource {
public:
  DiagnosticLabel(const char *label, FixedInk ink, PaintedPurpose purpose)
      : Fl_Box(0, 0, 0, 0, label), text_{ink, PaintedGround::beneath, purpose, false} {
    align(wrapped_left);
  }
  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    return {&text_, 1};
  }

private:
  void draw() override {
    const auto saved = labelcolor();
    labelcolor(kit::fl_of(fixed_ink(current_editor_tokens(), text_.ink)));
    Fl_Box::draw();
    labelcolor(saved);
  }
  PaintedText text_;
};

class DiagnosticValue final : public Fl_Box {
public:
  explicit DiagnosticValue(const char *label = nullptr) : Fl_Box(0, 0, 0, 0, label) {
    align(wrapped_left);
  }
  void unavailable(bool value) { unavailable_ = value; }

private:
  void draw() override {
    const auto saved = labelcolor();
    if (unavailable_) labelcolor(kit::fl_of(kit::control_ink(EditorRole::label).disabled));
    Fl_Box::draw();
    labelcolor(saved);
  }
  bool unavailable_{};
};

class StatusWord final : public Fl_Box, public PaintedTextSource {
public:
  StatusWord() : Fl_Box(0, 0, 0, 0) {
    align(wrapped_left);
    labelfont(FL_HELVETICA_BOLD);
  }

  void set(StatusKind kind, const char *word) {
    kind_ = kind;
    label(word);
    if (word)
      show();
    else
      hide();
  }

  [[nodiscard]] int preferred_width() const {
    fl_font(labelfont(), kit::body());
    return inset() + static_cast<int>(std::ceil(fl_width(label())));
  }

  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    // The connection or worker can change state without another Apply.
    static constexpr std::array inks{PaintedText{FixedInk::yes, PaintedGround::beneath,
                                                 PaintedPurpose::diagnostics_status, false},
                                     PaintedText{FixedInk::no, PaintedGround::beneath,
                                                 PaintedPurpose::diagnostics_status, false},
                                     PaintedText{FixedInk::warning, PaintedGround::beneath,
                                                 PaintedPurpose::diagnostics_status, false},
                                     PaintedText{FixedInk::accent_2, PaintedGround::beneath,
                                                 PaintedPurpose::diagnostics_status, false}};
    return inks;
  }

private:
  static int inset() { return metric(Metric::status_glyph) + metric(Metric::gap_dialog) / 2; }
  void draw() override {
    const int glyph = metric(Metric::status_glyph);
    kit::paint_status_glyph(kind_, x(), y() + (h() - glyph) / 2);
    fl_font(labelfont(), kit::body());
    fl_color(kit::fl_of(fixed_ink(current_editor_tokens(), kit::status_ink(kind_))));
    fl_draw(label(), x() + inset(), y(), std::max(1, w() - inset()), h(),
            wrapped_left | FL_ALIGN_CLIP, nullptr, 0);
  }
  StatusKind kind_{StatusKind::none};
};

class DiagnosticsOutput final : public EditorField<Fl_Multiline_Output>, public PaintedTextSource {
public:
  using EditorField<Fl_Multiline_Output>::EditorField;

  void empty(bool state) {
    empty_ = state;
    if (state) value("No snapshot yet.\nLayerD reports one while it runs.");
  }

  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    static constexpr std::array inks{PaintedText{FixedInk::secondary, PaintedGround::own_fill,
                                                 PaintedPurpose::diagnostics_empty_title, false},
                                     PaintedText{FixedInk::subtext, PaintedGround::own_fill,
                                                 PaintedPurpose::diagnostics_empty_hint, false}};
    return inks;
  }

private:
  void draw() override {
    if (!empty_) {
      EditorField<Fl_Multiline_Output>::draw();
      return;
    }
    draw_box();
    const int padding = metric(Metric::gap_dialog);
    const int width = std::max(1, w() - 2 * padding);
    const int title_height = kit::wrapped_height(empty_title, width);
    const int hint_height = kit::wrapped_height(empty_hint, width);
    const int top = y() + (h() - title_height - hint_height - padding / 2) / 2;
    const auto tokens = current_editor_tokens();
    const Fl_Align align = FL_ALIGN_CENTER | FL_ALIGN_WRAP | FL_ALIGN_CLIP;
    fl_font(FL_HELVETICA, kit::body());
    fl_color(kit::fl_of(tokens.secondary));
    fl_draw(empty_title, x() + padding, top, width, title_height, align, nullptr, 0);
    fl_color(kit::fl_of(tokens.subtext));
    fl_draw(empty_hint, x() + padding, top + title_height + padding / 2, width, hint_height, align,
            nullptr, 0);
    if (Fl::focus() == this && visible_focus() && Fl::visible_focus())
      draw_editor_focus(x(), y(), w(), h());
  }
  bool empty_{true};
};

struct WorkArea {
  int x{}, y{}, width{}, height{}, side{}, top{};
  float scale{};
  bool operator==(const WorkArea &) const = default;
};

[[nodiscard]] WorkArea work_area(Fl_Window &window) {
  WorkArea work;
  const int screen = window.screen_num();
  Fl::screen_work_area(work.x, work.y, work.width, work.height, screen);
  work.side = std::max(0, (window.decorated_w() - window.w()) / 2);
  work.top = std::max(0, window.decorated_h() - window.h() - work.side);
  work.scale = Fl::screen_scale(screen);
  return work;
}

// Native read-only text retains selection, copying and caret navigation
// even when the work area is too short to show the entire value.
class TextDialog final : public kit::DialogWindow {
public:
  TextDialog(Fl_Window &owner, const char *title, const std::string &text,
             const std::string &copy_text)
      : DialogWindow(1, 1, title), copy_text_(copy_text) {
    output_ = new DialogProse(title);
    output_->labeltype(FL_NO_LABEL);
    output_->value(text.c_str());

    buttons_ = new kit::ButtonRow;
    const int control = metric(Metric::control_height);
    if (!copy_text.empty()) {
      auto &copy = *new Fl_Button(0, 0, 0, control, "&Copy details");
      buttons_->leading(copy);
      copy.callback(
          [](Fl_Widget *widget, void *data) {
            auto &self = *static_cast<TextDialog *>(data);
            const auto &details = self.copy_text_;
            Fl::copy(details.c_str(), static_cast<int>(details.size()), 1);
            self.copied_ = true;
            widget->window()->hide();
          },
          this);
    }
    auto &close = *new Fl_Button(0, 0, 0, control, "Close");
    buttons_->action(close);
    primary_button(close);
    close.callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
    dialog_actions(close, close);
    buttons_->end();
    end();
    resizable(output_);
    set_modal();
    screen_num(owner.screen_num());
    apply_editor_window_appearance(*this);
    const int center_x = owner.x() + owner.w() / 2;
    const int center_y = owner.y() + owner.h() / 2;
    fit(work_area(*this), center_x, center_y, kit::scaled(560), 0);
    show();
    fit(work_area(*this), center_x, center_y, w(), 0);
    close.take_focus();

    subscription_ = kit::subscribe_metrics_changed([this] {
      if (shown()) refit();
    });
    Fl::add_check(check_work_area, this);
  }

  ~TextDialog() override {
    Fl::remove_check(check_work_area, this);
    kit::unsubscribe_metrics_changed(subscription_);
  }

  void resize(int x, int y, int width, int height) override {
    if (fitting_ || !shown() || (w() == width && h() == height))
      Fl_Double_Window::resize(x, y, width, height);
    else
      fit(work_area(*this), x, y, width, height);
  }

  [[nodiscard]] bool copied() const noexcept { return copied_; }

private:
  static void check_work_area(void *data) {
    auto &self = *static_cast<TextDialog *>(data);
    if (self.shown() && self.fitted_area_ != work_area(self)) self.refit();
  }

  void refit() { fit(work_area(*this), x(), y(), w(), h()); }

  [[nodiscard]] int text_height(const int width) const {
    return kit::field_text_height(*output_, output_->value(), width) + metric(Metric::outline);
  }

  void fit(WorkArea work, int x, int y, int requested_width, int requested_height) {
    fitting_ = true;
    fitted_area_ = work;
    const int margin = metric(Metric::margin);
    const int gap = metric(Metric::gap_main);
    const int control = metric(Metric::control_height);
    const int chrome = 2 * margin + gap + control;
    const int max_width = std::max(2 * margin + 1, work.width - 2 * work.side);
    const int min_width = std::min(
        max_width, 2 * margin + std::max(buttons_->width(), kit::text_width(label()) +
                                                                metric(Metric::button_text_pad)));
    const int width = std::clamp(requested_width, min_width, max_width);
    const int max_height = std::max(chrome + 1, work.height - work.top - work.side);
    output_->textsize(kit::body());
    const int min_height =
        std::min(max_height, chrome + std::max(control, text_height(max_width - 2 * margin)));
    const int height = std::clamp(requested_height > 0 ? requested_height
                                                       : chrome + text_height(width - 2 * margin),
                                  min_height, max_height);
    if (!requested_height) {
      x -= width / 2;
      y -= height / 2;
    }
    const int left = work.x + work.side, top = work.y + work.top;
    size_range(min_width, min_height, max_width, max_height);
    Fl_Double_Window::resize(
        std::clamp(x, left, std::max(left, work.x + work.width - width - work.side)),
        std::clamp(y, top, std::max(top, work.y + work.height - height - work.side)), width,
        height);
    output_->resize(margin, margin, width - 2 * margin, height - chrome);
    buttons_->resize(margin, height - margin - control, width - 2 * margin, control);
    redraw();
    fitting_ = false;
  }

  const std::string &copy_text_;
  bool copied_{};
  Fl_Multiline_Output *output_{};
  kit::ButtonRow *buttons_{};
  WorkArea fitted_area_{};
  kit::MetricsSubscription subscription_{};
  bool fitting_{};
};

std::string join_details(const RuntimeDiagnosticsView &view) {
  std::string text;
  // The window shows the summary in its own rows, so only the lines after it.
  for (std::size_t i = view.summary.size(); i < view.lines.size(); ++i) {
    if (view.lines[i].empty() && text.empty()) continue;
    if (!text.empty()) text += '\n';
    text += view.lines[i];
  }
  return text;
}
} // namespace

class DiagnosticsWindow::View final : public kit::DialogWindow {
public:
  explicit View(DiagnosticsWindow &owner)
      : DialogWindow(kit::scaled(640), kit::scaled(400), "Runtime diagnostics — LayerE") {
    scroll_ = new EditorScroll(0, 0, 0, 0);
    scroll_->scrollbar.hide();
    scroll_->hscrollbar.hide();
    content_ = new Fl_Group(0, 0, 0, 0);
    intro_ = new DiagnosticLabel(
        "LayerD’s health and a one-time snapshot. Nothing is kept after this window closes.",
        FixedInk::subtext, PaintedPurpose::diagnostics_intro);
    for (auto &row : rows_) {
      row.label =
          new DiagnosticLabel(nullptr, FixedInk::secondary, PaintedPurpose::diagnostics_label);
      row.status = new StatusWord;
      row.value = new DiagnosticValue;
    }

    mode_ = new Fl_Group(0, 0, 0, 0);
    heading_ = new DiagnosticValue("Details");
    heading_->labelfont(FL_HELVETICA_BOLD);
    heading_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    const int control = metric(Metric::control_height);
    summary_ = new kit::RadioButton(0, 0, 0, control, "&Summary");
    raw_ = new kit::RadioButton(0, 0, 0, control, "Raw &JSON");
    for (auto *button : {summary_, raw_}) {
      button->type(FL_RADIO_BUTTON);
      button->callback([](Fl_Widget *widget, void *) {
        static_cast<View *>(widget->window())->update_details();
      });
    }
    summary_->setonly();
    mode_->end();

    details_ = new DiagnosticsOutput(0, 0, 0, 0, "Runtime diagnostics");
    details_->labeltype(FL_NO_LABEL);
    details_->textfont(FL_COURIER);
    content_->end();
    scroll_->end();

    buttons_ = new kit::ButtonRow;
    auto *refresh = new Fl_Button(0, 0, 0, control, "&Refresh snapshot");
    refresh->callback(
        [](Fl_Widget *, void *data) { static_cast<DiagnosticsWindow *>(data)->refresh(); }, &owner);
    buttons_->leading(*refresh);
    retry_ = new Fl_Button(0, 0, 0, control, "Retry &visual");
    retry_->callback(
        [](Fl_Widget *, void *data) { static_cast<DiagnosticsWindow *>(data)->retry_visual(); },
        &owner);
    buttons_->leading(*retry_);
    copy_ = new Fl_Button(0, 0, 0, control, "&Copy raw JSON");
    copy_->callback(
        [](Fl_Widget *, void *data) {
          const auto &json = static_cast<DiagnosticsWindow *>(data)->raw_json();
          if (!json.empty()) Fl::copy(json.data(), static_cast<int>(json.size()), 1);
        },
        &owner);
    buttons_->leading(*copy_);
    close_ = new Fl_Button(0, 0, 0, control, "Close");
    buttons_->action(*close_);
    buttons_->end();
    end();

    primary_button(*close_);
    dialog_actions(*close_, *close_);
    const auto close =
        +[](Fl_Widget *, void *data) { static_cast<DiagnosticsWindow *>(data)->hide(); };
    close_->callback(close, &owner);
    callback(close, &owner);
    resizable(scroll_);
    set_non_modal();
    metrics_ = kit::subscribe_metrics_changed([this] {
      if (shown()) refit();
    });
    Fl::add_check(check_area, this);
  }

  ~View() override {
    Fl::remove_check(check_area, this);
    kit::unsubscribe_metrics_changed(metrics_);
  }

  void present(Fl_Window *owner) {
    if (owner) {
      screen_num(owner->screen_num());
      position(owner->x() + (owner->w() - w()) / 2, owner->y() + (owner->h() - h()) / 2);
    }
    refit();
    show();
    refit(); // Decorations can become measurable only after show.
    close_->take_focus();
  }

  void update(const RuntimeDiagnosticsView &view, const std::string &snapshot, bool can_retry,
              bool select_summary) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      auto &row = rows_[i];
      const auto &data = view.summary[i];
      row.label->label(data.label);
      row.status->set(data.kind, data.status);
      row.value->copy_label(data.text.c_str());
      row.value->unavailable(data.unavailable);
    }
    if (snapshot.empty() || select_summary) summary_->setonly();
    for (auto *button :
         {static_cast<Fl_Button *>(summary_), static_cast<Fl_Button *>(raw_), copy_}) {
      if (snapshot.empty())
        button->deactivate();
      else
        button->activate();
    }
    if (can_retry)
      retry_->show();
    else
      retry_->hide();
    empty_ = snapshot.empty();
    summary_text_ = join_details(view);
    raw_text_ = !empty_ ? core::json::format(snapshot) : std::string{};
    std::erase(raw_text_, '\r');
    update_details();
    apply_editor_window_appearance(*this);
    refit();
  }

  void resize(int x, int y, int width, int height) override {
    if (fitting_ || (width == w() && height == h())) {
      Fl_Double_Window::resize(x, y, width, height);
      return;
    }
    fit(work_area(*this), x, y, width, height);
  }

private:
  struct SummaryRow {
    DiagnosticLabel *label{};
    StatusWord *status{};
    DiagnosticValue *value{};
  };

  static void check_area(void *data) {
    auto &self = *static_cast<View *>(data);
    if (self.shown() && self.fitted_ != work_area(self)) self.refit();
  }

  void refit() { fit(work_area(*this), x(), y(), w(), h()); }

  void update_details() {
    details_->empty(empty_);
    if (!empty_) details_->value(raw_->value() ? raw_text_.c_str() : summary_text_.c_str());
    details_->wrap(!raw_->value());
    details_->redraw();
  }

  [[nodiscard]] int layout_contents(int x, int y, int width, int details_height, bool place) {
    const int top = y;
    const int gap = metric(Metric::gap_dialog);
    const int control = metric(Metric::control_height);
    const int label_width = metric(Metric::diagnostics_label);
    const int value_width = width - label_width - gap;
    const auto put = [&](Fl_Widget &widget, int left, int w, int h) {
      if (!place) return;
      widget.labelsize(kit::body());
      widget.resize(left, y, w, h);
    };

    const int intro_height = kit::wrapped_height(intro_->label(), width);
    put(*intro_, x, width, intro_height);
    y += intro_height + metric(Metric::section_gap);
    for (const auto &row : rows_) {
      if (!row.value->label()) continue; // Before the first snapshot query.
      const int status_width = row.status->label() ? row.status->preferred_width() : 0;
      const int start = x + label_width + gap;
      const int value_space = std::min(label_width, kit::text_width(row.value->label()));
      const bool beside = status_width == 0 || status_width + gap + value_space <= value_width;
      const int inset = beside && status_width != 0 ? status_width + gap : 0;
      const int word_height =
          row.status->label() ? kit::wrapped_height(row.status->label(), std::max(1, value_width))
                              : 0;
      const int value_height = kit::wrapped_height(row.value->label(), value_width - inset);
      const int label_height = kit::wrapped_height(row.label->label(), label_width);
      put(*row.label, x, label_width, label_height);
      put(*row.status, start, std::min(status_width, value_width), word_height);
      if (!beside) y += word_height;
      put(*row.value, start + inset, value_width - inset, value_height);
      y += beside ? std::max({word_height, value_height, label_height})
                  : std::max(value_height, label_height - word_height);
      y += gap;
    }
    y += metric(Metric::section_gap) - gap;

    fl_font(heading_->labelfont(), kit::body());
    const int heading = static_cast<int>(std::ceil(fl_width(heading_->label())));
    const int summary = radio_width(*summary_), raw = radio_width(*raw_);
    const bool inline_heading = heading + summary + raw + 2 * gap <= width;
    if (place) mode_->resize(x, y, width, inline_heading ? control : 2 * control);
    put(*heading_, x, heading, control);
    if (!inline_heading) y += control;
    const int radios = inline_heading ? x + heading + gap : x;
    put(*summary_, radios, summary, control);
    put(*raw_, radios + summary + gap, raw, control);
    y += control + gap;
    put(*details_, x, width, details_height);
    return y - top + details_height;
  }

  static int radio_width(const Fl_Button &radio) {
    return kit::check_label_offset() + kit::text_width(radio.label()) + kit::check_ring_margin();
  }

  void fit(WorkArea work, int x, int y, int requested_width, int requested_height) {
    fitting_ = true;
    fitted_ = work;
    const int padding = metric(Metric::margin);
    const int gap = metric(Metric::gap_dialog);
    const int control = metric(Metric::control_height);
    const int chrome = 2 * padding + gap + control;
    const int track = Fl::scrollbar_size();
    const int details_min = metric(Metric::diagnostics_details);
    int value_min = kit::text_width("Unavailable");
    for (const auto &row : rows_)
      if (row.status->label()) value_min = std::max(value_min, row.status->preferred_width());
    const int form_min = std::max(metric(Metric::diagnostics_label) + gap + value_min,
                                  radio_width(*summary_) + gap + radio_width(*raw_));
    const int width_cap = std::max(1, work.width - 2 * work.side);
    const int width_min =
        std::min(width_cap, 2 * padding + std::max(buttons_->width(), form_min + track));
    const int width = std::clamp(requested_width, width_min, width_cap);
    const int height_cap = std::max(chrome + 1, work.height - work.top - work.side);
    const int height_min = std::min(height_cap, chrome + metric(Metric::row_pitch) + details_min);
    const int height = std::clamp(requested_height, height_min, height_cap);
    const int view_width = std::max(1, width - 2 * padding), view_height = height - chrome;
    // If wrapping makes the form taller than the viewport, remeasure at the
    // narrower width left by the scrollbar. Grow only the detail box otherwise.
    int form_width = std::max(form_min, view_width);
    int natural = layout_contents(0, 0, form_width, details_min, false);
    const bool vertical = natural + (form_width > view_width ? track : 0) > view_height;
    if (vertical) {
      form_width = std::max(form_min, view_width - track);
      natural = layout_contents(0, 0, form_width, details_min, false);
    }
    const bool horizontal = form_width > view_width - (vertical ? track : 0);
    const int room = std::max(0, view_height - (horizontal ? track : 0) - natural);
    const int left = work.x + work.side, top = work.y + work.top;
    size_range(width_min, height_min);
    Fl_Double_Window::resize(
        std::clamp(x, left, std::max(left, work.x + work.width - width - work.side)),
        std::clamp(y, top, std::max(top, work.y + work.height - height - work.side)), width,
        height);
    const int old_x = scroll_->xposition(), old_y = scroll_->yposition();
    scroll_->scroll_to(0, 0);
    scroll_->resize(padding, padding, view_width, view_height);
    content_->resize(padding, padding, form_width, natural + room);
    (void)layout_contents(padding, padding, form_width, details_min + room, true);
    scroll_->scroll_to(
        std::clamp(old_x, 0, std::max(0, form_width - view_width + (vertical ? track : 0))),
        std::clamp(old_y, 0, std::max(0, natural + room - view_height + (horizontal ? track : 0))));
    buttons_->resize(padding, padding + view_height + gap, view_width, control);
    details_->textsize(kit::body());
    redraw();
    fitting_ = false;
  }

  EditorScroll *scroll_{};
  Fl_Group *content_{}, *mode_{};
  DiagnosticLabel *intro_{};
  DiagnosticValue *heading_{};
  std::array<SummaryRow, 4> rows_{};
  Fl_Round_Button *summary_{}, *raw_{};
  DiagnosticsOutput *details_{};
  kit::ButtonRow *buttons_{};
  Fl_Button *retry_{}, *copy_{}, *close_{};
  std::string summary_text_, raw_text_;
  std::optional<WorkArea> fitted_;
  kit::MetricsSubscription metrics_{};
  bool empty_{true}, fitting_{};
};

DiagnosticsWindow::DiagnosticsWindow(std::function<DaemonStatus()> status,
                                     std::function<DaemonCommandResult()> retry)
    : status_(std::move(status)), retry_(std::move(retry)) {}
DiagnosticsWindow::~DiagnosticsWindow() = default;

void DiagnosticsWindow::show() {
  if (window_) {
    window_->show();
    return;
  }
  auto *owner = Fl::first_window();
  window_ = std::make_unique<View>(*this);
  refresh();
  window_->present(owner);
}

void DiagnosticsWindow::hide() {
  // Close can run inside the window or a child callback. Let FLTK destroy
  // the view after dispatch has unwound, not while one of its methods is active.
  if (auto *view = window_.release()) Fl::delete_widget(view);
  std::string{}.swap(raw_json_);
  retry_outcome_.clear();
}

bool DiagnosticsWindow::shown() const { return window_ && window_->shown() != 0; }

void DiagnosticsWindow::refresh() {
  if (!window_) return;
  auto status = status_();
  raw_json_ = std::move(status.payload_json);
  auto view = runtime_diagnostics_view(raw_json_, status.running, status.running);
  auto &last_error = view.summary.back().text;
  if (!status.running) {
    if (raw_json_.empty())
      last_error = status.summary();
    else
      last_error += "\n" + status.summary();
  } else if (!status.error.empty())
    last_error += "\nStatus problem: " + status.error;
  if (view.lines.size() == view.summary.size() && !raw_json_.empty())
    view.lines.push_back(last_error);
  if (!retry_outcome_.empty()) {
    if (raw_json_.empty())
      last_error += "\n" + retry_outcome_;
    else
      view.lines.push_back(retry_outcome_);
  }
  window_->update(view, raw_json_, daemon_retry_supported() && status.running && view.retry_visual,
                  !retry_outcome_.empty());
  retry_outcome_.clear();
}

void DiagnosticsWindow::retry_visual() {
  const auto result = retry_();
  retry_outcome_ = (result.state == DaemonCommandState::acknowledged ? "Visual retry: "
                                                                     : "Visual retry failed: ") +
                   result.text;
  refresh();
}

bool show_text_dialog(Fl_Window &owner, const char *title, const std::string &text,
                      const std::string &copy_text) {
  TextDialog dialog(owner, title, text, copy_text);
  while (dialog.shown()) Fl::wait();
  return dialog.copied();
}

bool show_about_dialog(Fl_Window &owner, const std::string &daemon_summary,
                       const std::string &accessibility) {
#ifdef NDEBUG
  constexpr const char *build = "release";
#else
  constexpr const char *build = "debug";
#endif
  const std::string version(layerc::core::release_name);
  const std::string text = "LayerE " + version + " — " + std::string(editor_product_line()) +
                           "\n\n"
                           "Creates and edits cooldown overlay profiles. " +
                           std::string(about_input_promise()) +
                           "\n\n"
                           "Source and releases: github.com/EnderKeera/LayerC";
  const auto system = editor_system_details();
  const std::string details =
      "LayerE " + version + " (" + build + " build), FLTK " + std::to_string(Fl::api_version()) +
      ", display scale " +
      std::to_string(static_cast<int>(Fl::screen_scale(owner.screen_num()) * 100.0F + 0.5F)) +
      " %, text size " + std::to_string(current_editor_text_scale()) + " %\n" +
      (system.empty() ? "" : system + "\n") + accessibility + "\n" + daemon_summary;
  return show_text_dialog(owner, "About LayerE", text, details);
}

} // namespace layerc::editor
