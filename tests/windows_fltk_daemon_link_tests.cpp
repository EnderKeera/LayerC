#include "windows_fltk_daemon_link_fixture.hpp"

namespace {
void lazy_worker_and_absent_status() {
  const auto before = process_thread_count();
  if (!layerc::test::expect(before.has_value(), "the process thread list is available")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(private_pipe_name(), starts, signals));
  const auto after_construct = process_thread_count();
  layerc::test::expect(after_construct == before, "constructing the hub starts no worker thread");

  const auto status = hub.status();
  layerc::test::expect(status.socket_missing && !status.running,
                       "an absent private pipe reports a missing daemon");
  hub.shutdown();
  layerc::test::expect(process_thread_count() == before,
                       "shutdown joins the lazily started worker");
}

// What the editor says about a save, or about another change on disk.
bool editor_reports(const editor::ReloadResult &result, const editor::StatusKind kind,
                    const std::string_view part) {
  const auto save = editor::save_report_text({}, result, editor::SaveMode::autosave);
  const auto change = editor::change_report("Deleted.", result);
  return editor::save_report_kind({}, result, editor::SaveMode::autosave) == kind &&
         change.first == kind && save.starts_with("Autosaved") &&
         save.find(part) != std::string::npos && change.second.find(part) != std::string::npos;
}

void absent_reload_starts_once_without_claiming_success() {
  layerc::test::TempDirectory temporary("layerc-p2b1-absent");
  const auto profile = make_committed_profile(temporary);
  if (!layerc::test::expect(profile.has_value(), "a committed profile fixture is written")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(private_pipe_name(), starts, signals));
  const auto result = hub.reload(profile);
  layerc::test::expect(result.state == editor::ReloadState::starting && starts == 1 &&
                           signals == 0 && !result.error.empty() &&
                           editor_reports(result, editor::StatusKind::success, "is starting"),
                       "an absent daemon is started once but reload remains unconfirmed");
  auto environment = make_environment(private_pipe_name(), starts, signals);
  environment.start_daemon = [&starts] {
    ++starts;
    return false;
  };
  editor::DaemonHub unstartable(std::move(environment));
  const auto failed = unstartable.reload(profile);
  layerc::test::expect(
      failed.state == editor::ReloadState::start_failed && starts == 2 && signals == 0 &&
          !failed.error.empty() &&
          editor_reports(failed, editor::StatusKind::warning, "could not be started"),
      "a daemon that cannot be started is a warning, not an offline save");
}

void acknowledgement_confirms_committed_reload() {
  layerc::test::TempDirectory temporary("layerc-p2b1-ack");
  const auto profile = make_committed_profile(temporary);
  if (!layerc::test::expect(profile.has_value(), "a committed profile fixture is written")) return;
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto result = hub.reload(profile);
  layerc::test::expect(result.state == editor::ReloadState::acknowledged && starts == 0 &&
                           signals == 0,
                       "only the matching LayerD acknowledgement confirms reload");
}

void error_reply_fails_with_layerd_text() {
  layerc::test::TempDirectory temporary("layerc-p2b1-error");
  const auto profile = make_committed_profile(temporary);
  if (!layerc::test::expect(profile.has_value(), "a committed profile fixture is written")) return;
  FakeLayerD server(ReplyMode::error);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto result = hub.reload(profile);
  layerc::test::expect(result.state == editor::ReloadState::failed &&
                           result.error == "test reload rejected",
                       "an error reply is returned as a failed reload with its text");
}

void absent_reply_times_out_within_deadline() {
  layerc::test::TempDirectory temporary("layerc-p2b1-timeout");
  const auto profile = make_committed_profile(temporary);
  if (!layerc::test::expect(profile.has_value(), "a committed profile fixture is written")) return;
  FakeLayerD server(ReplyMode::silent);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals, 300ms));
  const auto began = std::chrono::steady_clock::now();
  const auto result = hub.reload(profile);
  const auto elapsed = std::chrono::steady_clock::now() - began;
  layerc::test::expect(result.state == editor::ReloadState::failed &&
                           result.error.find("deadline") != std::string::npos && elapsed < 2s,
                       "a missing reply fails within the monotonic deadline");
}

void rejected_client_fails_and_signals_without_launching() {
  const DWORD process_id = GetCurrentProcessId();
  const DWORD refused_client = process_id == 1 ? 2 : process_id - 1;
  FakeLayerD server(ReplyMode::acknowledge, refused_client);
  if (!layerc::test::expect(server.start(), "the private refusal pipe is ready")) return;
  layerc::test::TempDirectory temporary("layerc-p2b1-refused");
  const auto profile = make_committed_profile(temporary);
  if (!layerc::test::expect(profile.has_value(), "a committed profile fixture is written")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals, 700ms));
  const auto result = hub.reload(profile);
  layerc::test::expect(result.state == editor::ReloadState::failed && !result.error.empty() &&
                           starts == 0 && signals == 1,
                       "a refused peer fails, signals fallback and never launches");
}

void nullopt_reload_reports_signal_and_unavailable_results() {
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  {
    editor::DaemonHub hub(make_environment(private_pipe_name(), starts, signals));
    const auto result = hub.reload(std::nullopt);
    layerc::test::expect(result.state == editor::ReloadState::signalled && signals == 1,
                         "a delivered disk reload signal is reported as signalled");
  }
  std::atomic<unsigned> no_starts{};
  std::atomic<unsigned> failed_signals{};
  auto environment = make_environment(private_pipe_name(), no_starts, failed_signals);
  environment.signal_reload = [&failed_signals] {
    ++failed_signals;
    return false;
  };
  editor::DaemonHub unavailable(std::move(environment));
  const auto result = unavailable.reload(std::nullopt);
  layerc::test::expect(result.state == editor::ReloadState::daemon_unavailable &&
                           failed_signals == 1 && no_starts == 0 &&
                           editor_reports(result, editor::StatusKind::success, "is not running"),
                       "a failed disk reload signal without a live pipe finds LayerD absent");
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready")) return;
  environment = make_environment(server.pipe_name(), no_starts, failed_signals);
  environment.signal_reload = [] { return false; };
  editor::DaemonHub undelivered(std::move(environment));
  const auto failed = undelivered.reload(std::nullopt);
  layerc::test::expect(failed.state == editor::ReloadState::failed && no_starts == 0 &&
                           editor_reports(failed, editor::StatusKind::warning,
                                          "could not be confirmed: LayerD's reload signal"),
                       "a failed signal to a running LayerD warns instead of calling it absent");
}

void status_reply_is_parsed_and_windows_summary_is_neutral() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto status = hub.status();
  const auto summary = status.summary();
  layerc::test::expect(status.running && status.version == "test-build" && status.sessions == 2 &&
                           status.attachments && status.attachments->size() == 1 &&
                           status.attachments->front().source_key == "game-key" &&
                           status.capabilities.size() == 1 &&
                           status.capabilities.front().name == "overlay" &&
                           summary.find("LayerD test-build — 2 sessions") != std::string::npos &&
                           summary.find("X11") == std::string::npos,
                       "status parses diagnostics and omits Linux X11 wording");
}

void visual_status_follows_layerd() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  std::mutex mutex;
  std::condition_variable changed;
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  hub.set_visual_listener([&] {
    {
      std::lock_guard lock(mutex);
    }
    changed.notify_all();
  });
  const auto becomes = [&](const std::string_view text) {
    std::unique_lock lock(mutex);
    return changed.wait_for(lock, 2s, [&] { return hub.visual_status() == text; });
  };
  layerc::test::expect(hub.visual_status().empty(), "the state is unknown before a connection");
  const auto status = hub.status();
  layerc::test::expect(status.running &&
                           status.visual_recognition == FakeLayerD::greeting_visual_status,
                       "LayerD's greeting state arrives with the first status");
  constexpr auto active = "Visual recognition: WGC active - Test GPU";
  layerc::test::expect(server.push_visual_status(active) && becomes(active),
                       "an idle connection delivers a change without a request");
  layerc::test::expect(hub.status().visual_recognition == active && server.handshakes() == 1,
                       "a later status keeps the latest state on the same connection");
  layerc::test::expect(server.disconnect_client() && becomes(""),
                       "a closed connection leaves the state unknown");
  hub.shutdown();
}

void held_connection_serves_later_requests_without_rehandshake() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto first = hub.status();
  const auto second = hub.status();
  layerc::test::expect(first.running && second.running && second.error.empty() &&
                           server.wait_for_diagnostics(2, 1s) && server.handshakes() == 1,
                       "the authenticated connection is kept for the next request");
}

void second_editor_reports_a_busy_pipe() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub holder(make_environment(server.pipe_name(), starts, signals));
  if (!layerc::test::expect(holder.status().running,
                            "the first editor holds LayerD's single live pipe"))
    return;
  editor::DaemonHub second(make_environment(server.pipe_name(), starts, signals, 700ms));
  const auto status = second.status();
  layerc::test::expect(!status.running && !status.socket_missing &&
                           status.error.find("busy") != std::string::npos,
                       "a second editor reports the held pipe instead of a missing daemon");
  layerc::test::TempDirectory temporary("layerc-p2b1-busy");
  const auto profile = make_committed_profile(temporary);
  if (!layerc::test::expect(profile.has_value(), "a committed profile fixture is written")) return;
  const auto reload = second.reload(profile);
  layerc::test::expect(reload.state == editor::ReloadState::failed &&
                           reload.error.find("busy") != std::string::npos && starts == 0 &&
                           signals == 1,
                       "a busy pipe signals the disk reload but never claims it was applied");
}

void shutdown_joins_with_a_pending_status_demand() {
  FakeLayerD server(ReplyMode::silent);
  if (!layerc::test::expect(server.start(), "the private fake LayerD pipe is ready")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals, 2s));
  std::promise<editor::DaemonStatus> result_promise;
  auto result = result_promise.get_future();
  std::thread caller([&] { result_promise.set_value(hub.status()); });
  const bool request_received = server.wait_for_diagnostics(1, 1s);
  layerc::test::expect(request_received, "the fake daemon received the pending status demand");
  const auto began = std::chrono::steady_clock::now();
  hub.shutdown();
  const bool unblocked = result.wait_for(1s) == std::future_status::ready;
  layerc::test::expect(unblocked && std::chrono::steady_clock::now() - began < 1s,
                       "shutdown fails the pending caller and joins promptly");
  caller.join();
  if (unblocked) {
    const auto status = result.get();
    layerc::test::expect(!status.running && status.error == "The LayerD link was shut down.",
                         "shutdown returns a truthful unavailable status");
  }
}

void worker_fault_reaches_every_request() {
  using namespace editor::daemon_hub_detail;
  using layerc::test::expect;
  std::atomic<unsigned> starts{}, signals{};
  editor::DaemonHub hub(make_environment(private_pipe_name(), starts, signals));
  auto &state = editor::DaemonHubTestAccess::state(hub);
  const auto active = std::make_shared<Request>(Request::Status{}, Clock::now());
  const auto queued = std::make_shared<Request>(Request::Reload{}, Clock::now());
  const std::string reason = "The LayerD link worker could not wait for requests.";
  {
    std::lock_guard lock(state.mutex);
    state.active = active;
    state.queue.push_back(queued);
    fail_worker_locked(state, reason);
    expire_locked(state, *active);
    expect(!state.active && state.queue.empty(), "a worker fault drains pending demands");
  }
  expect(active->result && std::get<editor::DaemonStatus>(*active->result).error == reason &&
             queued->result && std::get<editor::ReloadResult>(*queued->result).error == reason &&
             hub.status().error == reason && signals == 0 && starts == 0,
         "active, queued and later calls keep the worker fault even after a late deadline");
}

void reload_backstop_matches_worker_deadline() {
  using namespace editor::daemon_hub_detail;
  Request sent(Request::Reload{}, Clock::now());
  sent.request_sent.store(true);
  editor::DaemonHub::State state;
  std::lock_guard lock(state.mutex);
  expire_locked(state, sent);
  const auto &reply = std::get<editor::ReloadResult>(*sent.result);
  layerc::test::expect(reply.state == editor::ReloadState::failed &&
                           reply.error ==
                               "LayerD did not confirm the profile reload before the deadline.",
                       "a sent reload expires as unconfirmed, not unavailable");
}
} // namespace

using layerc::test::daemon_link::absent_trace_retries_three_times_without_starting_layerd;
using layerc::test::daemon_link::disconnected_trace_resubscribes_with_a_gap;
using layerc::test::daemon_link::editor_image_allowlist_is_exact;
using layerc::test::daemon_link::hub_attach_replies_and_older_layerd;
using layerc::test::daemon_link::hub_discarded_drag_release_uses_reconnect_or_peer_exit;
using layerc::test::daemon_link::hub_edit_direct_drag_off_needs_an_answer;
using layerc::test::daemon_link::hub_edit_disconnect_and_shutdown;
using layerc::test::daemon_link::hub_edit_expires_without_server;
using layerc::test::daemon_link::hub_edit_heartbeats_and_multiplexes;
using layerc::test::daemon_link::hub_enable_enqueued_during_release_publication;
using layerc::test::daemon_link::hub_end_survives_wake_failure;
using layerc::test::daemon_link::hub_follows_a_layerd_that_was_away;
using layerc::test::daemon_link::hub_retry_visual_and_automation_replies;
using layerc::test::daemon_link::hub_trace_receives_a_push_while_idle_connected;
using layerc::test::daemon_link::hub_trace_subscribe_acknowledges_with_reset;
using layerc::test::daemon_link::hub_trace_unsubscribe_stops_later_pushes;
using layerc::test::daemon_link::hub_unsent_off_keeps_idle_session_until_capable_reconnect;
using layerc::test::daemon_link::shutdown_while_trace_is_held_reports_an_error;
using layerc::test::daemon_link::status_reload_and_trace_continue_on_one_held_connection;
using layerc::test::daemon_link::trace_subscribe_error_retries_with_layerd_text;
using layerc::test::daemon_link::unconfirmed_unsubscribe_closes_the_trace_connection;

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(worker_fault_reaches_every_request),
                 LAYERC_TEST_CASE(reload_backstop_matches_worker_deadline),
                 LAYERC_TEST_CASE(hub_retry_visual_and_automation_replies),
                 LAYERC_TEST_CASE(hub_attach_replies_and_older_layerd),
                 LAYERC_TEST_CASE(lazy_worker_and_absent_status),
                 LAYERC_TEST_CASE(absent_reload_starts_once_without_claiming_success),
                 LAYERC_TEST_CASE(acknowledgement_confirms_committed_reload),
                 LAYERC_TEST_CASE(error_reply_fails_with_layerd_text),
                 LAYERC_TEST_CASE(absent_reply_times_out_within_deadline),
                 LAYERC_TEST_CASE(rejected_client_fails_and_signals_without_launching),
                 LAYERC_TEST_CASE(nullopt_reload_reports_signal_and_unavailable_results),
                 LAYERC_TEST_CASE(status_reply_is_parsed_and_windows_summary_is_neutral),
                 LAYERC_TEST_CASE(visual_status_follows_layerd),
                 LAYERC_TEST_CASE(held_connection_serves_later_requests_without_rehandshake),
                 LAYERC_TEST_CASE(second_editor_reports_a_busy_pipe),
                 LAYERC_TEST_CASE(shutdown_joins_with_a_pending_status_demand),
                 LAYERC_TEST_CASE(hub_trace_subscribe_acknowledges_with_reset),
                 LAYERC_TEST_CASE(hub_trace_receives_a_push_while_idle_connected),
                 LAYERC_TEST_CASE(hub_trace_unsubscribe_stops_later_pushes),
                 LAYERC_TEST_CASE(unconfirmed_unsubscribe_closes_the_trace_connection),
                 LAYERC_TEST_CASE(absent_trace_retries_three_times_without_starting_layerd),
                 LAYERC_TEST_CASE(trace_subscribe_error_retries_with_layerd_text),
                 LAYERC_TEST_CASE(disconnected_trace_resubscribes_with_a_gap),
                 LAYERC_TEST_CASE(shutdown_while_trace_is_held_reports_an_error),
                 LAYERC_TEST_CASE(status_reload_and_trace_continue_on_one_held_connection),
                 LAYERC_TEST_CASE(hub_edit_heartbeats_and_multiplexes),
                 LAYERC_TEST_CASE(hub_edit_direct_drag_off_needs_an_answer),
                 LAYERC_TEST_CASE(hub_enable_enqueued_during_release_publication),
                 LAYERC_TEST_CASE(hub_unsent_off_keeps_idle_session_until_capable_reconnect),
                 LAYERC_TEST_CASE(hub_discarded_drag_release_uses_reconnect_or_peer_exit),
                 LAYERC_TEST_CASE(hub_end_survives_wake_failure),
                 LAYERC_TEST_CASE(hub_edit_expires_without_server),
                 LAYERC_TEST_CASE(hub_follows_a_layerd_that_was_away),
                 LAYERC_TEST_CASE(hub_edit_disconnect_and_shutdown),
                 LAYERC_TEST_CASE(editor_image_allowlist_is_exact))
