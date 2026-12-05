#pragma once

#include "editor_geometry.hpp"

#include <cstdint>
#include <optional>
#include <utility>

class Fl_Scrollbar;
class Fl_Widget;

namespace layerc::editor::kit {

struct ScrollbarInk {
  std::uint32_t track, edge, thumb, hot_thumb;
  std::optional<std::uint32_t> hot_outline;
};

struct ScrollbarGeometry {
  EditorBounds track, edge, thumb;
};

void apply_scrollbar_metrics();
[[nodiscard]] ScrollbarInk scrollbar_ink();
[[nodiscard]] ScrollbarGeometry scrollbar_geometry(const Fl_Scrollbar &bar, bool leading_edge);
void paint_scrollbar(const ScrollbarInk &ink, const ScrollbarGeometry &geometry, bool hot);

class ScrollbarPair {
public:
  // Observe the owner's ordinary FLTK events; never intercept a child event.
  void observe(int event, Fl_Widget &owner, const Fl_Scrollbar &vertical,
               const Fl_Scrollbar &horizontal);
  void paint(const Fl_Scrollbar &vertical, const Fl_Scrollbar &horizontal) const;

private:
  std::optional<std::pair<int, int>> pointer_;
  [[nodiscard]] bool hot(const ScrollbarGeometry &geometry) const;
};

} // namespace layerc::editor::kit
