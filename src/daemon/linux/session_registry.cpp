#include "session_registry.hpp"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <ranges>
#include <utility>
#include <variant>

namespace layerc::daemon {
namespace {
using layerc::core::AutomationPersistentValues;
using layerc::core::AutomationProfile;
using layerc::core::TimePoint;
using layerc::core::VisualProfile;

// One profile's module sidecars as value copies. Definitions without an
// enabled entry are dropped so they demand no capability.
[[nodiscard]] ConfiguredProfile load_configured(const layerc::platform::StoredProfile &source) {
  ConfiguredProfile bundle{.source = source,
                           .modules = layerc::platform::module_sidecars(
                               layerc::platform::load_profile_modules(source.path, source.profile)),
                           .presentation_defaults = std::nullopt,
                           .key = layerc::platform::canonical_profile_key(source.path)};
  auto &visual = bundle.modules.get<layerc::core::VisualModule>().profile;
  auto &automation = bundle.modules.get<layerc::core::AutomationModule>().profile;
  if (visual && !layerc::core::has_enabled_visual_assignments(*visual)) visual.reset();
  if (automation)
    bundle.presentation_defaults = layerc::core::automation_default_snapshot(*automation);
  if (automation && !layerc::core::has_enabled_automations(*automation)) automation.reset();
  return bundle;
}

[[nodiscard]] bool same_visual(const InputSession &session,
                               const std::optional<VisualProfile> &profile) noexcept {
  return session.visual_profile() == profile;
}

[[nodiscard]] bool same_automation(const InputSession &session,
                                   const std::optional<AutomationProfile> &profile) noexcept {
  if (!profile.has_value()) return session.automation.runtime() == nullptr;
  return session.automation.runtime() != nullptr &&
         session.automation.runtime()->profile() == *profile;
}

// The scanned window with this id. LayerE sends an XID; a Wayland provider has
// ids of its own and may name the XID beside them.
[[nodiscard]] const layerc::platform::WindowSnapshot *
find_window(const layerc::platform::WindowScan &scan, const std::uint64_t id) noexcept {
  const auto xwayland =
      std::ranges::find_if(scan.windows, [&](const auto &item) { return item.x11_window == id; });
  if (xwayland != scan.windows.end()) return &*xwayland;
  const auto native =
      std::ranges::find(scan.windows, id, &layerc::platform::WindowSnapshot::window);
  return native == scan.windows.end() ? nullptr : &*native;
}

[[nodiscard]] bool complete(const layerc::platform::WindowScan &scan) noexcept {
  return scan.authoritative && scan.warning.empty() && scan.truncated == 0;
}

// A complete list from an authoritative source proves that a window is gone.
// When the scan cannot, only the source's own answer about that window does. A
// window that is listed but not mapped is minimized, not closed.
[[nodiscard]] bool window_exists(const layerc::platform::WindowScan &scan,
                                 const layerc::core::AttachWindow &target,
                                 const DisplaySource *source) {
  if (const auto *window = find_window(scan, target.window))
    return !window->pid || *window->pid == target.pid;
  if (std::ranges::find(scan.unmapped, target.window) != scan.unmapped.end()) return true;
  if (source != nullptr && !source->knows_window_id(target.window)) return true;
  return !complete(scan) && (source == nullptr || !source->window_closed(target.window));
}

// The process's only window. An incomplete list cannot show that it is the only
// one.
[[nodiscard]] const layerc::platform::WindowSnapshot *
only_window_of(const layerc::platform::WindowScan &scan, const std::uint32_t pid) noexcept {
  const auto owned = [&](const auto &window) { return window.pid == pid; };
  if (!complete(scan) || std::ranges::count_if(scan.windows, owned) != 1) return nullptr;
  return &*std::ranges::find_if(scan.windows, owned);
}

[[nodiscard]] bool has_x11_ids(const layerc::platform::WindowScan &scan,
                               const DisplaySource *source) {
  return source == nullptr || source->supplies_x11_ids() ||
         std::ranges::any_of(scan.windows,
                             [](const auto &window) { return window.x11_window.has_value(); });
}

[[nodiscard]] const layerc::platform::WindowSnapshot *
attached_window(const layerc::platform::WindowScan &scan,
                const layerc::core::AttachWindow &target) noexcept {
  const auto *window = find_window(scan, target.window);
  return window != nullptr && window->pid == target.pid ? window : nullptr;
}

// LayerD itself, or a LayerC program from its own directory.
[[nodiscard]] bool layerc_window(const layerc::platform::WindowSnapshot &window) {
  const auto self = static_cast<std::uint32_t>(::getpid());
  if (window.pid == self) return true;
  constexpr std::array<std::string_view, 3> programs{"layere", "layercal", "layerd"};
  if (std::ranges::find(programs, std::string_view{window.executable_name}) == programs.end())
    return false;
  const auto own = layerc::platform::process_executable_path(self);
  return !own.empty() && std::filesystem::path(own).parent_path() ==
                             std::filesystem::path(window.executable_path).parent_path();
}

[[nodiscard]] const layerc::platform::StoredProfile *
find_stored(const std::span<const layerc::platform::StoredProfile> stored,
            const std::string_view profile_key) {
  const auto found = std::ranges::find_if(stored, [&](const auto &item) {
    return layerc::platform::canonical_profile_key(item.path) == profile_key;
  });
  return found == stored.end() ? nullptr : &*found;
}

} // namespace

// Device classes the matched sessions can consume: binding tokens plus the
// automation input rules, mirroring the Windows daemon's registration.
InputDeviceNeeds needed_devices(std::span<const InputSession> sessions) {
  using layerc::core::AutomationEventKind;
  using layerc::core::InputDevice;
  using layerc::core::source_filter_names_device;
  InputDeviceNeeds needed;
  const auto mark = [&](const InputDevice device) {
    needed.keyboard = needed.keyboard || device == InputDevice::keyboard;
    needed.mouse = needed.mouse || device == InputDevice::mouse;
    needed.gamepad = needed.gamepad || device == InputDevice::controller;
  };
  for (const auto &session : sessions) {
    // Only sessions dispatch() feeds can consume a device.
    if (!session.global && !session.active) continue;
    for (const auto &binding : session.automation.profile().bindings)
      for (const auto &token : binding.chord.tokens) mark(token.device);
    if (session.automation.runtime() == nullptr) continue;
    for (const auto &automation : session.automation.runtime()->profile().automations) {
      if (!automation.enabled) continue;
      for (const auto &rule : automation.rules) {
        const bool edge = rule.event == AutomationEventKind::input_pressed ||
                          rule.event == AutomationEventKind::input_released;
        const bool value = rule.event == AutomationEventKind::input_value_changed;
        if (!edge && !value) continue;
        for (const auto device :
             {InputDevice::keyboard, InputDevice::mouse, InputDevice::controller})
          if (rule.source_filter.empty() || source_filter_names_device(rule.source_filter, device))
            mark(device);
      }
    }
  }
  return needed;
}

// The adapter supplies only durable storage. All event, validation,
// cooldown, origin, and fault policy lives in core::AutomationSession; the
// persistent values belong to the registry's AutomationPersistence.
namespace {
class InputSessionSink final : public layerc::core::AutomationSessionSink {
public:
  explicit InputSessionSink(InputSession &session) : session_(session) {}
  void on_persistent_change(const AutomationPersistentValues &values,
                            const TimePoint now) override {
    if (session_.persistence != nullptr)
      session_.persistence->publish(session_.source_path, session_.automation.profile().id, values,
                                    now);
  }
  void on_stopping(const TimePoint now) override {
    if (session_.persistence == nullptr || !session_.automation.runtime()) return;
    session_.persistence->publish(session_.source_path, session_.automation.profile().id,
                                  session_.automation.runtime()->persistent_values(), now);
    // The final write happens now; a failure stays pending in the owner,
    // visible in its diagnostics, and is retried after the session is gone.
    // Values of a deleted or replaced profile are dropped instead.
    // The runtime is retiring, so there is nothing to acknowledge.
    session_.persistence->checkpoint(now, true, &session_.source_path);
  }

private:
  InputSession &session_;
};
} // namespace

InputSession::InputSession(const ConfiguredProfile &bundle, const std::uint64_t window,
                           layerc::platform::AutomationPersistence &owner)
    : automation(bundle.source.profile), source_path(bundle.source.path), window(window),
      global(bundle.source.profile.game.global), matcher(automation.profile().bindings),
      modules(bundle.modules), presentation_defaults(bundle.presentation_defaults),
      invalid_automation_sidecar(bundle.invalid_automation()), persistence(&owner) {
  cues.configure(automation.profile());
  rebuild_shown_input();
  automation.set_invalid_visual_sidecar(bundle.invalid_visual());
  automation.configure_visual(visual_profile());
  if (const auto &automation = bundle.automation_profile()) {
    const auto now = layerc::core::MonotonicClock::now();
    const auto &state = owner.attach(source_path, *automation, now);
    InputSessionSink sink(*this);
    auto validated =
        layerc::core::ValidatedAutomationProfile::validate(*automation, bundle.source.profile);
    if (const auto *error = std::get_if<layerc::core::AutomationError>(&validated))
      this->automation.reject_automation(*error);
    else
      (void)this->automation.start(
          std::get<layerc::core::ValidatedAutomationProfile>(std::move(validated)), state.values,
          now, &sink);
  }
}

std::vector<std::string> InputSession::feed(const layerc::core::InputEvent &input,
                                            const TimePoint now) {
  InputSessionSink sink(*this);
  auto result = automation.feed_input(matcher, input, now, &sink);
  // Only a press that an active session sees here can light a row. Every event
  // batch is painted afterwards, so the change needs no flag of its own.
  if (active && !shown_input_suspended) (void)held.feed(input, now);
  if (result.matched && !shown_input_suspended)
    last_input_match = std::string(layerc::core::input_device_label(input.token.device)) + ":" +
                       std::to_string(input.token.code) + (input.pressed ? ":press" : ":release");
  return std::move(result.triggered);
}

void InputSession::clear_input() {
  matcher.clear();
  clear_shown_input();
}

void InputSession::clear_shown_input() {
  last_input_match.clear();
  (void)held.clear();
}

void InputSession::rebuild_shown_input() {
  last_input_match.clear();
  held = layerc::core::HeldBindings(automation.profile());
  input_rows = layerc::core::input_rows(automation.profile());
}

std::vector<std::string> InputSession::feed_measurements(
    const std::span<const layerc::core::ObservationMeasurement> measurements, const TimePoint now) {
  InputSessionSink sink(*this);
  return automation.feed_measurements(measurements, now, &sink).triggered;
}

void InputSession::poll_automation(const TimePoint now) {
  InputSessionSink sink(*this);
  (void)automation.poll(now, &sink);
}

std::optional<TimePoint> InputSession::next_automation_deadline(const TimePoint now) {
  return automation.next_deadline(now);
}

void InputSession::stop_automation(const TimePoint now) {
  InputSessionSink sink(*this);
  (void)automation.stop(now, &sink);
}

void SessionRegistry::configure(const std::span<const layerc::platform::StoredProfile> profiles) {
  visual_configurations_.clear();
  configured_.clear();
  configured_.reserve(profiles.size());
  visual_configurations_.reserve(profiles.size());
  for (const auto &source : profiles) {
    if (!source.profile.enabled) continue;
    configured_.push_back(load_configured(source));
    const auto &loaded = configured_.back();
    if (loaded.visual_profile() &&
        loaded.source.profile.visual_runtime == layerc::core::VisualRuntime::inline_process)
      visual_configurations_.push_back(
          {loaded.source.path, loaded.source.profile.id, *loaded.visual_profile()});
  }
  configuration_changed_ = true;
}

std::optional<layerc::core::AttachError>
SessionRegistry::attach(const std::string_view profile_key, layerc::core::AttachWindow target,
                        const std::span<const layerc::platform::StoredProfile> stored,
                        const layerc::platform::WindowScan &scan,
                        const DisplaySource *const display) {
  using layerc::core::AttachError;
  if (profile_key.empty() || target.window == 0 || target.pid == 0)
    return AttachError::invalid_request;
  const auto *source = find_stored(stored, profile_key);
  if (const auto refused =
          layerc::core::attach_profile_error(source == nullptr ? nullptr : &source->profile))
    return refused;
  if (scan.windows.empty() && !scan.authoritative) return AttachError::unavailable;
  const auto *window = find_window(scan, target.window);
  if (!has_x11_ids(scan, display)) {
    // LayerE's XID means nothing here, and an equal id may be another window.
    if (window == nullptr || window->pid != target.pid) window = only_window_of(scan, target.pid);
    if (window == nullptr) return AttachError::window_unidentified;
    target.window = window->window;
  }
  if (window == nullptr) return AttachError::window_not_found;
  if (window->pid != target.pid) return AttachError::pid_mismatch;
  if (layerc_window(*window)) return AttachError::own_window;
  attachments_.attach(std::string(profile_key), source->profile.id, target);
  return std::nullopt;
}

void SessionRegistry::retain_attachments(const layerc::platform::ProfileDirectoryScan &store) {
  if (attachments_.empty()) return;
  attachments_.end_unrunnable(
      [&](const std::string_view key) {
        const auto *source = find_stored(store.profiles, key);
        return source == nullptr ? nullptr : &source->profile;
      },
      [&](const std::string_view key) {
        return store.error.empty() && std::ranges::none_of(store.faults, [&](const auto &fault) {
                 return layerc::platform::canonical_profile_key(fault.path) == key;
               });
      });
}

void SessionRegistry::refresh(const layerc::platform::WindowScan &scan, const TimePoint now,
                              const DisplaySource *const display) {
  auto previous = std::move(sessions_);
  std::vector<InputSession> next;
  visual_diagnostics_.clear();
  matched_automation_diagnostics_.clear();
  layerc_in_front_ = std::ranges::any_of(
      scan.windows, [](const auto &window) { return window.active && layerc_window(window); });
  attachments_.end_closed([&](const layerc::core::AttachWindow &target) {
    return window_exists(scan, target, display);
  });
  const auto replaced = configuration_changed_ ? persistence_.forget_replaced()
                                               : std::vector<std::filesystem::path>{};
  for (const auto &bundle : configured_) {
    const auto &source = bundle.source;
    const auto &profile = source.profile;
    // Admission follows the complete loaded bundle, independent of whether
    // XI2 has any direct binding to feed.
    if (profile.bindings.empty() && profile.panels.empty() && !bundle.visual_profile() &&
        !bundle.automation_profile() && !bundle.invalid_visual() && !bundle.invalid_automation())
      continue;
    const auto previous_session =
        std::ranges::find(previous, source.path, &InputSession::source_path);
    const auto previous_window = previous_session == previous.end() ? 0 : previous_session->window;
    // A draft can make an attached profile global; it then runs as one.
    const auto *target = profile.game.global ? nullptr : attachments_.find(bundle.key);
    const auto *window = target != nullptr
                             ? attached_window(scan, *target)
                             : layerc::platform::match_window(scan, profile.game, previous_window);
    if (window == nullptr) continue;
    if (bundle.invalid_visual())
      visual_diagnostics_.push_back(source.path.string() + ": " +
                                    bundle.modules.get<layerc::core::VisualModule>().diagnostic);
    if (bundle.invalid_automation())
      matched_automation_diagnostics_.push_back(
          source.path.string() + ": " +
          bundle.modules.get<layerc::core::AutomationModule>().diagnostic);

    // Foreground eligibility is runtime state, not profile identity: a
    // background game keeps its automation profile and cooldown engine so
    // focus-away/back never reconstructs the session. Dispatch still gates
    // event feeding on session.active below.
    const bool active = profile.game.global || window->active;

    const auto retained = std::ranges::find_if(previous, [&](const InputSession &session) {
      const bool same_target = profile.game.global || session.window == window->window;
      return same_target && session.source_path == source.path &&
             std::ranges::find(replaced, source.path) == replaced.end() &&
             session.automation.profile() == profile &&
             same_visual(session, bundle.visual_profile()) &&
             same_automation(session, bundle.automation_profile());
    });
    if (retained == previous.end()) {
      const auto stale = std::ranges::find(previous, source.path, &InputSession::source_path);
      std::optional<TimePoint> presentation_epoch;
      if (stale != previous.end()) {
        if (stale->global || stale->window == window->window)
          presentation_epoch = stale->presentation_epoch;
        stale->stop_automation(now);
        previous.erase(stale);
      }
      // A replacement continues from the owner's values, including unsaved
      // ones whose write is still being retried.
      next.emplace_back(bundle, window->window, persistence_);
      next.back().presentation_epoch = presentation_epoch.value_or(now);
      next.back().trace_generation = ++trace_generation_;
    } else {
      if (configuration_changed_ && retained->automation.runtime()) {
        // An explicit reload re-reads the durable state unless values are
        // still unsaved.
        auto &runtime = *retained->automation.runtime();
        const auto &state = persistence_.attach(source.path, runtime.profile(), now, true);
        if (!runtime.persistent_dirty()) runtime.apply_persistent_values(state.values);
        // Values the store lacked (an unreadable store) are rewritten from
        // the runtime instead of from the empty reload.
        persistence_.publish(source.path, profile.id, runtime.persistent_values(), now);
      }
      next.push_back(std::move(*retained));
      previous.erase(retained);
      next.back().window = window->window;
      next.back().automation.set_invalid_visual_sidecar(bundle.invalid_visual());
      next.back().invalid_automation_sidecar = bundle.invalid_automation();
    }
    // Every loaded module travels with the retained session, even when no
    // platform capability currently consumes that module.
    next.back().modules = bundle.modules;
    next.back().presentation_defaults = bundle.presentation_defaults;
    // On every reload, whether or not this profile changed.
    if (configuration_changed_) next.back().rebuild_shown_input();
    if (!active) next.back().clear_input();
    next.back().active = active;
    next.back().shown_input_suspended = shown_input_suspended_;
  }
  for (auto &session : previous) session.stop_automation(now);
  sessions_ = std::move(next);
  std::vector<std::filesystem::path> live;
  for (const auto &session : sessions_)
    if (session.automation.runtime()) live.push_back(session.source_path);
  persistence_.retain(live);
  configuration_changed_ = false;
}

void SessionRegistry::interrupt_input(const bool suspended) {
  shown_input_suspended_ = suspended;
  for (auto &session : sessions_) {
    session.clear_input();
    session.shown_input_suspended = suspended;
  }
}

void SessionRegistry::suspend_shown_input(const bool suspended) {
  if (suspended && !shown_input_suspended_) return interrupt_input(true);
  shown_input_suspended_ = suspended;
  for (auto &session : sessions_) session.shown_input_suspended = suspended;
}

void SessionRegistry::clear_shown_input() {
  for (auto &session : sessions_) session.clear_shown_input();
}

bool SessionRegistry::shows_input() const noexcept {
  return std::ranges::any_of(sessions_,
                             [](const InputSession &session) { return session.held.tracking(); });
}

void SessionRegistry::expire_shown_input(const TimePoint now) {
  for (auto &session : sessions_) (void)session.held.expire(now);
}

std::optional<TimePoint> SessionRegistry::next_shown_input_deadline() const noexcept {
  std::optional<TimePoint> next;
  for (const auto &session : sessions_)
    next = layerc::core::earliest_deadline(next, session.held.next_deadline());
  return next;
}

void SessionRegistry::acknowledge_saved(const std::span<const std::filesystem::path> saved) {
  for (const auto &path : saved) {
    const auto *entry = persistence_.find(path);
    if (entry == nullptr) continue;
    for (auto &session : sessions_) {
      if (session.source_path != path || !session.automation.runtime()) continue;
      if (session.automation.runtime()->persistent_values() == entry->values)
        session.automation.runtime()->mark_persistent_saved();
    }
  }
}

std::size_t SessionRegistry::pending_checkpoint_count() const {
  return static_cast<std::size_t>(
      std::ranges::count_if(persistence_.pending_paths(), [&](const std::filesystem::path &path) {
        return std::ranges::none_of(sessions_, [&](const InputSession &session) {
          return session.source_path == path && session.automation.runtime();
        });
      }));
}

std::vector<std::string> SessionRegistry::automation_diagnostics() const {
  auto diagnostics = matched_automation_diagnostics_;
  for (auto &line : persistence_.diagnostics()) diagnostics.push_back(std::move(line));
  for (const auto &session : sessions_)
    for (auto &line : session.automation.health().lines(session.source_path.string()))
      diagnostics.push_back(std::move(line));
  return diagnostics;
}

void SessionRegistry::stop_sessions(const TimePoint now) {
  for (auto &session : sessions_) session.stop_automation(now);
  sessions_.clear();
  // Shutdown flush: no session is left to acknowledge; a failed write stays
  // pending in the owner with its fault visible in diagnostics.
  persistence_.checkpoint(now, true);
}

void SessionRegistry::checkpoint_automation(const TimePoint now) {
  acknowledge_saved(persistence_.checkpoint(now, true));
}

std::vector<layerc::runtime::SessionCapabilityRequest> SessionRegistry::session_requests() const {
  std::vector<layerc::runtime::SessionCapabilityRequest> requests;
  requests.reserve(sessions_.size());
  for (const auto &session : sessions_) {
    layerc::runtime::SessionCapabilityRequest request;
    request.window = layerc::runtime::WindowId{session.window};
    request.active = session.active;
    request.global = session.global;
    const auto devices = needed_devices(std::span<const InputSession>{&session, 1});
    request.input = devices.keyboard || devices.mouse || devices.gamepad;
    request.overlay = !session.automation.profile().panels.empty();
    request.visual = !session.global && session.visual_profile().has_value();
    request.isolated_visual = request.visual && session.automation.profile().visual_runtime ==
                                                    layerc::core::VisualRuntime::isolated;
    request.automation =
        session.automation.runtime() != nullptr || session.invalid_automation_sidecar;
    request.sound = session.cues.identity != nullptr;
    request.profile_id = session.automation.profile().id;
    requests.push_back(request);
  }
  // Unsaved values without a session keep the automation service (and its
  // retry deadline) alive until their write succeeds.
  for (std::size_t index = 0; index < pending_checkpoint_count(); ++index) {
    layerc::runtime::SessionCapabilityRequest request;
    request.automation = true;
    requests.push_back(request);
  }
  return requests;
}

std::size_t SessionRegistry::automation_count() const noexcept {
  return static_cast<std::size_t>(std::ranges::count_if(
      sessions_, [](const auto &session) { return session.automation.runtime() != nullptr; }));
}

bool SessionRegistry::poll_automation(const TimePoint now) {
  for (auto &session : sessions_) session.poll_automation(now);
  // A completed write of a session-less entry drops its automation demand.
  const auto orphaned = pending_checkpoint_count();
  acknowledge_saved(persistence_.checkpoint(now));
  return pending_checkpoint_count() != orphaned;
}

std::optional<TimePoint> SessionRegistry::next_automation_deadline(const TimePoint now) {
  std::optional<TimePoint> next = persistence_.next_deadline();
  for (auto &session : sessions_)
    next = layerc::core::earliest_deadline(next, session.next_automation_deadline(now));
  return next;
}

} // namespace layerc::daemon
