#pragma once

#include <initializer_list>
#include <utility>

class Fl_Widget;

namespace layerc::editor {
class EditorApp;

// The client size of a first launch, before any clamping to the screen: wide
// enough for the look slot's paired colours.
struct MainOpeningSize {
  int w{}, h{};
};
[[nodiscard]] MainOpeningSize main_opening_size();

// A row cursor for one slot of the tab-free main window: field labels start at
// the slot's left edge and share the row height, and the label column fits the
// widest visible label in the flow. A dry run (commit=false) advances the
// cursor exactly as placement does without touching any widget, so one code
// path both measures and places. Hidden widgets take no room.
class RowFlow final {
public:
  RowFlow(int x, int y, int width, bool commit);

  // Sets the label column from the widest visible label among `fields`, at
  // least `minimum` wide so slots keep one column at the usual text.
  void label_column(std::initializer_list<Fl_Widget *> fields, int minimum = 0);
  // The widest label right of a pair's middle, so the right fields line up too.
  void right_labels(std::initializer_list<Fl_Widget *> fields);
  // A section heading on a row of its own.
  void heading(Fl_Widget *widget);

  // One labelled field; width 0 fills to the right edge, capped at field_cap.
  void row(Fl_Widget *field, int field_w = 0);
  // A labelled field followed by buttons on the same row. A button width of
  // 0 measures the caption (plus padding, at least button_min_width).
  void row_with_buttons(Fl_Widget *field,
                        std::initializer_list<std::pair<Fl_Widget *, int>> buttons);
  // Buttons only, at their measured widths from the label column. They use the
  // full width, then more rows, when they do not fit.
  void button_row(std::initializer_list<Fl_Widget *> buttons);
  // Two labelled fields sharing one row, `field_w` wide at most. The left one
  // keeps the shared label column; both take rows of their own when too narrow.
  void pair(Fl_Widget *left, Fl_Widget *right, int field_w = 0);
  // An unlabelled widget (check or button row) at the label column.
  void plain(Fl_Widget *widget, int width = 0);
  // A full-width multi-line output or list; its label sits above the box.
  void block(Fl_Widget *widget, int height);
  // block() stretched to the row bottom when one was set (see set_bottom).
  void block_to_bottom(Fl_Widget *widget, int min_height);

  void place(Fl_Widget *widget, int x, int y, int w, int h);
  void skip(int dy);
  void set_bottom(int bottom) { bottom_ = bottom; }
  // Measure without the error and warning lines that come and go with an edit.
  void leave_out_messages() noexcept { messages_ = false; }
  [[nodiscard]] bool messages() const noexcept { return messages_; }

  [[nodiscard]] int x() const noexcept { return x_; }
  [[nodiscard]] int y() const noexcept { return y_; }
  [[nodiscard]] int width() const noexcept { return width_; }
  // Minimum span for fixed placements and button runs; flexible fields
  // and blocks can shrink with the available width.
  [[nodiscard]] int required_width() const noexcept { return required_width_; }
  [[nodiscard]] int label_width() const noexcept { return label_col_; }
  [[nodiscard]] int bottom() const noexcept { return bottom_; }
  [[nodiscard]] bool commit() const noexcept { return commit_; }

private:
  // Places a field at (px, py) with its caption: from `label_x` beside it, or
  // on the reserved line above it. Does nothing in a dry run.
  void put(Fl_Widget *field, int label_x, int px, int py, int pw, bool above);
  int field_height(const Fl_Widget *widget) const;
  int label_reserve(const Fl_Widget *widget) const;
  // Extra advance so a field's error line, painted below it, never reaches the
  // next row: the error height beyond the clearance the row already leaves.
  int error_reserve(const Fl_Widget *field, int clearance) const;

  int x_{};
  int y_{};
  int width_{};
  int label_col_{};
  int right_label_col_{};
  int required_width_{};
  int bottom_{};
  bool commit_{true};
  bool messages_{true};
};

// Height of a field's label line at its own font (0 when unlabelled).
int label_reserve(const Fl_Widget *widget);
int text_line_height(const Fl_Widget *widget);
int wrapped_widget_text_height(const Fl_Widget *widget, int width);
// The same, for a text the widget does not carry yet.
int wrapped_text_height(const Fl_Widget *widget, const char *text, int width);

// Places every main-window widget for the current EditorScroll viewport.
[[nodiscard]] int layout_main_window(EditorApp &app);

} // namespace layerc::editor
