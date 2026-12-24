#include "status_strip.hpp"

#include "accessible_widgets.hpp"
#include "editor_app.hpp"
#include "editor_pages.hpp"
#include "editor_style.hpp"
#include "kit/layout.hpp"
#include "kit/list_browser.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"
#include "kit/status.hpp"
#include "main_layout.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Tooltip.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cmath>
#include <utility>

namespace layerc::editor {
namespace {

using kit::Metric;
using kit::metric;

bool shown(const Fl_Widget *widget) noexcept {
  return widget != nullptr && widget->visible() != 0;
}

int glyph_advance(const StatusKind kind) {
  return kind == StatusKind::none ? 0 : metric(Metric::status_glyph) + kit::scaled(6);
}

int state_gap() { return kit::scaled(24); }

// In the current font.
int state_width(const StripState &state) {
  return glyph_advance(state.kind) + static_cast<int>(std::ceil(fl_width(state.text.c_str())));
}

} // namespace

// --- StripStatus ------------------------------------------------------------

StripStatus::StripStatus(const char *name, const Edge edge)
    : Fl_Multiline_Output(0, 0, 0, 0, name), edge_(edge) {
  box(FL_FLAT_BOX);
  labeltype(FL_NO_LABEL);
  textsize(FL_NORMAL_SIZE);
}

void StripStatus::set(const StatusKind kind, std::vector<StripState> states,
                      const std::string &message) {
  kind_ = kind;
  states_ = std::move(states);
  // The strip is one line; the message keeps its own lines.
  for (auto &state : states_) std::ranges::replace(state.text, '\n', ' ');
  redraw();
  if (message == value()) return;
  value(message.c_str());
  const bool hovered = Fl_Tooltip::current() == this && Fl::belowmouse() == this;
  std::string tip;
  for (const char character : message) {
    // Tooltips read '@' as symbol syntax; two draw one.
    if (character == '@') tip += '@';
    tip += character;
  }
  accessibility::set_tooltip(*this, tip);
  if (hovered) Fl_Tooltip::enter(this);
}

int StripStatus::natural_width() const {
  fl_font(textfont(), FL_NORMAL_SIZE);
  int width = 2 * metric(Metric::margin);
  for (std::size_t index = 0; index < states_.size(); ++index)
    width += state_width(states_[index]) + (index > 0 ? state_gap() : 0);
  return width;
}

void StripStatus::draw() {
  fl_push_clip(x(), y(), w(), h());
  fl_color(color());
  fl_rectf(x(), y(), w(), h());
  fl_color(kit::fl_of(current_editor_tokens().divider));
  fl_xyline(x(), y(), x() + w() - 1);
  fl_font(textfont(), FL_NORMAL_SIZE);
  const int glyph = metric(Metric::status_glyph);
  const auto paint = [&](const StripState &state, const int left, const int width) {
    const int text_left = left + glyph_advance(state.kind);
    const int text_width = left + width - text_left;
    if (text_width <= 0) return;
    kit::paint_status_glyph(state.kind, left, y() + (h() - glyph) / 2);
    fl_color(textcolor());
    fl_draw(kit::elided_text(state.text, text_width).c_str(), text_left, y(), text_width, h(),
            FL_ALIGN_LEFT, nullptr, 0);
  };
  const int left = x() + metric(Metric::margin);
  int right = x() + w() - metric(Metric::margin);
  if (edge_ == Edge::left) {
    if (!states_.empty()) paint(states_.front(), left, right - left);
  } else {
    // The last state keeps its width; the ones before it shorten first.
    for (auto state = states_.rbegin(); state != states_.rend() && right > left; ++state) {
      const int width = std::min(state_width(*state), right - left);
      paint(*state, right - width, width);
      right -= width + state_gap();
    }
  }
  if (Fl::focus() == this && Fl::visible_focus()) draw_editor_focus(x(), y(), w(), h());
  fl_pop_clip();
}

// The painted line is not the value, so the field's own caret and selection
// would point at nothing.
int StripStatus::handle(const int event) {
  switch (event) {
  case FL_ENTER:
  case FL_MOVE:
  case FL_LEAVE:
  case FL_DRAG:
  case FL_RELEASE: return 1;
  case FL_PUSH:
    if (Fl::visible_focus()) take_focus();
    return 1;
  case FL_FOCUS:
  case FL_UNFOCUS: redraw(); return 1;
  case FL_KEYBOARD:
    if ((Fl::event_state() & (FL_CTRL | FL_ALT | FL_SHIFT | FL_META)) == FL_CTRL &&
        Fl::event_key() == 'c') {
      Fl::copy(value(), size(), 1);
      return 1;
    }
    return 0;
  default: return Fl_Widget::handle(event);
  }
}

// --- StatusPane -------------------------------------------------------------

namespace {

int mark_width() { return kit::scaled(18); }

int module_height(const Fl_Multiline_Output &output, const int width) {
  fl_font(output.textfont(), output.textsize());
  int text_w = std::max(1, width - 2 * metric(Metric::margin) - mark_width() - 2), text_h = 0;
  fl_measure(output.value(), text_w, text_h, 0);
  // A long report scrolls inside its own field rather than taking the window.
  return std::clamp(text_h + 2, metric(Metric::control_height), kit::scaled(72));
}

int line_height(const Fl_Box &line, const int width) {
  return line.label() ? kit::wrapped_height(line.label(), width - 2 * metric(Metric::margin)) : 0;
}

} // namespace

void StatusPane::build() {
  module_mark_ = new EditorStatusMark(0, 0, 0, 0);
  module_status_ = new EditorField<Fl_Multiline_Output>(0, 0, 0, 0, "Preservation / module faults");
  module_status_->wrap(1);
  module_status_->labeltype(FL_NO_LABEL);
  module_status_->box(FL_FLAT_BOX);
  module_status_->textfont(FL_COURIER);
  module_status_->textsize(FL_NORMAL_SIZE);
  warning_mark_ = new EditorStatusMark(0, 0, 0, 0);
  warning_mark_->kind(StatusKind::warning);
  warning_status_ = new kit::WrappedText(0, 0, 0, 0);
  accessibility_status_ = new kit::WrappedText(0, 0, 0, 0);
  for (Fl_Box *line : {warning_status_, accessibility_status_}) {
    line->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
    line->labelsize(FL_NORMAL_SIZE);
  }
  for (Fl_Widget *notice :
       std::initializer_list<Fl_Widget *>{module_mark_, module_status_, warning_mark_,
                                          warning_status_, accessibility_status_})
    notice->hide();
  status_ = new StripStatus("Save / reload outcome", StripStatus::Edge::left);
  accessibility::set_accessible_description(*status_, "The result of the last action");
  daemon_status_ =
      new StripStatus("LayerD status and capability faults", StripStatus::Edge::right);
  accessibility::set_accessible_description(*daemon_status_,
                                            "Tools > LayerD status checks it again");
}

int StatusPane::height_for(const int width) const {
  const int gap = metric(Metric::gap_dialog);
  int height = metric(Metric::status_strip);
  if (shown(module_status_)) height += module_height(*module_status_, width) + gap;
  if (shown(warning_status_)) height += line_height(*warning_status_, width - mark_width()) + gap;
  if (shown(accessibility_status_)) height += line_height(*accessibility_status_, width) + gap;
  return height;
}

void StatusPane::place(const int width, const int bottom) {
  const int gap = metric(Metric::gap_dialog);
  const int margin = metric(Metric::margin);
  int top = bottom - height_for(width);
  if (shown(module_status_)) {
    const int height = module_height(*module_status_, width);
    module_mark_->resize(margin, top, mark_width(), height);
    module_status_->resize(margin + mark_width(), top, width - 2 * margin - mark_width(), height);
    top += height + gap;
  }
  if (shown(warning_status_)) {
    const int height = line_height(*warning_status_, width - mark_width());
    warning_mark_->resize(margin, top, mark_width(), text_line_height(warning_status_));
    warning_status_->resize(margin + mark_width(), top, width - 2 * margin - mark_width(), height);
    top += height + gap;
  }
  if (shown(accessibility_status_))
    accessibility_status_->resize(margin, top, width - 2 * margin,
                                  line_height(*accessibility_status_, width));
  width_ = width;
  strip_top_ = bottom - metric(Metric::status_strip);
  place_strip();
}

// The states take the width they need, up to three fifths; the outcome has the rest.
void StatusPane::place_strip() {
  const int height = metric(Metric::status_strip);
  const int states = std::min(daemon_status_->natural_width(), width_ * 3 / 5);
  status_->resize(0, strip_top_, width_ - states, height);
  daemon_status_->resize(width_ - states, strip_top_, states, height);
  status_->redraw();
  daemon_status_->redraw();
}

void StatusPane::set_status(const StatusKind kind, const std::string &outcome,
                            const std::string &warnings) {
  // A result that worked is only text; a glyph marks what needs a look.
  const bool marked = kind == StatusKind::failure || kind == StatusKind::warning;
  status_->set(warnings.empty() || kind == StatusKind::failure ? kind : StatusKind::warning,
               {{marked ? kind : StatusKind::none, outcome}},
               warnings.empty() ? outcome : warnings + '\n' + outcome);
  if (warnings == (warning_status_->label() ? warning_status_->label() : "")) return;
  warning_status_->copy_label(warnings.c_str());
  for (Fl_Widget *widget : std::initializer_list<Fl_Widget *>{warning_mark_, warning_status_}) {
    if (warnings.empty()) widget->hide();
    else widget->show();
  }
  app_.relayout_main();
}

void StatusPane::set_daemon(const StatusKind kind, std::vector<StripState> states,
                            const std::string &report) {
  daemon_status_->set(kind, std::move(states), report);
  if (width_ > 0) place_strip();
}

void StatusPane::set_modules(const StatusKind kind, const std::string &text) {
  const bool notice = kind == StatusKind::warning || kind == StatusKind::failure;
  const bool changed = notice != shown(module_status_) || (notice && text != module_status_->value());
  module_status_->value(text.c_str());
  module_mark_->kind(kind);
  for (Fl_Widget *widget : std::initializer_list<Fl_Widget *>{module_mark_, module_status_}) {
    if (notice) widget->show();
    else widget->hide();
  }
  if (changed) app_.relayout_main();
}

void StatusPane::set_accessibility(const std::string &text, const bool unavailable) {
  const bool changed = unavailable != shown(accessibility_status_) ||
                       (unavailable && text != accessibility_text());
  accessibility_status_->copy_label(text.c_str());
  if (unavailable) accessibility_status_->show();
  else accessibility_status_->hide();
  if (changed) app_.relayout_main();
}

std::string StatusPane::accessibility_text() const {
  return accessibility_status_->label() ? accessibility_status_->label() : "";
}

} // namespace layerc::editor
