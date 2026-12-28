#include "panel_item_preview_state.hpp"

#include "platform/services.hpp"
#include "layerc/core/cooldown_engine.hpp"
#include "layerc/core/panel_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <variant>

namespace layerc::editor {
namespace {

[[nodiscard]] std::string presented_state_word(const core::ItemPresentation &row) {
  if (row.unavailable) return "Unavailable";
  switch (row.kind) {
  case core::OverlayItemKind::cooldown:
    return row.ready ? "Ready" : "Cooling";
  case core::OverlayItemKind::timer:
    return row.active ? "Running" : "Stopped";
  case core::OverlayItemKind::counter:
    return row.value_text;
  case core::OverlayItemKind::indicator:
    return row.active ? "Lit" : "Off";
  case core::OverlayItemKind::input:
    return row.active ? "Pressed" : "Not pressed";
  }
  return row.value_text;
}

} // namespace

std::optional<std::array<double, 3>> counter_preview_values(const core::CounterItem &counter) {
  const bool pips = counter.display == core::CounterDisplay::pips;
  if (!counter.max) {
    if (pips) return std::nullopt;
    return std::array{0.0, 1.0, 10.0};
  }
  const double top = *counter.max;
  if (!std::isfinite(top) || top <= 0.0 ||
      (pips && (top > core::max_counter_pips || std::trunc(top) != top)))
    return std::nullopt;
  return std::array{0.0, pips ? std::floor(top / 2.0) : top / 2.0, top};
}

StagedItemPreview stage_item_preview(const core::GameProfile &profile,
                                     const std::optional<core::AutomationProfile> &automation,
                                     const core::Panel &panel_in, const core::OverlayItem &draft,
                                     const bool replaced_current, const int show,
                                     const core::TimePoint epoch, const core::TimePoint now,
                                     const bool moving) {
  StagedItemPreview staged;
  staged.panel = panel_in;
  if (!staged.panel.items) staged.panel.items = std::vector<core::OverlayItem>{};
  auto &items = *staged.panel.items;
  // New drafts and opaque siblings both have empty typed IDs.
  const auto slot = replaced_current && !draft.id.empty()
                        ? std::ranges::find(items, draft.id, &core::OverlayItem::id)
                        : items.end();
  auto &staged_draft = slot == items.end() ? items.emplace_back(draft) : (*slot = draft);

  const auto *cooldown = std::get_if<core::CooldownItem>(&draft.content);
  const auto *active = std::get_if<core::CooldownActiveTimerItem>(&draft.content);
  const auto *timer = std::get_if<core::AutomationTimerItem>(&draft.content);
  const auto *counter = std::get_if<core::CounterItem>(&draft.content);
  const auto *indicator = std::get_if<core::IndicatorItem>(&draft.content);
  const auto *input = std::get_if<core::InputItem>(&draft.content);

  std::vector<core::CooldownDefinition> definitions = profile.cooldowns;
  if ((cooldown || active) && show == 2) {
    const std::string &missing = cooldown ? cooldown->cooldown_id : active->cooldown_id;
    definitions.erase(std::remove_if(definitions.begin(), definitions.end(),
                                     [&](const core::CooldownDefinition &definition) {
                                       return definition.id == missing;
                                     }),
                      definitions.end());
  }
  core::CooldownEngine engine(definitions, profile.cooldown_groups);
  core::TimePoint present_now = now;
  core::TimePoint effective_epoch = epoch;
  const auto find_definition = [&](const std::string &id) -> const core::CooldownDefinition * {
    const auto found = std::ranges::find(definitions, id, &core::CooldownDefinition::id);
    return found == definitions.end() ? nullptr : &*found;
  };
  bool cooldown_moving = false;
  if (cooldown && show == 1) {
    if (const auto *definition = find_definition(cooldown->cooldown_id);
        definition && definition->duration > core::Milliseconds::zero()) {
      if (moving) {
        if (now - effective_epoch >= definition->duration) effective_epoch = now;
        cooldown_moving = engine.trigger(cooldown->cooldown_id, effective_epoch);
        present_now = now;
      } else if (engine.trigger(cooldown->cooldown_id, now)) {
        present_now = now + definition->duration / 2;
      }
    }
  } else if (active && show == 0) {
    if (const auto *definition = find_definition(active->cooldown_id);
        definition && definition->active_duration > core::Milliseconds::zero() &&
        engine.trigger(active->cooldown_id, now))
      present_now = now + definition->active_duration / 2;
  }
  const auto states = engine.snapshot(present_now);
  std::optional<core::AutomationRuntimeSnapshot> automation_snapshot;
  if (automation) automation_snapshot = core::automation_default_snapshot(*automation);
  if (timer && automation_snapshot) {
    if (show == 2) {
      auto &declared = automation_snapshot->declared_timer_ids;
      declared.erase(std::remove(declared.begin(), declared.end(), timer->timer_id),
                     declared.end());
    } else if (show == 0) {
      core::AutomationTimer entry;
      entry.id = timer->timer_id;
      entry.interval = core::Milliseconds{20000};
      entry.due = now + core::Milliseconds{10000};
      const auto found =
          std::ranges::find(automation_snapshot->timers, entry.id, &core::AutomationTimer::id);
      if (found == automation_snapshot->timers.end())
        automation_snapshot->timers.push_back(entry);
      else
        *found = entry;
    }
  }
  if (counter) {
    const auto values = counter_preview_values(*counter);
    if (!values || show < 0 || show >= 3)
      automation_snapshot.reset();
    else if (automation_snapshot) {
      const double value = (*values)[static_cast<std::size_t>(show)];
      automation_snapshot->variables[counter->variable] =
          counter->display == core::CounterDisplay::pips
              ? core::AutomationValue(static_cast<std::int64_t>(value))
              : core::AutomationValue(value);
    }
  }
  if (indicator) {
    if (show == 0) {
      if (auto *lit = std::get_if<core::IndicatorItem>(&staged_draft.content)) lit->flash_hz = 0.0;
    }
    if (show == 3)
      automation_snapshot.reset();
    else if (automation_snapshot)
      automation_snapshot->variables[indicator->variable] = core::AutomationValue(show != 2);
  }
  core::PanelPresentationOverrides overrides;
  overrides.edit_mode = true;
  overrides.presentation_epoch = moving && indicator && show == 1 ? effective_epoch : now;
  // The draft as part of its profile, so that its keys and limits are real.
  auto shown_profile = profile;
  const auto own = std::ranges::find(shown_profile.panels, staged.panel.id, &core::Panel::id);
  if (own == shown_profile.panels.end())
    shown_profile.panels.push_back(staged.panel);
  else
    *own = staged.panel;
  auto input_rows = core::input_rows(shown_profile, keyboard_key_name);
  core::HeldBindings held(shown_profile);
  if (input && show == 2)
    for (auto &row : input_rows)
      if (row.panel_id == staged.panel.id && row.item_id == draft.id)
        row.problem = core::InputRowProblem::missing_cooldown;
  if (input && show == 0) {
    for (const auto &token : held.waiting()) held.observed_up(token);
    const auto binding = std::ranges::find(shown_profile.bindings, input->cooldown_id,
                                           &core::InputBinding::cooldown_id);
    if (binding != shown_profile.bindings.end())
      for (const auto &token : binding->chord.tokens) (void)held.feed({token, true}, now);
    overrides.held = &held;
  }
  overrides.input_rows = input_rows;
  const auto presentation = core::present_panel(
      core::session_kind(profile), staged.panel, definitions, states,
      automation_snapshot ? &*automation_snapshot : nullptr, overrides, present_now);
  staged.items = presentation.items;
  staged.next_wakeup = presentation.next_wakeup;
  staged.epoch = effective_epoch;
  staged.cooldown_moving = cooldown_moving;
  const auto geometry = core::panel_geometry(staged.panel, staged.items.size());
  for (std::size_t index = 0; index < staged.items.size(); ++index) {
    const auto &row = staged.items[index];
    if (row.item_id == draft.id) {
      if (index < geometry.items.size()) staged.draft_rect = geometry.items[index];
      staged.name = row.label.empty() ? row.name : row.label;
      staged.state_word = presented_state_word(row);
      if (indicator && show == 1 && !row.unavailable && row.active)
        staged.state_word = core::indicator_flash_hz(indicator->flash_hz) > 0.0
                                ? "Lit flashing"
                                : "Lit (Flash Hz is off)";
      staged.moving =
          cooldown_moving || (moving && indicator && show == 1 && !row.unavailable && row.active &&
                              core::indicator_flash_hz(indicator->flash_hz) > 0.0);
      break;
    }
  }
  staged.paint = overlay_preview_paint(staged.panel, staged.items);
  staged.width = geometry.size.width;
  staged.height = geometry.size.height;
  return staged;
}

} // namespace layerc::editor
