#include "kit/field_error.hpp"

#include "accessible_widgets.hpp"
#include "kit/status.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace layerc::editor::kit {
namespace {

class ErrorLine final : public Fl_Box {
public:
  using Fl_Box::Fl_Box;

private:
  void draw() override {
    const int glyph = metric(Metric::status_glyph);
    const int inset = glyph + metric(Metric::gap_dialog) / 2;
    paint_status_glyph(StatusKind::failure, x(), y() + (h() - glyph) / 2);
    draw_label(x() + inset, y(), std::max(0, w() - inset), h(),
               FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_CLIP);
  }
};

} // namespace

void FieldError::place_error_line(const int width) {
  // The error line tracks the field wherever layout places it.
  if (error_line_ != nullptr) {
    error_line_->labelsize(FL_NORMAL_SIZE);
    error_line_->resize(field_.x(), field_.y() + field_.h(), std::max(field_.w(), width),
                        error_height());
  }
}

int FieldError::error_height() const {
  return error_line_ && error_line_->visible() ? FL_NORMAL_SIZE + metric(Metric::outline) * 2 : 0;
}

std::string_view FieldError::error_text() const {
  return error_line_ && error_line_->label() ? error_line_->label() : std::string_view{};
}

void FieldError::add_error_line() {
  // The diagnostic is one body line below the field, with room only while it shows.
  error_line_ = new ErrorLine(field_.x(), field_.y() + field_.h(), field_.w(),
                              FL_NORMAL_SIZE + metric(Metric::outline) * 2);
  error_line_->labelsize(FL_NORMAL_SIZE);
  error_line_->hide();
}

bool FieldError::error(const std::string_view message) {
  if (!error_line_) return false;
  const std::string_view current = error_text();
  if (current == message) return false;
  const bool moved = current.empty() != message.empty();
  const std::string text(message);
  error_line_->copy_label(text.c_str());
  if (text.empty())
    error_line_->hide();
  else
    error_line_->show();
  std::string description = field_.tooltip() ? field_.tooltip() : "";
  if (!text.empty()) {
    if (!description.empty()) description += ". ";
    description += text;
  }
  accessibility::set_accessible_description(field_, std::move(description));
  return moved;
}

TextField::TextField(const int x, const int y, const int width, const char *label)
    : HintedInput(x, y, width, metric(Metric::control_height), label),
      FieldError(static_cast<Fl_Input &>(*this)) {}

} // namespace layerc::editor::kit
