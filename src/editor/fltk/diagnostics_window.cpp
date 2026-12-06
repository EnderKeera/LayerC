#include "diagnostics_window.hpp"
#include "appearance_window.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "kit/status.hpp"
#include "editor_promise_text.hpp"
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
constexpr int text_dialog_margin = 10; // Existing generic text dialogs.
int button_height() noexcept { return kit::metric(kit::Metric::control_height); }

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
    if (word) show();
    else hide();
  }

  [[nodiscard]] int preferred_width() const {
    fl_font(labelfont(), kit::body());
    return inset() + static_cast<int>(std::ceil(fl_width(label())));
  }

  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    // The connection or worker can change state without another Apply.
    static constexpr std::array inks{
        PaintedText{FixedInk::yes, PaintedGround::beneath, PaintedPurpose::diagnostics_status, false},
        PaintedText{FixedInk::no, PaintedGround::beneath, PaintedPurpose::diagnostics_status, false},
        PaintedText{FixedInk::warning, PaintedGround::beneath, PaintedPurpose::diagnostics_status, false},
        PaintedText{FixedInk::accent_2, PaintedGround::beneath, PaintedPurpose::diagnostics_status, false}};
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
    static constexpr std::array inks{
        PaintedText{FixedInk::secondary, PaintedGround::own_fill, PaintedPurpose::diagnostics_empty_title, false},
        PaintedText{FixedInk::subtext, PaintedGround::own_fill, PaintedPurpose::diagnostics_empty_hint, false}};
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
    fl_draw(empty_hint, x() + padding, top + title_height + padding / 2,
            width, hint_height, align, nullptr, 0);
    if (Fl::focus() == this && visible_focus() && Fl::visible_focus())
      draw_editor_focus(x(), y(), w(), h());
  }
  bool empty_{true};
};

// The window stretches its content; the action row stretches only its spacer.
// Buttons are measured once and stay fixed-width and right-aligned on resize.
class TextDialogShell final : public kit::DialogWindow {
public:
  TextDialogShell(int width, int height, const char *title)
      : DialogWindow(width, height, title) {
    body_ = new Fl_Group(text_dialog_margin, text_dialog_margin, width - 2 * text_dialog_margin,
                         height - 3 * text_dialog_margin - button_height());
    body_->end();
    row_ = new Fl_Group(text_dialog_margin, height - text_dialog_margin - button_height(),
                        width - 2 * text_dialog_margin, button_height());
    spacer_ = new Fl_Box(row_->x(), row_->y(), row_->w(), row_->h());
    row_->resizable(spacer_); row_->end();
    end(); resizable(body_);
  }
  Fl_Group &body() { return *body_; }
  Fl_Button &action(const char *label) {
    row_->begin();
    fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
    const int width = std::max(110, static_cast<int>(fl_width(label)) + 2 * text_dialog_margin);
    auto *button = new Fl_Button(0, row_->y(), width, button_height(), label);
    row_->end();
    int x = row_->x() + row_->w();
    for (int i = row_->children(); i-- > 1;) {
      auto *child = row_->child(i); x -= child->w();
      child->position(x, row_->y()); x -= text_dialog_margin;
    }
    spacer_->resize(row_->x(), row_->y(), std::max(0, x - row_->x()), row_->h());
    row_->init_sizes();
    return *button;
  }
  Fl_Button &close_action() {
    auto &close = action("Close");
    primary_button(close);
    close.callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
    dialog_actions(close, close);
    return close;
  }
  void minimum(int content_width, int content_height) {
    const int actions = row_->w() - spacer_->w();
    size_range(std::max(content_width, actions) + 2 * text_dialog_margin,
               content_height + 3 * text_dialog_margin + button_height());
  }
private:
  Fl_Group *body_{}, *row_{};
  Fl_Box *spacer_{};
};

std::string join_details(const RuntimeDiagnosticsView &view) {
  std::string text;
  // The window has separate label/value rows. Win32 still consumes the
  // original four-line prefix followed by these same detailed sections.
  for (std::size_t i = view.summary.size(); i < view.lines.size(); ++i) {
    if (view.lines[i].empty() && text.empty()) continue;
    if (!text.empty()) text += '\n';
    text += view.lines[i];
  }
  return text;
}
} // namespace

void fit_text_view(Fl_Window &window, Fl_Multiline_Output &text) {
  fl_font(text.textfont(), text.textsize());
  // Fl_Input_ draws inside its box frame with a small text margin.
  int width = text.w() - Fl::box_dw(text.box()) - 6, height = 0;
  if (width <= 0) return;
  fl_measure(text.value(), width, height, 0);
  const int needed = height + Fl::box_dh(text.box()) + fl_height();
  if (needed <= text.h()) return;
  int x = 0, y = 0, w = 0, h = 0;
  Fl::screen_work_area(x, y, w, h, window.x(), window.y());
  const int limit = std::max(window.h(), h - 40); // room for decorations
  window.size(window.w(), std::min(window.h() + needed - text.h(), limit));
}

class DiagnosticsWindow::View final : public kit::DialogWindow {
public:
  explicit View(DiagnosticsWindow &owner)
      : DialogWindow(kit::scaled(640), kit::scaled(400), "Runtime diagnostics — LayerE") {
    scroll_ = new EditorScroll(0, 0, 0, 0);
    scroll_->scrollbar.hide();
    scroll_->hscrollbar.hide();
    content_ = new Fl_Group(0, 0, 0, 0);
    intro_ = new DiagnosticLabel("LayerD’s health and a one-time snapshot. Nothing is kept after this window closes.",
                                FixedInk::subtext, PaintedPurpose::diagnostics_intro);
    for (auto &row : rows_) {
      row.label = new DiagnosticLabel(nullptr, FixedInk::secondary, PaintedPurpose::diagnostics_label);
      row.status = new StatusWord;
      row.value = new DiagnosticValue;
    }

    mode_ = new Fl_Group(0, 0, 0, 0);
    heading_ = new DiagnosticValue("Details");
    heading_->labelfont(FL_HELVETICA_BOLD);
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
    refresh->callback([](Fl_Widget *, void *data) { static_cast<DiagnosticsWindow *>(data)->refresh(); },
                      &owner);
    buttons_->leading(*refresh);
    retry_ = new Fl_Button(0, 0, 0, control, "Retry &visual");
    retry_->callback([](Fl_Widget *, void *data) { static_cast<DiagnosticsWindow *>(data)->retry_visual(); },
                     &owner);
    buttons_->leading(*retry_);
    copy_ = new Fl_Button(0, 0, 0, control, "&Copy raw JSON");
    copy_->callback([](Fl_Widget *, void *data) {
      const auto &json = static_cast<DiagnosticsWindow *>(data)->raw_json();
      if (!json.empty()) Fl::copy(json.data(), static_cast<int>(json.size()), 1);
    }, &owner);
    buttons_->leading(*copy_);
    close_ = new Fl_Button(0, 0, 0, control, "Close");
    buttons_->action(*close_);
    buttons_->end();
    end();

    primary_button(*close_);
    dialog_actions(*close_, *close_);
    const auto close = +[](Fl_Widget *, void *data) { static_cast<DiagnosticsWindow *>(data)->hide(); };
    close_->callback(close, &owner);
    callback(close, &owner);
    resizable(scroll_);
    set_non_modal();
    metrics_ = kit::subscribe_metrics_changed([this] { if (shown()) refit(); });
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

  void update(const RuntimeDiagnosticsView &view, const std::string &snapshot,
              bool can_retry, bool select_summary) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      auto &row = rows_[i];
      const auto &data = view.summary[i];
      row.label->label(data.label);
      row.status->set(data.kind, data.status);
      row.value->copy_label(data.text.c_str());
      row.value->unavailable(data.unavailable);
    }
    if (snapshot.empty() || select_summary) summary_->setonly();
    for (auto *button : {static_cast<Fl_Button *>(summary_), static_cast<Fl_Button *>(raw_), copy_}) {
      if (snapshot.empty()) button->deactivate();
      else button->activate();
    }
    if (can_retry) retry_->show();
    else retry_->hide();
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
    fit(work_area(), x, y, width, height);
  }

private:
  struct SummaryRow {
    DiagnosticLabel *label{};
    StatusWord *status{};
    DiagnosticValue *value{};
  };

  struct WorkArea {
    int x{}, y{}, width{}, height{}, side{}, top{};
    float scale{};
    bool operator==(const WorkArea &) const = default;
  };

  [[nodiscard]] WorkArea work_area() {
    WorkArea work;
    const int screen = screen_num();
    Fl::screen_work_area(work.x, work.y, work.width, work.height, screen);
    work.side = std::max(0, (decorated_w() - w()) / 2);
    work.top = std::max(0, decorated_h() - h() - work.side);
    work.scale = Fl::screen_scale(screen);
    return work;
  }

  static void check_area(void *data) {
    auto &self = *static_cast<View *>(data);
    if (self.shown() && self.fitted_ != self.work_area()) self.refit();
  }

  void refit() { fit(work_area(), x(), y(), w(), h()); }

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
      const int word_height = row.status->label() ? kit::wrapped_height(row.status->label(), std::max(1, value_width)) : 0;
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
    const int width_min = std::min(width_cap, 2 * padding + std::max(buttons_->width(), form_min + track));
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
    Fl_Double_Window::resize(std::clamp(x, left, std::max(left, work.x + work.width - width - work.side)),
                             std::clamp(y, top, std::max(top, work.y + work.height - height - work.side)),
                             width, height);
    const int old_x = scroll_->xposition(), old_y = scroll_->yposition();
    scroll_->scroll_to(0, 0);
    scroll_->resize(padding, padding, view_width, view_height);
    content_->resize(padding, padding, form_width, natural + room);
    (void)layout_contents(padding, padding, form_width, details_min + room, true);
    scroll_->scroll_to(std::clamp(old_x, 0, std::max(0, form_width - view_width + (vertical ? track : 0))),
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
  auto view = runtime_diagnostics_view(raw_json_, status.running, status.running, true);
  auto &last_error = view.summary.back().text;
  if (!status.running) {
    if (raw_json_.empty()) last_error = status.summary();
    else last_error += "\n" + status.summary();
  } else if (!status.error.empty())
    last_error += "\nStatus problem: " + status.error;
  if (view.lines.size() == view.summary.size() && !raw_json_.empty())
    view.lines.push_back(last_error);
  if (!retry_outcome_.empty()) {
    if (raw_json_.empty()) last_error += "\n" + retry_outcome_;
    else view.lines.push_back(retry_outcome_);
  }
  window_->update(view, raw_json_, daemon_retry_supported() && status.running && view.retry_visual,
                  !retry_outcome_.empty());
  retry_outcome_.clear();
}

void DiagnosticsWindow::retry_visual() {
  const auto result = retry_();
  retry_outcome_ = (result.state == DaemonCommandState::acknowledged
                        ? "Visual retry: " : "Visual retry failed: ") + result.text;
  refresh();
}

void show_text_dialog(const char *title, const std::string &text, const std::string &copy_text) {
  TextDialogShell dialog(560, 400, title);
  auto &body = dialog.body(); body.begin();
  auto *output = new EditorField<Fl_Multiline_Output>(body.x(), body.y(), body.w(), body.h(), title);
  output->wrap(1);
  output->labeltype(FL_NO_LABEL);
  output->value(text.c_str());
  body.resizable(output); body.end();
  if (!copy_text.empty()) {
    auto *copy = &dialog.action("&Copy details");
    copy->callback([](Fl_Widget *, void *data) {
      const auto &details = *static_cast<const std::string *>(data);
      Fl::copy(details.c_str(), static_cast<int>(details.size()), 1);
    }, const_cast<std::string *>(&copy_text));
  }
  auto *close = &dialog.close_action();
  fl_font(output->textfont(), output->textsize());
  dialog.minimum(static_cast<int>(fl_width("LayerE — Runtime diagnostics")) + 2 * text_dialog_margin,
                   8 * fl_height());
  fit_text_view(dialog, *output);
  apply_editor_window_appearance(dialog);
  dialog.set_modal();
  dialog.show();
  close->take_focus();
  while (dialog.shown()) Fl::wait();
}

void show_about_dialog(const std::string &daemon_summary, const std::string &accessibility) {
#ifdef NDEBUG
  constexpr const char *build = "release";
#else
  constexpr const char *build = "debug";
#endif
  const std::string version(layerc::core::product_version);
  const std::string text =
      "LayerE " + version + " — " + std::string(editor_product_line()) + "\n\n"
      "Creates and edits cooldown overlay profiles. " + std::string(about_input_promise()) +
      "\n\n"
      "Source and releases: github.com/EnderKeera/LayerC";
  const std::string details = "LayerE " + version + " (" + build + " build), FLTK " +
      std::to_string(Fl::api_version()) + ", display scale " +
      std::to_string(static_cast<int>(Fl::screen_scale(0) * 100.0F + 0.5F)) + " %\n" +
      accessibility + "\n" + daemon_summary;
  show_text_dialog("About LayerE", text, details);
}

} // namespace layerc::editor
