// F01: the live-edit controller owns the daemon protocol lifecycle. A scripted
// transport, an injected clock and an injected target predicate keep every
// protocol rule testable without a daemon, a pipe or a real window.
#include "editor_live_edit_test_access.hpp"
#include "live_edit_session.hpp"
#include "test_support.hpp"

#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

namespace core = layerc::core;
namespace editor = layerc::editor;
using layerc::test::expect;

const HWND target = reinterpret_cast<HWND>(std::uintptr_t{0x51});
const HWND second_target = reinterpret_cast<HWND>(std::uintptr_t{0x52});

struct Fixture {
  editor::FakeLiveEditTransport *transport{};
  editor::LiveEditSession session;
  ULONGLONG now{1000};
  bool usable{true};

  Fixture() {
    auto owned = std::make_unique<editor::FakeLiveEditTransport>();
    transport = owned.get();
    session = editor::LiveEditSession(
        std::move(owned), [this] { return now; },
        [this](HWND) { return usable; });
  }

  void receive(const core::LiveMessage &message) {
    transport->inbox.push_back(message);
  }
  void receive(core::LiveMessageType type, std::string text = {},
               core::EditSessionId edit_session = 0,
               core::ProfileRevision revision = 0) {
    core::LiveMessage message;
    message.type = type;
    message.revision = revision;
    message.edit_session = edit_session;
    message.text = std::move(text);
    receive(message);
  }
  void queue_ack(std::string_view capabilities = "baseline,release-proof-v1,trace") {
    receive(core::LiveMessageType::acknowledgement,
            core::package_identity("LayerD") + ";" + std::string(capabilities));
  }
  void authenticate(std::string_view capabilities = "baseline,release-proof-v1,trace") {
    queue_ack(capabilities);
    (void)session.poll({});
  }
  core::EditSessionId begin_armed() {
    authenticate();
    expect(session.request_begin(target, {}, 2000) == editor::LiveEditBegin::started &&
               session.send_direct_drag(true),
           "the fixture begins an armed edit");
    return session.session_id();
  }
  [[nodiscard]] std::vector<core::LiveMessage>
  sent(const core::LiveMessageType type) const {
    return transport->sent_of(type);
  }
  [[nodiscard]] std::size_t sent_count() const { return transport->sent.size(); }
};

core::LiveMessage anchor(const core::ProfileRevision revision,
                         core::EditSessionId session, std::string panel,
                         const bool final = false) {
  core::LiveMessage message;
  message.type = core::LiveMessageType::anchor_changed;
  message.revision = revision;
  message.edit_session = session;
  message.panel_id = std::move(panel);
  message.anchor_x = 0.25;
  message.anchor_y = 0.75;
  message.final = final;
  return message;
}

void handshake_and_authentication() {
  Fixture fixture;
  const auto step = fixture.session.poll({});
  expect(fixture.sent(core::LiveMessageType::handshake).size() == 1 &&
             fixture.session.connected() && !fixture.session.authenticated() &&
             step.authenticating && !step.authenticated_now,
         "a connection change authenticates the package with one handshake");
  expect(!fixture.session.poll({}).authenticating,
         "the authenticating notice belongs to the handshake poll only");

  fixture.receive(core::LiveMessageType::acknowledgement, "other-package;1");
  auto rejected = fixture.session.poll({});
  expect(rejected.authentication_rejected && !fixture.session.authenticated() &&
             !rejected.authenticating,
         "an acknowledgement from another package is rejected, not accepted");
  expect(!fixture.session.poll({}).authenticating,
         "a rejected acknowledgement does not re-announce authentication");

  fixture.receive(core::LiveMessageType::acknowledgement,
                  core::package_identity("LayerD") + ";1");
  auto accepted = fixture.session.poll({});
  expect(accepted.authenticated_now && fixture.session.authenticated(),
         "the matching package acknowledgement authenticates the session");
  (void)rejected;
}

void pending_target_and_disconnect() {
  Fixture fixture;
  (void)fixture.session.poll({});
  expect(fixture.session.request_begin(
             target, {.profile_key = "key", .panel_id = "p", .profile_json = {}}, 2000) ==
             editor::LiveEditBegin::awaiting_daemon &&
             fixture.session.awaiting_target(),
         "an unauthenticated begin awaits the daemon instead of starting");

  fixture.transport->online = false;
  fixture.transport->changed = true;
  auto disconnected = fixture.session.poll({});
  expect(!disconnected.authenticating &&
             !disconnected.begin_ready &&
             fixture.sent(core::LiveMessageType::begin_edit).empty(),
         "a disconnect cannot begin the awaited session");
  expect(fixture.session.awaiting_target(),
         "a disconnect keeps the awaited target for its deadline");

  fixture.now += 2000;
  auto expired = fixture.session.poll({});
  expect(expired.pending_expired && !fixture.session.awaiting_target(),
         "the awaited target expires at its deadline");
  expect(!fixture.session.poll({}).pending_expired,
         "the expiry is reported once");

  fixture.transport->online = true;
  fixture.transport->changed = true;
  (void)fixture.session.poll({});
  expect(fixture.session.request_begin(
             second_target, {.profile_key = "key", .panel_id = "p", .profile_json = {}}, 2000) ==
             editor::LiveEditBegin::awaiting_daemon,
         "a later begin before authentication awaits the daemon again");
  fixture.receive(core::LiveMessageType::acknowledgement,
                  core::package_identity("LayerD") + ";1");
  auto ready = fixture.session.poll({});
  expect(ready.authenticated_now &&
             ready.begin_ready == std::optional<HWND>{second_target} &&
             !fixture.session.awaiting_target(),
         "authentication releases the awaited target as begin_ready");
}

void session_lifecycle_and_reconnect() {
  Fixture fixture;
  (void)fixture.session.poll({});
  fixture.authenticate();
  expect(fixture.session.request_begin(
             target, {.profile_key = "key", .panel_id = "p", .profile_json = {}}, 2000) ==
                 editor::LiveEditBegin::started &&
             fixture.session.editing() &&
             fixture.sent(core::LiveMessageType::begin_edit).size() == 1,
         "an authenticated begin starts the session and sends begin_edit");

  // A reconnect inside one poll interval leaves no session behind.
  fixture.transport->online = false;
  fixture.transport->changed = true;
  fixture.transport->online = true;
  auto reconnected = fixture.session.poll({});
  expect(reconnected.ended &&
             reconnected.ended->reason == editor::LiveEditEndReason::connection_lost &&
             !fixture.session.editing(),
         "a reconnect inside one poll interval ends the stale session");

  (void)fixture.session.poll({});
  fixture.authenticate();
  (void)fixture.session.request_begin(target, {}, 2000);
  fixture.transport->online = false;
  fixture.transport->changed = true;
  auto lost = fixture.session.poll({});
  expect(lost.ended && lost.ended->reason == editor::LiveEditEndReason::connection_lost &&
             !fixture.session.editing() && fixture.session.target() == nullptr,
         "an active-session disconnect reports connection_lost");

  fixture.transport->online = true;
  fixture.transport->changed = true;
  auto reauth = fixture.session.poll({});
  expect(!fixture.session.authenticated() && !reauth.ended,
         "a bare reconnect re-handshakes and starts unauthenticated");
}

void anchor_ordering() {
  Fixture fixture;
  (void)fixture.session.poll({});
  fixture.authenticate();
  (void)fixture.session.request_begin(target, {}, 2000);
  const auto session = fixture.session.session_id();

  fixture.receive(anchor(5, session, "p"));
  auto first = fixture.session.poll([&](std::string_view panel) {
    return panel == "p";
  });
  expect(first.anchors.size() == 1 && first.anchors[0].panel_id == "p" &&
             fixture.session.peer_revision() == 5,
         "an accepted anchor advances the peer revision");

  fixture.receive(anchor(5, session, "p"));
  auto stale = fixture.session.poll([&](std::string_view) { return true; });
  expect(stale.anchors.empty() && fixture.session.peer_revision() == 5,
         "a stale peer revision is ignored");

  fixture.receive(anchor(6, session, "unknown"));
  auto unknown = fixture.session.poll([&](std::string_view panel) {
    return panel == "p";
  });
  expect(unknown.anchors.empty() && fixture.session.peer_revision() == 5,
         "an unknown panel never advances the peer revision");

  fixture.receive(anchor(6, session, "p", true));
  auto accepted = fixture.session.poll([&](std::string_view) { return true; });
  expect(accepted.anchors.size() == 1 && accepted.anchors[0].final &&
             fixture.session.peer_revision() == 6,
         "the next accepted anchor advances the peer revision again");

  fixture.receive(anchor(7, session, "p", true));
  fixture.receive(anchor(8, session, "p"));
  auto both = fixture.session.poll([&](std::string_view) { return true; });
  expect(both.anchors.size() == 2 && both.anchors[0].final &&
             !both.anchors[1].final && fixture.session.peer_revision() == 8,
         "a final followed by a new drag in one poll keeps both, in order");
}

// An anchor that cannot be applied is dropped whole: it is not reported and
// its revision, however high, does not shut out the next valid one.
void unusable_anchors_are_dropped() {
  Fixture fixture;
  (void)fixture.session.poll({});
  fixture.authenticate();
  const auto known = [](std::string_view panel) { return panel == "p"; };
  const auto at = [](const core::ProfileRevision revision, const core::EditSessionId session,
                     const double x, const double y, std::string panel = "p") {
    auto message = anchor(revision, session, std::move(panel));
    message.anchor_x = x;
    message.anchor_y = y;
    return message;
  };

  fixture.receive(at(1, 0, 0.8, 0.2));
  expect(fixture.session.poll(known).anchors.empty() && fixture.session.peer_revision() == 0,
         "without an edit session no anchor is accepted, not even for session zero");

  (void)fixture.session.request_begin(target, {}, 2000);
  const auto session = fixture.session.session_id();
  fixture.receive(at(1, session, 0.8, 0.2));
  const auto first = fixture.session.poll(known);
  if (!expect(first.anchors.size() == 1 && first.anchors[0].x == 0.8 &&
                  first.anchors[0].y == 0.2 && fixture.session.peer_revision() == 1,
              "the session's own anchor is accepted"))
    return;

  constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
  constexpr double infinite = std::numeric_limits<double>::infinity();
  const std::vector<std::pair<std::string_view, core::LiveMessage>> unusable{
      {"a foreign session", at(2, session + 1, 0.5, 0.5)},
      {"session zero", at(2, 0, 0.5, 0.5)},
      {"a repeated revision", at(1, session, 0.5, 0.5)},
      {"a NaN x", at(100, session, not_a_number, 0.5)},
      {"a NaN y", at(100, session, 0.5, not_a_number)},
      {"an infinite x", at(100, session, -infinite, 0.5)},
      {"an infinite y", at(100, session, 0.5, infinite)},
      {"x below the target", at(100, session, -0.1, 0.5)},
      {"x beyond the target", at(100, session, 1.1, 0.5)},
      {"y below the target", at(100, session, 0.5, -0.1)},
      {"y beyond the target", at(100, session, 0.5, 1.1)},
      {"an unknown panel", at(100, session, 0.5, 0.5, "missing")}};
  for (const auto &[what, message] : unusable) {
    fixture.receive(message);
    const auto step = fixture.session.poll(known);
    expect(step.anchors.empty() && step.forwarded.empty() && !step.ended &&
               fixture.session.editing() && fixture.session.peer_revision() == 1,
           "an anchor with " + std::string(what) + " is dropped without a trace");
  }

  fixture.receive(at(2, session, 0.0, 1.0));
  const auto next = fixture.session.poll(known);
  expect(next.anchors.size() == 1 && next.anchors[0].x == 0.0 && next.anchors[0].y == 1.0 &&
             fixture.session.peer_revision() == 2,
         "the next valid lower revision is accepted, up to the target's edges");
}

// LayerD ends Direct drag itself after losing the pointer capture; the edit
// session continues and the end shares the anchor revision order.
void daemon_ends_direct_drag() {
  Fixture fixture;
  (void)fixture.session.poll({});
  fixture.authenticate();
  (void)fixture.session.request_begin(target, {}, 2000);
  const auto session = fixture.session.session_id();
  const auto direct_drag = [&](const core::ProfileRevision revision,
                               const core::EditSessionId id, const bool enabled) {
    core::LiveMessage message;
    message.type = core::LiveMessageType::set_direct_drag;
    message.revision = revision;
    message.edit_session = id;
    message.direct_drag = enabled;
    return message;
  };
  const auto any_panel = [](std::string_view) { return true; };

  fixture.receive(anchor(5, session, "p"));
  (void)fixture.session.poll(any_panel);
  fixture.receive(direct_drag(6, session, false));
  auto ended = fixture.session.poll(any_panel);
  expect(ended.direct_drag_ended && !ended.ended && ended.forwarded.empty() &&
             fixture.session.editing() && fixture.session.peer_revision() == 6,
         "LayerD ending Direct drag keeps the session and advances the peer revision");

  fixture.receive(direct_drag(6, session, false));
  fixture.receive(direct_drag(7, session + 1, false));
  fixture.receive(direct_drag(8, session, true));
  auto ignored = fixture.session.poll(any_panel);
  expect(!ignored.direct_drag_ended && fixture.session.peer_revision() == 6,
         "a stale, foreign or enabling Direct drag message is ignored");
}

// layer57 L57-01: Direct drag counts as off only once LayerD confirms the
// newest off request. A request that cannot be sent, or an off LayerD never
// confirms, stops the session so no heartbeat keeps LayerD's lease alive.
void direct_drag_off_needs_confirmation() {
  const auto any_panel = [](std::string_view) { return true; };
  const auto off_ack = [](const core::ProfileRevision revision,
                          const core::EditSessionId id) {
    core::LiveMessage message;
    message.type = core::LiveMessageType::acknowledgement;
    message.revision = revision;
    message.edit_session = id;
    message.text = std::string(core::live_direct_drag_off_ack);
    return message;
  };
  const auto started = [](Fixture &fixture) {
    (void)fixture.session.poll({});
    fixture.authenticate();
    (void)fixture.session.request_begin(target, {}, 2000);
    return fixture.session.session_id();
  };
  const auto last_toggle = [](const Fixture &fixture) {
    return fixture.sent(core::LiveMessageType::set_direct_drag).back().revision;
  };
  const auto heartbeats = [](const Fixture &fixture) {
    return fixture.sent(core::LiveMessageType::heartbeat).size();
  };
  {
    Fixture fixture;
    const auto id = started(fixture);
    expect(fixture.session.direct_drag_settled(), "a new session starts settled");
    expect(fixture.session.send_direct_drag(true) && !fixture.session.direct_drag_settled() &&
               !fixture.session.direct_drag_disarming(),
           "Direct drag on is not settled");
    expect(fixture.session.send_direct_drag(false) && fixture.session.direct_drag_disarming() &&
               !fixture.session.direct_drag_settled(),
           "an off request waits for LayerD's confirmation");
    const auto first_off = last_toggle(fixture);
    expect(fixture.session.send_direct_drag(true) && fixture.session.send_direct_drag(false),
           "Direct drag toggles again before the first answer");
    const auto newest_off = last_toggle(fixture);

    fixture.receive(off_ack(first_off, id));
    const auto older = fixture.session.poll(any_panel);
    expect(!older.direct_drag_off && !older.session_acknowledged && older.forwarded.empty() &&
               fixture.session.direct_drag_disarming(),
           "the answer to an older off does not confirm the newest one");
    fixture.receive(off_ack(newest_off, id + 1));
    const auto foreign = fixture.session.poll(any_panel);
    expect(!foreign.direct_drag_off && foreign.forwarded.size() == 1 &&
               fixture.session.direct_drag_disarming(),
           "another session's answer is forwarded, not taken as confirmation");
    fixture.receive(off_ack(newest_off, id));
    const auto confirmed = fixture.session.poll(any_panel);
    expect(confirmed.direct_drag_off && !confirmed.session_acknowledged && !confirmed.ended &&
               fixture.session.editing() && fixture.session.direct_drag_settled(),
           "LayerD's answer to the newest off settles Direct drag and keeps the session");

    expect(fixture.session.send_direct_drag(true), "Direct drag turns on again");
    core::LiveMessage lost;
    lost.type = core::LiveMessageType::set_direct_drag;
    lost.revision = fixture.session.peer_revision() + 1;
    lost.edit_session = id;
    lost.direct_drag = false;
    fixture.receive(lost);
    const auto ended = fixture.session.poll(any_panel);
    expect(ended.direct_drag_ended && fixture.session.direct_drag_settled(),
           "LayerD ending Direct drag itself settles it");

  }

  {
    Fixture fixture;
    (void)started(fixture);
    expect(fixture.session.send_direct_drag(true) && fixture.session.send_direct_drag(false),
           "Direct drag turns on, then off");
    fixture.now += editor::LiveEditSession::direct_drag_ack_ms - 1;
    const auto waiting = fixture.session.poll(any_panel);
    expect(!waiting.ended && fixture.session.editing() && fixture.session.direct_drag_disarming(),
           "the session waits the whole confirmation time");
    const auto ends = fixture.sent(core::LiveMessageType::end_edit).size();
    fixture.now += 1;
    const auto unconfirmed = fixture.session.poll(any_panel);
    expect(unconfirmed.ended &&
               unconfirmed.ended->reason == editor::LiveEditEndReason::direct_drag_unconfirmed &&
               !fixture.session.editing() &&
               fixture.sent(core::LiveMessageType::end_edit).size() == ends + 1,
           "an off LayerD never confirms stops the session and tells LayerD");
    const auto beats = heartbeats(fixture);
    fixture.now += 4 * editor::LiveEditSession::heartbeat_interval_ms;
    (void)fixture.session.poll(any_panel);
    expect(heartbeats(fixture) == beats && fixture.session.release_pending() &&
               !fixture.session.direct_drag_settled(),
           "no heartbeat follows an unconfirmed off, and Pick still needs proof");
  }

  for (const bool enabling : {true, false}) {
    Fixture fixture;
    (void)started(fixture);
    if (!enabling)
      expect(fixture.session.send_direct_drag(true), "Direct drag turns on before a lost off");
    fixture.transport->accept_send = false;
    expect(!fixture.session.send_direct_drag(enabling) && !fixture.session.editing() &&
               !fixture.session.direct_drag_disarming() && fixture.session.release_pending() &&
               !fixture.session.direct_drag_settled() && !fixture.session.authenticated() &&
               fixture.transport->resets == 1,
           "an unsent Direct drag request stops the session and resets for proof");
    fixture.transport->accept_send = true;
    const auto beats = heartbeats(fixture);
    fixture.now += 4 * editor::LiveEditSession::heartbeat_interval_ms;
    (void)fixture.session.poll(any_panel);
    expect(heartbeats(fixture) == beats, "no heartbeat follows the unsent request");
  }
}

void release_requires_matching_proof() {
  for (const auto proof : {core::LiveMessageType::end_edit, core::LiveMessageType::error}) {
    Fixture fixture;
    const auto id = fixture.begin_armed();
    expect(fixture.session.end(false) && fixture.session.release_pending() &&
               !fixture.session.direct_drag_settled(),
           "an armed explicit end needs proof even when notification was not requested");
    const auto ends = fixture.sent(core::LiveMessageType::end_edit);
    expect(ends.size() == 1 && ends.front().edit_session == id,
           "the release obligation overrides a silent end only for a possibly armed session");
    fixture.receive(core::LiveMessageType::end_edit, {}, id + 1);
    fixture.receive(core::LiveMessageType::error, "unknown panel id", id);
    (void)fixture.session.poll({});
    expect(fixture.session.release_pending() && !fixture.session.direct_drag_settled(),
           "a foreign id or other error text does not prove release");
    fixture.receive(proof, std::string(core::live_edit_session_inactive), id);
    (void)fixture.session.poll({});
    expect(!fixture.session.release_pending() && fixture.session.direct_drag_settled(),
           "a capable peer's end or exact inactive reply for the retired id proves release");
  }
  for (const bool retire_first : {false, true}) {
    Fixture incapable;
    incapable.authenticate("release-proof-v10");
    const auto id = incapable.begin_armed();
    if (retire_first) (void)incapable.session.end(true);
    incapable.receive(core::LiveMessageType::end_edit, {}, id);
    (void)incapable.session.poll({});
    expect(!incapable.session.editing() && incapable.session.release_pending() &&
               !incapable.session.direct_drag_settled(),
           "an end from a peer without the exact capability does not prove release");
  }
}

void superseded_session_keeps_its_release() {
  Fixture fixture;
  const auto a = fixture.begin_armed();
  const auto previous = fixture.sent_count();
  (void)fixture.session.request_begin(second_target, {}, 2000);
  const auto b = fixture.session.session_id();
  if (expect(fixture.sent_count() == previous + 2,
             "replacement sends both the end and the begin")) {
    const auto &sent = fixture.transport->sent;
    expect(sent[previous].type == core::LiveMessageType::end_edit &&
               sent[previous].edit_session == a &&
               sent[previous + 1].type == core::LiveMessageType::begin_edit &&
               sent[previous + 1].edit_session == b,
           "end_edit(A) precedes begin_edit(B)");
  }
  fixture.receive(core::LiveMessageType::error, "edit target or profile is invalid", b);
  const auto refused = fixture.session.poll({});
  expect(refused.ended && !fixture.session.editing() && fixture.session.release_pending(),
         "a refused replacement does not release the predecessor");
  fixture.receive(core::LiveMessageType::error, std::string(core::live_edit_session_inactive), b);
  (void)fixture.session.poll({});
  expect(fixture.session.release_pending(), "proof for B cannot release A");
  fixture.receive(core::LiveMessageType::end_edit, {}, a);
  (void)fixture.session.poll({});
  expect(fixture.session.direct_drag_settled(), "the matching proof releases A");
}

void release_needs_a_fresh_capable_connection() {
  Fixture fixture;
  const auto id = fixture.begin_armed();
  fixture.transport->changed = true;
  fixture.queue_ack("release-proof-v10");
  const auto change = fixture.session.poll({});
  expect(change.ended && change.ended->reason == editor::LiveEditEndReason::connection_lost &&
             change.authenticating && change.authenticated_now && !change.session_acknowledged &&
             fixture.session.release_pending() && !fixture.session.direct_drag_settled(),
         "a change retires the old edit before handling an incapable new ack in the same poll");
  expect(fixture.sent(core::LiveMessageType::end_edit).empty(),
         "connection change never sends the old id to the successor");
  fixture.receive(core::LiveMessageType::end_edit, {}, id);
  fixture.authenticate();
  expect(fixture.session.release_pending(), "frames on the already authenticated link do not prove reconnect");
  fixture.transport->changed = true;
  fixture.queue_ack();
  const auto fresh = fixture.session.poll({});
  expect(fresh.authenticated_now && !fixture.session.release_pending() && fixture.session.direct_drag_settled(),
         "a fresh capable acknowledgement proves release after reconnect");
}

void release_deadline_only_resets() {
  Fixture fixture;
  (void)fixture.begin_armed();
  (void)fixture.session.end(true);
  expect(fixture.session.next_due() == 2000, "the pending release schedules its 2000 ms deadline");
  fixture.now += 1999;
  (void)fixture.session.poll({});
  expect(fixture.transport->resets == 0 && fixture.session.next_due() == 1,
         "the connection is not reset before the deadline");
  ++fixture.now;
  (void)fixture.session.poll({});
  expect(fixture.transport->resets == 1 && !fixture.session.authenticated() &&
             fixture.session.release_pending() && !fixture.session.direct_drag_settled() &&
             fixture.session.next_due() == 100,
         "the deadline resets rather than settles and schedules disconnected polls at 100 ms");
  fixture.now += 1999;
  (void)fixture.session.poll({});
  expect(fixture.transport->resets == 1 && fixture.session.next_due() == 1,
         "the reset is not repeated inside the next interval");
  ++fixture.now;
  (void)fixture.session.poll({});
  expect(fixture.transport->resets == 2 && fixture.session.release_pending(),
         "a second full interval resets again while unproven");
  fixture.now += 10000;
  (void)fixture.session.poll({});
  expect(!fixture.session.direct_drag_settled(), "ten seconds of clock alone never settles release");
}

void failed_end_and_peer_exit() {
  Fixture fixture;
  bool exited{};
  fixture.transport->exit_probe = [&] { return exited; };
  (void)fixture.begin_armed();
  fixture.transport->accept_send = false;
  expect(fixture.session.end(true) && fixture.transport->resets == 1 &&
             fixture.session.release_pending() && !fixture.session.direct_drag_settled(),
         "a failed end send while armed resets and retains the release obligation");
  fixture.transport->exit_probe = {};
  (void)fixture.session.poll({});
  exited = true;
  expect(fixture.session.direct_drag_settled(), "the retained peer-exit probe proves release");
  (void)fixture.session.poll({});
  expect(!fixture.session.release_pending() && !fixture.session.next_due(),
         "process exit latches release and stops scheduling retries");
}

void internal_retirement_notifies_layerd() {
  for (const bool armed : {false, true}) {
    for (const bool error : {false, true}) {
      Fixture fixture;
      fixture.authenticate();
      (void)fixture.session.request_begin(target, {}, 2000);
      const auto id = fixture.session.session_id();
      if (armed) (void)fixture.session.send_direct_drag(true);
      if (error) {
        fixture.receive(core::LiveMessageType::error, "stale edit revision", id);
      } else {
        fixture.usable = false;
        fixture.now += editor::LiveEditSession::heartbeat_interval_ms;
      }
      const auto step = fixture.session.poll({});
      const auto ends = fixture.sent(core::LiveMessageType::end_edit);
      expect(step.ended && step.ended->reason == (error ? editor::LiveEditEndReason::daemon_error
                                                        : editor::LiveEditEndReason::target_closed) &&
                 ends.size() == 1 && ends.front().edit_session == id &&
                 fixture.session.release_pending() == armed,
             "an internal unproven retirement sends end_edit for armed and unarmed edits (R1/R7)");
    }
  }
  Fixture fixture;
  const auto id = fixture.begin_armed();
  fixture.receive(core::LiveMessageType::error, std::string(core::live_edit_session_inactive), id);
  const auto step = fixture.session.poll({});
  expect(step.ended && !fixture.session.editing() && fixture.session.direct_drag_settled() &&
             fixture.sent(core::LiveMessageType::end_edit).empty(),
         "a capable current session's exact inactive error proves release without another end");
}

void release_moves_between_session_objects() {
  for (const bool exit_proof : {false, true}) {
    bool exited{};
    Fixture source;
    Fixture destination;
    source.transport->exit_probe = [&] { return exited; };
    (void)source.begin_armed();
    (void)source.session.end(true);
    auto moved = source.session.take_release();
    if (!expect(moved && !source.session.release_pending() && !source.session.take_release(),
                "taking release moves the obligation out of the original session")) continue;
    destination.session.adopt_release(std::move(*moved));
    expect(destination.session.release_pending() && !destination.session.direct_drag_settled(),
           "the adopted obligation blocks Pick on the new session");
    if (exit_proof) exited = true;
    else destination.queue_ack();
    (void)destination.session.poll({});
    expect(!destination.session.release_pending() && destination.session.direct_drag_settled(),
           "an adopting session can settle on either fresh authentication or the retained probe");
  }
}

void session_ids_do_not_repeat_within_a_tick() {
  Fixture first;
  Fixture second;
  const auto a = first.begin_armed();
  const auto b = second.begin_armed();
  (void)first.session.request_begin(target, {}, 2000);
  const auto c = first.session.session_id();
  expect(a != 0 && b != 0 && c != 0 && a != b && b != c && a != c,
         "the same HWND gets distinct nonzero ids within and across sessions at one tick");
}

void end_and_pending_sends() {
  Fixture fixture;
  fixture.session.seed_revision(7);
  (void)fixture.session.poll({});
  fixture.authenticate();
  (void)fixture.session.request_begin(target, {}, 2000);
  const auto session = fixture.session.session_id();

  fixture.session.request_live_profile();
  auto due = fixture.session.poll({});
  expect(!due.live_profile_due,
         "a coalesced live profile is not due before its interval");
  fixture.now += editor::LiveEditSession::live_profile_interval_ms;
  due = fixture.session.poll({});
  expect(due.live_profile_due && !fixture.session.live_profile_pending(),
         "a coalesced live profile is reported once when due");

  expect(fixture.session.send_anchor("p", 0.5, 0.5, false),
         "the first drag anchor is sent");
  expect(!fixture.session.send_anchor("p", 0.6, 0.5, false),
         "a drag anchor inside one frame is throttled");
  expect(fixture.session.send_anchor("p", 0.6, 0.5, true),
         "a final anchor is never throttled");
  const auto anchors = fixture.sent(core::LiveMessageType::anchor_changed);
  expect(anchors.size() == 2 &&
             anchors.front().revision < anchors.back().revision &&
             anchors.back().final,
         "accepted anchors are stamped with increasing revisions");

  fixture.session.request_live_profile();
  const auto before_end = fixture.sent_count();
  expect(fixture.session.end(true) && !fixture.session.editing(),
         "ending an active session reports that it was active");
  expect(fixture.sent_count() == before_end + 1 &&
             fixture.sent(core::LiveMessageType::end_edit).size() == 1 &&
             fixture.sent(core::LiveMessageType::end_edit).front().edit_session ==
                 session,
         "end_edit is sent only for the notified, active session");
  fixture.now += editor::LiveEditSession::live_profile_interval_ms;
  auto after_end = fixture.session.poll({});
  expect(!after_end.live_profile_due && !fixture.session.live_profile_pending() &&
             !fixture.session.send_anchor("p", 0.7, 0.7, true) &&
             !fixture.session.send_live_profile("{}"),
         "an ended session never sends its pending profile or anchors again");

  fixture.authenticate();
  (void)fixture.session.request_begin(target, {}, 2000);
  const auto before_silent_end = fixture.sent_count();
  expect(fixture.session.end(false),
         "a silent end still retires the session");
  expect(fixture.sent_count() == before_silent_end,
         "end_edit is not sent when the caller does not notify the daemon");
}

void heartbeat_cadence_and_target_loss() {
  Fixture fixture;
  (void)fixture.session.poll({});
  fixture.authenticate();
  (void)fixture.session.request_begin(target, {}, 2000);
  auto step = fixture.session.poll({});
  expect(step.timer_interval && *step.timer_interval == 16 &&
             fixture.session.timer_interval() == 16,
         "an active session moves to the frame-rate poll cadence");
  expect(fixture.sent(core::LiveMessageType::heartbeat).empty(),
         "no heartbeat is sent before the interval elapses");
  fixture.now += editor::LiveEditSession::heartbeat_interval_ms - 1;
  (void)fixture.session.poll({});
  expect(fixture.sent(core::LiveMessageType::heartbeat).empty(),
         "a heartbeat inside the interval is skipped");
  fixture.now += 1;
  (void)fixture.session.poll({});
  expect(fixture.sent(core::LiveMessageType::heartbeat).size() == 1,
         "the heartbeat resumes at the 250 ms interval");

  fixture.usable = false;
  fixture.now += editor::LiveEditSession::heartbeat_interval_ms;
  auto closed = fixture.session.poll({});
  expect(closed.ended &&
             closed.ended->reason == editor::LiveEditEndReason::target_closed &&
             !fixture.session.editing(),
         "a target that fails the predicate ends the session as closed");

  fixture.transport->online = false;
  fixture.transport->changed = true;
  (void)fixture.session.poll({});
  expect(fixture.session.timer_interval() == 100,
         "an idle connection drops back to the reconnect cadence");
}

void committed_publish_and_forwarding() {
  Fixture fixture;
  (void)fixture.session.poll({});
  const auto start = fixture.session.revision();
  expect(!fixture.session.publish_committed("key", "{}") &&
             fixture.session.revision() == start + 1,
         "a commit while disconnected advances the revision without sending");

  fixture.authenticate();
  const auto before = fixture.session.revision();
  expect(fixture.session.publish_committed("key", "{}") &&
             fixture.session.revision() == before + 1 &&
             fixture.sent(core::LiveMessageType::committed_profile).size() == 1,
         "an authenticated commit is published with a new revision");

  fixture.receive(core::LiveMessageType::runtime_status, "status");
  fixture.receive(core::LiveMessageType::error, "unsolicited", 99);
  core::LiveMessage acknowledgement;
  acknowledgement.type = core::LiveMessageType::acknowledgement;
  acknowledgement.revision = fixture.session.revision();
  acknowledgement.text = "committed profile applied";
  fixture.receive(acknowledgement);
  const auto step = fixture.session.poll({});
  expect(step.forwarded.size() == 3 &&
              step.forwarded.front().type == core::LiveMessageType::runtime_status &&
              step.forwarded[1].type == core::LiveMessageType::error &&
              step.forwarded.back().type == core::LiveMessageType::acknowledgement &&
              step.forwarded.back().revision == acknowledgement.revision,
          "messages this session does not own, including acknowledgements, are forwarded in order");

  expect(!fixture.session.send_in_session({}) ,
         "no session-scoped send exists without an active session");
  (void)fixture.session.request_begin(target, {}, 2000);
  const auto session = fixture.session.session_id();
  expect(fixture.session.send_in_session(
             {.type = core::LiveMessageType::select_panel, .panel_id = "p"}) &&
             fixture.sent(core::LiveMessageType::select_panel).front().edit_session ==
                 session,
         "a session-scoped send is stamped with the session and revision");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(handshake_and_authentication),
                 LAYERC_TEST_CASE(pending_target_and_disconnect),
                 LAYERC_TEST_CASE(session_lifecycle_and_reconnect),
                 LAYERC_TEST_CASE(anchor_ordering),
                 LAYERC_TEST_CASE(unusable_anchors_are_dropped),
                 LAYERC_TEST_CASE(daemon_ends_direct_drag),
                 LAYERC_TEST_CASE(direct_drag_off_needs_confirmation),
                 LAYERC_TEST_CASE(release_requires_matching_proof),
                 LAYERC_TEST_CASE(superseded_session_keeps_its_release),
                 LAYERC_TEST_CASE(release_needs_a_fresh_capable_connection),
                 LAYERC_TEST_CASE(release_deadline_only_resets),
                 LAYERC_TEST_CASE(failed_end_and_peer_exit),
                 LAYERC_TEST_CASE(internal_retirement_notifies_layerd),
                 LAYERC_TEST_CASE(release_moves_between_session_objects),
                 LAYERC_TEST_CASE(session_ids_do_not_repeat_within_a_tick),
                 LAYERC_TEST_CASE(end_and_pending_sends),
                 LAYERC_TEST_CASE(heartbeat_cadence_and_target_loss),
                 LAYERC_TEST_CASE(committed_publish_and_forwarding))
