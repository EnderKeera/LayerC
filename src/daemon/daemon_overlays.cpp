#include "daemon_state.hpp"
#include "overlay_cadence.hpp"

#include "layerc/platform/text.hpp"
#include "layerc/platform/window_query.hpp"

#include <algorithm>
#include <chrono>
#include <optional>
#include <string>

namespace layerc::daemon {
namespace {

// No "already applied" cache: a released and recreated collection, or a
// rebuilt base panel, must receive the still-active overrides again.
void apply_automation_overrides(Session &session,
                                const layerc::core::AutomationRuntimeSnapshot *snapshot) {
  session.overlays.apply_overrides(
      session.automation.profile(),
      snapshot ? std::span<const layerc::core::OverlayPropertyOverride>(snapshot->overlay_overrides)
               : std::span<const layerc::core::OverlayPropertyOverride>{});
}

} // namespace

void OverlayRuntime::sync_location(const HWND changed_window) {
  const HWND changed_root = GetAncestor(changed_window, GA_ROOT);
  if (changed_root == nullptr) {
    return;
  }
  if (IsIconic(changed_root) || !IsWindowVisible(changed_root)) {
    control_.refresh_game_windows();
    return;
  }
  const HWND foreground_root = GetAncestor(GetForegroundWindow(), GA_ROOT);
  const bool affects_runtime =
      std::any_of(sessions_.sessions.begin(), sessions_.sessions.end(),
                  [&](const std::unique_ptr<Session> &session) {
                    return (!session->is_global() && session->game_window == changed_root) ||
                           (session->is_global() && changed_root == foreground_root);
                  });
  const bool affects_edit =
      live_edit_.edit_session() != nullptr && live_edit_.edit_session()->target == changed_root;
  if (affects_runtime || affects_edit) {
    mark_dirty();
    live_edit_.update_overlays();
  }
}

RECT OverlayRuntime::target_rect() const {
  RECT target{};
  const HWND foreground = GetAncestor(GetForegroundWindow(), GA_ROOT);
  if (foreground != nullptr && foreground != window_ && !IsIconic(foreground)) {
    RECT client{};
    POINT origin{};
    if (GetClientRect(foreground, &client) && ClientToScreen(foreground, &origin)) {
      target = {origin.x, origin.y, origin.x + client.right - client.left,
                origin.y + client.bottom - client.top};
      if (target.right > target.left && target.bottom > target.top) {
        return target;
      }
    }
  }
  if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &target, 0) && target.right > target.left &&
      target.bottom > target.top) {
    return target;
  }
  return {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

layerc::runtime::ServiceReconcileResult
OverlayRuntime::reconcile(const layerc::runtime::CapabilityDemand &) {
  active_ = true;
  for (auto *session : sessions_.active_inputs) {
    if (session != nullptr)
      session->overlays.ensure(session->automation.profile(), capture_exclusion_);
  }
  mark_dirty();
  return {};
}

void OverlayRuntime::quiesce() noexcept {
  active_ = false;
  if (timer_running_ && window_ != nullptr) KillTimer(window_, overlay_render_timer);
  timer_running_ = false;
  timer_delay_.reset();
  if (shown_input_timer_running_ && window_ != nullptr) KillTimer(window_, shown_input_timer);
  shown_input_timer_running_ = false;
  for (auto &session : sessions_.sessions) session->overlays.release();
}

void OverlayRuntime::flush() {
  const bool dirty = std::exchange(dirty_, false);
  const bool shown_input = std::exchange(shown_input_dirty_, false);
  if (!dirty && !shown_input) return;
  const auto now = layerc::core::MonotonicClock::now();
  if (dirty) companion_.publish_snapshot(now);
  // A quiesced renderer never recreates its timer or native resources.
  if (active_) render(now, !dirty);
}

void OverlayRuntime::shown_input_elapsed() {
  const auto now = layerc::core::MonotonicClock::now();
  bool changed{};
  for (auto &session : sessions_.sessions) changed = session->held.expire(now) || changed;
  if (changed)
    mark_shown_input_dirty();
  else
    arm_shown_input(now);
}

// Its own timer, not the presentation wakeup: that one publishes a Game Bar
// snapshot each time it fires.
void OverlayRuntime::arm_shown_input(const layerc::core::TimePoint now) {
  std::optional<layerc::core::TimePoint> next;
  for (const auto &session : sessions_.sessions)
    next = layerc::core::earliest_deadline(next, session->held.next_deadline());
  if (next && window_ != nullptr) {
    const auto delay =
        std::clamp<std::int64_t>(std::chrono::ceil<layerc::core::Milliseconds>(*next - now).count(),
                                 USER_TIMER_MINIMUM, layerc::core::min_input_lit_time.count());
    shown_input_timer_running_ =
        SetTimer(window_, shown_input_timer, static_cast<UINT>(delay), nullptr) != 0;
  } else if (shown_input_timer_running_) {
    KillTimer(window_, shown_input_timer);
    shown_input_timer_running_ = false;
  }
}

void OverlayRuntime::render(const layerc::core::TimePoint now, const bool shown_input_only) {
  OverlayCadence cadence;

  for (auto &session : sessions_.sessions) {
    std::optional<layerc::core::AutomationRuntimeSnapshot> runtime_snapshot;
    if (session->automation.runtime()) runtime_snapshot = session->automation.runtime()->snapshot();
    const auto *automation =
        runtime_snapshot
            ? &*runtime_snapshot
            : (session->presentation_defaults ? &*session->presentation_defaults : nullptr);
    apply_automation_overrides(*session, automation);
    const bool hidden_for_edit = live_edit_.edit_session() != nullptr && !session->is_global() &&
                                 session->game_window == live_edit_.edit_session()->target;
    const bool attached_window_invalid =
        !session->is_global() &&
        (session->game_window == nullptr || !IsWindow(session->game_window) ||
         !IsWindowVisible(session->game_window) || IsIconic(session->game_window));
    const bool input_active =
        !session->is_global() ||
        std::find(sessions_.active_inputs.begin(), sessions_.active_inputs.end(), session.get()) !=
            sessions_.active_inputs.end();
    if (hidden_for_edit || attached_window_invalid || !input_active) {
      session->overlays.hide();
      continue;
    }

    (void)session->held.expire(now);
    session->overlays.show_input(session->input_rows, &session->held);
    (void)session->automation.snapshot(now);
    const auto &states = session->automation.snapshot_buffer();
    const bool session_is_running =
        std::any_of(states.begin(), states.end(), [](const layerc::core::CooldownState &state) {
          return !layerc::core::cooldown_ready(state);
        });
    if (session->is_global())
      session->overlays.render_on_rect(target_rect(), states, now, automation,
                                       session->presentation_epoch);
    else
      session->overlays.render_for(session->game_window, states, now, automation,
                                   session->presentation_epoch);
    const auto demand =
        overlay_cadence(session->overlays.last_presentations(), session_is_running, now);
    cadence.continuous = cadence.continuous || demand.continuous;
    if (demand.delay && (!cadence.delay || *demand.delay < *cadence.delay))
      cadence.delay = demand.delay;
  }

  arm_shown_input(now);
  // The countdown timer keeps its phase, so that its snapshots do not shift with
  // a key press.
  if (shown_input_only) return;
  captures_.sync_exclusions();

  if (cadence.continuous) cadence.delay = layerc::core::Milliseconds{16};
  if (cadence.delay && (!timer_running_ || timer_delay_ != cadence.delay)) {
    const auto delay =
        static_cast<UINT>(std::clamp<std::int64_t>(cadence.delay->count(), 1, USER_TIMER_MAXIMUM));
    timer_running_ =
        window_ != nullptr && SetTimer(window_, overlay_render_timer, delay, nullptr) != 0;
    timer_delay_ = timer_running_ ? cadence.delay : std::nullopt;
  } else if (!cadence.delay && timer_running_) {
    KillTimer(window_, overlay_render_timer);
    timer_running_ = false;
    timer_delay_.reset();
  }
}

} // namespace layerc::daemon
