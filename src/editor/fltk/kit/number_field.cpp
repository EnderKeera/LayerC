#include "kit/number_field.hpp"

#include "accessible_widgets.hpp"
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
} // namespace

NumberField::NumberField(const int x, const int y, const int width, const char *label,
                         const NumberFieldDomain domain, const char *step_description)
    : EditorField<Fl_Input>(x, y, width, metric(Metric::control_height), label),
      FieldError(static_cast<Fl_Input &>(*this)), domain_(domain) {
  accessibility::set_accessible_role(*this, a11y::Role::number_field);
  accessibility::describe_with_tooltip(*this, step_description);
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
    // Like a count outside its range, which parse_count refuses above: the
    // accessibility tree accepts no value beyond its own bounds.
    if (units < domain_.minimum || units > domain_.maximum) return std::nullopt;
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
