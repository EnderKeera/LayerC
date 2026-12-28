#include "editor_app.hpp"
#include "editor_style.hpp"
#include "accessible_widgets.hpp"
#include "literal_text.hpp"
#include "item_preview.hpp"
#include "kit/painters.hpp"
#include "layerc/core/panel_presentation.hpp"
#include "layerc/core/panel_geometry.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/core/cooldown_engine.hpp"
#include "automation_simulator.hpp"
#include "platform/overlay_preview.hpp"
#include "overlay_preview_draw.hpp"

#include <FL/Fl.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace layerc::editor {
namespace {
Fl_Color token_color(const std::uint32_t value) {
  return fl_rgb_color(static_cast<uchar>((value >> 16U) & 0xFFU),
                      static_cast<uchar>((value >> 8U) & 0xFFU), static_cast<uchar>(value & 0xFFU));
}

// Single-line literal form of a target title for raw fl_draw: valid UTF-8
// keeps its review-quoted form (control characters stay escaped on one
// line); empty or invalid titles fall back to "window".
std::string literal_position_name(const std::string &title) {
  if (!title.empty() && core::is_valid_utf8(title)) return review_text(title);
  return "window";
}

// Chooses the positioning caption that fits the placement frame: the full
// caption first, then the longest UTF-8-boundary title prefix (binary
// search over complete candidate strings) with an ellipsis, then the bare
// positioned form, then the dimensions alone. The caller must already have
// set the caption font; measurements use whole strings. Omits the caption
// when no candidate fits the width or the full line height cannot fit.
std::optional<std::string> positioning_caption(const std::string &title, const int width,
                                               const int height, const int available_w,
                                               const int available_h) {
  if (available_h < fl_height()) return std::nullopt;
  const std::string dimensions = "(" + std::to_string(width) + "x" + std::to_string(height) + ")";
  const auto fits = [&](const std::string &text) {
    return !text.empty() && fl_width(text.c_str()) <= available_w;
  };
  const std::string name = literal_position_name(title);
  const std::string full = "Positioning on " + name + " " + dimensions;
  if (fits(full)) return full;
  std::vector<std::size_t> boundaries{0};
  for (std::size_t i = 1; i <= name.size(); ++i)
    if (i == name.size() || (static_cast<unsigned char>(name[i]) & 0xC0U) != 0x80U)
      boundaries.push_back(i);
  const auto candidate = [&](const std::size_t count) {
    return "Positioning on " + name.substr(0, boundaries[count]) + "... " + dimensions;
  };
  std::size_t lo = 0, hi = boundaries.size() - 1;
  while (lo < hi) {
    const std::size_t mid = lo + (hi - lo + 1) / 2;
    if (fits(candidate(mid)))
      lo = mid;
    else
      hi = mid - 1;
  }
  if (fits(candidate(lo))) return candidate(lo);
  const std::string positioned = "Positioning " + dimensions;
  if (fits(positioned)) return positioned;
  if (fits(dimensions)) return dimensions;
  return std::nullopt;
}
} // namespace

namespace {
struct PlacedPanel {
  layerc::core::PanelGeometry geometry;
  int left{}, top{};
  double scale{};
};
// Without a live game the corner frames the documented 1920 x 1080
// reference target (DesignSystem, "The preview corner").
constexpr int reference_target_width = 1920;
constexpr int reference_target_height = 1080;
struct TargetSize {
  int width{}, height{};
};
TargetSize target_size(const EditorApp &app) {
  if (const auto *task = app.preview_target()) return {task->width, task->height};
  return {reference_target_width, reference_target_height};
}
// The area anchors span: the target window's frame at its own shape, so bars
// always sit by the overlay's centre rule at the game's scale.
PlacedPanel placement(const layerc::core::Panel &panel, const PlacementFrame &frame,
                      const std::size_t count) {
  auto geometry = layerc::core::panel_geometry(panel, count);
  const auto scale = frame.scale > 0.0 ? frame.scale : 1.0;
  const auto width = static_cast<int>(geometry.size.width * scale);
  const auto height = static_cast<int>(geometry.size.height * scale);
  const auto origin = placed_origin(frame, panel.anchor_x, panel.anchor_y, width, height);
  return {std::move(geometry), origin.x, origin.y, scale};
}
} // namespace
PreviewCorner PanelPreview::corner() const {
  const auto target = target_size(app_);
  // A tall panel gets a clipped actual-size viewport, never more than half the
  // corner. Reserve the caption separately so the item cannot cover it.
  int actual_height = 0;
  if (const auto index = app_.panel_index()) {
    const auto &panel = app_.session.document().profile().panels[*index];
    const auto view = present(panel);
    if (view.presentation.visible && !view.presentation.items.empty()) {
      const auto geometry = core::panel_geometry(view.panel, view.presentation.items.size());
      const int label =
          kit::metric(kit::Metric::profile_row) + kit::metric(kit::Metric::gap_dialog);
      if (h() / 2 > label)
        actual_height =
            std::min(static_cast<int>(geometry.size.height * actual_size_scale()) + label, h() / 2);
    }
  }
  // The kit margin insets the frame (scaled).
  return preview_corner(x(), y(), w(), h(), target.width, target.height,
                        kit::metric(kit::Metric::margin), actual_height);
}
PanelPreview::PanelPreview(int x, int y, int width, int height, EditorApp &app)
    : Fl_Widget(x, y, width, height, "Local panel preview"), app_(app) {
  accessibility::set_accessible_role(*this, a11y::Role::canvas);
  sync_position_description();
  // The Preview role's default; Appearance may override it.
  color(token_color(current_editor_tokens().input));
}
PanelPreview::~PanelPreview() = default;

void PanelPreview::sync_position_description() {
  std::string text = "Drag the selected bar. Arrow keys nudge it one target pixel (Shift: ten).";
  if (app_.placement_active()) {
    const auto &target = *app_.placement();
    text += " Positioning on " + literal_position_name(target.title) + " (" +
            std::to_string(target.width) + "x" + std::to_string(target.height) + ").";
  }
  if (accessibility::accessible_description(*this) != text)
    accessibility::describe_with_tooltip(*this, text);
}

SimulatorPanelPreview PanelPreview::present(const core::Panel &panel, bool *simulated) const {
  if (simulated) *simulated = false;
  if (app_.automation) {
    if (auto value = app_.automation->panel_preview(panel.id)) {
      if (simulated) *simulated = true;
      return *value;
    }
  }
  const auto &document = app_.session.document();
  const auto &profile = document.profile();
  // LayerD's unreleased Direct Drag moves only the preview.
  core::Panel shown = panel;
  if (const auto *remote = app_.remote_anchor(panel.id)) {
    shown.anchor_x = remote->x;
    shown.anchor_y = remote->y;
  }
  const auto now = core::MonotonicClock::now();
  core::CooldownEngine engine(profile.cooldowns, profile.cooldown_groups);
  const auto states = engine.snapshot(now);
  std::optional<core::AutomationRuntimeSnapshot> automation;
  if (document.automation()) automation = core::automation_default_snapshot(*document.automation());
  core::PanelPresentationOverrides overrides;
  overrides.edit_mode = true;
  overrides.presentation_epoch = epoch_;
  const auto input_rows = core::input_rows(profile, keyboard_key_name);
  overrides.input_rows = input_rows;
  return {shown, core::present_panel(core::session_kind(profile), shown, profile.cooldowns, states,
                                     automation ? &*automation : nullptr, overrides, now)};
}

void PanelPreview::draw() {
  // The only preview wakeup is a real core flash edge. Deterministic replay
  // redraws on a simulator step, never against the wall clock.
  wake_timer_.cancel();
  std::optional<core::TimePoint> next;
  fl_push_clip(x(), y(), w(), h());
  fl_rectf(x(), y(), w(), h(), color());
  const auto view_corner = corner();
  const auto &frame = view_corner.frame;
  kit::paint_rect({frame.x, frame.y, frame.width, frame.height}, current_editor_tokens().border);
  if (app_.placement_active()) {
    fl_font(FL_HELVETICA, static_cast<int>(FL_NORMAL_SIZE));
    const auto &target = *app_.placement();
    const int inset = kit::metric(kit::Metric::gap_dialog) / 2;
    const int avail_w = frame.width - inset * 2;
    const int avail_h = frame.height - inset * 2;
    if (const auto caption =
            positioning_caption(target.title, target.width, target.height, avail_w, avail_h)) {
      fl_color(labelcolor());
      fl_push_clip(frame.x + inset, frame.y + inset, std::max(avail_w, 0), std::max(avail_h, 0));
      fl_draw(caption->c_str(), frame.x + inset, frame.y + inset + fl_height() - fl_descent());
      fl_pop_clip();
    }
  }
  if (app_.session.has_document()) {
    // A scaled panel may extend past the game edge, but the separate
    // Actual size caption and viewport never belong to the drag surface.
    if (view_corner.strip_height > 0)
      fl_push_clip(x(), y(), w(), std::max(0, view_corner.strip_top - y()));
    const auto &profile = app_.session.document().profile();
    for (const auto &panel : profile.panels) {
      bool simulated = false;
      const auto view = present(panel, &simulated);
      if (!view.presentation.visible) continue;
      const auto placed = placement(view.panel, frame, view.presentation.items.size());
      // The local overlay's own paint model: the shared display list on
      // Linux, the GDI overlay's rounded shapes on Windows.
      const auto paint = overlay_preview_paint(view.panel, view.presentation.items);
      draw_overlay_paint(paint, placed.left, placed.top, placed.scale);
      if (!simulated && view.presentation.next_wakeup &&
          (!next || *view.presentation.next_wakeup < *next))
        next = view.presentation.next_wakeup;
      if (panel.id == app_.selected_panel()) {
        // The renderer's edit-mode outline, drawn inside the placed rect so
        // the clip at the widget edge cannot halve it.
        const int outline_width = core::overlay_metrics.edit_selection_width;
        const int outline_inset = outline_width / 2;
        const int outline_w = static_cast<int>(placed.geometry.size.width * placed.scale);
        const int outline_h = static_cast<int>(placed.geometry.size.height * placed.scale);
        fl_color(token_color(core::overlay_palette.edit_selection));
        fl_line_style(FL_SOLID, outline_width);
        fl_rect(placed.left + outline_inset, placed.top + outline_inset,
                std::max(0, outline_w - outline_inset * 2),
                std::max(0, outline_h - outline_inset * 2));
        fl_line_style(0);
      }
    }
    if (view_corner.strip_height > 0) fl_pop_clip();
  }
  if (view_corner.strip_height > 0) {
    if (const auto index = app_.panel_index()) {
      const auto &selected = app_.session.document().profile().panels[*index];
      const auto view = present(selected);
      if (view.presentation.visible && !view.presentation.items.empty()) {
        const int inset = kit::metric(kit::Metric::margin);
        fl_font(FL_HELVETICA, static_cast<int>(FL_NORMAL_SIZE));
        fl_color(token_color(current_editor_tokens().subtext));
        fl_draw("Actual size", x() + inset, view_corner.strip_top, std::max(w() - inset * 2, 1),
                kit::metric(kit::Metric::profile_row), FL_ALIGN_LEFT | FL_ALIGN_TOP, nullptr, 0);
        const auto paint = overlay_preview_paint(view.panel, view.presentation.items);
        const auto geometry = core::panel_geometry(view.panel, view.presentation.items.size());
        std::optional<core::PanelRect> focus;
        // Opaque and hidden rows need not occupy a presentation slot.
        if (const auto row = app_.panel_page_->items().selected()) {
          std::string id;
          if (selected.items && *row < selected.items->size())
            id = (*selected.items)[*row].id;
          else if (!selected.items && *row < selected.cooldown_ids.size())
            id = core::legacy_item_id(*row);
          if (!id.empty()) {
            const auto &items = view.presentation.items;
            for (std::size_t i = 0; i < items.size() && i < geometry.items.size(); ++i)
              if (items[i].item_id == id) {
                focus = geometry.items[i];
                break;
              }
          }
        }
        const int label =
            kit::metric(kit::Metric::profile_row) + kit::metric(kit::Metric::gap_dialog);
        const int width = std::max(w() - inset * 2, 0);
        const int height = view_corner.strip_height - label;
        const double scale = actual_size_scale();
        const auto [dx, dy] = preview_offset(width, height, geometry.size.width,
                                             geometry.size.height, scale, 0.0, 0.0, focus);
        fl_push_clip(x() + inset, view_corner.strip_top + label, width, height);
        draw_overlay_paint(paint, x() + inset + dx, view_corner.strip_top + label + dy, scale);
        fl_pop_clip();
      }
    }
  }
  if (Fl::focus() == this && Fl::visible_focus()) draw_editor_focus(x(), y(), w(), h());
  fl_pop_clip();
  if (next && visible_r()) {
    const SteadyTimeout::Clock::duration minimum = std::chrono::milliseconds{1};
    wake_timer_.start(std::max(*next - core::MonotonicClock::now(), minimum));
  }
}

void PanelPreview::move_anchor(const std::string_view panel_id,
                               const std::function<void(core::Panel &)> &move) {
  const auto error = app_.session.edit(
      [&](auto &profile) {
        for (auto &panel : profile.panels)
          if (panel.id == panel_id) move(panel);
      },
      true);
  if (error)
    app_.report(StatusKind::failure, *error);
  else {
    app_.refresh_forms();
    app_.send_on_window_anchor(panel_id, false);
    app_.report(StatusKind::information,
                !app_.placement_active() ? "Unsaved preview placement."
                : on_window_edit_sessions()
                    ? "Positioning on the window: LayerD mirrors the preview on the game."
                    : "Positioning on the window: the live draft moves LayerD's overlay.",
                StatusVoice::silent);
    redraw();
  }
}

void PanelPreview::finish_move(const std::string_view panel_id) {
  // The release sends LayerD the drag's final position.
  app_.send_on_window_anchor(panel_id, true);
  dragging_.clear();
  app_.session.end_text_edit();
}

bool PanelPreview::nudge(const int key) {
  if (key != FL_Left && key != FL_Right && key != FL_Up && key != FL_Down) return false;
  if (!app_.apply_fields()) return true;
  const auto selected = app_.panel_index();
  if (!selected) return true;
  const auto &panel = app_.session.document().profile().panels[*selected];
  const auto view = present(panel);
  if (!view.presentation.visible || view.presentation.items.empty()) return true;
  const auto size = target_size(app_);
  const double step = Fl::event_shift() ? 10.0 : 1.0;
  const auto panel_id = panel.id;
  app_.session.end_text_edit();
  move_anchor(panel_id, [&](core::Panel &item) {
    if (key == FL_Left || key == FL_Right)
      item.anchor_x = std::clamp(
          item.anchor_x + (key == FL_Left ? -step : step) / std::max(size.width, 1), 0.0, 1.0);
    else
      item.anchor_y = std::clamp(
          item.anchor_y + (key == FL_Up ? -step : step) / std::max(size.height, 1), 0.0, 1.0);
  });
  finish_move(panel_id);
  return true;
}

const core::Panel *PanelPreview::panel_at(const int x, const int y) const {
  const auto view_corner = corner();
  if (view_corner.strip_height > 0 && y >= view_corner.strip_top) return nullptr;
  const core::Panel *over = nullptr, *around = nullptr;
  for (const auto &panel : app_.session.document().profile().panels) {
    const auto view = present(panel);
    if (!view.presentation.visible) continue;
    const auto placed = placement(view.panel, view_corner.frame, view.presentation.items.size());
    const double width = placed.geometry.size.width * placed.scale;
    const double height = placed.geometry.size.height * placed.scale;
    const auto hit = [&](const double grow_x, const double grow_y) {
      return x >= placed.left - grow_x && x < placed.left + width + grow_x &&
             y >= placed.top - grow_y && y < placed.top + height + grow_y;
    };
    // A bar drawn tiny at the target's scale stays large enough to grab.
    const bool grabbed = hit(std::max(0.0, (kit::scaled(28) - width) / 2),
                             std::max(0.0, (kit::scaled(14) - height) / 2));
    // The selected panel can be dragged even where others cover it. After it
    // comes the last one drawn under the pointer, then the last one near it.
    if (grabbed && panel.id == app_.selected_panel()) return &panel;
    if (hit(0, 0)) over = &panel;
    if (grabbed) around = &panel;
  }
  return over != nullptr ? over : around;
}

void PanelPreview::begin_drag(std::string panel_id) {
  dragging_ = std::move(panel_id);
  app_.panel_id_ = dragging_;
  app_.follow_panel();
  app_.session.end_text_edit();
  app_.refresh();
  // Selecting a panel can resize the frame, so measure the grab where the
  // panel is now. The grabbed point then stays under the pointer.
  const auto selected = app_.panel_index();
  if (dragging_.empty() || !selected) {
    dragging_.clear();
    return;
  }
  const auto &panel = app_.session.document().profile().panels[*selected];
  const auto view = present(panel);
  const auto centre = placed_origin(corner().frame, view.panel.anchor_x, view.panel.anchor_y, 0, 0);
  const int x = Fl::event_x(), y = Fl::event_y();
  grab_ = {.start_x = x,
           .start_y = y,
           .last_x = x,
           .last_y = y,
           .offset_x = x - centre.x,
           .offset_y = y - centre.y,
           .anchor_x = panel.anchor_x,
           .anchor_y = panel.anchor_y};
}

void PanelPreview::drag_to(const int x, const int y) {
  if (x == grab_.last_x && y == grab_.last_y) return; // a click moves nothing
  grab_.last_x = x;
  grab_.last_y = y;
  grab_.moved = true;
  // Back at the start is exactly the start, not its nearest pixel.
  const auto anchor = x == grab_.start_x && y == grab_.start_y
                          ? Anchor{grab_.anchor_x, grab_.anchor_y}
                          : anchor_at(corner().frame, x - grab_.offset_x, y - grab_.offset_y);
  move_anchor(dragging_, [&](core::Panel &panel) {
    panel.anchor_x = anchor.x;
    panel.anchor_y = anchor.y;
  });
}

void PanelPreview::end_drag() {
  const auto panel_id = std::exchange(dragging_, {});
  if (!std::exchange(grab_, {}).moved) return;
  finish_move(panel_id);
  // A drag that ended where it began left no undo step; show that.
  app_.report(app_.status_kind_,
              app_.placement_active() || app_.session.has_unsaved_changes() ? app_.status_text_
                                                                            : app_.edit_status(),
              StatusVoice::silent);
}

int PanelPreview::handle(int event) {
  // A narrower window hides the preview, and FLTK then sends neither a leave
  // nor a release.
  if (event == FL_HIDE && (Fl::belowmouse() == this || !dragging_.empty()))
    if (auto *top = window()) top->cursor(FL_CURSOR_DEFAULT);
  // Another window took the keyboard and with it the mouse: the drag is over.
  if ((event == FL_UNFOCUS || event == FL_HIDE) && !dragging_.empty()) end_drag();
  if (event == FL_ENTER || event == FL_MOVE || event == FL_LEAVE) {
    const bool over = event != FL_LEAVE && app_.session.has_document() &&
                      panel_at(Fl::event_x(), Fl::event_y()) != nullptr;
    if (auto *top = window()) top->cursor(over ? FL_CURSOR_MOVE : FL_CURSOR_DEFAULT);
    return 1;
  }
  if (event == FL_FOCUS || event == FL_UNFOCUS) {
    redraw();
    return event == FL_UNFOCUS || app_.session.has_document();
  }
  // Esc takes a drag back; the release that follows then moves nothing.
  if (event == FL_KEYDOWN && Fl::event_key() == FL_Escape && !dragging_.empty()) {
    drag_to(grab_.start_x, grab_.start_y);
    end_drag();
    return 1;
  }
  if (event == FL_KEYDOWN && Fl::focus() == this && app_.session.has_document() &&
      nudge(Fl::event_key()))
    return 1;
  if (!app_.session.has_document()) return Fl_Widget::handle(event);
  if (event == FL_PUSH && Fl::event_button() == FL_LEFT_MOUSE) {
    take_focus();
    if (!app_.apply_fields()) return 1;
    if (const auto *panel = panel_at(Fl::event_x(), Fl::event_y())) begin_drag(panel->id);
    return 1;
  } else if (event == FL_DRAG && !dragging_.empty()) {
    // FLTK sends no event when another window takes the mouse, so the release
    // may never arrive. Motion with the button up ends the drag instead.
    if ((Fl::event_state() & FL_BUTTON1) == 0) {
      end_drag();
      Fl::pushed(nullptr);
      return 1;
    }
    drag_to(Fl::event_x(), Fl::event_y());
    return 1;
  } else if (event == FL_RELEASE && !dragging_.empty()) {
    drag_to(Fl::event_x(), Fl::event_y());
    end_drag();
    return 1;
  }
  return Fl_Widget::handle(event);
}
} // namespace layerc::editor
