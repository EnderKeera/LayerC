#pragma once

#include "daemon_state.hpp"
#include "session_coordinator.hpp"
#include "storable_profile.hpp"
#include "test_support.hpp"

#include "layerc/core/live_edit.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/live_channel.hpp"
#include "layerc/platform/profile_deletion.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/profile_transaction.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <windows.h>

namespace layerc::daemon {

struct OverlayWindowTestAccess {
  static HWND hwnd(const OverlayWindow &overlay) { return overlay.window_; }
};

struct LiveEditHostTestAccess {
  static void observe(LiveEditHost &host,
                      std::function<void(const layerc::core::LiveMessage &)> observer) {
    host.reply_observer_ = std::move(observer);
  }
  static void expire_lease(LiveEditHost &host) {
    host.session_->last_heartbeat = layerc::core::MonotonicClock::now() -
                                    layerc::core::live_edit_lease - layerc::core::Milliseconds{1};
  }
  static void renew_lease(LiveEditHost &host) {
    if (host.session_) host.session_->last_heartbeat = layerc::core::MonotonicClock::now();
  }
  static auto &channel(LiveEditHost &host) { return *host.channel_; }
};

// Reaches the private presentation-timer owner with a caller-supplied
// message-only window; no transport, package resource or input is involved.
struct CompanionHostTestAccess {
  static void schedule(CompanionHost &host, const std::optional<layerc::core::TimePoint> next,
                       const layerc::core::TimePoint now) {
    host.schedule_publication(next, now);
  }
};

} // namespace layerc::daemon

namespace layerc::test::daemon_owner {

using namespace layerc::daemon;
using layerc::runtime::IRuntimeService;
using layerc::runtime::RuntimeResourceStats;
using layerc::runtime::ServiceReconcileStatus;

inline std::wstring disposable_pipe_name() {
  static unsigned sequence{};
  return L"\\\\.\\pipe\\LayerC.OwnerTest." + std::to_wstring(GetCurrentProcessId()) + L"." +
         std::to_wstring(++sequence);
}

// Real service owners, independently composed with narrow fake ports.
// No DaemonApp, product store, production pipe, input synthesis, or package
// transport is used. Binding references to later peers is inert; service calls
// begin only after this complete graph has been constructed.
class OwnerFixture final : public SessionControl,
                           public SessionQueries,
                           public RuntimeNotifications,
                           public RuntimeDiagnosticsSource,
                           public OverlayEventSink {
public:
  explicit OwnerFixture(std::wstring pipe = disposable_pipe_name(), const DWORD expected_editor = 0)
      : live(sessions, *this, overlays, captures, automation, *this, *this, std::move(pipe),
             expected_editor),
        overlays(*this, sessions, live, window, *this, companion, captures),
        input(sessions, window, hid, automation, overlays, *this),
        hid(sessions, window, input, automation, *this),
        captures(sessions, live, overlays, automation, *this), isolated(captures),
        automation(sessions, live, overlays, window), companion(sessions, *this, *this, window) {}

  ~OwnerFixture() {
    live.quiesce();
    automation.quiesce();
    isolated.quiesce();
    captures.quiesce();
    overlays.quiesce();
    input.quiesce();
    hid.quiesce();
    companion.quiesce();
  }

  void reload_profiles() override { ++reloads; }
  void apply_profile_update(std::string, layerc::core::GameProfile,
                            layerc::core::ProfileRevision) override {
    ++updates;
  }
  void refresh_game_windows() override { ++refreshes; }
  [[nodiscard]] std::optional<layerc::core::AttachError>
  attach_session(const std::string_view key, const layerc::core::AttachWindow target) override {
    if (attach_refusal) return attach_refusal;
    attached_key = key;
    attached_to = target;
    return std::nullopt;
  }
  void detach_session(const std::string_view key) override {
    if (attached_key == key) attached_key.clear();
  }
  [[nodiscard]] std::vector<Session *> foreground_sessions() const override { return foreground; }
  void sync_foreground_state() override { ++foreground_syncs; }
  void reconcile_runtime_services() override { ++reconciliations; }
  void update_tooltip(const std::wstring &value) override { tooltip = value; }
  [[nodiscard]] std::string runtime_diagnostics_json() const override {
    return "{\"ownerTest\":true}";
  }
  void on_overlay_event(DWORD, HWND) override {}

  TempDirectory sandbox{"LayerC-owner-test"};
  HWND window{};
  SessionRegistry sessions;
  LiveEditHost live;
  OverlayRuntime overlays;
  InputRuntime input;
  HidRuntime hid;
  VisualCaptureRuntime captures;
  IsolatedVisualCaptureService isolated;
  AutomationRuntimeHost automation;
  CompanionHost companion;

  std::vector<Session *> foreground;
  std::optional<layerc::core::AttachError> attach_refusal;
  std::string attached_key;
  layerc::core::AttachWindow attached_to;
  std::wstring tooltip;
  unsigned reloads{};
  unsigned updates{};
  unsigned refreshes{};
  unsigned foreground_syncs{};
  unsigned reconciliations{};
};

inline layerc::core::GameProfile input_profile() {
  layerc::core::GameProfile profile;
  profile.id = "owner-test";
  profile.game.global = true;
  layerc::core::CooldownDefinition cooldown;
  cooldown.id = "spell";
  cooldown.name = "Spell";
  cooldown.duration = layerc::core::Milliseconds{1000};
  profile.cooldowns.push_back(std::move(cooldown));
  layerc::core::InputBinding binding;
  binding.cooldown_id = "spell";
  binding.chord.tokens.push_back({layerc::core::InputDevice::keyboard, 0x1E});
  profile.bindings.push_back(std::move(binding));
  return profile;
}

inline Session &add_session(OwnerFixture &fixture, layerc::core::GameProfile profile) {
  SessionInit init;
  init.profile = std::move(profile);
  init.source_key = "owner-source";
  fixture.sessions.sessions.push_back(std::make_unique<Session>(std::move(init)));
  return *fixture.sessions.sessions.back();
}

class MessageWindow final {
public:
  MessageWindow()
      : handle(CreateWindowExW(0, L"STATIC", L"LayerC owner test", 0, 0, 0, 0, 0, HWND_MESSAGE,
                               nullptr, nullptr, nullptr)) {}
  ~MessageWindow() {
    if (handle) DestroyWindow(handle);
  }
  MessageWindow(const MessageWindow &) = delete;
  MessageWindow &operator=(const MessageWindow &) = delete;
  HWND handle;
};

} // namespace layerc::test::daemon_owner
