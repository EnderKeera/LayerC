#pragma once

#include "platform/win32/daemon_hub_internal.hpp"
#include "layerc/core/live_edit.hpp"
#include "layerc/platform/live_channel.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/runtime/diagnostics.hpp"
#include "layerc/runtime/runtime_services.hpp"
#include "test_support.hpp"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace layerc::editor {
struct DaemonHubTestAccess {
  static void before_release_publish(DaemonHub &hub, std::function<void()> callback) {
    std::lock_guard lock(hub.state_->mutex);
    hub.state_->before_release_publish_for_test = std::move(callback);
  }
  static void on_release_carried(DaemonHub &hub,
                                 std::function<void(DirectDragRelease &)> callback) {
    std::lock_guard lock(hub.state_->mutex);
    hub.state_->on_release_carried_for_test = std::move(callback);
  }
  static DaemonHub::State &state(DaemonHub &hub) { return *hub.state_; }
  static void fail_edit_wake(DaemonHub &hub) {
    std::lock_guard lock(hub.state_->mutex);
    hub.state_->fail_edit_wake_for_test = true;
  }
};
} // namespace layerc::editor

namespace {
using namespace std::chrono_literals;
namespace core = layerc::core;
namespace editor = layerc::editor;
namespace platform = layerc::platform;
namespace runtime = layerc::runtime;

inline std::wstring private_pipe_name() {
  static std::atomic<std::uint64_t> sequence{};
  std::wstring name = L"\\\\.\\pipe\\LayerC.P2B2.Tests.";
  name += std::to_wstring(GetCurrentProcessId());
  name += L".";
  name += std::to_wstring(sequence.fetch_add(1));
  return name;
}

inline std::optional<std::size_t> process_thread_count() {
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snapshot == INVALID_HANDLE_VALUE) return std::nullopt;
  THREADENTRY32 entry{};
  entry.dwSize = static_cast<DWORD>(sizeof(entry));
  std::size_t count{};
  if (Thread32First(snapshot, &entry) != FALSE) {
    do {
      if (entry.th32OwnerProcessID == GetCurrentProcessId()) ++count;
    } while (Thread32Next(snapshot, &entry) != FALSE);
  } else {
    CloseHandle(snapshot);
    return std::nullopt;
  }
  CloseHandle(snapshot);
  return count;
}

inline std::string test_diagnostics_json() {
  runtime::RuntimeDiagnostics diagnostics;
  diagnostics.package_version = "test-build";
  diagnostics.sessions.resize(2);
  diagnostics.attachments.push_back(
      {.profile_id = "game", .source_key = "game-key", .window = 7, .pid = 42});
  runtime::RuntimeServiceStats overlay;
  overlay.capability = runtime::Capability::overlay;
  overlay.state = runtime::ServiceState::active;
  diagnostics.services.push_back(overlay);
  return runtime::serialize_runtime_diagnostics_json(diagnostics);
}

enum class ReplyMode {
  acknowledge,
  error,
  silent,
  silent_trace_unsubscribe,
  // A LayerD of this release that was built before session-only attach.
  predates_attach,
};

class FakeLayerD final {
public:
  explicit FakeLayerD(const ReplyMode mode, const DWORD expected_client_pid = GetCurrentProcessId())
      : pipe_name_(private_pipe_name()), mode_(mode), expected_client_pid_(expected_client_pid),
        stop_event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
        work_event_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
        diagnostics_json_(test_diagnostics_json()) {}

  ~FakeLayerD() {
    stop();
    if (work_event_ != nullptr) CloseHandle(work_event_);
    if (stop_event_ != nullptr) CloseHandle(stop_event_);
  }

  FakeLayerD(const FakeLayerD &) = delete;
  FakeLayerD &operator=(const FakeLayerD &) = delete;

  void stop() {
    if (stop_event_ != nullptr) (void)SetEvent(stop_event_);
    if (thread_.joinable()) thread_.join();
  }

  [[nodiscard]] bool start() {
    if (stop_event_ == nullptr || work_event_ == nullptr || !ResetEvent(stop_event_)) return false;
    ready_ = false;
    thread_ = std::thread([this] { serve(); });
    std::unique_lock lock(mutex_);
    return ready_cv_.wait_for(lock, 2s, [this] { return ready_; }) && pipe_ready_;
  }

  [[nodiscard]] const std::wstring &pipe_name() const noexcept { return pipe_name_; }

  [[nodiscard]] bool wait_for_diagnostics(const std::size_t count,
                                          const std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    return request_cv_.wait_for(lock, timeout,
                                [this, count] { return diagnostics_count_ >= count; });
  }

  [[nodiscard]] std::size_t handshakes() {
    std::lock_guard lock(mutex_);
    return handshake_count_;
  }

  void release_proof_capability(bool capable) { release_proof_ = capable; }

  [[nodiscard]] bool pause_reads(bool pause) {
    std::unique_lock lock(mutex_);
    pause_reads_requested_ = pause;
    return SetEvent(work_event_) != FALSE &&
           request_cv_.wait_for(lock, 2s, [&] { return reads_paused_ == pause; });
  }

  void hold_off_ack(bool hold) {
    hold_off_ack_ = hold;
    (void)SetEvent(work_event_);
  }

  [[nodiscard]] bool wait_for_trace_subscribes(const std::size_t count,
                                               const std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    return request_cv_.wait_for(lock, timeout,
                                [this, count] { return trace_subscribe_count_ >= count; });
  }

  [[nodiscard]] bool wait_for_trace_unsubscribes(const std::size_t count,
                                                 const std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    return request_cv_.wait_for(lock, timeout,
                                [this, count] { return trace_unsubscribe_count_ >= count; });
  }

  [[nodiscard]] std::size_t trace_subscribe_count() {
    std::lock_guard lock(mutex_);
    return trace_subscribe_count_;
  }

  [[nodiscard]] std::size_t trace_unsubscribe_count() {
    std::lock_guard lock(mutex_);
    return trace_unsubscribe_count_;
  }

  [[nodiscard]] bool push_trace(std::string packet) {
    return push({.type = core::LiveMessageType::automation_trace_event, .text = std::move(packet)});
  }

  [[nodiscard]] bool push_visual_status(std::string text) {
    return push({.type = core::LiveMessageType::runtime_status, .text = std::move(text)});
  }

  [[nodiscard]] bool wait_for_disconnect(const std::chrono::milliseconds timeout,
                                         const std::size_t count = 1) {
    std::unique_lock lock(mutex_);
    return request_cv_.wait_for(lock, timeout, [&] { return disconnects_ >= count; });
  }

  [[nodiscard]] std::size_t disconnects() {
    std::lock_guard lock(mutex_);
    return disconnects_;
  }

  [[nodiscard]] bool disconnect_client() {
    {
      std::lock_guard lock(mutex_);
      disconnect_requested_ = true;
    }
    return work_event_ != nullptr && SetEvent(work_event_) != FALSE;
  }

  struct EditPacket {
    core::LiveMessage message;
    std::chrono::steady_clock::time_point received;
  };

  [[nodiscard]] std::vector<EditPacket> edit_packets() {
    std::lock_guard lock(mutex_);
    return edit_packets_;
  }

  [[nodiscard]] std::vector<core::LiveMessage> retry_packets() {
    std::lock_guard lock(mutex_);
    return retry_packets_;
  }
  [[nodiscard]] std::vector<core::LiveMessage> attach_packets() {
    std::lock_guard lock(mutex_);
    return attach_packets_;
  }
  [[nodiscard]] bool wait_for_edit_packets(core::LiveMessageType type, std::size_t count,
                                           std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    return request_cv_.wait_for(lock, timeout, [&] {
      std::size_t seen{};
      for (const auto &packet : edit_packets_)
        if (packet.message.type == type && ++seen == count) return true;
      return false;
    });
  }

  // What LayerD sends right after it accepts a handshake.
  static constexpr auto greeting_visual_status = "Visual recognition: inactive";

private:
  bool push(core::LiveMessage message) {
    {
      std::lock_guard lock(mutex_);
      pending_pushes_.push_back(std::move(message));
    }
    return work_event_ != nullptr && SetEvent(work_event_) != FALSE;
  }

  void reply(platform::NamedPipeEditorDaemonChannel &channel, const core::LiveMessage &request,
             const core::LiveMessageType type, std::string text = {}) {
    core::LiveMessage message;
    message.type = type;
    message.revision = request.revision;
    message.edit_session = request.edit_session;
    message.text = std::move(text);
    (void)channel.send(message);
  }

  void handle(platform::NamedPipeEditorDaemonChannel &channel, const core::LiveMessage &message) {
    if (message.type == core::LiveMessageType::handshake) {
      {
        std::lock_guard lock(mutex_);
        ++handshake_count_;
      }
      reply(channel, message, core::LiveMessageType::acknowledgement,
            core::package_identity("LayerD") + ";" +
                (release_proof_ ? std::string(core::live_release_proof_capability) : "test"));
      (void)channel.send(
          {.type = core::LiveMessageType::runtime_status, .text = greeting_visual_status});
      return;
    }
    if (message.type == core::LiveMessageType::diagnostics_request) {
      {
        std::lock_guard lock(mutex_);
        ++diagnostics_count_;
      }
      request_cv_.notify_all();
      if (mode_ != ReplyMode::silent)
        reply(channel, message, core::LiveMessageType::diagnostics_reply, diagnostics_json_);
      return;
    }
    if (message.type == core::LiveMessageType::automation_trace_subscribe) {
      {
        std::lock_guard lock(mutex_);
        ++trace_subscribe_count_;
      }
      request_cv_.notify_all();
      if (mode_ == ReplyMode::error) {
        reply(channel, message, core::LiveMessageType::error, "test trace subscribe rejected");
      } else if (mode_ != ReplyMode::silent) {
        reply(channel, message, core::LiveMessageType::acknowledgement, "trace subscribed");
      }
      return;
    }
    if (message.type == core::LiveMessageType::automation_trace_unsubscribe) {
      {
        std::lock_guard lock(mutex_);
        ++trace_unsubscribe_count_;
      }
      request_cv_.notify_all();
      if (mode_ != ReplyMode::silent_trace_unsubscribe)
        reply(channel, message, core::LiveMessageType::acknowledgement, "trace unsubscribed");
      return;
    }
    if (message.type == core::LiveMessageType::retry_visual ||
        message.type == core::LiveMessageType::retry_automation) {
      {
        std::lock_guard lock(mutex_);
        retry_packets_.push_back(message);
      }
      if (mode_ == ReplyMode::error)
        reply(channel, message, core::LiveMessageType::error, "test retry refused");
      else if (mode_ != ReplyMode::silent)
        reply(channel, message, core::LiveMessageType::acknowledgement,
              message.type == core::LiveMessageType::retry_visual ? "visual runtime retry requested"
                                                                  : "automation retry requested");
      return;
    }
    if (message.type == core::LiveMessageType::attach_session ||
        message.type == core::LiveMessageType::detach_session) {
      {
        std::lock_guard lock(mutex_);
        attach_packets_.push_back(message);
      }
      if (mode_ == ReplyMode::predates_attach)
        // It could not read the request, so it cannot echo the revision.
        (void)channel.send({.type = core::LiveMessageType::error,
                            .text = std::string(core::live_unknown_message_type)});
      else if (mode_ == ReplyMode::error)
        reply(channel, message, core::LiveMessageType::error, "test attach refused");
      else if (mode_ != ReplyMode::silent)
        reply(channel, message, core::LiveMessageType::acknowledgement, "test attach done");
      return;
    }
    if (message.edit_session != 0) {
      {
        std::lock_guard lock(mutex_);
        edit_packets_.push_back({message, std::chrono::steady_clock::now()});
      }
      request_cv_.notify_all();
      // Like LayerD, answer an applied Direct drag off; a silent LayerD never does.
      if (message.type == core::LiveMessageType::set_direct_drag && !message.direct_drag &&
          mode_ != ReplyMode::silent) {
        if (hold_off_ack_)
          held_off_ = message;
        else
          reply(channel, message, core::LiveMessageType::acknowledgement,
                std::string(core::live_direct_drag_off_ack));
      }
      if (message.type == core::LiveMessageType::begin_edit) {
        reply(channel, message, core::LiveMessageType::acknowledgement);
        (void)channel.send({.type = core::LiveMessageType::anchor_changed,
                            .revision = message.revision + 1,
                            .edit_session = message.edit_session,
                            .panel_id = message.panel_id,
                            .anchor_x = .2,
                            .anchor_y = .3,
                            .final = true});
      }
      return;
    }
    if (message.type != core::LiveMessageType::committed_profile) return;
    if (mode_ == ReplyMode::silent) return;
    if (mode_ == ReplyMode::error) {
      reply(channel, message, core::LiveMessageType::error, "test reload rejected");
    } else {
      reply(channel, message, core::LiveMessageType::acknowledgement, "profile applied");
    }
  }

  void serve() {
    auto channel = std::make_unique<platform::NamedPipeEditorDaemonChannel>(
        platform::NamedPipeEditorDaemonChannel::Role::server, pipe_name_, expected_client_pid_);
    const bool pipe_ready = WaitNamedPipeW(pipe_name_.c_str(), 1000) != FALSE;
    {
      std::lock_guard lock(mutex_);
      pipe_ready_ = pipe_ready;
      ready_ = true;
    }
    ready_cv_.notify_all();
    if (!pipe_ready) return;

    while (WaitForSingleObject(stop_event_, 0) != WAIT_OBJECT_0) {
      std::deque<core::LiveMessage> pushes;
      bool disconnect{};
      bool reads_paused{};
      {
        std::lock_guard lock(mutex_);
        reads_paused = reads_paused_ = pause_reads_requested_;
        if (!reads_paused) {
          disconnect = std::exchange(disconnect_requested_, false);
          pushes.swap(pending_pushes_);
        }
      }
      request_cv_.notify_all();
      if (reads_paused) {
        const HANDLE handles[]{stop_event_, work_event_};
        if (WaitForMultipleObjects(2, handles, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) break;
        continue;
      }
      const bool was_connected = channel->connected();
      if (disconnect) channel->disconnect_peer();
      if (!hold_off_ack_ && held_off_) {
        reply(*channel, *held_off_, core::LiveMessageType::acknowledgement,
              std::string(core::live_direct_drag_off_ack));
        held_off_.reset();
      }
      for (const auto &message : pushes) (void)channel->send(message);
      for (const auto &result : channel->poll()) {
        if (const auto *message = std::get_if<core::LiveMessage>(&result))
          handle(*channel, *message);
      }
      // One poll can drop the peer and accept the next client at once, so
      // connected() alone would miss that disconnect.
      const bool changed = channel->take_connection_changed();
      if (was_connected && (changed || !channel->connected())) {
        held_off_.reset();
        {
          std::lock_guard lock(mutex_);
          ++disconnects_;
        }
        request_cv_.notify_all();
      }
      if (WaitForSingleObject(stop_event_, 0) == WAIT_OBJECT_0) break;
      std::array<HANDLE, 5> handles{};
      handles[0] = stop_event_;
      handles[1] = work_event_;
      const auto pipe_count = channel->wait_handles(std::span<HANDLE>(handles).subspan(2));
      const DWORD count = static_cast<DWORD>(pipe_count + 2U);
      const DWORD waited = WaitForMultipleObjects(count, handles.data(), FALSE, INFINITE);
      if (waited == WAIT_OBJECT_0 || waited == WAIT_FAILED) break;
    }
  }

  std::wstring pipe_name_;
  std::vector<core::LiveMessage> retry_packets_;
  std::vector<core::LiveMessage> attach_packets_;
  ReplyMode mode_;
  DWORD expected_client_pid_{};
  HANDLE stop_event_{};
  HANDLE work_event_{};
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable ready_cv_;
  std::condition_variable request_cv_;
  bool ready_{};
  bool pipe_ready_{};
  bool pause_reads_requested_{};
  bool reads_paused_{};
  std::atomic<bool> release_proof_{true};
  std::atomic<bool> hold_off_ack_{};
  std::optional<core::LiveMessage> held_off_;
  std::size_t diagnostics_count_{};
  std::size_t handshake_count_{};
  std::size_t trace_subscribe_count_{};
  std::size_t trace_unsubscribe_count_{};
  bool disconnect_requested_{};
  std::size_t disconnects_{};
  std::deque<core::LiveMessage> pending_pushes_;
  std::vector<EditPacket> edit_packets_;
  std::string diagnostics_json_;
};

inline editor::DaemonHubEnvironment make_environment(std::wstring pipe_name,
                                                     std::atomic<unsigned> &starts,
                                                     std::atomic<unsigned> &signals,
                                                     const std::chrono::milliseconds timeout = 2s) {
  editor::DaemonHubEnvironment environment;
  environment.pipe_name = std::move(pipe_name);
  environment.expected_server_process_id = GetCurrentProcessId();
  environment.start_daemon = [&starts] {
    ++starts;
    return true;
  };
  environment.signal_reload = [&signals] {
    ++signals;
    return true;
  };
  environment.reply_timeout = timeout;
  return environment;
}

inline std::optional<editor::CommittedProfile>
make_committed_profile(layerc::test::TempDirectory &temporary) {
  const auto path = temporary.path() / "profile.json";
  constexpr std::string_view json = "{}";
  if (!layerc::test::write_file(path, json)) return std::nullopt;
  return editor::CommittedProfile{path, std::string(json)};
}

inline std::optional<editor::AutomationTraceUpdate>
wait_for_trace_update(editor::DaemonHub &hub, const std::uint64_t id,
                      const std::chrono::milliseconds timeout = 2s) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    if (auto update = hub.take_trace(id)) return update;
    std::this_thread::sleep_for(20ms);
  }
  return hub.take_trace(id);
}
} // namespace

namespace layerc::test::daemon_link {
void hub_trace_subscribe_acknowledges_with_reset();
void hub_trace_receives_a_push_while_idle_connected();
void hub_trace_unsubscribe_stops_later_pushes();
void unconfirmed_unsubscribe_closes_the_trace_connection();
void absent_trace_retries_three_times_without_starting_layerd();
void trace_subscribe_error_retries_with_layerd_text();
void disconnected_trace_resubscribes_with_a_gap();
void shutdown_while_trace_is_held_reports_an_error();
void status_reload_and_trace_continue_on_one_held_connection();
void hub_edit_heartbeats_and_multiplexes();
void hub_edit_direct_drag_off_needs_an_answer();
void hub_enable_enqueued_during_release_publication();
void hub_unsent_off_keeps_idle_session_until_capable_reconnect();
void hub_discarded_drag_release_uses_reconnect_or_peer_exit();
void hub_end_survives_wake_failure();
void hub_edit_expires_without_server();
void hub_follows_a_layerd_that_was_away();
void hub_edit_disconnect_and_shutdown();
void editor_image_allowlist_is_exact();
void hub_retry_visual_and_automation_replies();
void hub_attach_replies_and_older_layerd();
} // namespace layerc::test::daemon_link
