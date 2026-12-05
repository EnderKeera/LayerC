#pragma once

#include "a11y/fltk_hooks.hpp"
#include "kit/metrics.hpp"
#include "kit/scrollbar.hpp"

#include <FL/Fl_Hold_Browser.H>
#include <cstdint>
#include <span>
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

class ListBrowser : public Fl_Hold_Browser, public a11y::RowGeometry {
public:
  ListBrowser(int x, int y, int width, int height, const char *label = nullptr);
  ListBrowser(int x, int y, int width, int height, const char *label, EditorRole role);
  ~ListBrowser() override;

  [[nodiscard]] EditorRole appearance_role() const noexcept { return role_; }
  [[nodiscard]] int row_at(int x, int y) const;
  [[nodiscard]] std::optional<EditorBounds> row_bounds(int row) const;
  [[nodiscard]] std::optional<EditorBounds>
  row_bounds(int row, const std::vector<int> &tops) const override;
  [[nodiscard]] std::vector<int> row_tops() const override;
  int handle(int event) override;

protected:
  void draw() override;
  int item_height(void *item) const override;
  int item_width(void *item) const override;
  void item_draw(void *item, int x, int y, int width, int height) const override;
  [[nodiscard]] EditorBounds viewport() const;

private:
  [[nodiscard]] Metric row_metric() const noexcept;
  void refit_rows();
  void select_pointer_row(int row);
  void page(int direction);
  void paint_item(void *item, const EditorBounds &box) const;

  EditorRole role_;
  MetricsSubscription metrics_changed_;
  ScrollbarPair scrollbar_chrome_;
  int pointer_x_{}, pointer_y_{};
  bool pointer_inside_{}, list_focused_{};
  bool selecting_{}, selection_changed_{};
  int previous_drag_y_{};
  ListRowInk ink_{};
  // FLTK paints its own frame over the focused item after item_draw().
  mutable std::optional<EditorBounds> deferred_focus_;
};

} // namespace kit
} // namespace layerc::editor
