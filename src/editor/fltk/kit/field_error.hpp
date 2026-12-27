#pragma once

#include "editor_style.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Input.H>

#include <string_view>

namespace layerc::editor::kit {

// The `no` line under an edit that says why its value is refused
// (DesignSystem.md, NumberField). RowFlow reserves its room and places it.
class FieldError {
public:
  // Move the error line directly below the field after layout places it. A
  // narrow field passes the `width` its message may use.
  void place_error_line(int width = 0);
  // Create the optional error line as a sibling in the field's owning group.
  void add_error_line();
  // Height layout must reserve below the field for its error line, measured
  // at the current body size (0 while no error shows).
  [[nodiscard]] int error_height() const;
  // The shown message, or nothing.
  [[nodiscard]] std::string_view error_text() const;
  // True when the line appeared or went away, which moves the rows below.
  bool error(std::string_view message);

protected:
  explicit FieldError(Fl_Input &field) noexcept : field_(field) {}
  ~FieldError() = default;
  FieldError(const FieldError &) = delete;
  FieldError &operator=(const FieldError &) = delete;

private:
  Fl_Input &field_;
  Fl_Box *error_line_{};
};

// A text field with a painted hint and an error line of its own.
class TextField final : public HintedInput, public FieldError {
public:
  TextField(int x, int y, int width, const char *label);
};

} // namespace layerc::editor::kit
