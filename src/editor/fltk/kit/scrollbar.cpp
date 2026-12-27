#include "kit/scrollbar.hpp"

#include "editor_style.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"

#include <FL/Fl_Scrollbar.H>
#include <FL/fl_draw.H>

#include <algorithm>

namespace layerc::editor::kit {
namespace {

void fill(const EditorBounds &box, const std::uint32_t rgb) {
  if (box.width > 0 && box.height > 0) fl_rectf(box.x, box.y, box.width, box.height, fl_of(rgb));
}

} // namespace

void apply_scrollbar_metrics() {
  // Logical pixels. FLTK applies the actual screen scale to paint and input.
  [[maybe_unused]] static const auto subscription =
      subscribe_metrics_changed(apply_scrollbar_metrics);
  Fl::scrollbar_size(metric(Metric::scrollbar_track));
}

ScrollbarInk scrollbar_ink() {
  const auto colors = current_editor_tokens();
  const bool contrast = editor_style_contrast_palette().has_value();
  const bool system = !contrast && current_editor_style_appearance().theme == EditorTheme::system;
  ScrollbarInk ink{colors.input,
                   system ? rgb_of(fl_inactive(FL_FOREGROUND_COLOR)) : colors.divider,
                   system ? control_border(colors.input) : colors.border,
                   colors.secondary,
                   {}};
  if (contrast) {
    if (colors.accent != ink.track && colors.accent != ink.thumb)
      ink.hot_thumb = colors.accent;
    else
      ink.hot_outline = ink.track;
  }
  return ink;
}

ScrollbarGeometry scrollbar_geometry(const Fl_Scrollbar &bar, const bool leading_edge) {
  const EditorBounds track{bar.x(), bar.y(), bar.w(), bar.h()};
  const bool across = bar.type() == FL_HORIZONTAL;
  const int length = across ? track.width : track.height;
  const int thickness = across ? track.height : track.width;
  if (thickness <= 0 || length <= 0) return {};

  // Kit bars have FLTK's inset-free box. Match Fl_Scrollbar::handle (end
  // squares) and Fl_Slider::draw (rounded length/offset and minimum thumb).
  const int end = length / 3 >= thickness ? thickness : 0;
  const int travel = length - 2 * end;
  const int extent =
      std::clamp(static_cast<int>(bar.slider_size() * static_cast<float>(travel) + .5),
                 std::min(travel, thickness / 2 + 1), travel);
  const double span = bar.maximum() - bar.minimum();
  const double fraction =
      span == 0.0 ? 0.5 : std::clamp((bar.Fl_Slider::value() - bar.minimum()) / span, 0.0, 1.0);
  const int start = end + static_cast<int>(fraction * (travel - extent) + .5);
  const int thumb = std::min(thickness, metric(Metric::scrollbar_thumb));
  const int inset = (thickness - thumb) / 2;
  const int edge = std::min(thickness, metric(Metric::outline));
  const int cross = leading_edge ? 0 : thickness - edge;
  if (across)
    return {track,
            {track.x, track.y + cross, length, edge},
            {track.x + start, track.y + inset, extent, thumb}};
  return {track,
          {track.x + cross, track.y, edge, length},
          {track.x + inset, track.y + start, thumb, extent}};
}

void paint_scrollbar(const ScrollbarInk &ink, const ScrollbarGeometry &geometry, const bool hot) {
  fill(geometry.track, ink.track);
  if (geometry.edge.width > 0 && geometry.edge.height > 0)
    paint_rule(geometry.edge, ink.edge,
               geometry.edge.x != geometry.track.x || geometry.edge.y != geometry.track.y);
  fill(geometry.thumb, hot ? ink.hot_thumb : ink.thumb);
  if (hot && ink.hot_outline && geometry.thumb.width > 1 && geometry.thumb.height > 1) {
    paint_rect(geometry.thumb, *ink.hot_outline);
  }
}

bool ScrollbarPair::hot(const ScrollbarGeometry &geometry) const {
  return pointer_ && geometry.thumb.contains(pointer_->first, pointer_->second);
}

void ScrollbarPair::observe(const int event, Fl_Widget &owner, const Fl_Scrollbar &vertical,
                            const Fl_Scrollbar &horizontal) {
  const auto previous = pointer_;
  switch (event) {
  case FL_ENTER:
  case FL_MOVE:
  case FL_MOUSEWHEEL:
  case FL_PUSH:
    pointer_.emplace(Fl::event_x(), Fl::event_y());
    break;
  case FL_LEAVE:
  case FL_HIDE:
  case FL_DEACTIVATE:
    pointer_.reset();
    break;
  default:
    return;
  }
  if (pointer_ == previous) return;
  const auto changed = [&](const Fl_Scrollbar &bar) {
    if (!bar.visible()) return false;
    const auto thumb = scrollbar_geometry(bar, true).thumb;
    return (pointer_ && thumb.contains(pointer_->first, pointer_->second)) !=
           (previous && thumb.contains(previous->first, previous->second));
  };
  if (changed(vertical) || changed(horizontal)) owner.redraw();
}

void ScrollbarPair::paint(const Fl_Scrollbar &vertical, const Fl_Scrollbar &horizontal) const {
  if (!vertical.visible() && !horizontal.visible()) return;
  const auto ink = scrollbar_ink();
  const auto paint_bar = [&](const Fl_Scrollbar &bar, const bool leading_edge) {
    if (!bar.visible()) return;
    const auto geometry = scrollbar_geometry(bar, leading_edge);
    paint_scrollbar(ink, geometry, bar.active_r() && hot(geometry));
  };
  paint_bar(vertical, (vertical.align() & FL_ALIGN_LEFT) == 0);
  paint_bar(horizontal, (vertical.align() & FL_ALIGN_TOP) == 0);
  if (vertical.visible() && horizontal.visible())
    fill({vertical.x(), horizontal.y(), vertical.w(), horizontal.h()}, ink.track);
}

} // namespace layerc::editor::kit
