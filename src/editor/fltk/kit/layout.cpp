#include "layout.hpp"
#include "dialog_keys.hpp"
#include "list_browser.hpp"

#include "../accessible_widgets.hpp"
#include "../editor_scroll.hpp"
#include "../editor_style.hpp"

#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input_.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cmath>
#include <utility>

namespace layerc::editor::kit {
namespace {

int measure(const char *text, int &width, const char shortcut) {
  fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
  const auto saved = fl_draw_shortcut;
  fl_draw_shortcut = shortcut;
  int height = 0;
  fl_measure(text, width, height, 0);
  fl_draw_shortcut = saved;
  return height;
}

int check_width(const Fl_Widget &check) {
  return check_label_offset() + text_width(check.label()) + check_ring_margin();
}

int spacing_after(const bool hint) {
  return hint ? metric(Metric::gap_dialog)
              : metric(Metric::row_pitch) - metric(Metric::control_height);
}

class FormHint final : public WrappedText, public PaintedTextSource {
public:
  using WrappedText::WrappedText;
  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    return form_hint_painted_text;
  }

private:
  void draw() override {
    const auto ink = fixed_ink(current_editor_tokens(), painted_text().front().ink);
    labelcolor(fl_rgb_color(static_cast<uchar>(ink >> 16U), static_cast<uchar>(ink >> 8U),
                            static_cast<uchar>(ink)));
    draw_box();
    draw_label(x(), y(), w(), h());
  }
};

} // namespace

int text_width(const char *label) {
  int width = 0;
  measure(label, width, 2);
  return width;
}

int wrapped_height(const char *text, int width) {
  width = std::max(1, width);
  return measure(text, width, 0);
}

int field_text_width(const Fl_Input_ &field, const char *text) {
  // FLTK starts the text 1 px inside its box; keep the same free at its end.
  fl_font(field.textfont(), field.textsize());
  return static_cast<int>(std::ceil(fl_width(text))) + Fl::box_dw(field.box()) + 2;
}

int field_text_height(const Fl_Input_ &field, const char *text, const int width) {
  // Beside its box the field keeps 2 px free. It wraps a line whose width rounds
  // up past the rest, but fl_measure rounds down, so measure a pixel narrower.
  int room = std::max(1, width - Fl::box_dw(field.box()) - 3), height = 0;
  fl_font(field.textfont(), field.textsize());
  fl_measure(text, room, height, 0);
  return height + Fl::box_dh(field.box());
}

int button_width(const char *label) {
  return std::max(metric(Metric::button_min_width),
                  text_width(label) + metric(Metric::button_text_pad));
}

int check_label_offset() noexcept { return metric(Metric::checkbox) + metric(Metric::gap_dialog); }
int check_ring_margin() noexcept { return 2 * metric(Metric::focus_width); }

int caption_gap() noexcept { return metric(Metric::gap_dialog) / 2; }
int caption_height() { return fl_height() + caption_gap(); }
void caption_above(Fl_Widget &control) {
  control.align(FL_ALIGN_TOP_LEFT);
  control.vertical_label_margin(caption_gap());
}

RowLabel::RowLabel(const char *text, Fl_Widget &buddy) : Fl_Box(0, 0, 0, 0), buddy_(&buddy) {
  copy_label(text);
  align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  shortcut_label(1);
  labelcolor(fl_of(current_editor_tokens().secondary));
  accessibility::label_with(buddy, *this);
}

void RowLabel::draw() {
  draw_box();
  draw_label(x(), y(), w(), h());
}

int RowLabel::handle(const int event) {
  if (event == FL_SHORTCUT && test_shortcut())
    if (auto *buddy = buddy_.widget(); buddy && buddy->visible_r() && buddy->active_r())
      return buddy->take_focus();
  return Fl_Box::handle(event);
}

Heading::Heading(const char *text, const int logical_size)
    : Fl_Box(0, 0, 0, 0), logical_size_(logical_size) {
  copy_label(text);
  align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  labelfont(FL_HELVETICA_BOLD);
}

void Heading::name(const std::string &text) {
  copy_label(text.c_str());
  accessibility::set_accessible_name(*this, text);
}

void Heading::draw() {
  draw_box();
  if (label() == nullptr) return;
  fl_font(labelfont(), logical_size_ > 0 ? scaled(logical_size_) : FL_NORMAL_SIZE);
  fl_color(FL_FOREGROUND_COLOR);
  fl_draw(elided_text(label(), w()).c_str(), x(), y(), w(), h(), FL_ALIGN_LEFT, nullptr, 0);
}

Form::Form() : Fl_Grid(0, 0, 0, 0) {}

RowLabel &Form::field_row(const char *label, Fl_Widget &control,
                          const std::optional<int> logical_width) {
  auto &side = *new RowLabel(label, control);
  add(control);
  insert(side, &control);
  Row row{};
  row.control = &control;
  row.label = &side;
  row.logical_width = logical_width;
  rows_.push_back(std::move(row));
  return side;
}

void Form::check_row(Fl_Check_Button &button) {
  add(button);
  button.align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
  Row row{};
  row.control = &button;
  rows_.push_back(std::move(row));
}

Fl_Box &Form::hint(Fl_Widget &owner, const char *text, std::initializer_list<std::string> reserve) {
  auto &line = *new FormHint(0, 0, 0, 0);
  line.copy_label(text);
  add(line);
  line.align(FL_ALIGN_TOP_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
  accessibility::describe_with(owner, line);
  Row row{};
  row.control = &owner;
  row.hint = &line;
  row.reserve = reserve;
  for (const auto &candidate : rows_)
    if (candidate.control == &owner && candidate.label) row.label = candidate.label;
  rows_.push_back(std::move(row));
  return line;
}

void Form::gap_row(const Metric value) {
  Row row{};
  row.gap = value;
  rows_.push_back(std::move(row));
}

int Form::label_column() const {
  int width = 0;
  for (const auto &row : rows_)
    if (row.label && row.control->visible())
      width = std::max(width, text_width(row.label->label()) + metric(Metric::gap_dialog));
  return width;
}

int Form::widest_check() const {
  int width = 0;
  for (const auto &row : rows_)
    if (!row.gap && !row.label && !row.hint && row.control->visible())
      width = std::max(width, check_width(*row.control));
  return width;
}

int Form::minimum_width() const {
  int field = 0;
  for (const auto &row : rows_)
    if (row.label && !row.hint && row.control->visible())
      field = std::max(field, row.logical_width ? scaled(*row.logical_width) : 1);
  return std::max({1, label_column() + field,
                   widest_check() ? check_label_offset() + check_ring_margin() + 1 : 0});
}

std::vector<int> Form::row_heights(const int width, const int column) const {
  const int height = metric(Metric::control_height);
  std::vector<int> heights;
  heights.reserve(rows_.size());
  for (const auto &row : rows_) {
    if (row.gap) {
      heights.push_back(metric(*row.gap));
    } else if (!row.control->visible()) {
      heights.push_back(0);
    } else if (row.hint) {
      const int available = width - (row.label ? column : check_label_offset());
      int result = wrapped_height(row.hint->label(), available);
      for (const auto &text : row.reserve)
        result = std::max(result, wrapped_height(text.c_str(), available));
      heights.push_back(result);
    } else if (row.label || check_width(*row.control) <= width) {
      heights.push_back(height);
    } else {
      int available = std::max(1, width - check_label_offset() - check_ring_margin());
      const int lines = measure(row.control->label(), available, 2);
      heights.push_back(std::max(height, lines + std::max(0, height - fl_height())));
    }
  }
  return heights;
}

int Form::height_for(const int width) const {
  const auto heights = row_heights(width, label_column());
  int height = 0;
  const Row *previous = nullptr;
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const auto &row = rows_[i];
    if (!heights[i]) continue;
    if (!row.gap) {
      if (previous && !row.hint) height += spacing_after(previous->hint != nullptr);
      previous = &row;
    }
    height += heights[i];
  }
  return height;
}

void Form::finish() {
  if (Fl_Group::current() == this) end();
  finished_ = true;
  resize(x(), y(), w(), h());
}

void Form::resize(const int x, const int y, const int w, const int h) {
  Fl_Widget::resize(x, y, w, h);
  if (!finished_ || rows_.empty()) return;
  const int width = std::max(w, minimum_width());
  const int column = label_column();
  const auto heights = row_heights(width, column);
  layout(static_cast<int>(rows_.size()), 2, 0, 0);
  col_width(0, column);
  col_width(1, width - column);
  int previous = -1;
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const auto &row = rows_[i];
    const int index = static_cast<int>(i);
    const int height = heights[i];
    row_height(index, height);
    row_gap(index, 0);
    if (row.gap) continue;

    row.control->labelsize(FL_NORMAL_SIZE);
    if (row.hint) {
      if (height)
        row.hint->show();
      else
        row.hint->hide();
      row.hint->labelsize(FL_NORMAL_SIZE);
      const int indent = row.label ? column : check_label_offset();
      widget(row.hint, index, 0, 1, 2, FL_GRID_RIGHT)
          ->minimum_size(std::max(0, width - indent), height);
    } else if (row.label) {
      if (height)
        row.label->show();
      else
        row.label->hide();
      row.label->labelsize(FL_NORMAL_SIZE);
      widget(row.label, index, 0)
          ->minimum_size(std::max(0, column - metric(Metric::gap_dialog)), height);
      const int preferred =
          row.logical_width ? scaled(*row.logical_width) : metric(Metric::field_cap);
      const auto *choice = dynamic_cast<const Fl_Choice *>(row.control);
      const int control_height = choice ? metric(Metric::combo_height) : height;
      if (auto *menu = dynamic_cast<Fl_Choice *>(row.control)) menu->textsize(FL_NORMAL_SIZE);
      if (auto *input = dynamic_cast<Fl_Input_ *>(row.control)) input->textsize(FL_NORMAL_SIZE);
      widget(row.control, index, 1, FL_GRID_LEFT)
          ->minimum_size(std::min(width - column, preferred), control_height);
    } else {
      widget(row.control, index, 0, 1, 2)->minimum_size(width, height);
    }

    if (height) {
      if (previous >= 0 && !row.hint)
        row_gap(previous, spacing_after(rows_[static_cast<std::size_t>(previous)].hint != nullptr));
      previous = index;
    }
  }
  Fl_Grid::layout();
}

ButtonRow::ButtonRow() : Fl_Flex(0, 0, 0, 0, Fl_Flex::HORIZONTAL) {
  spacer_ = new Fl_Box(0, 0, 0, 0);
}

void ButtonRow::leading(Fl_Button &button) { insert(button, spacer_); }
void ButtonRow::action(Fl_Button &button) { add(button); }

int ButtonRow::width() const {
  int total = 0, count = 0;
  for (int i = 0; i < children(); ++i)
    if (auto *item = child(i); item != spacer_ && item->visible()) {
      total += button_width(item->label());
      ++count;
    }
  return total + std::max(0, count - 1) * metric(Metric::gap_dialog);
}

void ButtonRow::resize(const int x, const int y, const int w, const int h) {
  const int space = metric(Metric::gap_dialog);
  if (w - width() >= space)
    spacer_->show();
  else
    spacer_->hide();
  gap(space);
  for (int i = 0; i < children(); ++i)
    if (auto *item = child(i); item != spacer_) {
      item->labelsize(FL_NORMAL_SIZE);
      fixed(item, button_width(item->label()));
    }
  Fl_Flex::resize(x, y, w, h);
}

namespace {
EditorScroll &wrap_dialog_content(Fl_Window &window, Fl_Group &content) {
  // Keep the scroll host in the content's original tab position, with
  // the action row outside it.
  auto *current = Fl_Group::current();
  Fl_Group::current(nullptr);
  auto *viewport = new EditorScroll(0, 0, 0, 0);
  viewport->end();
  // FLTK establishes scrollbar bounds and visibility at the first paint.
  viewport->scrollbar.hide();
  viewport->hscrollbar.hide();
  window.insert(*viewport, &content);
  viewport->add(content);
  Fl_Group::current(current);
  return *viewport;
}
} // namespace

DialogFrame::DialogFrame(Fl_Window &window, DialogContent &content, ButtonRow &buttons,
                         const int preferred_logical_width, const int work_width,
                         const DialogSizing sizing)
    : window_(window), content_(content), buttons_(buttons),
      viewport_(wrap_dialog_content(window, content.group())),
      preferred_logical_width_(preferred_logical_width), work_width_(work_width), sizing_(sizing) {
  if (auto *dialog = dynamic_cast<DialogWindow *>(&window_))
    dialog->set_resize_sink(this, &resize_sink);
  content_.finish();
  refit();
  subscription_ = subscribe_metrics_changed([this] { refit(); });
  Fl::add_check(check_work_area, this);
}

DialogFrame::~DialogFrame() {
  if (auto *dialog = dynamic_cast<DialogWindow *>(&window_))
    dialog->set_resize_sink(nullptr, nullptr);
  Fl::remove_check(check_work_area, this);
  unsubscribe_metrics_changed(subscription_);
}

int DialogFrame::minimum_width() const {
  return std::max(content_.minimum_width(), buttons_.width()) + 2 * metric(Metric::margin);
}

DialogFrame::WorkArea DialogFrame::work_area() const {
  WorkArea area{};
  area.screen = window_.screen_num();
  area.scale = Fl::screen_scale(area.screen);
  Fl::screen_work_area(area.x, area.y, area.width, area.height, area.screen);
  area.frame_width = window_.decorated_w() - window_.w();
  area.frame_height = window_.decorated_h() - window_.h();
  return area;
}

void DialogFrame::check_work_area(void *data) {
  auto &frame = *static_cast<DialogFrame *>(data);
  // No timer: notice monitor, DPI, zoom and decoration changes before the
  // event loop blocks again. A move within the same work area needs no refit.
  if (frame.window_.shown() && frame.fitted_area_ != frame.work_area()) frame.refit();
}

void DialogFrame::refit(const int requested_client_width) {
  if (fitting_) return;
  fitting_ = true;
  const auto area = work_area();
  fitted_area_ = area;
  const int margin = metric(Metric::margin);
  const int action_width = buttons_.width() + 2 * margin;
  const int client_cap = area.width - area.frame_width;
  const int maximum =
      std::max(action_width, work_width_ > 0 ? std::min(client_cap, work_width_) : client_cap);
  const int fixed_height = chrome_height();
  const int available = std::max(1, area.height - area.frame_height - fixed_height);
  const int track = Fl::scrollbar_size();
  const int minimum_content = content_.minimum_width();
  // Where the narrowest body is too tall for the work area, its vertical bar
  // needs room beside the controls instead of covering their right edge.
  const int minimum_track = content_.height_for(minimum_content) > available ? track : 0;
  const int minimum =
      std::min(std::max(minimum_width(), minimum_content + minimum_track + 2 * margin), maximum);
  const int natural =
      std::max(scaled(preferred_logical_width_), content_.natural_width() + 2 * margin);
  const int preferred = user_width_ > 0 ? user_width_ : natural;
  const int width =
      std::clamp(requested_client_width > 0 ? requested_client_width : preferred, minimum, maximum);
  const int content = width - 2 * margin;
  const int gap = metric(Metric::gap_main);
  const int button_height = metric(Metric::control_height);
  int body_width = std::max(content, minimum_content);
  int body_height = content_.height_for(body_width);
  // A horizontal bar can force a vertical one. Once the vertical bar is
  // needed, measure the wrapping again in the width it actually leaves.
  const bool vertical = body_height > available - (body_width > content ? track : 0);
  if (vertical) {
    body_width = std::max(content - track, minimum_content);
    body_height = content_.height_for(body_width);
  }
  const int horizontal_track = body_width > content - (vertical ? track : 0) ? track : 0;
  const int fitted_viewport_height = std::min(body_height + horizontal_track, available);
  if (sizing_ == DialogSizing::resizable && content_.grows_vertically() &&
      grown_viewport_height_ > 0)
    // Capped like the viewport, or a height past the work area would scroll empty space.
    body_height =
        std::max(body_height, std::min(grown_viewport_height_, available) - horizontal_track);
  const int viewport_height = std::min(body_height + horizontal_track, available);
  const int height = fixed_height + viewport_height;

  if (sizing_ == DialogSizing::fixed)
    window_.size_range(width, height, width, height);
  else if (content_.grows_vertically())
    window_.size_range(minimum, fixed_height + fitted_viewport_height);
  else
    window_.size_range(minimum, fixed_height +
                                    std::min(available, content_.height_for(maximum - 2 * margin)));
  window_.size(width, height);
  fitted_width_ = width;
  fitted_height_ = height;

  const int scroll_x = viewport_.xposition(), scroll_y = viewport_.yposition();
  viewport_.scroll_to(0, 0);
  viewport_.resize(margin, margin, content, viewport_height);
  auto &body = content_.group();
  body.resize(margin, margin, body_width, body_height);
  viewport_.scroll_to(
      std::clamp(scroll_x, 0, std::max(0, body_width - content + (vertical ? track : 0))),
      std::clamp(scroll_y, 0, std::max(0, body_height - viewport_height + horizontal_track)));
  if (auto *focus = Fl::focus(); focus && body.contains(focus)) viewport_.reveal(*focus);
  viewport_.redraw();
  buttons_.resize(margin, margin + viewport_height + gap, content, button_height);
  place(area);
  fitting_ = false;
}

int DialogFrame::chrome_height() {
  // Margins around the body, the gap above the action row and the row.
  return 2 * metric(Metric::margin) + metric(Metric::gap_main) + metric(Metric::control_height);
}

void DialogFrame::resize_sink(void *data, const int width, const int height) {
  static_cast<DialogFrame *>(data)->user_resized(width, height);
}

void DialogFrame::user_resized(const int width, const int height) {
  // The refit's own window_.size() re-enters here; fitting_ already guards
  // that pass, and only a user resize of a growing resizable dialog counts.
  if (fitting_ || sizing_ != DialogSizing::resizable || !content_.grows_vertically()) return;
  // Moving the window arrives here too, with the size of the last fit.
  if (width == fitted_width_ && height == fitted_height_) return;
  if (width != fitted_width_) user_width_ = width;
  if (height != fitted_height_) grown_viewport_height_ = std::max(0, height - chrome_height());
  refit(width);
}

void DialogFrame::place() { place(work_area()); }

void DialogFrame::place(const WorkArea &area) {
  const int edge = area.frame_width / 2;
  const int top = area.frame_height - edge;
  const int left = area.x + edge;
  const int upper = area.y + top;
  const int fitted_x =
      std::clamp(window_.x(), left, std::max(left, area.x + area.width - window_.w() - edge));
  const int fitted_y =
      std::clamp(window_.y(), upper, std::max(upper, area.y + area.height - window_.h() - edge));
  if (window_.x() != fitted_x || window_.y() != fitted_y) window_.position(fitted_x, fitted_y);
}

} // namespace layerc::editor::kit
