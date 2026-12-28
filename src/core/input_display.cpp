#include "layerc/core/input_display.hpp"

#include "layerc/core/automation.hpp"

#include <algorithm>
#include <set>
#include <variant>

namespace layerc::core {
namespace {

// A wheel step reports its press and release together, so it is never "already
// down" and has no release to wait for.
[[nodiscard]] bool momentary(const InputToken &token) noexcept {
  return token.device == InputDevice::mouse && (token.code == 6 || token.code == 7);
}

[[nodiscard]] bool bound(const GameProfile &profile, const std::string_view cooldown_id) {
  return std::ranges::any_of(profile.bindings, [&](const InputBinding &binding) {
    return binding.cooldown_id == cooldown_id && !binding.chord.tokens.empty();
  });
}

template <typename Visit>
void visit_input_items(const GameProfile &profile, Visit visit) {
  for (const auto &panel : profile.panels) {
    if (!panel.items) continue;
    for (const auto &item : *panel.items)
      if (const auto *input = std::get_if<InputItem>(&item.content)) visit(panel, item, *input);
  }
}

} // namespace

std::vector<InputRow> input_rows(const GameProfile &profile, const KeyNames names) {
  std::vector<InputRow> rows;
  visit_input_items(
      profile, [&](const Panel &panel, const OverlayItem &item, const InputItem &input) {
        InputRow row{.panel_id = panel.id, .item_id = item.id, .cooldown_id = input.cooldown_id};
        if (std::ranges::find(profile.cooldowns, input.cooldown_id, &CooldownDefinition::id) ==
            profile.cooldowns.end())
          row.problem = InputRowProblem::missing_cooldown;
        else if (!bound(profile, input.cooldown_id))
          row.problem = InputRowProblem::unbound;
        else
          row.keys = bindings_label(profile, input.cooldown_id, names);
        // The limit counts every input item, so a bundle cannot reach past it
        // with rows that become usable later.
        if (rows.size() >= max_input_rows_per_profile) row.problem = InputRowProblem::over_limit;
        rows.push_back(std::move(row));
      });
  return rows;
}

const InputRow *find_input_row(const std::span<const InputRow> rows,
                               const std::string_view panel_id,
                               const std::string_view item_id) noexcept {
  const auto found = std::ranges::find_if(rows, [&](const InputRow &row) {
    return row.panel_id == panel_id && row.item_id == item_id;
  });
  return found == rows.end() ? nullptr : &*found;
}

HeldBindings::HeldBindings(const GameProfile &profile) {
  if (profile.game.global) return;
  for (const auto &row : input_rows(profile))
    if (row.problem == InputRowProblem::none &&
        std::ranges::find(rows_, row.cooldown_id, &Row::cooldown_id) == rows_.end())
      rows_.push_back({.cooldown_id = row.cooldown_id});
  const auto row_of = [&](const InputBinding &binding) {
    return std::ranges::find(rows_, binding.cooldown_id, &Row::cooldown_id);
  };
  std::set<InputToken> tokens;
  for (const auto &binding : profile.bindings)
    if (row_of(binding) != rows_.end())
      tokens.insert(binding.chord.tokens.begin(), binding.chord.tokens.end());
  tokens_.reserve(tokens.size());
  for (const auto &token : tokens)
    tokens_.push_back({.token = token,
                       .state = momentary(token) ? TokenState::up : TokenState::waiting,
                       .chords = {}});
  for (const auto &binding : profile.bindings) {
    const auto row = row_of(binding);
    if (row == rows_.end() || binding.chord.tokens.empty()) continue;
    Chord chord{.row = static_cast<std::size_t>(row - rows_.begin()), .tokens = {}};
    for (const auto &token : binding.chord.tokens) {
      auto *entry = find(token);
      chord.tokens.push_back(static_cast<std::size_t>(entry - tokens_.data()));
      if (entry->chords.empty() || entry->chords.back() != chords_.size())
        entry->chords.push_back(chords_.size());
    }
    chords_.push_back(std::move(chord));
  }
}

bool HeldBindings::feed(const InputEvent &event, const TimePoint now) {
  auto *token = find(event.token);
  if (token == nullptr) return false;
  bool changed{};
  if (event.pressed) {
    // A key that waits for its release, or repeats, changes nothing.
    if (token->state != TokenState::up) return false;
    token->state = TokenState::down;
    for (const auto index : token->chords) {
      const auto &chord = chords_[index];
      if (!chord_down(chord)) continue;
      auto &row = rows_[chord.row];
      changed = changed || !row.lit;
      row.lit = true;
      row.until = now + min_input_lit_time;
    }
    return changed;
  }
  const bool was_down = token->state == TokenState::down;
  token->state = TokenState::up;
  return was_down && expire(now);
}

bool HeldBindings::clear() noexcept {
  for (auto &token : tokens_)
    token.state = momentary(token.token) ? TokenState::up : TokenState::waiting;
  bool changed{};
  for (auto &row : rows_) {
    changed = changed || row.lit;
    row.lit = false;
    row.until = {};
  }
  return changed;
}

std::vector<InputToken> HeldBindings::waiting() const {
  std::vector<InputToken> result;
  for (const auto &token : tokens_)
    if (token.state == TokenState::waiting) result.push_back(token.token);
  return result;
}

void HeldBindings::observed_up(const InputToken &token) noexcept {
  if (auto *entry = find(token); entry != nullptr && entry->state == TokenState::waiting)
    entry->state = TokenState::up;
}

bool HeldBindings::expire(const TimePoint now) noexcept {
  bool changed{};
  for (std::size_t index = 0; index < rows_.size(); ++index) {
    auto &row = rows_[index];
    if (!row.lit || now < row.until || row_down(index)) continue;
    row.lit = false;
    changed = true;
  }
  return changed;
}

std::optional<TimePoint> HeldBindings::next_deadline() const noexcept {
  std::optional<TimePoint> next;
  for (std::size_t index = 0; index < rows_.size(); ++index)
    if (rows_[index].lit && !row_down(index)) next = earliest_deadline(next, rows_[index].until);
  return next;
}

bool HeldBindings::lit(const std::string_view cooldown_id) const noexcept {
  const auto found = std::ranges::find(rows_, cooldown_id, &Row::cooldown_id);
  return found != rows_.end() && found->lit;
}

HeldBindings::Token *HeldBindings::find(const InputToken &token) noexcept {
  const auto found = std::ranges::lower_bound(tokens_, token, {}, &Token::token);
  return found == tokens_.end() || found->token != token ? nullptr : &*found;
}

bool HeldBindings::chord_down(const Chord &chord) const noexcept {
  return std::ranges::all_of(chord.tokens, [&](const std::size_t token) {
    return tokens_[token].state == TokenState::down;
  });
}

bool HeldBindings::row_down(const std::size_t row) const noexcept {
  return std::ranges::any_of(
      chords_, [&](const Chord &chord) { return chord.row == row && chord_down(chord); });
}

std::size_t shown_input_count(const GameProfile &profile) {
  if (profile.game.global) return 0;
  const auto rows = input_rows(profile);
  std::set<InputToken> shown;
  for (const auto &binding : profile.bindings)
    if (std::ranges::any_of(rows, [&](const InputRow &row) {
          return row.problem == InputRowProblem::none && row.cooldown_id == binding.cooldown_id;
        }))
      shown.insert(binding.chord.tokens.begin(), binding.chord.tokens.end());
  return shown.size();
}

bool automation_reads_every_key(const AutomationProfile &automation) {
  return std::ranges::any_of(automation.automations, [](const AutomationDefinition &entry) {
    return entry.enabled && std::ranges::any_of(entry.rules, [](const AutomationRule &rule) {
             return rule.source_filter.empty() &&
                    (rule.event == AutomationEventKind::input_pressed ||
                     rule.event == AutomationEventKind::input_released);
           });
  });
}

std::vector<std::string> import_notices(const GameProfile &profile,
                                        const AutomationProfile *automation,
                                        const std::size_t missing_sounds) {
  std::vector<std::string> notices;
  if (const auto count = shown_input_count(profile); count != 0)
    notices.push_back("This profile shows when you press " + std::to_string(count) +
                      " of its keys. Anyone who can see your screen or stream can see them.");
  if (automation != nullptr && automation_reads_every_key(*automation))
    notices.push_back("An automation in this profile runs on every key you press, including keys "
                      "the profile doesn't bind.");
  if (missing_sounds == 1)
    notices.push_back("1 sound is missing; its cue will use the default sound.");
  else if (missing_sounds != 0)
    notices.push_back(std::to_string(missing_sounds) +
                      " sounds are missing; their cues will use the default sound.");
  return notices;
}

} // namespace layerc::core
