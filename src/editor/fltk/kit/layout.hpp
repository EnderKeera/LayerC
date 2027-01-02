#pragma once

#include "../editor_appearance.hpp"
#include "metrics.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Flex.H>
#include <FL/Fl_Grid.H>

#include <array>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

class Fl_Button;
class Fl_Check_Button;
class Fl_Input_;
class Fl_Window;

namespace layerc::editor {
class EditorScroll;
}

namespace layerc::editor::kit {

// Layout and the FLTK measurements it uses belong to the UI thread.
[[nodiscard]] int text_width(const char *label);
[[nodiscard]] int wrapped_height(const char *text, int width);
// The width at which a one-line text field shows all of `text`.
[[nodiscard]] int field_text_width(const Fl_Input_ &field, const char *text);
// The height at which a wrapping text field of this width shows all of `text`.
[[nodiscard]] int field_text_height(const Fl_Input_ &field, const char *text, int width);
[[nodiscard]] int button_width(const char *label);
[[nodiscard]] int check_label_offset() noexcept;
[[nodiscard]] int check_ring_margin() noexcept;
// One caption line above a control in the current font, with the space under it.
[[nodiscard]] int caption_gap() noexcept;
[[nodiscard]] int caption_height();
// Draws the control's own label on that line. Call it from the layout pass: the
// space follows the text size.
void caption_above(Fl_Widget &control);

// Wrapped text drawn at exactly the width the layout measured. A plain
// Fl_Box insets a left/right-aligned label by 3 px per side, so text
// measured at the box width would wrap one line later than it draws.
class WrappedText : public Fl_Box {
public:
  using Fl_Box::Fl_Box;

protected:
  void draw() override {
    draw_box();
    draw_label(x(), y(), w(), h());
  }
};

// A section heading, or a title at `logical_size`: the window's own text in
// semibold (DesignSystem.md, Typography). It never dims with the group it
// names, and an authored name is literal text that shortens when too long.
class Heading final : public Fl_Box {
public:
  explicit Heading(const char *text = nullptr, int logical_size = 0);
  // An authored name: a screen reader hears its '&' as well.
  void name(const std::string &text);

private:
  void draw() override;
  int logical_size_;
};

class RowLabel final : public Fl_Box {
public:
  RowLabel(const char *text, Fl_Widget &buddy);
  int handle(int event) override;

private:
  void draw() override;
  Fl_Widget_Tracker buddy_;
};

inline constexpr std::array form_hint_painted_text{
    PaintedText{FixedInk::subtext, PaintedGround::beneath, PaintedPurpose::options_hint, false}};

// Measured content for DialogFrame. The window owns the actual FLTK group.
class DialogContent {
public:
  [[nodiscard]] virtual Fl_Group &group() = 0;
  [[nodiscard]] virtual int minimum_width() const = 0;
  [[nodiscard]] virtual int natural_width() const { return minimum_width(); }
  [[nodiscard]] virtual int height_for(int width) const = 0;
  // Opt-in vertical growth: with DialogSizing::resizable the frame keeps the
  // user's width and grown height (capped at the work area) and resize() receives the
  // extra body height to distribute. Requires a kit::DialogWindow host so
  // the frame sees window resizes.
  [[nodiscard]] virtual bool grows_vertically() const { return false; }
  virtual void finish() {}

protected:
  ~DialogContent() = default;
};

class Form final : public Fl_Grid, public DialogContent {
public:
  Form();
  RowLabel &field_row(const char *label, Fl_Widget &control,
                      std::optional<int> logical_width = std::nullopt);
  void check_row(Fl_Check_Button &button);
  Fl_Box &hint(Fl_Widget &owner, const char *text, std::initializer_list<std::string> reserve = {});
  void gap_row(Metric metric);

  [[nodiscard]] int label_column() const;
  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override;
  [[nodiscard]] int natural_width() const override { return widest_check(); }
  [[nodiscard]] int height_for(int width) const override;
  void finish() override;
  void resize(int x, int y, int w, int h) override;

private:
  struct Row {
    Fl_Widget *control{};
    RowLabel *label{};
    Fl_Box *hint{};
    std::optional<int> logical_width;
    std::optional<Metric> gap;
    std::vector<std::string> reserve;
  };

  [[nodiscard]] int widest_check() const;
  [[nodiscard]] std::vector<int> row_heights(int width, int column) const;
  std::vector<Row> rows_;
  bool finished_{};
};

class ButtonRow final : public Fl_Flex {
public:
  ButtonRow();
  void leading(Fl_Button &button);
  void action(Fl_Button &button);
  [[nodiscard]] int width() const;
  void resize(int x, int y, int w, int h) override;

private:
  Fl_Box *spacer_{};
};

enum class DialogSizing { fixed, resizable };

class DialogFrame final {
public:
  DialogFrame(Fl_Window &window, DialogContent &content, ButtonRow &buttons,
              int preferred_logical_width, int work_width, DialogSizing sizing);
  ~DialogFrame();
  DialogFrame(const DialogFrame &) = delete;
  DialogFrame &operator=(const DialogFrame &) = delete;

  void refit(int requested_client_width = 0);
  void place();
  // Without the vertical scroll bar: the window's own minimum is wider when the
  // narrowest content is too tall for the work area.
  [[nodiscard]] int minimum_width() const;

private:
  struct WorkArea {
    int screen, x, y, width, height, frame_width, frame_height;
    float scale;
    bool operator==(const WorkArea &) const = default;
  };

  [[nodiscard]] WorkArea work_area() const;
  void place(const WorkArea &area);
  [[nodiscard]] static int chrome_height();
  void user_resized(int width, int height);
  static void resize_sink(void *data, int width, int height);
  static void check_work_area(void *data);

  Fl_Window &window_;
  DialogContent &content_;
  ButtonRow &buttons_;
  EditorScroll &viewport_;
  int preferred_logical_width_;
  int work_width_;
  DialogSizing sizing_;
  std::optional<WorkArea> fitted_area_;
  MetricsSubscription subscription_{};
  bool fitting_{};
  int user_width_{};                     // Client width the user chose; 0 = natural width.
  int grown_viewport_height_{};          // User-grown viewport height; 0 = fitted height.
  int fitted_width_{}, fitted_height_{}; // Client size set by the last refit.
};

} // namespace layerc::editor::kit
