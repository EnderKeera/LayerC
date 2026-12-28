#include "automation_controls.hpp"
#include "kit/layout.hpp"
#include "kit/metrics.hpp"
#include "main_layout.hpp"

#include <algorithm>
#include <iterator>

namespace layerc::editor {
namespace {
// A disabled button's reason, wrapped under its row; no room while hidden.
void place_reason(RowFlow &flow, Fl_Box *reason) {
  if (!reason->visible()) return;
  const int height = wrapped_widget_text_height(reason, flow.width());
  if (flow.commit()) reason->resize(flow.x(), flow.y(), flow.width(), height);
  flow.skip(height + kit::metric(kit::Metric::gap_dialog));
}

// A status line: its glyph beside the first line of the wrapped text.
void place_status(RowFlow &flow, EditorStatusMark *mark, Fl_Box *text) {
  if (!text->visible()) return;
  const int glyph = kit::metric(kit::Metric::status_glyph);
  const int indent = glyph + kit::metric(kit::Metric::gap_dialog);
  const int width = std::max(1, flow.width() - indent);
  const int height = kit::wrapped_height(text->label(), width);
  if (flow.commit()) {
    const int line = kit::wrapped_height("X", width);
    mark->resize(flow.x(), flow.y() + (line - glyph) / 2, glyph, glyph);
    text->resize(flow.x() + indent, flow.y(), width, height);
  }
  flow.skip(height + kit::metric(kit::Metric::gap_dialog));
}
} // namespace

// During placement resize the selected group before placing its children (a
// scroll group can move them on resize).
AutomationControls::Extent AutomationControls::place(const int x, const int y, const int width,
                                                     const bool commit) const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int control_h = kit::metric(kit::Metric::control_height);
  RowFlow flow(x, y, width, commit);
  if (current_view == 0 && !basic_splits(width))
    basic_columns(flow, true);
  else
    flow.label_column({view, preset});
  flow.row_with_buttons(view, {});
  flow.row_with_buttons(preset, {{create, 0}, {remove, 0}});
  place_reason(flow, create_reason);
  flow.skip(gap);
  const int top = flow.y();
  const auto view_layout = [&](const bool apply_layout) {
    switch (current_view) {
    case 1:
      return place_simulation(x, top, width, apply_layout);
    case 2:
      return place_advanced(x, top, width, apply_layout);
    case 3:
      return place_live(x, top, width, apply_layout);
    default:
      return place_basic(x, top, width, apply_layout);
    }
  };
  const auto extent = view_layout(false);
  if (commit) {
    Fl_Group *const groups[] = {basic, simulation, advanced, live_view};
    groups[current_view]->resize(x, top, width, extent.height);
    view_layout(true);
  }
  flow.skip(extent.height);
  flow.skip(gap);
  const int buttons_w = kit::scaled(160);
  flow.place(load_trace, x, flow.y(), buttons_w, control_h);
  flow.place(save_trace, x + buttons_w + gap, flow.y(), buttons_w, control_h);
  flow.skip(control_h + gap);
  flow.block(validation, control_h);
  return {std::max(extent.width, flow.required_width()), flow.y() - y};
}

AutomationControls::Extent AutomationControls::place_basic(const int x, const int y,
                                                           const int width,
                                                           const bool commit) const {
  const int gap_main = kit::metric(kit::Metric::gap_main);
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int left_w = kit::metric(kit::Metric::slot_min);
  if (basic_splits(width)) {
    const int right_x = x + left_w + gap_main;
    const int right_w = width - left_w - gap_main;
    RowFlow left(x, y, left_w, commit);
    left.label_column({automations});
    left.block(automations, kit::scaled(150));
    if (retry) left.plain(retry, kit::scaled(110));
    RowFlow right(right_x, y, right_w, commit);
    place_basic_fields(right, right_x, false, commit);
    return {right_x - x + right.required_width(), std::max(left.y(), right.y()) - y + gap};
  }
  RowFlow flow(x, y, width, commit);
  basic_columns(flow, true);
  flow.block(automations, kit::scaled(150));
  if (retry) flow.plain(retry, kit::scaled(110));
  place_basic_fields(flow, x, true, commit);
  return {flow.required_width(), flow.y() - y + gap};
}

// Only split when the properties column can accommodate its fixed controls.
bool AutomationControls::basic_splits(const int width) const {
  const int left_w = kit::metric(kit::Metric::slot_min);
  RowFlow probe(0, 0, left_w, false);
  place_basic_fields(probe, 0, false, false);
  return width >=
         left_w + kit::metric(kit::Metric::gap_main) + std::max(left_w, probe.required_width());
}

// Every row of one column shares its label widths, so the fields line up. The
// view's own two rows join them where nothing stands between.
void AutomationControls::basic_columns(RowFlow &flow, const bool with_view) const {
  if (sentence->visible()) {
    // Hidden blanks take no part, so the column fits the sentence on screen.
    if (with_view)
      flow.label_column({view, preset, name, palette, when, when_input, then, amount, set_number,
                         set_state, set_time, panel_state, timer_time});
    else
      flow.label_column({name, palette, when, when_input, then, amount, set_number, set_state,
                         set_time, panel_state, timer_time});
    flow.right_labels({when_cooldown, when_timer, then_counter, then_variable, then_cooldown,
                       then_panel, then_timer, panel_time});
    return;
  }
  if (with_view)
    flow.label_column({view, preset, name, palette, rule_id, source, action, value});
  else
    flow.label_column({name, palette, rule_id, source, action, value});
  flow.right_labels({event, priority, target});
}

void AutomationControls::place_basic_fields(RowFlow &flow, const int x, const bool with_view,
                                            const bool commit) const {
  basic_columns(flow, with_view);
  flow.pair(name, enabled);
  flow.row_with_buttons(palette, {{add, 0}, {erase, 0}});
  place_reason(flow, add_reason);
  flow.block(nodes, kit::scaled(110));
  place_reason(flow, fields_reason);
  if (sentence->visible()) {
    // Resizing the group moves its children, so it is sized from a dry run first.
    RowFlow measure(x, flow.y(), flow.width(), false);
    basic_columns(measure, with_view);
    place_sentence(measure);
    if (commit) sentence->resize(x, flow.y(), flow.width(), measure.y() - flow.y());
    place_sentence(flow);
    place_basic_end(flow);
    return;
  }
  const int props_y = flow.y();
  const int props_w = flow.width();
  // Measure the nested groups first: resizing a group after its children
  // are placed moves them, so each group is sized once, before placement.
  RowFlow measure(x, props_y, props_w, false);
  basic_columns(measure, with_view);
  measure.pair(rule_id, event);
  measure.pair(source, priority);
  const int fields_y = measure.y();
  RowFlow measure_fields(x, fields_y, props_w, false);
  basic_columns(measure_fields, with_view);
  measure_fields.pair(action, target);
  measure_fields.pair(value, repeating);
  const int fields_h = measure_fields.y() - fields_y;
  measure.skip(fields_h);
  if (commit) {
    properties->resize(x, props_y, props_w, measure.y() - props_y);
    action_fields->resize(x, fields_y, props_w, fields_h);
  }
  RowFlow props(x, props_y, props_w, commit);
  basic_columns(props, with_view);
  props.pair(rule_id, event);
  props.pair(source, priority);
  RowFlow fields(x, fields_y, props_w, commit);
  basic_columns(fields, with_view);
  fields.pair(action, target);
  fields.pair(value, repeating);
  flow.skip(measure.y() - props_y);
  place_basic_end(flow);
}

void AutomationControls::place_sentence(RowFlow &flow) const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int words = kit::wrapped_height(sentence_words->label(), flow.width());
  flow.place(sentence_words, flow.x(), flow.y(), flow.width(), words);
  flow.skip(words + gap);
  // Exactly one source and one target show; a hidden half takes no room.
  if (when_input->visible()) {
    flow.row(when);
    flow.row_with_buttons(when_input, {{capture_input, 0}});
  } else {
    flow.pair(when, when_cooldown->visible() ? when_cooldown : when_timer);
  }
  Fl_Widget *const targets[]{then_counter, then_variable, then_cooldown, then_panel, then_timer};
  const auto shown_target =
      std::ranges::find_if(targets, [](const auto *blank) { return blank->visible() != 0; });
  flow.pair(then, shown_target == std::end(targets) ? nullptr : *shown_target);
  flow.row(amount);
  flow.row(set_number);
  flow.row(set_state);
  flow.row(set_time);
  flow.pair(panel_state, panel_time);
  place_reason(flow, panel_time_hint);
  flow.pair(timer_time, timer_repeats);
  flow.button_row({try_it});
  place_status(flow, try_mark, try_text);
  place_reason(flow, try_note);
}

// What the sentence and the fields share under them.
void AutomationControls::place_basic_end(RowFlow &flow) const {
  place_status(flow, wiring_mark, wiring_text);
  flow.button_row({wiring_go});
  flow.plain(as_fields);
  flow.plain(apply, kit::scaled(245));
}

AutomationControls::Extent AutomationControls::place_advanced(const int x, const int y,
                                                              const int width,
                                                              const bool commit) const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int control_h = kit::metric(kit::Metric::control_height);
  RowFlow flow(x, y, width, commit);
  flow.label_column({json});
  flow.block(json, kit::scaled(185));
  const int buttons_w = kit::scaled(220);
  flow.place(json_apply, x, flow.y(), buttons_w, control_h);
  flow.place(json_validate, x + buttons_w + gap, flow.y(), kit::scaled(150), control_h);
  flow.skip(control_h + gap);
  place_reason(flow, json_reason);
  return {flow.required_width(), flow.y() - y};
}

AutomationControls::Extent AutomationControls::place_simulation(const int x, const int y,
                                                                const int width,
                                                                const bool commit) const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  RowFlow flow(x, y, width, commit);
  flow.label_column({sim_event, sim_source, sim_fields, speed, breakpoint, assertions});
  flow.row(sim_event);
  flow.pair(sim_source, sim_fields);
  flow.button_row({event_add, reset, step, play});
  flow.row(speed);
  flow.pair(breakpoint, assertions);
  flow.block(state_scroll, kit::scaled(92));
  if (commit) {
    kit::caption_above(*state);
    place_state();
  }
  return {flow.required_width(), flow.y() - y + gap};
}

void AutomationControls::place_state() const {
  const int gap = kit::metric(kit::Metric::gap_dialog), top = label_reserve(state);
  int width = std::max(1, state_scroll->w() - 2 * gap);
  const auto height = [&] {
    return std::max(kit::scaled(65), kit::field_text_height(*state, state->value(), width));
  };
  int tall = height();
  if (top + tall > state_scroll->h()) {
    const int bar = state_scroll->scrollbar_size();
    width = std::max(1, width - (bar ? bar : Fl::scrollbar_size()));
    tall = height();
  }
  // Fl_Scroll counts from the text once it has drawn, not from the caption above
  // it, so the place comes from where the text is, and goes back the same way.
  // Before the first layout the area has no size, so there is no place to keep.
  const int first = state_scroll->y() + top;
  const int seen = state_scroll->h() <= 0 ? 0
                                          : std::clamp(first - state->y(), 0,
                                                       std::max(0, top + tall - state_scroll->h()));
  state_scroll->scroll_to(0, seen - top);
  state->resize(state_scroll->x() + gap, first - seen, width, tall);
  state_scroll->redraw();
}

AutomationControls::Extent AutomationControls::place_live(const int x, const int y, const int width,
                                                          const bool commit) const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  RowFlow flow(x, y, width, commit);
  // Both controls draw their own labels, so neither needs a label column.
  flow.plain(trace_enabled, 0);
  flow.plain(trace_replay, kit::scaled(350));
  flow.block(trace_state, kit::scaled(100));
  return {flow.required_width(), flow.y() - y + gap};
}
} // namespace layerc::editor
