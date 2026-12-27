#pragma once

#include "layerc/core/types.hpp"
#include "layerc/core/version.hpp"
#include "layerc/core/frame.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace layerc::core {

inline constexpr std::uint32_t live_protocol_version = 5;
[[nodiscard]] inline std::string package_identity(const std::string_view component) {
  std::string result;
  result.reserve(component.size() + 1U + product_version.size());
  result.append(component);
  result.push_back('/');
  result.append(product_version);
  return result;
}
// LayerD ends an edit session after this long without a message in it.
inline constexpr std::chrono::milliseconds live_edit_lease{1000};
inline constexpr std::chrono::milliseconds live_edit_lease_check{250};
inline constexpr std::string_view live_edit_session_inactive = "edit session is not active";
inline constexpr std::string_view live_release_proof_capability = "release-proof-v1";
// LayerD's acknowledgement text for an editor's Direct drag off request, sent
// with the request's session and revision once every bar is click-through.
inline constexpr std::string_view live_direct_drag_off_ack = "direct drag off";
// The answer to a message type the receiver does not know. A peer cannot echo
// such a request, so this error carries revision 0.
inline constexpr std::string_view live_unknown_message_type = "unknown live message type";
inline constexpr std::size_t max_live_message_bytes = 512U * 1024U;
inline constexpr std::size_t max_live_buffer_bytes = 8U * max_live_message_bytes;
using ProfileRevision = std::uint64_t;
using EditSessionId = std::uint64_t;

enum class RevisionDecision : std::uint8_t { accept, duplicate, stale };
[[nodiscard]] RevisionDecision revision_decision(ProfileRevision incoming, ProfileRevision current);

struct ProfileDelta {
  bool metadata_changed{};
  // Visual runtime or module set: running instances must be recreated.
  bool instance_shape_changed{};
  bool enablement_changed{};
  bool matcher_changed{};
  bool bindings_changed{};
  bool panels_changed{};
  bool cooldown_visuals_changed{};
  std::vector<std::string> added_cooldown_ids;
  std::vector<std::string> removed_cooldown_ids;
  std::vector<std::string> reset_cooldown_ids;

  [[nodiscard]] bool empty() const noexcept;
};

struct SessionReconcilePlan {
  bool recreate_instances{};
  bool rebuild_input_matcher{};
  bool rebuild_overlays{};
  std::vector<std::string> added_cooldown_ids;
  std::vector<std::string> removed_cooldown_ids;
  std::vector<std::string> reset_cooldown_ids;
  std::vector<std::string> preserved_cooldown_ids;
};

[[nodiscard]] ProfileDelta diff_profiles(const GameProfile &before, const GameProfile &after);
[[nodiscard]] SessionReconcilePlan plan_session_reconciliation(const GameProfile &before,
                                                               const GameProfile &after);

struct NormalizedAnchor {
  double x{0.5};
  double y{0.5};

  bool operator==(const NormalizedAnchor &) const = default;
};

struct PixelRect {
  long left{};
  long top{};
  long right{};
  long bottom{};

  bool operator==(const PixelRect &) const = default;
};

[[nodiscard]] NormalizedAnchor normalized_anchor_for_drag(long pointer_x, long pointer_y,
                                                          long grab_offset_x, long grab_offset_y,
                                                          const PixelRect &target);
[[nodiscard]] PixelRect overlay_rectangle(NormalizedAnchor anchor, const PixelRect &target,
                                          long width, long height);

enum class LiveMessageType : std::uint8_t {
  handshake,
  committed_profile,
  begin_edit,
  live_profile,
  select_panel,
  anchor_changed,
  set_direct_drag,
  end_edit,
  heartbeat,
  runtime_status,
  diagnostics_request,
  diagnostics_reply,
  retry_visual,
  automation_trace_subscribe,
  automation_trace_unsubscribe,
  automation_trace_event,
  retry_automation,
  // Session-only attach: runs a saved profile on one window (window and
  // process id together), or ends that. Never changes the profile.
  attach_session,
  detach_session,
  acknowledgement,
  error,
};

struct LiveMessage {
  LiveMessageType type{LiveMessageType::handshake};
  std::uint32_t protocol_version{live_protocol_version};
  ProfileRevision revision{};
  EditSessionId edit_session{};
  std::uint64_t target_window{};
  std::uint32_t target_process{};
  std::string profile_key{};
  std::string panel_id{};
  std::string profile_json{};
  std::string text{};
  double anchor_x{0.5};
  double anchor_y{0.5};
  bool direct_drag{};
  bool final{};
};

struct LiveProtocolError {
  std::string message;
};

using LiveMessageResult = std::variant<LiveMessage, LiveProtocolError>;
using LiveFrameResult = std::variant<std::vector<std::byte>, LiveProtocolError>;

// Profile-carrying messages require a bounded JSON object; invalid local
// documents throw std::invalid_argument. encode_live_frame returns the failure.
[[nodiscard]] std::string encode_live_message_json(const LiveMessage &message);
[[nodiscard]] LiveMessageResult decode_live_message_json(std::string_view source);
[[nodiscard]] LiveFrameResult encode_live_frame(const LiveMessage &message);

struct AutomationTraceEntry;
// How many leading entries fit when exported into base_message.text without
// the encoded message exceeding max_live_message_bytes.
[[nodiscard]] std::size_t live_trace_prefix_count(const LiveMessage &base_message,
                                                  std::span<const AutomationTraceEntry> entries);

class LiveFrameDecoder {
public:
  [[nodiscard]] std::vector<LiveMessageResult> push(std::span<const std::byte> bytes);
  // A disconnected editor can leave a frame-sized allocation behind. Release
  // it instead of retaining capacity in the always-on daemon.
  void clear() noexcept { decoder_.clear(); }
  [[nodiscard]] std::size_t buffered_bytes() const noexcept { return decoder_.buffered_bytes(); }
  [[nodiscard]] std::size_t reserved_bytes() const noexcept { return decoder_.reserved_bytes(); }

private:
  FrameDecoder decoder_{max_live_message_bytes, max_live_buffer_bytes};
};

} // namespace layerc::core
