#include "kit/number_field.hpp"

#include "accessible_widgets.hpp"
#include "kit/status.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>
#include <string_view>

namespace layerc::editor::kit {
namespace {
constexpr int shift_step_multiplier = 10;

class NumberErrorLine final : public Fl_Box {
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

NumberField::NumberField(const int x, const int y, const int width, const char *label,
                         const NumberFieldDomain domain, const char *step_description)
    : EditorField<Fl_Input>(x, y, width, metric(Metric::control_height), label), domain_(domain) {
  accessibility::set_accessible_role(*this, a11y::Role::number_field);
  accessibility::describe_with_tooltip(*this, step_description);
}

void NumberField::place_error_line(const int width) {
  // The error line tracks the field wherever layout places it.
  if (error_line_ != nullptr) {
    error_line_->labelsize(FL_NORMAL_SIZE);
    error_line_->resize(x(), y() + h(), std::max(w(), width), error_height());
  }
}

int NumberField::error_height() const {
  return error_line_ && error_line_->visible() ? FL_NORMAL_SIZE + metric(Metric::outline) * 2 : 0;
}

void NumberField::add_error_line() {
  // The diagnostic is one body line below the field, with room only while it shows.
  error_line_ =
      new NumberErrorLine(x(), y() + h(), w(), FL_NORMAL_SIZE + metric(Metric::outline) * 2);
  error_line_->labelsize(FL_NORMAL_SIZE);
  error_line_->hide();
}

bool NumberField::error(const std::string_view message) {
  if (!error_line_) return false;
  const std::string_view current = error_line_->label() ? error_line_->label() : "";
  if (current == message) return false;
  const bool moved = current.empty() != message.empty();
  const std::string text(message);
  error_line_->copy_label(text.c_str());
  if (text.empty())
    error_line_->hide();
  else
    error_line_->show();
  std::string description = tooltip() ? tooltip() : "";
  if (!text.empty()) {
    if (!description.empty()) description += ". ";
    description += text;
  }
  accessibility::set_accessible_description(*this, std::move(description));
  return moved;
}

int NumberField::handle(const int event) {
  if (Fl::focus() == this && active_r() && !readonly()) {
    const int key = Fl::event_key();
    const std::int64_t steps = event == FL_KEYDOWN      ? (key == FL_Up     ? 1
                                                           : key == FL_Down ? -1
                                                                            : 0)
                               : event == FL_MOUSEWHEEL ? -static_cast<std::int64_t>(Fl::event_dy())
                                                        : 0;
    if (steps != 0) {
      step_by(steps * (Fl::event_shift() ? shift_step_multiplier : 1));
      return 1;
    }
  }
  return EditorField<Fl_Input>::handle(event);
}

void NumberField::step_by(const std::int64_t steps) {
  // As in the original Windows editor, a number prefix can be stepped.
  // A buffer with no usable number starts from the stepping minimum.
  std::string_view text(value());
  const auto first = text.find_first_not_of(" \t\r\n\f\v");
  text.remove_prefix(std::min(first, text.size()));
  if (text.starts_with('+') && !text.starts_with("+-")) text.remove_prefix(1);
  double number{};
  auto units = domain_.step_minimum;
  if (!text.empty()) {
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), number);
    if (parsed.ec == std::errc{} && std::isfinite(number)) {
      const auto bounded = std::clamp(number * scale(), static_cast<double>(domain_.step_minimum),
                                      static_cast<double>(domain_.maximum));
      units = std::llround(bounded / static_cast<double>(domain_.step)) * domain_.step;
    }
  }
  const auto next = std::clamp(units + steps * domain_.step, domain_.step_minimum, domain_.maximum);
  const bool changed = replace_units(next);
  insert_position(size(), 0);
  if (changed) do_callback(stepped);
}

std::optional<a11y::Range> NumberField::number_range() const {
  std::int64_t units;
  if (domain_.seconds) {
    const auto duration = parse_duration_seconds(value());
    if (!duration) return std::nullopt;
    units = duration->count();
  } else {
    const auto whole = parse_count(value(), static_cast<std::uint32_t>(domain_.minimum),
                                   static_cast<std::uint32_t>(domain_.maximum));
    if (!whole) return std::nullopt;
    units = *whole;
  }
  const double step = static_cast<double>(domain_.step) / scale();
  return a11y::Range{static_cast<double>(domain_.minimum) / scale(),
                     static_cast<double>(domain_.maximum) / scale(), step,
                     static_cast<double>(units) / scale(), step * shift_step_multiplier};
}

bool NumberField::replace_number(const double number) {
  // The adaptor checks the published bounds. Retain the same precision as
  // typing, not the coarser grid used by Up/Down.
  return replace_units(std::llround(number * scale()));
}

bool NumberField::replace_units(const std::int64_t units) {
  const auto replacement =
      domain_.seconds ? format_seconds(core::Milliseconds(units)) : std::to_string(units);
  return value(replacement.c_str()) != 0;
}

} // namespace layerc::editor::kit
