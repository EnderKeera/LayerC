#pragma once

#include "a11y/fltk_hooks.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"
#include "kit/scrollbar.hpp"

#include <FL/Fl_Hold_Browser.H>
#include <chrono>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace layerc::editor {
enum class EditorRole : std::uint8_t;

namespace kit {

struct ListRowInk {
  std::uint32_t fill, text, hover_fill, selection, selected_text, disabled, accent, selected_focus;
  bool outline_hover;
};

struct RowState {
  bool enabled, hot, selected, focused_row, list_focused;
};

struct ListRowLabel {
  std::string_view text;
  Fl_Font face;
  Fl_Fontsize size;
  std::span<const int> columns{};
  char separator{'\t'};
  int horizontal_offset{};
};

void paint_list_row(const EditorBounds &box, const ListRowInk &ink, RowState state,
                    ListRowLabel label);

// A row that leads with its own check box: a name, a quieter detail beside it
// where both fit, and a tag at the right edge.
struct CheckRow {
  std::string_view name, detail{}, tag{};
  bool checked{};
};

// `check` is the list role's ink; its secondary paints the detail and the tag.
void paint_check_row(const EditorBounds &box, const ListRowInk &ink, ControlInk check,
                     RowState state, const CheckRow &row, Fl_Font face, Fl_Fontsize size);

// `text` whole where it fits `width` in the current font, otherwise its longest
// start that fits with an ellipsis. Never cuts inside a UTF-8 character.
[[nodiscard]] std::string elided_text(std::string_view text, int width);

// Finds an entry by the start of its name as it is typed, as Windows lists do.
// Keys in quick succession build a prefix; one repeated letter steps through
// the entries that start with it.
class TypeSearch {
public:
  using Clock = std::chrono::steady_clock;
  static constexpr Clock::duration pause = std::chrono::seconds(1);

  // Takes the current key event's text. False for a key that types nothing
  // here, such as a shortcut or a Space that starts no name.
  [[nodiscard]] bool type_key();
  [[nodiscard]] bool type(std::string_view text, Clock::time_point now);
  // The matching entry of 0 to count - 1, or -1. `current` is -1 for none. The
  // search goes past the end and on from the start.
  [[nodiscard]] int find(int current, int count, const std::function<std::string(int)> &name) const;
  void reset() { prefix_.clear(); }

private:
  std::u32string prefix_; // lower case
  Clock::time_point last_{};
};

class ListBrowser : public Fl_Hold_Browser, public a11y::RowGeometry {
public:
  ListBrowser(int x, int y, int width, int height, const char *label = nullptr);
  ListBrowser(int x, int y, int width, int height, const char *label, EditorRole role);
  ~ListBrowser() override;

  [[nodiscard]] EditorRole appearance_role() const noexcept { return role_; }
  [[nodiscard]] int row_at(int x, int y) const;
  [[nodiscard]] std::optional<EditorBounds> row_bounds(int row) const;
  [[nodiscard]] std::optional<EditorBounds> row_bounds(int row,
                                                       const std::vector<int> &tops) const override;
  [[nodiscard]] std::vector<int> row_tops() const override;
  [[nodiscard]] std::optional<bool> row_checked(int row) const override;
  // The full text shown as a tooltip while the pointer is over a cut row.
  [[nodiscard]] const std::string &row_tip() const noexcept { return row_tip_; }
  int handle(int event) override;

protected:
  void draw() override;
  int item_height(void *item) const override;
  int item_width(void *item) const override;
  void item_draw(void *item, int x, int y, int width, int height) const override;
  [[nodiscard]] EditorBounds viewport() const;
  // A row described here paints as a check row; its text still names it.
  [[nodiscard]] virtual std::optional<CheckRow> check_row(int) const { return {}; }

private:
  [[nodiscard]] Metric row_metric() const noexcept;
  void refit_rows();
  void select_pointer_row(int row);
  void page(int direction);
  void select_key_row(int row);
  void select_edge(bool at_end);
  [[nodiscard]] bool handle_key();
  [[nodiscard]] ListRowLabel row_label(void *item) const;
  [[nodiscard]] std::string cut_row_text(int row) const;
  void update_row_tip(bool inside);
  void paint_item(void *item, const EditorBounds &box) const;

  EditorRole role_;
  MetricsSubscription metrics_changed_;
  ScrollbarPair scrollbar_chrome_;
  int pointer_x_{}, pointer_y_{};
  bool pointer_inside_{}, list_focused_{};
  bool selecting_{}, selection_changed_{}, toggling_{};
  int previous_drag_y_{};
  TypeSearch search_;
  std::string row_tip_;
  ListRowInk ink_{};
  ControlInk check_ink_{};
  // FLTK paints its own frame over the focused item after item_draw().
  mutable std::optional<EditorBounds> deferred_focus_;
};

} // namespace kit
} // namespace layerc::editor
