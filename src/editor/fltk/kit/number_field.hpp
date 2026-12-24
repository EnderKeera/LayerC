#pragma once

#include "a11y/fltk_hooks.hpp"
#include "editor_style.hpp"

#include <FL/Fl_Input.H>
#include <cstdint>

namespace layerc::editor::kit {

struct NumberFieldDomain {
  // Whole units, or milliseconds when the field displays decimal seconds.
  std::int64_t minimum;
  std::int64_t maximum;
  std::int64_t step;
  std::int64_t step_minimum;
  bool seconds = false;
};

class NumberField final : public EditorField<Fl_Input>, public a11y::NumberValue {
public:
  // The form can separate explicit steps from coalesced text edits.
  static constexpr Fl_Callback_Reason stepped = FL_REASON_USER;

  NumberField(int x, int y, int width, const char *label, NumberFieldDomain domain,
              const char *step_description);
  int handle(int event) override;
  // Move the error line directly below the field after layout places it. A
  // narrow field passes the `width` its message may use.
  void place_error_line(int width = 0);
  // Create the optional error line as a sibling in the field's owning group.
  void add_error_line();
  // Height layout must reserve below the field for its error line, measured
  // at the current body size (0 while no error shows).
  [[nodiscard]] int error_height() const;
  // True when the line appeared or went away, which moves the rows below.
  bool error(std::string_view message);

private:
  [[nodiscard]] std::optional<a11y::Range> number_range() const override;
  [[nodiscard]] bool replace_number(double number) override;
  [[nodiscard]] bool replace_units(std::int64_t units);
  void step_by(std::int64_t steps);
  [[nodiscard]] double scale() const noexcept { return domain_.seconds ? 1000.0 : 1.0; }

  NumberFieldDomain domain_;
  Fl_Box *error_line_{};
};

} // namespace layerc::editor::kit
