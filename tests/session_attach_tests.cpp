// The session-only attach rules, wire formats and report that both daemons share.
#include "layerc/core/json.hpp"
#include "layerc/core/live_edit.hpp"
#include "layerc/core/session_attach.hpp"
#include "layerc/runtime/diagnostics.hpp"

#include "test_support.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>

namespace {

using namespace layerc::core;
using layerc::test::expect;

GameProfile window_profile(const std::string &id) {
  GameProfile profile;
  profile.id = id;
  profile.game.executable_name = "game.exe";
  return profile;
}

std::optional<AttachRequest> parse(const std::string_view text) {
  const auto parsed = json::parse(text);
  const auto *value = std::get_if<json::Value>(&parsed);
  return value == nullptr ? std::nullopt : parse_attach_request(*value);
}

void profile_refusals_name_their_reason() {
  auto profile = window_profile("game");
  expect(!attach_profile_error(&profile), "an enabled window profile can be attached");
  profile.enabled = false;
  expect(attach_profile_error(&profile) == AttachError::profile_disabled,
         "a disabled profile is refused");
  profile.enabled = true;
  profile.game.global = true;
  expect(attach_profile_error(&profile) == AttachError::profile_global,
         "a global profile is refused");
  expect(attach_profile_error(nullptr) == AttachError::unknown_profile,
         "a profile that is not stored is refused");

  std::set<std::string_view> texts;
  std::set<std::string_view> names;
  for (const auto &entry : attach_error_wire) {
    texts.insert(attach_error_text(entry.value));
    names.insert(entry.name);
  }
  expect(texts.size() == attach_error_wire.size() && names.size() == attach_error_wire.size() &&
             !texts.contains("") && !names.contains(""),
         "every refusal has its own code and its own sentence");
}

void one_window_for_each_profile() {
  SessionAttachments attachments;
  attachments.attach("a", "id-a", {1, 10});
  attachments.attach("b", "id-b", {1, 10});
  attachments.attach("a", "id-a", {2, 20});
  const auto *first = attachments.find("a");
  const auto *second = attachments.find("b");
  expect(attachments.all().size() == 2 && first != nullptr && *first == AttachWindow{2, 20} &&
             second != nullptr && *second == AttachWindow{1, 10},
         "attaching again replaces the window of that profile only");
  expect(attachments.detach("a") && !attachments.detach("a") && attachments.find("a") == nullptr &&
             attachments.find("b") != nullptr,
         "detach ends one profile's attachment once");
}

void attachments_end_with_their_profile() {
  const auto survives = [](const std::optional<GameProfile> &stored, const bool removed = true) {
    SessionAttachments attachments;
    attachments.attach("game", "id", {1, 10});
    attachments.end_unrunnable(
        [&](const std::string_view key) -> const GameProfile * {
          return key == "game" && stored ? &*stored : nullptr;
        },
        [&](const std::string_view key) { return key == "game" && removed; });
    return !attachments.empty();
  };
  auto stored = window_profile("id");
  expect(survives(stored), "a reload keeps the attachment");
  stored.name = "Renamed";
  stored.game.executable_name = "other.exe";
  expect(survives(stored), "a save keeps it, even when the matcher changes");
  auto changed = stored;
  changed.enabled = false;
  expect(!survives(changed), "disabling the profile ends it");
  changed = stored;
  changed.game.global = true;
  expect(!survives(changed), "making the profile global ends it");
  changed = stored;
  changed.id = "another";
  expect(!survives(changed), "another profile at the same path does not inherit it");
  expect(!survives(std::nullopt), "removing the profile ends it");
  expect(survives(std::nullopt, false), "a profile that could not be read keeps it");
  expect(!survives(changed, false), "a loaded profile is judged by what it says");
}

void attachments_end_with_their_window() {
  SessionAttachments attachments;
  attachments.attach("a", "a", {1, 10});
  attachments.attach("b", "b", {2, 10});
  attachments.end_closed([](const AttachWindow &) { return true; });
  expect(attachments.all().size() == 2, "open windows keep their attachments");
  attachments.end_closed([](const AttachWindow &target) { return target.window != 1; });
  expect(attachments.find("a") == nullptr && attachments.find("b") != nullptr,
         "only the closed window's attachment ends");
}

void control_payload_round_trips() {
  constexpr auto max_window = std::numeric_limits<std::uint64_t>::max();
  constexpr auto max_pid = std::numeric_limits<std::uint32_t>::max();
  const AttachRequest attach{"/profiles/\"game\".json", AttachWindow{max_window, max_pid}};
  const AttachRequest detach{"/profiles/game.json", std::nullopt};
  expect(parse(serialize_attach_request(attach)) == attach,
         "attach keeps full-width window and process ids");
  expect(parse(serialize_attach_request(detach)) == detach, "detach carries no window");
  for (const std::string_view invalid : {
           R"({})",
           R"([])",
           R"({"attachVersion":2,"profileKey":"a"})",
           R"({"attachVersion":1})",
           R"({"attachVersion":1,"profileKey":""})",
           R"({"attachVersion":1,"profileKey":"a","extra":1})",
           R"({"attachVersion":1,"profileKey":"a","window":"1"})",
           R"({"attachVersion":1,"profileKey":"a","pid":1})",
           R"({"attachVersion":1,"profileKey":"a","window":"0","pid":1})",
           R"({"attachVersion":1,"profileKey":"a","window":"1","pid":0})",
           R"({"attachVersion":1,"profileKey":"a","window":1,"pid":1})",
           R"({"attachVersion":1,"profileKey":"a","window":"1","pid":4294967296})",
       })
    expect(!parse(invalid), "a malformed attach payload is refused: " + std::string(invalid));
  expect(!attach_request_valid({std::string(attach_profile_key_bytes + 1, 'k'), std::nullopt}),
         "profile keys are bounded");
}

void live_messages_round_trip() {
  const LiveMessage attach{.type = LiveMessageType::attach_session,
                           .revision = 7,
                           .target_window = std::numeric_limits<std::uint64_t>::max(),
                           .target_process = std::numeric_limits<std::uint32_t>::max(),
                           .profile_key = "game.json"};
  const auto decoded = decode_live_message_json(encode_live_message_json(attach));
  const auto *received = std::get_if<LiveMessage>(&decoded);
  expect(received != nullptr && received->type == attach.type && received->revision == 7 &&
             received->target_window == attach.target_window &&
             received->target_process == attach.target_process &&
             received->profile_key == attach.profile_key,
         "attach carries the profile, window and process");
  const LiveMessage detach{
      .type = LiveMessageType::detach_session, .revision = 8, .profile_key = "game.json"};
  const auto wire = encode_live_message_json(detach);
  const auto ended = decode_live_message_json(wire);
  const auto *message = std::get_if<LiveMessage>(&ended);
  expect(message != nullptr && message->type == detach.type &&
             message->profile_key == detach.profile_key &&
             wire.find("targetWindow") == std::string::npos,
         "detach names only the profile");

  const auto unknown =
      decode_live_message_json(R"({"protocolVersion":5,"type":"fromTheFuture","revision":"9"})");
  const auto *error = std::get_if<LiveProtocolError>(&unknown);
  static_assert(live_protocol_version == 5);
  expect(error != nullptr && error->message == live_unknown_message_type,
         "a type this build does not know is one readable error");
}

void report_is_optional() {
  using namespace layerc::runtime;
  RuntimeDiagnostics diagnostics;
  const auto plain = serialize_runtime_diagnostics_json(diagnostics);
  const auto old_report = parse_runtime_diagnostics_json(plain);
  const auto *without = std::get_if<RuntimeDiagnostics>(&old_report);
  expect(plain.find("attachments") == std::string::npos && without != nullptr &&
             without->attachments.empty(),
         "a report without attachments has the bytes older builds read and write");
  diagnostics.attachments.push_back({.profile_id = "game",
                                     .source_key = "game.json",
                                     .window = std::numeric_limits<std::uint64_t>::max(),
                                     .pid = 42});
  const auto parsed =
      parse_runtime_diagnostics_json(serialize_runtime_diagnostics_json(diagnostics));
  const auto *value = std::get_if<RuntimeDiagnostics>(&parsed);
  expect(value != nullptr && *value == diagnostics, "attachment rows round-trip");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(profile_refusals_name_their_reason),
                 LAYERC_TEST_CASE(one_window_for_each_profile),
                 LAYERC_TEST_CASE(attachments_end_with_their_profile),
                 LAYERC_TEST_CASE(attachments_end_with_their_window),
                 LAYERC_TEST_CASE(control_payload_round_trips),
                 LAYERC_TEST_CASE(live_messages_round_trip), LAYERC_TEST_CASE(report_is_optional))
