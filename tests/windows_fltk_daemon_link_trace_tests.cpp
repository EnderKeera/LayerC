#include "windows_fltk_daemon_link_fixture.hpp"

using namespace std::chrono_literals;
namespace core = layerc::core;
namespace editor = layerc::editor;
namespace platform = layerc::platform;
namespace runtime = layerc::runtime;

namespace {
core::AutomationEvent make_trace_event(const std::uint64_t id) {
  core::AutomationEvent event;
  event.kind = core::AutomationEventKind::session_started;
  event.timestamp = core::TimePoint{} + core::Milliseconds{
      static_cast<std::int64_t>(id)};
  event.source_id = "hub-event-" + std::to_string(id);
  event.origin_token = id;
  event.fields.emplace("id", core::AutomationValue{
                                  static_cast<std::int64_t>(id)});
  return event;
}

std::string trace_packet(const std::vector<core::AutomationEvent> &events) {
  std::vector<core::AutomationTraceEntry> entries;
  entries.reserve(events.size());
  for (std::size_t index{}; index < events.size(); ++index)
    entries.push_back(
        core::make_automation_root_trace_entry(events[index], index + 1U));
  return core::export_layerc_trace(entries);
}
} // namespace

namespace layerc::test::daemon_link {
void hub_trace_subscribe_acknowledges_with_reset() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready"))
    return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto id = hub.subscribe_trace();
  const auto reset = wait_for_trace_update(hub, id);
  const bool requested = server.wait_for_trace_subscribes(1, 1s);
  layerc::test::expect(requested && server.trace_subscribe_count() == 1 &&
                           reset.has_value() && reset->reply.has_value() &&
                           reset->reply->reset && reset->reply->packet.empty() &&
                           reset->reply->generation == id,
                       "one acknowledged subscribe produces a reset reply");
  hub.unsubscribe_trace(id);
}

void hub_trace_receives_a_push_while_idle_connected() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready"))
    return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto id = hub.subscribe_trace();
  const auto reset = wait_for_trace_update(hub, id);
  if (!layerc::test::expect(reset.has_value() && reset->reply.has_value() &&
                               reset->reply->reset,
                           "the initial trace reset is consumed before the push"))
    return;

  const std::vector<core::AutomationEvent> events{make_trace_event(1)};
  layerc::test::expect(server.push_trace(trace_packet(events)),
                       "the fake server queues a trace event");
  const auto update = wait_for_trace_update(hub, id);
  if (!layerc::test::expect(update.has_value() && update->reply.has_value(),
                            "an idle-connected push reaches take_trace"))
    return;
  const auto parsed = core::parse_layerc_trace(update->reply->packet);
  const auto *delivered =
      std::get_if<std::vector<core::AutomationEvent>>(&parsed);
  layerc::test::expect(delivered != nullptr && delivered->size() == 1 &&
                           delivered->front().source_id == "hub-event-1" &&
                           update->reply->cursor == 1,
                       "the pushed event arrives without a pending request");
  hub.unsubscribe_trace(id);
}

void hub_trace_unsubscribe_stops_later_pushes() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready"))
    return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto id = hub.subscribe_trace();
  const auto reset = wait_for_trace_update(hub, id);
  if (!layerc::test::expect(reset.has_value() && reset->reply.has_value() &&
                               reset->reply->reset,
                           "the trace subscription is established"))
    return;
  hub.unsubscribe_trace(id);
  const bool unsubscribed = server.wait_for_trace_unsubscribes(1, 1s);
  layerc::test::expect(unsubscribed && server.trace_unsubscribe_count() == 1,
                       "one unsubscribe is sent to the private server");
  const std::vector<core::AutomationEvent> events{make_trace_event(2)};
  layerc::test::expect(server.push_trace(trace_packet(events)),
                       "the fake server queues a post-unsubscribe trace");
  bool delivered{};
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (std::chrono::steady_clock::now() < deadline) {
    if (hub.take_trace(id).has_value()) {
      delivered = true;
      break;
    }
    std::this_thread::sleep_for(20ms);
  }
  layerc::test::expect(!delivered,
                       "a post-unsubscribe push is not delivered to the old id");
}

void unconfirmed_unsubscribe_closes_the_trace_connection() {
  FakeLayerD server(ReplyMode::silent_trace_unsubscribe);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready"))
    return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals, 700ms));
  const auto id = hub.subscribe_trace();
  const auto reset = wait_for_trace_update(hub, id);
  if (!layerc::test::expect(reset && reset->reply && reset->reply->reset,
                           "the trace subscription is established"))
    return;

  hub.unsubscribe_trace(id);
  if (!layerc::test::expect(server.wait_for_trace_unsubscribes(1, 1s) &&
                               server.wait_for_disconnect(2s),
                           "an unconfirmed unsubscribe closes the pipe so recording cannot remain active"))
    return;
  const auto status = hub.status();
  layerc::test::expect(status.running && status.error.empty() &&
                           server.handshakes() == 2,
                       "the next status demand reconnects after trace cleanup");
}

void absent_trace_retries_three_times_without_starting_layerd() {
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(private_pipe_name(), starts, signals));
  const auto id = hub.subscribe_trace();
  std::optional<editor::AutomationTraceUpdate> failure;
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (std::chrono::steady_clock::now() < deadline) {
    if (auto update = hub.take_trace(id)) {
      failure = std::move(update);
      break;
    }
    hub.poll_trace(id);
    std::this_thread::sleep_for(20ms);
  }
  if (!layerc::test::expect(failure.has_value(),
                            "three absent-pipe attempts produce an update"))
    return;
  layerc::test::expect(!failure->reply.has_value() &&
                           failure->error.find("LayerD is not running") !=
                               std::string::npos &&
                           starts == 0,
                       "an absent trace subscription reports LayerD without launching it");
}

void trace_subscribe_error_retries_with_layerd_text() {
  FakeLayerD server(ReplyMode::error);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready"))
    return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto id = hub.subscribe_trace();
  std::optional<editor::AutomationTraceUpdate> failure;
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (std::chrono::steady_clock::now() < deadline) {
    if (auto update = hub.take_trace(id)) {
      failure = std::move(update);
      break;
    }
    hub.poll_trace(id);
    std::this_thread::sleep_for(20ms);
  }
  layerc::test::expect(failure.has_value() && !failure->reply.has_value() &&
                           failure->error == "test trace subscribe rejected" &&
                           server.trace_subscribe_count() == 3 && starts == 0,
                       "three private error replies end the subscription without launching");
}

void disconnected_trace_resubscribes_with_a_gap() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready"))
    return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto id = hub.subscribe_trace();
  const auto reset = wait_for_trace_update(hub, id);
  if (!layerc::test::expect(reset.has_value() && reset->reply.has_value() &&
                               reset->reply->reset,
                           "the first trace subscription is established"))
    return;
  if (!layerc::test::expect(server.disconnect_client(),
                            "the fake server requests a client disconnect"))
    return;

  std::optional<editor::AutomationTraceUpdate> retried;
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (std::chrono::steady_clock::now() < deadline) {
    hub.poll_trace(id);
    if (auto update = hub.take_trace(id)) {
      retried = std::move(update);
      break;
    }
    std::this_thread::sleep_for(20ms);
  }
  const bool resubscribed = server.wait_for_trace_subscribes(2, 1s);
  layerc::test::expect(resubscribed && server.trace_subscribe_count() == 2 &&
                           retried.has_value() && retried->reply.has_value() &&
                           retried->reply->gap && !retried->reply->reset,
                       "the next poll resubscribes and reports a trace gap");
  hub.unsubscribe_trace(id);
}

void shutdown_while_trace_is_held_reports_an_error() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready"))
    return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto id = hub.subscribe_trace();
  const auto reset = wait_for_trace_update(hub, id);
  if (!layerc::test::expect(reset.has_value() && reset->reply.has_value() &&
                               reset->reply->reset,
                           "the trace subscription is established before shutdown"))
    return;
  hub.shutdown();
  const auto stopped = hub.take_trace(id);
  layerc::test::expect(stopped.has_value() && !stopped->reply.has_value() &&
                           stopped->error == "The LayerD link was shut down.",
                       "shutdown ends the held trace with the documented error");
}

void status_reload_and_trace_continue_on_one_held_connection() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready"))
    return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto id = hub.subscribe_trace();
  const auto reset = wait_for_trace_update(hub, id);
  if (!layerc::test::expect(reset.has_value() && reset->reply.has_value() &&
                               reset->reply->reset,
                           "the trace subscription is held before status and reload"))
    return;
  const auto status = hub.status();
  layerc::test::TempDirectory temporary("layerc-p2b2-trace-reload");
  const auto profile = make_committed_profile(temporary);
  if (!layerc::test::expect(profile.has_value(), "a committed profile fixture is written"))
    return;
  const auto reload = hub.reload(profile);
  const std::vector<core::AutomationEvent> events{make_trace_event(3)};
  layerc::test::expect(server.push_trace(trace_packet(events)),
                       "the fake server queues a trace after status and reload");
  const auto update = wait_for_trace_update(hub, id);
  if (!layerc::test::expect(update.has_value() && update->reply.has_value(),
                            "trace events continue flowing after status and reload"))
    return;
  const auto parsed = core::parse_layerc_trace(update->reply->packet);
  const auto *delivered =
      std::get_if<std::vector<core::AutomationEvent>>(&parsed);
  layerc::test::expect(status.running && status.error.empty() &&
                           reload.state == editor::ReloadState::acknowledged &&
                           delivered != nullptr && delivered->size() == 1 &&
                           delivered->front().source_id == "hub-event-3" &&
                           starts == 0 && signals == 0,
                       "status, committed reload, and trace share the held hub");
  hub.unsubscribe_trace(id);
}
} // namespace layerc::test::daemon_link
