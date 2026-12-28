#include "layerc/core/cooldown_engine.hpp"

#include "layerc/core/automation.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <ranges>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace layerc::core {
namespace {

// Parallel recovery derives the public next-charge time from the earliest
// pending deadline; every derivation site shares this rule so the empty
// (fully charged) case maps to nullopt exactly once.
[[nodiscard]] std::optional<TimePoint>
earliest_deadline(const std::vector<TimePoint> &deadlines) noexcept {
  if (deadlines.empty()) return std::nullopt;
  return *std::ranges::min_element(deadlines);
}

} // namespace

Milliseconds cooldown_remaining_ms(const std::optional<TimePoint> &next_charge_at,
                                   const TimePoint now) noexcept {
  if (!next_charge_at.has_value()) return Milliseconds::zero();
  return std::max(Milliseconds::zero(),
                  std::chrono::duration_cast<Milliseconds>(*next_charge_at - now));
}

std::string format_tenths(const Milliseconds remaining) {
  const auto tenths = (std::max(Milliseconds::zero(), remaining).count() + 99) / 100;
  return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + "s";
}

std::string cooldown_status_value(const CooldownState &state, const TimePoint now) {
  std::string value = state.next_charge_at.has_value()
                          ? format_tenths(cooldown_remaining_ms(state.next_charge_at, now))
                          : std::string("READY");
  if (state.max_charges > 1) value += "  [" + std::to_string(state.available_charges) + "]";
  return value;
}

std::string cooldown_status_text(const CooldownDefinition &definition, const CooldownState &state,
                                 const TimePoint now) {
  return definition.name + "  " + cooldown_status_value(state, now);
}

const CooldownState *cooldown_state_at(const std::span<const CooldownState> states,
                                       const std::size_t index,
                                       const std::string_view cooldown_id) noexcept {
  if (index < states.size() && states[index].id == cooldown_id) return &states[index];
  const auto found = std::ranges::find(states, cooldown_id, &CooldownState::id);
  return found == states.end() ? nullptr : &*found;
}

double cooldown_progress(const CooldownState &state, const TimePoint now) noexcept {
  if (!state.next_charge_at.has_value()) return 1.0;
  const auto duration = state.recharge_duration;
  if (duration <= Milliseconds::zero()) return 0.0;
  const auto remaining = cooldown_remaining_ms(state.next_charge_at, now);
  return std::clamp(static_cast<double>(remaining.count()) / static_cast<double>(duration.count()),
                    0.0, 1.0);
}

CooldownEngine::CooldownEngine(const std::span<const CooldownDefinition> definitions,
                               const std::span<const CooldownGroup> groups)
    : groups_(groups) {
  entries_.reserve(definitions.size());
  order_.reserve(definitions.size());
  owner_slots_.reserve(definitions.size());
  // Every pool has at least one member, so there can be no more owners than
  // public cooldowns. This sentinel is outside every assigned slot.
  const auto unassigned = definitions.size();

  for (const auto &source : definitions) {
    if (source.id.empty()) throw std::invalid_argument("cooldown id must not be empty");
    if (source.duration <= Milliseconds::zero())
      throw std::invalid_argument("cooldown duration must be positive");
    if (source.max_charges == 0)
      throw std::invalid_argument("cooldown max_charges must be positive");
    if (source.active_duration < Milliseconds::zero())
      throw std::invalid_argument("cooldown active duration must not be negative");

    if (!owner_slots_.emplace(source.id, unassigned).second)
      throw std::invalid_argument("duplicate cooldown id: " + source.id);
    public_slots_.emplace(source.id, order_.size());
    order_.push_back(source.id);
    activity_.push_back(
        {.duration = source.active_duration, .until = std::nullopt, .owner = unassigned});
    max_active_duration_ = std::max(max_active_duration_, source.active_duration);
  }

  std::unordered_set<std::string> group_ids;
  for (const auto &group : groups_.groups()) {
    if (group.id.empty() || !group_ids.insert(group.id).second)
      throw std::invalid_argument("duplicate or empty cooldown group id");
    if (group.cooldown_ids.empty())
      throw std::invalid_argument("cooldown group must contain a member");

    std::unordered_set<std::string> members;
    for (const auto &id : group.cooldown_ids) {
      if (!owner_slots_.contains(id) || !members.insert(id).second)
        throw std::invalid_argument("invalid cooldown group member: " + id);
    }
    if (group.mode != CooldownGroupMode::shared_pool) continue;
    if (group.duration <= Milliseconds::zero() || group.max_charges == 0)
      throw std::invalid_argument("shared pool requires duration and charges");

    const auto slot = entries_.size();
    entries_.push_back({.definition = pool_owner(group),
                        .available_charges = group.max_charges,
                        .next_charge_at = std::nullopt,
                        .recovery_deadlines = {}});
    for (const auto &id : group.cooldown_ids) {
      auto &member_slot = owner_slots_.at(id);
      if (member_slot != unassigned)
        throw std::invalid_argument("cooldown cannot belong to multiple shared pools: " + id);
      member_slot = slot;
    }
  }
  // Allocate standalone owners only after pool membership is known. Pooled
  // members keep their public identity, but never acquire dormant state.
  for (const auto &source : definitions) {
    auto &slot = owner_slots_.at(source.id);
    if (slot != unassigned) continue;
    slot = entries_.size();
    entries_.push_back({.definition = standalone_owner(source),
                        .available_charges = source.max_charges,
                        .next_charge_at = std::nullopt,
                        .recovery_deadlines = {}});
  }
  for (std::size_t index = 0; index < order_.size(); ++index)
    activity_[index].owner = owner_slots_.at(order_[index]);
}

bool CooldownEngine::can_arm_active(const TimePoint now) const noexcept {
  return max_active_duration_ <= Milliseconds::zero() ||
         automation_time_after(now, max_active_duration_).has_value();
}

// Callers checked can_arm_active(now) before mutating anything.
void CooldownEngine::arm(const std::string_view cooldown_id, const TimePoint now) {
  const auto found = public_slots_.find(cooldown_id);
  if (found == public_slots_.end()) return;
  auto &activity = activity_[found->second];
  expire_activity(activity, now);
  if (activity.duration > Milliseconds::zero()) activity.until = now + activity.duration;
  ++activity.triggers.count;
  activity.triggers.last_at = now;
  ++revision_;
}

// Exact expiry is inactive.
void CooldownEngine::expire_activity(Activity &activity, const TimePoint now) {
  if (!activity.until || *activity.until > now) return;
  ++activity.ends.count;
  activity.ends.last_at = activity.until;
  activity.ends.timed = true;
  activity.until.reset();
  ++revision_;
}

void CooldownEngine::clear_owner_activity(const std::size_t owner) {
  for (auto &activity : activity_)
    if (activity.owner == owner) activity.until.reset();
}

CooldownEngine::Entry *CooldownEngine::entry_for(const std::string_view cooldown_id) {
  return const_cast<Entry *>(std::as_const(*this).entry_for(cooldown_id));
}

const CooldownEngine::Entry *CooldownEngine::entry_for(const std::string_view cooldown_id) const {
  const auto found = owner_slots_.find(cooldown_id);
  return found == owner_slots_.end() ? nullptr : &entries_[found->second];
}

const CooldownOwnerDefinition *
CooldownEngine::owner_definition(const std::string_view cooldown_id) const {
  const auto *entry = entry_for(cooldown_id);
  return entry == nullptr ? nullptr : &entry->definition;
}

bool CooldownEngine::claim_origin(Entry &entry, const std::uint64_t origin_token) {
  if (origin_token == 0) return true;
  if (entry.last_trigger_origin == origin_token) return false;
  entry.last_trigger_origin = origin_token;
  return true;
}

bool CooldownEngine::usable(const Entry &entry) noexcept {
  return entry.definition.recovery == RecoveryMode::single ? !entry.next_charge_at.has_value()
                                                           : entry.available_charges > 0;
}

void CooldownEngine::set_next_charge(Entry &entry, const std::optional<TimePoint> next,
                                     const TimePoint began_at) {
  if (entry.next_charge_at == next) return;
  entry.next_charge_at = next;
  entry.charging_since = next ? std::optional(began_at) : std::nullopt;
  ++revision_;
}

void CooldownEngine::note_recovery(Entry &entry, const bool was_usable,
                                   const std::optional<TimePoint> first,
                                   const std::optional<TimePoint> last, const bool timed) {
  ++revision_;
  // Single recovery can take a charge back and still refuse every trigger.
  if (!usable(entry)) return;
  entry.recoveries = {.count = entry.recoveries.count + 1, .last_at = last, .timed = timed};
  if (was_usable) return;
  entry.readies = {.count = entry.readies.count + 1, .last_at = first, .timed = timed};
  entry.unusable_since.reset();
}

bool CooldownEngine::trigger_entry(Entry &entry, const TimePoint now) {
  update_entry(entry, now);

  const auto recovery = entry.definition.recovery;
  if (recovery == RecoveryMode::single && entry.next_charge_at) {
    if (entry.definition.retrigger != RetriggerPolicy::restart) return false;
    set_next_charge(entry, now + entry.definition.duration, now);
    return true;
  }

  if (entry.available_charges > 0) {
    --entry.available_charges;
    if (recovery == RecoveryMode::parallel) {
      entry.recovery_deadlines.push_back(now + entry.definition.duration);
      set_next_charge(entry, earliest_deadline(entry.recovery_deadlines), now);
    } else if (!entry.next_charge_at) {
      set_next_charge(entry, now + entry.definition.duration, now);
    }
    if (!usable(entry)) entry.unusable_since = now;
    ++revision_;
    return true;
  }

  if (entry.definition.retrigger != RetriggerPolicy::restart) return false;
  if (recovery == RecoveryMode::parallel && !entry.recovery_deadlines.empty()) {
    const auto earliest = earliest_deadline(entry.recovery_deadlines);
    const auto shift = now + entry.definition.duration - *earliest;
    for (auto &deadline : entry.recovery_deadlines) deadline += shift;
    set_next_charge(entry, earliest_deadline(entry.recovery_deadlines), now);
  } else {
    set_next_charge(entry, now + entry.definition.duration, now);
  }
  return true;
}

std::vector<std::string>
CooldownEngine::trigger_many_with_propagation(const std::span<const std::string> cooldown_ids,
                                              const TimePoint now,
                                              const std::uint64_t origin_token) {
  std::vector<std::string> pending(cooldown_ids.begin(), cooldown_ids.end());
  std::vector<std::string> triggered;
  std::unordered_set<Entry *> visited_entries;
  std::unordered_set<std::string> expanded_members;

  for (std::size_t index{}; index < pending.size(); ++index) {
    // Copy the work item: expanding pending below may reallocate the queue
    // and invalidate any reference into it (overlapping propagation groups
    // such as {a,b} and {a,c} trigger this reliably under ASan).
    const auto id = pending[index];
    auto *entry = entry_for(id);
    if (entry == nullptr || !visited_entries.insert(entry).second ||
        !claim_origin(*entry, origin_token) || !trigger_entry(*entry, now))
      continue;

    arm(id, now);
    triggered.push_back(id);
    if (!expanded_members.insert(id).second) continue;
    for (auto &member : groups_.propagation_step(id))
      if (!expanded_members.contains(member)) pending.push_back(std::move(member));
  }
  return triggered;
}

std::vector<std::string>
CooldownEngine::trigger_with_propagation(const std::string_view cooldown_id, const TimePoint now,
                                         const std::uint64_t origin_token) {
  if (!can_arm_active(now)) return {};
  const std::array<std::string, 1> seed{std::string(cooldown_id)};
  return trigger_many_with_propagation(seed, now, origin_token);
}

bool CooldownEngine::trigger(const std::string_view cooldown_id, const TimePoint now) {
  if (!can_arm_active(now)) return false;
  // Profiles without groups never propagate; skip the closure bookkeeping.
  if (groups_.empty()) {
    auto *entry = entry_for(cooldown_id);
    if (entry == nullptr || !trigger_entry(*entry, now)) return false;
    arm(cooldown_id, now);
    return true;
  }
  return !trigger_with_propagation(cooldown_id, now).empty();
}
bool CooldownEngine::reset(const std::string_view cooldown_id) {
  const auto slot = owner_slots_.find(cooldown_id);
  if (slot == owner_slots_.end()) return false;
  auto &entry = entries_[slot->second];
  const bool was_usable = usable(entry);
  const bool was_full =
      entry.available_charges >= entry.definition.max_charges && !entry.next_charge_at;
  entry.available_charges = entry.definition.max_charges;
  entry.next_charge_at.reset();
  entry.charging_since.reset();
  entry.recovery_deadlines.clear();
  ++entry.resets;
  ++revision_;
  if (!was_full) note_recovery(entry, was_usable, std::nullopt, std::nullopt, false);
  // A pool reset through any alias ends every member's active window.
  clear_owner_activity(slot->second);
  return true;
}

bool CooldownEngine::refund(const std::string_view cooldown_id, const TimePoint now) {
  auto *entry = entry_for(cooldown_id);
  if (entry == nullptr) return false;
  update_entry(*entry, now);
  if (entry->available_charges >= entry->definition.max_charges) return false;

  const bool was_usable = usable(*entry);
  ++entry->available_charges;
  if (entry->definition.recovery == RecoveryMode::parallel && !entry->recovery_deadlines.empty()) {
    // Cancel the latest pending recovery. Deadlines are appended in trigger
    // order, but reduce/restart can disturb that ordering, so pick the
    // maximum explicitly instead of assuming the back element is newest.
    entry->recovery_deadlines.erase(std::ranges::max_element(entry->recovery_deadlines));
  }
  if (entry->available_charges >= entry->definition.max_charges) {
    entry->available_charges = entry->definition.max_charges;
    set_next_charge(*entry, std::nullopt, now);
    entry->recovery_deadlines.clear();
  } else if (entry->definition.recovery == RecoveryMode::parallel) {
    set_next_charge(*entry, earliest_deadline(entry->recovery_deadlines), now);
  }
  note_recovery(*entry, was_usable, now, now, false);
  return true;
}

bool CooldownEngine::reduce(const std::string_view cooldown_id, const Milliseconds amount,
                            const bool all_deadlines, const TimePoint now) {
  auto *entry = entry_for(cooldown_id);
  if (entry == nullptr || amount <= Milliseconds::zero()) return false;
  update_entry(*entry, now);
  if (!entry->next_charge_at) return false;

  if (entry->definition.recovery == RecoveryMode::parallel) {
    if (all_deadlines) {
      for (auto &deadline : entry->recovery_deadlines) deadline -= amount;
    } else {
      auto earliest = std::ranges::min_element(entry->recovery_deadlines);
      if (earliest == entry->recovery_deadlines.end()) return false;
      *earliest -= amount;
    }
    entry->next_charge_at = earliest_deadline(entry->recovery_deadlines);
  } else {
    *entry->next_charge_at -= amount;
  }
  update_entry(*entry, now, Recovery::forced);
  ++revision_;
  return true;
}

std::vector<std::string> CooldownEngine::trigger_group(const std::string_view group_id,
                                                       const TimePoint now,
                                                       const std::uint64_t origin_token) {
  const auto *found = groups_.find(group_id);
  if (found == nullptr || !can_arm_active(now)) return {};
  if (found->mode == CooldownGroupMode::shared_pool) {
    // One pool charge for every member; pools never propagate.
    auto *entry = entry_for(found->cooldown_ids.front());
    if (entry == nullptr || !claim_origin(*entry, origin_token) || !trigger_entry(*entry, now))
      return {};
    auto members = groups_.group_trigger_members(group_id);
    for (const auto &member : members) arm(member, now);
    return members;
  }
  return trigger_many_with_propagation(found->cooldown_ids, now, origin_token);
}

bool CooldownEngine::reset_group(const std::string_view group_id) {
  bool reset_any{};
  for (const auto &id : groups_.group_reset_members(group_id)) reset_any = reset(id) || reset_any;
  return reset_any;
}

void CooldownEngine::update(const TimePoint now) {
  for (auto &entry : entries_) update_entry(entry, now);
  for (auto &activity : activity_) expire_activity(activity, now);
}

std::vector<CooldownState> CooldownEngine::snapshot(const TimePoint now) {
  std::vector<CooldownState> result;
  snapshot(now, result);
  return result;
}

void CooldownEngine::snapshot(const TimePoint now, std::vector<CooldownState> &output) {
  update(now);
  output.resize(order_.size());
  for (std::size_t index = 0; index < order_.size(); ++index) {
    const auto &id = order_[index];
    const auto &entry = entries_[owner_slots_.at(id)];
    auto &state = output[index];
    state.id = id;
    state.available_charges = entry.available_charges;
    state.max_charges = entry.definition.max_charges;
    state.next_charge_at = entry.next_charge_at;
    state.recovery_deadlines = entry.recovery_deadlines;
    state.recharge_duration = entry.definition.duration;
    state.active_until = activity_[index].until;
    state.active_duration = activity_[index].duration;
    state.usable = usable(entry);
    state.charging_since = entry.charging_since;
    state.unusable_since = entry.unusable_since;
    state.recoveries = entry.recoveries;
    state.readies = entry.readies;
    state.resets = entry.resets;
    state.triggers = activity_[index].triggers;
    state.active_ends = activity_[index].ends;
  }
}

std::optional<Milliseconds> CooldownEngine::remaining(const std::string_view cooldown_id,
                                                      const TimePoint now) {
  auto *entry = entry_for(cooldown_id);
  if (entry == nullptr) return std::nullopt;
  update_entry(*entry, now);
  return cooldown_remaining_ms(entry->next_charge_at, now);
}

void CooldownEngine::update_entry(Entry &entry, const TimePoint now, const Recovery cause) {
  const bool timed = cause == Recovery::timed;
  const bool was_usable = usable(entry);
  if (entry.definition.recovery == RecoveryMode::parallel) {
    const auto before = entry.recovery_deadlines.size();
    auto first = TimePoint::max();
    auto last = TimePoint::min();
    std::erase_if(entry.recovery_deadlines, [&](const TimePoint deadline) {
      if (deadline > now) return false;
      first = std::min(first, deadline);
      last = std::max(last, deadline);
      return true;
    });
    const auto recovered = before - entry.recovery_deadlines.size();
    entry.available_charges =
        std::min(entry.definition.max_charges,
                 entry.available_charges + static_cast<std::uint32_t>(recovered));
    if (recovered == 0 || !timed) first = last = now;
    set_next_charge(entry, earliest_deadline(entry.recovery_deadlines), last);
    if (recovered != 0) note_recovery(entry, was_usable, first, last, timed);
    return;
  }

  if (!entry.next_charge_at || *entry.next_charge_at > now) return;
  const auto first = timed ? *entry.next_charge_at : now;

  if (entry.definition.recovery == RecoveryMode::single) {
    entry.available_charges = entry.definition.max_charges;
    set_next_charge(entry, std::nullopt, now);
    note_recovery(entry, was_usable, first, first, timed);
    return;
  }

  auto last = first;
  while (entry.next_charge_at && *entry.next_charge_at <= now) {
    if (timed) last = *entry.next_charge_at;
    ++entry.available_charges;
    if (entry.available_charges >= entry.definition.max_charges) {
      entry.available_charges = entry.definition.max_charges;
      set_next_charge(entry, std::nullopt, last);
    } else {
      set_next_charge(entry, *entry.next_charge_at + entry.definition.duration, last);
    }
  }
  note_recovery(entry, was_usable, first, last, timed);
}

void CooldownEngine::reconfigure(const std::span<const CooldownDefinition> definitions,
                                 const std::span<const std::string> reset_ids, const TimePoint now,
                                 const std::span<const CooldownGroup> groups) {
  update(now);
  CooldownEngine next(definitions, groups);
  // Resolve the complete reset set before restoring anything. A later alias
  // must never be able to undo a reset requested through another member.
  std::vector<bool> reset_owners(next.entries_.size());
  for (const auto &id : reset_ids) {
    const auto found = next.owner_slots_.find(id);
    if (found != next.owner_slots_.end()) reset_owners[found->second] = true;
  }
  for (std::size_t slot = 0; slot < next.entries_.size(); ++slot) {
    if (reset_owners[slot]) continue;
    auto &replacement = next.entries_[slot];
    const auto previous = std::ranges::find(entries_, replacement.definition, &Entry::definition);
    if (previous != entries_.end()) replacement = *previous;
  }
  // An active window survives only an unchanged ID, active duration and
  // effective recharge owner that was not explicitly reset; name edits keep it.
  for (std::size_t index = 0; index < next.order_.size(); ++index) {
    auto &activity = next.activity_[index];
    if (reset_owners[activity.owner]) continue;
    const auto previous = public_slots_.find(next.order_[index]);
    if (previous == public_slots_.end()) continue;
    const auto &old = activity_[previous->second];
    if (old.duration == activity.duration &&
        entries_[old.owner].definition == next.entries_[activity.owner].definition) {
      activity.until = old.until;
      activity.triggers = old.triggers;
      activity.ends = old.ends;
    }
  }
  next.revision_ = revision_ + 1;
  *this = std::move(next);
}

} // namespace layerc::core