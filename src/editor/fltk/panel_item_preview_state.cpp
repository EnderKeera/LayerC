#include "panel_item_preview_state.hpp"

#include "layerc/core/cooldown_engine.hpp"
#include "layerc/core/panel_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <variant>

namespace layerc::editor {
namespace {

[[nodiscard]] std::string presented_state_word(
    const core::ItemPresentation &row) {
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
  }
  return row.value_text;
}

} // namespace

StagedItemPreview stage_item_preview(
    const core::GameProfile &profile,
    const std::optional<core::AutomationProfile> &automation,
    const core::Panel &panel_in, const core::OverlayItem &draft,
    const bool replaced_current, const int show, const core::TimePoint epoch,
    const core::TimePoint now, const bool moving) {
  StagedItemPreview staged;
  staged.panel = panel_in;
  if (!staged.panel.items)
    staged.panel.items = std::vector<core::OverlayItem>{};
  bool replaced = false;
  if (replaced_current) {
    for (auto &item : *staged.panel.items) {
      if (item.id == draft.id) {
        item = draft;
        replaced = true;
        break;
      }
    }
  }
  if (!replaced) staged.panel.items->push_back(draft);

  const auto *cooldown = std::get_if<core::CooldownItem>(&draft.content);
  const auto *active =
      std::get_if<core::CooldownActiveTimerItem>(&draft.content);
  const auto *timer = std::get_if<core::AutomationTimerItem>(&draft.content);
  const auto *counter = std::get_if<core::CounterItem>(&draft.content);
  const auto *indicator = std::get_if<core::IndicatorItem>(&draft.content);

  std::vector<core::CooldownDefinition> definitions = profile.cooldowns;
  if ((cooldown || active) && show == 2) {
    const std::string &missing =
        cooldown ? cooldown->cooldown_id : active->cooldown_id;
    definitions.erase(
        std::remove_if(definitions.begin(), definitions.end(),
                       [&](const core::CooldownDefinition &definition) {
                         return definition.id == missing;
                       }),
        definitions.end());
  }
  core::CooldownEngine engine(definitions, profile.cooldown_groups);
  core::TimePoint present_now = now;
  core::TimePoint effective_epoch = epoch;
  const auto find_definition =
      [&](const std::string &id) -> const core::CooldownDefinition * {
    const auto found =
        std::ranges::find(definitions, id, &core::CooldownDefinition::id);
    return found == definitions.end() ? nullptr : &*found;
  };
  bool cooldown_moving = false;
  if (cooldown && show == 1) {
    if (const auto *definition = find_definition(cooldown->cooldown_id);
        definition && definition->duration > core::Milliseconds::zero()) {
      if (moving) {
        if (now - effective_epoch >= definition->duration)
          effective_epoch = now;
        cooldown_moving = engine.trigger(cooldown->cooldown_id,
                                         effective_epoch);
        present_now = now;
      } else if (engine.trigger(cooldown->cooldown_id, now)) {
        present_now = now + definition->duration / 2;
      }
    }
  } else if (active && show == 0) {
    if (const auto *definition = find_definition(active->cooldown_id);
        definition &&
        definition->active_duration > core::Milliseconds::zero() &&
        engine.trigger(active->cooldown_id, now))
      present_now = now + definition->active_duration / 2;
  }
  const auto states = engine.snapshot(present_now);
  std::optional<core::AutomationRuntimeSnapshot> automation_snapshot;
  if (automation)
    automation_snapshot = core::automation_default_snapshot(*automation);
  if (timer && automation_snapshot) {
    if (show == 2) {
      auto &declared = automation_snapshot->declared_timer_ids;
      declared.erase(
          std::remove(declared.begin(), declared.end(), timer->timer_id),
          declared.end());
    } else if (show == 0) {
      core::AutomationTimer entry;
      entry.id = timer->timer_id;
      entry.interval = core::Milliseconds{20000};
      entry.due = now + core::Milliseconds{10000};
      const auto found = std::ranges::find(automation_snapshot->timers,
                                           entry.id,
                                           &core::AutomationTimer::id);
      if (found == automation_snapshot->timers.end())
        automation_snapshot->timers.push_back(entry);
      else
        *found = entry;
    }
  }
  if (counter) {
    if (show == 3)
      automation_snapshot.reset();
    else if (automation_snapshot) {
      std::int64_t value{};
      if (counter->max) {
        if (show == 1)
          value = static_cast<std::int64_t>(std::floor(*counter->max / 2.0));
        else if (show == 2)
          value = static_cast<std::int64_t>(*counter->max);
      } else if (show == 1) {
        value = 1;
      } else if (show == 2) {
        value = 10;
      }
      automation_snapshot->variables[counter->variable] =
          core::AutomationValue(value);
    }
  }
  if (indicator) {
    if (show == 0) {
      // Steady Lit: the presented panel copy loses the flash rate; the
      // draft (and any saved item) keeps its own flash_hz.
      for (auto &item : *staged.panel.items)
        if (item.id == draft.id)
          std::get<core::IndicatorItem>(item.content).flash_hz = 0.0;
    }
    if (show == 3)
      automation_snapshot.reset();
    else if (automation_snapshot)
      automation_snapshot->variables[indicator->variable] =
          core::AutomationValue(show != 2);
  }
  core::PanelPresentationOverrides overrides;
  overrides.edit_mode = true;
  overrides.presentation_epoch =
      moving && indicator && show == 1 ? effective_epoch : now;
  const auto presentation = core::present_panel(
      staged.panel, definitions, states,
      automation_snapshot ? &*automation_snapshot : nullptr, overrides,
      present_now);
  staged.items = presentation.items;
  staged.next_wakeup = presentation.next_wakeup;
  staged.epoch = effective_epoch;
  staged.cooldown_moving = cooldown_moving;
  const auto geometry =
      core::panel_geometry(staged.panel, staged.items.size());
  for (std::size_t index = 0; index < staged.items.size(); ++index) {
    const auto &row = staged.items[index];
    if (row.item_id == draft.id) {
      if (index < geometry.items.size())
        staged.draft_rect = geometry.items[index];
      staged.name = row.label.empty() ? row.name : row.label;
      staged.state_word = presented_state_word(row);
      if (indicator && show == 1 && !row.unavailable && row.active)
        staged.state_word =
            core::indicator_flash_hz(indicator->flash_hz) > 0.0
                ? "Lit flashing"
                : "Lit (Flash Hz is off)";
      staged.moving =
          cooldown_moving ||
          (moving && indicator && show == 1 && !row.unavailable &&
           row.active &&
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
