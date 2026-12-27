#include "windows_fltk_daemon_link_fixture.hpp"

using namespace std::chrono_literals;
namespace core = layerc::core;
namespace editor = layerc::editor;
namespace platform = layerc::platform;
namespace runtime = layerc::runtime;

namespace layerc::test::daemon_link {
std::vector<editor::OnWindowEditEvent>
wait_for_edit_event(editor::DaemonHub &hub, const std::uint64_t id,
                    const editor::OnWindowEditEvent::Kind kind,
                    const std::chrono::milliseconds timeout = 2s) {
  std::vector<editor::OnWindowEditEvent> events;
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  do {
    bool found{};
    for (auto &event : hub.take_edit_events(id)) {
      found = found || event.kind == kind;
      events.push_back(std::move(event));
    }
    if (found) break;
    std::this_thread::sleep_for(5ms);
  } while (std::chrono::steady_clock::now() < deadline);
  return events;
}

std::uint64_t begin_on_desktop(editor::DaemonHub &hub) {
  return hub.begin_edit(reinterpret_cast<std::uintptr_t>(GetDesktopWindow()),
                        {"position-profile", "bar", "{}"});
}

void hub_edit_heartbeats_and_multiplexes() {
  using Type = core::LiveMessageType;
  using Kind = editor::OnWindowEditEvent::Kind;
  using layerc::test::expect;
  FakeLayerD server(ReplyMode::acknowledge);
  if (!expect(server.start(), "private fake LayerD listens")) return;
  std::atomic<unsigned> starts{}, signals{}, notifications{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  hub.set_edit_listener([&] { ++notifications; });
  const auto id = begin_on_desktop(hub);
  const auto events = wait_for_edit_event(hub, id, Kind::anchor);
  if (!expect(events.size() == 4 && events[0].kind == Kind::awaiting &&
                  events[1].kind == Kind::started && events[2].kind == Kind::acknowledged &&
                  events[3].kind == Kind::anchor && events[3].final && events[3].x == .2,
              "begin, acknowledgement and pushed anchor arrive in order"))
    return;
  const auto received = server.edit_packets();
  expect(!received.empty() && received.front().message.type == Type::begin_edit &&
             received.front().message.target_window ==
                 reinterpret_cast<std::uintptr_t>(GetDesktopWindow()) &&
             received.front().message.profile_key == "position-profile" &&
             received.front().message.panel_id == "bar" &&
             received.front().message.profile_json == "{}",
         "private LayerD receives the begin payload");
  expect(hub.status().running, "status answers while editing");
  layerc::test::TempDirectory temporary("layerc-p2h-edit-reload");
  const auto profile = make_committed_profile(temporary);
  expect(profile && hub.reload(profile).state == editor::ReloadState::acknowledged,
         "committed reload answers while editing");
  const auto trace = hub.subscribe_trace();
  const auto reset = wait_for_trace_update(hub, trace);
  expect(reset && reset->reply && reset->reply->reset, "trace subscribes while editing");
  expect(server.handshakes() == 1 && starts == 0 && signals == 0,
         "the active edit and requests share one authenticated pipe");
  expect(server.wait_for_edit_packets(Type::heartbeat, 3, 1500ms), "three edit heartbeats arrive");
  std::optional<std::chrono::steady_clock::time_point> previous;
  for (const auto &packet : server.edit_packets()) {
    if (packet.message.type != Type::heartbeat) continue;
    if (previous)
      expect(packet.received - *previous <= 300ms, "heartbeat intervals are at most 300 ms");
    previous = packet.received;
  }
  hub.end_edit(id, true);
  if (!expect(server.wait_for_edit_packets(Type::end_edit, 1, 1s), "manual end reaches LayerD"))
    return;
  const auto idle_packets = server.edit_packets().size();
  const auto idle_notifications = notifications.load();
  std::this_thread::sleep_for(350ms);
  expect(server.edit_packets().size() == idle_packets && notifications == idle_notifications,
         "idle link sends no heartbeats or edit notifications after end");
}

// layer57 L57-01: the hub reports LayerD's answer to a Direct drag off, and
// ends the edit when LayerD never answers so no heartbeat keeps it alive.
void hub_edit_direct_drag_off_needs_an_answer() {
  using Type = core::LiveMessageType;
  using Event = editor::OnWindowEditEvent;
  using layerc::test::expect;
  for (const auto mode : {ReplyMode::acknowledge, ReplyMode::silent}) {
    const bool answers = mode == ReplyMode::acknowledge;
    FakeLayerD server(mode);
    server.hold_off_ack(true);
    if (!expect(server.start(), "private fake LayerD listens")) return;
    std::atomic<unsigned> starts{}, signals{};
    editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
    const auto id = begin_on_desktop(hub);
    if (!expect(!wait_for_edit_event(hub, id, Event::Kind::anchor).empty(), "the edit starts"))
      return;
    expect(hub.direct_drag_released(), "a session that has not enabled Direct drag is released");
    hub.edit_direct_drag(id, true);
    expect(!hub.direct_drag_released(), "an enqueued enable makes Direct drag unreleased");
    hub.edit_direct_drag(id, false);
    if (!expect(server.wait_for_edit_packets(Type::set_direct_drag, 2, 1s),
                "both Direct drag requests reach LayerD"))
      return;
    expect(!hub.direct_drag_released(), "sending off does not release before its answer");
    if (answers) {
      server.hold_off_ack(false);
      const auto events = wait_for_edit_event(hub, id, Event::Kind::direct_drag_off);
      expect(hub.direct_drag_released() && !events.empty() &&
                 events.back().kind == Event::Kind::direct_drag_off &&
                 std::ranges::none_of(
                     events, [](const Event &event) { return event.kind == Event::Kind::ended; }),
             "LayerD's answer confirms the off and keeps the edit");
      hub.end_edit(id, true);
      expect(server.wait_for_edit_packets(Type::end_edit, 1, 1s), "the edit then ends normally");
      continue;
    }
    const auto events = wait_for_edit_event(hub, id, Event::Kind::ended, 3s);
    if (!expect(!events.empty() && events.back().kind == Event::Kind::ended &&
                    events.back().reason == Event::EndReason::direct_drag_unconfirmed,
                "an unanswered off ends the edit as unconfirmed") ||
        !expect(server.wait_for_edit_packets(Type::end_edit, 1, 1s),
                "the hub tells LayerD the edit ended"))
      return;
    const auto packets = server.edit_packets().size();
    std::this_thread::sleep_for(350ms);
    expect(server.edit_packets().size() == packets && !hub.direct_drag_released(),
           "no heartbeat or release proof follows an unanswered off");
  }
}

bool until(const auto &condition, const std::chrono::milliseconds timeout = 2s) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!condition()) {
    if (std::chrono::steady_clock::now() >= deadline) return false;
    std::this_thread::sleep_for(5ms);
  }
  return true;
}

void hub_enable_enqueued_during_release_publication() {
  using Kind = editor::OnWindowEditEvent::Kind;
  using layerc::test::expect;
  FakeLayerD server(ReplyMode::acknowledge);
  if (!expect(server.start(), "private fake LayerD listens")) return;
  std::atomic<unsigned> starts{}, signals{};
  std::atomic<bool> queued{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto id = begin_on_desktop(hub);
  if (!expect(!wait_for_edit_event(hub, id, Kind::anchor).empty(), "the edit starts")) return;
  editor::DaemonHubTestAccess::before_release_publish(hub, [&] {
    hub.edit_direct_drag(id, true);
    queued = true;
  });
  expect(hub.status().running && queued &&
             server.wait_for_edit_packets(core::LiveMessageType::set_direct_drag, 1, 1s) &&
             !hub.direct_drag_released(),
         "publication cannot release an enable queued after the worker swapped commands");
}

void hub_unsent_off_keeps_idle_session_until_capable_reconnect() {
  using Type = core::LiveMessageType;
  using Event = editor::OnWindowEditEvent;
  using layerc::test::expect;
  FakeLayerD server(ReplyMode::acknowledge);
  if (!expect(server.start(), "private fake LayerD listens")) return;
  std::atomic<unsigned> starts{}, signals{}, carries{}, forgets{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  editor::DaemonHubTestAccess::on_release_carried(hub,
                                                  [&](editor::DirectDragRelease &) { ++carries; });
  const auto id = begin_on_desktop(hub);
  if (!expect(!wait_for_edit_event(hub, id, Event::Kind::anchor).empty(), "the edit starts"))
    return;
  hub.edit_direct_drag(id, true);
  if (!expect(server.wait_for_edit_packets(Type::set_direct_drag, 1, 1s) &&
                  server.pause_reads(true),
              "LayerD receives the enable, then stops draining the pipe"))
    return;
  server.release_proof_capability(false);
  // Final anchors neither coalesce nor throttle. Fill the pipe and queue,
  // then use smaller frames to fill the space that would fit the short off.
  const std::string panel(core::max_live_message_bytes * 3U / 4U, 'p');
  for (unsigned index = 0; index < 8; ++index) hub.edit_anchor(id, panel, .5, .5, true);
  for (auto size = panel.size() / 2U; size != 0; size /= 2U)
    hub.edit_anchor(id, panel.substr(0, size), .5, .5, true);
  // A heartbeat is even shorter than an off; give the worker several
  // intervals to fill any space left below the smallest anchor frame.
  std::this_thread::sleep_for(750ms);
  hub.edit_direct_drag(id, false);
  const auto events = wait_for_edit_event(hub, id, Event::Kind::ended);
  if (!expect(!events.empty() && events.back().kind == Event::Kind::ended &&
                  events.back().reason == Event::EndReason::direct_drag_unsent &&
                  !hub.direct_drag_released(),
              "a full channel makes off unsent without treating the drag as released"))
    return;
  const bool reconnected = server.pause_reads(false) && server.wait_for_disconnect(2s) &&
                           until([&] { return server.handshakes() >= 2; }) && hub.status().running;
  expect(carries == 0, "the idle worker polls a pending release without discarding its session");
  if (!expect(reconnected, "the reset closes the pipe and the idle hub authenticates again"))
    return;
  expect(!hub.direct_drag_released(), "an ack without release-proof-v1 does not release");
  server.release_proof_capability(true);
  hub.set_visual_listener([&] {
    if (hub.visual_status().empty()) ++forgets;
  });
  expect(server.disconnect_client() && until([&] { return hub.direct_drag_released(); }, 3s) &&
             server.handshakes() >= 3 && starts == 0,
         "only the fresh capable handshake releases the drag after an unsent off");
  expect(forgets == 1 &&
             until([&] { return hub.visual_status() == FakeLayerD::greeting_visual_status; }),
         "a session kept for its release still forgets the lost connection's visual state");
}

void hub_discarded_drag_release_uses_reconnect_or_peer_exit() {
  using Kind = editor::OnWindowEditEvent::Kind;
  using layerc::test::expect;
  for (const bool peer_exits : {false, true}) {
    FakeLayerD server(ReplyMode::silent_trace_unsubscribe);
    if (!expect(server.start(), "private fake LayerD listens")) return;
    std::atomic<unsigned> starts{}, signals{}, carries{};
    std::atomic<bool> exited{};
    editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals, 800ms));
    editor::DaemonHubTestAccess::on_release_carried(hub, [&](editor::DirectDragRelease &release) {
      if (peer_exits) release.probe = [&] { return exited.load(); };
      ++carries;
    });
    const auto id = begin_on_desktop(hub);
    if (!expect(!wait_for_edit_event(hub, id, Kind::anchor).empty(), "the edit starts")) return;
    hub.edit_direct_drag(id, true);
    if (!expect(server.wait_for_edit_packets(core::LiveMessageType::set_direct_drag, 1, 1s),
                "the first connection carried an enable"))
      return;
    const auto trace = hub.subscribe_trace();
    if (!expect(wait_for_trace_update(hub, trace).has_value(), "trace subscribes while editing"))
      return;
    hub.unsubscribe_trace(trace);
    if (!expect(server.wait_for_trace_unsubscribes(1, 1s), "trace unsubscribe awaits an answer"))
      return;
    server.stop();
    if (!expect(until([&] { return carries.load() != 0; }),
                "discarding the connection carries its armed release"))
      return;
    expect(!until([&] { return hub.direct_drag_released(); }, 350ms),
           "a carried release keeps Pick unavailable with no session or live pipe");
    if (peer_exits) {
      exited = true;
      expect(until([&] { return hub.direct_drag_released(); }) && server.handshakes() == 1 &&
                 starts == 0,
             "the carried peer-exit probe releases without a handshake or launch");
    } else {
      expect(server.start() && until([&] { return hub.direct_drag_released(); }) &&
                 server.handshakes() >= 2 && starts == 0,
             "a discarded armed release reconnects to the existing pipe without launching LayerD");
    }
  }
}

void hub_end_survives_wake_failure() {
  using Type = core::LiveMessageType;
  using Kind = editor::OnWindowEditEvent::Kind;
  using layerc::test::expect;
  FakeLayerD server(ReplyMode::acknowledge);
  if (!expect(server.start(), "private fake LayerD listens")) return;
  std::atomic<unsigned> starts{}, signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto id = begin_on_desktop(hub);
  if (!expect(!wait_for_edit_event(hub, id, Kind::anchor).empty() &&
                  server.wait_for_edit_packets(Type::heartbeat, 1, 1s),
              "the edit is sending heartbeats before the wake failure"))
    return;
  editor::DaemonHubTestAccess::fail_edit_wake(hub);
  hub.end_edit(id, true);
  if (!expect(server.wait_for_edit_packets(Type::end_edit, 1, 1s),
              "an end whose wake failed still ends the driver session"))
    return;
  const auto count = server.edit_packets().size();
  std::this_thread::sleep_for(350ms);
  expect(server.edit_packets().size() == count, "a failed end wake leaves no more heartbeats");
}

void hub_edit_expires_without_server() {
  using Kind = editor::OnWindowEditEvent::Kind;
  using layerc::test::expect;
  std::atomic<unsigned> starts{}, signals{};
  editor::DaemonHub hub(make_environment(private_pipe_name(), starts, signals));
  const auto id = begin_on_desktop(hub);
  const auto events = wait_for_edit_event(hub, id, Kind::expired, 7s);
  expect(events.size() == 2 && events.front().kind == Kind::awaiting &&
             events.back().kind == Kind::expired && starts == 1 && signals == 0,
         "an absent private pipe requests one launch and expires without authenticating");
}

void hub_follows_a_layerd_that_was_away() {
  using layerc::test::expect;
  FakeLayerD server(ReplyMode::acknowledge);
  std::atomic<unsigned> starts{}, signals{};
  auto environment = make_environment(server.pipe_name(), starts, signals);
  environment.watch_interval = 50ms;
  std::atomic<unsigned> changes{};
  editor::DaemonHub hub(std::move(environment));
  hub.set_visual_listener([&] { ++changes; });
  const auto becomes = [&](const std::string_view text) {
    return until([&] { return hub.visual_status() == text; }, 3s);
  };
  constexpr std::string_view greeting = FakeLayerD::greeting_visual_status;
  expect(hub.status().socket_missing, "LayerD is away at first");
  // The hub stores the state first and calls its listener after that.
  expect(server.start() && becomes(greeting) && until([&] { return changes == 1; }, 3s),
         "the listener hears of a LayerD that starts later, without a request");
  server.stop();
  expect(becomes(""), "the end of LayerD leaves its state unknown");
  expect(server.start() && becomes(greeting) && server.handshakes() == 2,
         "the listener hears of the next LayerD as well");
  hub.set_visual_listener({});
  server.stop();
  expect(becomes(""), "LayerD ends again");
  if (!expect(server.start(), "LayerD returns while nothing listens")) return;
  std::this_thread::sleep_for(400ms);
  expect(server.handshakes() == 2 && starts == 0 && signals == 0,
         "without a listener the link waits for a request, and it never launches LayerD");
}

void hub_edit_disconnect_and_shutdown() {
  using Event = editor::OnWindowEditEvent;
  using layerc::test::expect;
  FakeLayerD server(ReplyMode::acknowledge);
  if (!expect(server.start(), "private fake LayerD listens")) return;
  const auto threads = process_thread_count();
  std::atomic<unsigned> starts{}, signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto first = begin_on_desktop(hub);
  auto events = wait_for_edit_event(hub, first, Event::Kind::anchor);
  if (!expect(!events.empty() && events.back().kind == Event::Kind::anchor,
              "the first connection acknowledges and pushes an anchor") ||
      !expect(server.disconnect_client(), "force disconnect only on the private pipe"))
    return;
  events = wait_for_edit_event(hub, first, Event::Kind::ended);
  expect(!events.empty() && events.back().kind == Event::Kind::ended &&
             events.back().reason == Event::EndReason::connection_lost,
         "server disconnect produces connection_lost");
  const auto next = begin_on_desktop(hub);
  events = wait_for_edit_event(hub, next, Event::Kind::anchor);
  if (!expect(!events.empty() && events.back().kind == Event::Kind::anchor,
              "a new edit begins on a fresh connection"))
    return;
  const auto before = server.disconnects();
  hub.shutdown();
  // The end_edit is best-effort: a frame read in the poll that sees the close
  // is discarded with its connection, and LayerD ends the session on the close.
  expect(server.wait_for_disconnect(1s, before + 1) && process_thread_count() == threads,
         "shutdown closes the private daemon's connection and joins the worker");
}

void editor_image_allowlist_is_exact() {
  layerc::test::expect(std::wstring_view(platform::layerc_editor_image_name) == L"layere.exe" &&
                           !platform::is_sibling_editor_process(GetCurrentProcessId()),
                       "LayerD trusts only layere.exe beside it, not another image there");
}

void hub_retry_visual_and_automation_replies() {
  using enum editor::DaemonCommandState;
  using layerc::test::expect;
  layerc::test::TempDirectory temporary("layerc-retry");
  const auto profile = make_committed_profile(temporary);
  if (!expect(profile.has_value(), "create a private retry profile")) return;
  std::atomic<unsigned> starts{}, signals{};
  for (const auto mode : {ReplyMode::acknowledge, ReplyMode::error}) {
    FakeLayerD server(mode);
    if (!expect(server.start(), "start the private retry fixture")) return;
    editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
    const bool accepts = mode == ReplyMode::acknowledge;
    const auto visual = hub.retry_visual();
    const auto automation = hub.retry_automation(profile->path, "test-automation");
    expect(visual.state == (accepts ? acknowledged : refused) &&
               visual.text == (accepts ? "visual runtime retry requested" : "test retry refused"),
           "visual retry preserves the correlated reply");
    expect(automation.state == (accepts ? acknowledged : refused) &&
               automation.text == (accepts ? "automation retry requested" : "test retry refused"),
           "automation retry preserves the correlated reply");
    const auto packets = server.retry_packets();
    expect(packets.size() == 2 && packets[0].type == core::LiveMessageType::retry_visual &&
               packets[1].type == core::LiveMessageType::retry_automation &&
               packets[1].profile_key == platform::canonical_profile_key(profile->path) &&
               packets[1].text == "test-automation" && server.handshakes() == 1,
           "retries share the authenticated pipe and send the canonical automation identity");
  }
  editor::DaemonHub absent(make_environment(private_pipe_name(), starts, signals));
  expect(absent.retry_visual().state == daemon_unavailable &&
             absent.retry_automation(profile->path, "test-automation").state ==
                 daemon_unavailable &&
             starts == 0 && signals == 0,
         "retry never launches or signals LayerD when its private pipe is absent");
}

void hub_attach_replies_and_older_layerd() {
  using enum editor::DaemonCommandState;
  using layerc::test::expect;
  layerc::test::TempDirectory temporary("layerc-attach");
  const auto profile = make_committed_profile(temporary);
  if (!expect(profile.has_value(), "create a private attach profile")) return;
  const editor::AttachTarget target{0xFFFF'FFFF'0000'0001ULL, 4242};
  std::atomic<unsigned> starts{}, signals{};
  for (const auto &[mode, state] :
       {std::pair{ReplyMode::acknowledge, acknowledged}, std::pair{ReplyMode::error, refused},
        std::pair{ReplyMode::predates_attach, unsupported}}) {
    FakeLayerD server(mode);
    if (!expect(server.start(), "start the private attach fixture")) return;
    editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
    const auto attached = hub.attach(profile->path, target);
    const auto detached = hub.attach(profile->path, std::nullopt);
    expect(attached.state == state && detached.state == state && !attached.text.empty(),
           "attach and detach report LayerD's answer");
    if (mode == ReplyMode::error)
      expect(attached.text == "test attach refused", "a refusal keeps LayerD's reason");
    const auto packets = server.attach_packets();
    expect(packets.size() == 2 && packets[0].type == core::LiveMessageType::attach_session &&
               packets[0].profile_key == platform::canonical_profile_key(profile->path) &&
               packets[0].target_window == target.window &&
               packets[0].target_process == target.pid &&
               packets[1].type == core::LiveMessageType::detach_session &&
               packets[1].profile_key == packets[0].profile_key,
           "the request names the canonical profile, the window and its process");
    expect(hub.status().running && server.handshakes() == 1 && server.disconnects() == 0,
           "every answer leaves the connection usable");
  }
  editor::DaemonHub absent(make_environment(private_pipe_name(), starts, signals));
  expect(absent.attach(profile->path, target).state == daemon_unavailable && starts == 0 &&
             signals == 0,
         "attach never launches or signals LayerD");
}

} // namespace layerc::test::daemon_link
