#pragma once

#include "layerc/core/enum_wire.hpp"
#include "layerc/core/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace layerc::core {
namespace json {
class Value;
}

// Session-only attach: LayerD runs a saved profile on one chosen window
// instead of the windows its matcher finds. The rules both daemons share live
// here. Nothing here is ever written to a profile, sidecar or state file.

// Both must hold for the same window, so a reused window id never inherits an
// attachment.
struct AttachWindow {
  std::uint64_t window{};
  std::uint32_t pid{};

  bool operator==(const AttachWindow &) const = default;
};

enum class AttachError : std::uint8_t {
  invalid_request,
  unavailable,
  unknown_profile,
  profile_disabled,
  profile_global,
  window_not_found,
  pid_mismatch,
  own_window,
  window_unidentified,
};
inline constexpr std::array attach_error_wire{
    EnumWireEntry{AttachError::invalid_request, "invalid-request"},
    EnumWireEntry{AttachError::unavailable, "unavailable"},
    EnumWireEntry{AttachError::unknown_profile, "unknown-profile"},
    EnumWireEntry{AttachError::profile_disabled, "profile-disabled"},
    EnumWireEntry{AttachError::profile_global, "profile-global"},
    EnumWireEntry{AttachError::window_not_found, "window-not-found"},
    EnumWireEntry{AttachError::pid_mismatch, "pid-mismatch"},
    EnumWireEntry{AttachError::own_window, "own-window"},
    EnumWireEntry{AttachError::window_unidentified, "window-unidentified"},
};
// The reason as a person reads it.
[[nodiscard]] std::string_view attach_error_text(AttachError error) noexcept;
inline constexpr std::string_view attached_text = "Attached for this session.";
inline constexpr std::string_view detached_text = "Detached.";

// Why LayerD cannot attach this profile; null means that it has no such
// profile. Empty when it can.
[[nodiscard]] std::optional<AttachError> attach_profile_error(const GameProfile *profile) noexcept;

struct SessionAttachment {
  std::string profile_key;
  std::string profile_id;
  AttachWindow target;

  bool operator==(const SessionAttachment &) const = default;
};

// At most one window for each profile key.
class SessionAttachments {
public:
  // Replaces the window that the profile was attached to.
  void attach(std::string profile_key, std::string profile_id, AttachWindow target);
  // False when the profile was not attached.
  bool detach(std::string_view profile_key);
  [[nodiscard]] const AttachWindow *find(std::string_view profile_key) const noexcept;
  [[nodiscard]] std::span<const SessionAttachment> all() const noexcept { return entries_; }
  [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

  // After a profile load: ends the attachment of every profile that was replaced
  // by one with another id, disabled or made global. `profile` is null for one
  // that is not loaded; its attachment ends only when `removed` says that the
  // store was read and no longer has it. Otherwise it waits for the profile.
  void
  end_unrunnable(const std::function<const GameProfile *(std::string_view profile_key)> &profile,
                 const std::function<bool(std::string_view profile_key)> &removed);
  // Ends the attachment of every window that is known to be closed or to
  // belong to another process now. Minimized, hidden and unreadable windows
  // still exist.
  void end_closed(const std::function<bool(const AttachWindow &)> &exists);

private:
  std::vector<SessionAttachment> entries_;
};

// The versioned payload of the Linux control command. The Windows live pipe
// carries the same values as message fields.
inline constexpr std::uint32_t attach_control_version = 1;
inline constexpr std::size_t attach_profile_key_bytes = 16U * 1024U;
struct AttachRequest {
  std::string profile_key;
  // Empty detaches the profile.
  std::optional<AttachWindow> target;

  bool operator==(const AttachRequest &) const = default;
};
[[nodiscard]] bool attach_request_valid(const AttachRequest &request) noexcept;
[[nodiscard]] std::string serialize_attach_request(const AttachRequest &request);
[[nodiscard]] std::optional<AttachRequest> parse_attach_request(const json::Value &value);

} // namespace layerc::core
