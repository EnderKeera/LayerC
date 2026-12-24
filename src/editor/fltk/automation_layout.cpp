#include "automation_controls.hpp"
#include "kit/metrics.hpp"
#include "main_layout.hpp"

#include <algorithm>

namespace layerc::editor {
namespace {
// A disabled button's reason, wrapped under its row; no room while hidden.
void place_reason(RowFlow &flow, Fl_Box *reason) {
  if (!reason->visible()) return;
  const int height = wrapped_widget_text_height(reason, flow.width());
  if (flow.commit()) reason->resize(flow.x(), flow.y(), flow.width(), height);
  flow.skip(height + kit::metric(kit::Metric::gap_dialog));
}
} // namespace

// RowFlow reserves each field's label room, above it or in its label column.
void AutomationControls::place_keyed_labels() const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  for (const auto &[label, field] : keyed_labels) {
    label->labelsize(field->labelsize());
    const int label_w = label_text_width(field);
    if (field->align() & FL_ALIGN_TOP) {
      const int reserve = label_reserve(field);
      label->resize(field->x(), field->y() - reserve, std::min(label_w, field->w()), reserve);
    } else {
      label->resize(field->x() - gap - label_w, field->y(), label_w, field->h());
    }
  }
}

// During placement resize the selected group before placing its children (a
// scroll group can move them on resize).
AutomationControls::Extent AutomationControls::place(const int x, const int y, const int width,
                                                     const bool commit) const {
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int control_h = kit::metric(kit::Metric::control_height);
  RowFlow flow(x, y, width, commit);
  flow.label_column({view, preset});
  flow.row_with_buttons(view, {});
  flow.row_with_buttons(preset, {{create, 0}, {remove, 0}});
  place_reason(flow, create_reason);
  flow.skip(gap);
  const int top = flow.y();
  const auto view_layout = [&](const bool apply_layout) {
    switch (current_view) {
    case 1: return place_simulation(x, top, width, apply_layout);
    case 2: return place_advanced(x, top, width, apply_layout);
    case 3: return place_live(x, top, width, apply_layout);
    default: return place_basic(x, top, width, apply_layout);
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
  if (commit) place_keyed_labels();
  return {std::max(extent.width, flow.required_width()), flow.y() - y};
}

AutomationControls::Extent AutomationControls::place_basic(const int x, const int y,
                                                           const int width,
                                                           const bool commit) const {
  const int gap_main = kit::metric(kit::Metric::gap_main);
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int left_w = kit::metric(kit::Metric::slot_min);
  // Only split when the properties column can accommodate its fixed controls.
  RowFlow probe(0, 0, left_w, false);
  place_basic_fields(probe, 0, false);
  if (width >= left_w + gap_main + std::max(left_w, probe.required_width())) {
    const int right_x = x + left_w + gap_main;
    const int right_w = width - left_w - gap_main;
    RowFlow left(x, y, left_w, commit);
    left.label_column({automations});
    left.block(automations, kit::scaled(150));
    if (retry) left.plain(retry, kit::scaled(110));
    RowFlow right(right_x, y, right_w, commit);
    place_basic_fields(right, right_x, commit);
    return {right_x - x + right.required_width(), std::max(left.y(), right.y()) - y + gap};
  }
  RowFlow flow(x, y, width, commit);
  flow.label_column({automations, name, enabled, palette, nodes});
  flow.block(automations, kit::scaled(150));
  if (retry) flow.plain(retry, kit::scaled(110));
  place_basic_fields(flow, x, commit);
  return {flow.required_width(), flow.y() - y + gap};
}

void AutomationControls::place_basic_fields(RowFlow &flow, const int x, const bool commit) const {
  flow.label_column({name, enabled, palette, nodes});
  flow.pair(name, enabled);
  flow.row_with_buttons(palette, {{add, 0}, {erase, 0}});
  place_reason(flow, add_reason);
  flow.block(nodes, kit::scaled(110));
  const int props_y = flow.y();
  const int props_w = flow.width();
  // Measure the nested groups first: resizing a group after its children
  // are placed moves them, so each group is sized once, before placement.
  RowFlow measure(x, props_y, props_w, false);
  measure.label_column({rule_id, event, source, priority, action, target, value});
  measure.pair(rule_id, event);
  measure.pair(source, priority);
  const int fields_y = measure.y();
  RowFlow measure_fields(x, fields_y, props_w, false);
  measure_fields.label_column({action, target, value, repeating});
  measure_fields.pair(action, target);
  measure_fields.pair(value, repeating);
  const int fields_h = measure_fields.y() - fields_y;
  measure.skip(fields_h);
  if (commit) {
    properties->resize(x, props_y, props_w, measure.y() - props_y);
    action_fields->resize(x, fields_y, props_w, fields_h);
  }
  RowFlow props(x, props_y, props_w, commit);
  props.label_column({rule_id, event, source, priority, action, target, value});
  props.pair(rule_id, event);
  props.pair(source, priority);
  RowFlow fields(x, fields_y, props_w, commit);
  fields.label_column({action, target, value, repeating});
  fields.pair(action, target);
  fields.pair(value, repeating);
  flow.skip(measure.y() - props_y);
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
  if (commit)
    state->resize(state_scroll->x() + gap,
                  state_scroll->y() + label_reserve(state), state_scroll->w() - 2 * gap,
                  kit::scaled(65));
  return {flow.required_width(), flow.y() - y + gap};
}

AutomationControls::Extent AutomationControls::place_live(const int x, const int y,
                                                          const int width,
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
