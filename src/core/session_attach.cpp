#include "layerc/core/session_attach.hpp"

#include "layerc/core/json.hpp"
#include "layerc/core/json_reader.hpp"
#include "layerc/core/utf8.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace layerc::core {

std::string_view attach_error_text(const AttachError error) noexcept {
  switch (error) {
  case AttachError::invalid_request:
    return "The attach request was not valid.";
  case AttachError::unavailable:
    return "LayerD cannot see windows in this session.";
  case AttachError::unknown_profile:
    return "LayerD has no saved profile at this path.";
  case AttachError::profile_disabled:
    return "The profile is disabled.";
  case AttachError::profile_global:
    return "A global profile runs in every window and cannot be attached to one.";
  case AttachError::window_not_found:
    return "The window was not found. It may have closed.";
  case AttachError::pid_mismatch:
    return "The window belongs to another program now.";
  case AttachError::own_window:
    return "A profile cannot be attached to LayerC's own windows.";
  case AttachError::window_unidentified:
    return "The window can't be identified in this session.";
  }
  return "The attach request failed.";
}

std::optional<AttachError> attach_profile_error(const GameProfile *const profile) noexcept {
  if (profile == nullptr) return AttachError::unknown_profile;
  if (!profile->enabled) return AttachError::profile_disabled;
  if (profile->game.global) return AttachError::profile_global;
  return std::nullopt;
}

void SessionAttachments::attach(std::string profile_key, std::string profile_id,
                                const AttachWindow target) {
  (void)detach(profile_key);
  entries_.push_back({std::move(profile_key), std::move(profile_id), target});
}

bool SessionAttachments::detach(const std::string_view profile_key) {
  return std::erase_if(entries_, [&](const SessionAttachment &entry) {
           return entry.profile_key == profile_key;
         }) != 0;
}

const AttachWindow *SessionAttachments::find(const std::string_view profile_key) const noexcept {
  const auto found = std::ranges::find(entries_, profile_key, &SessionAttachment::profile_key);
  return found == entries_.end() ? nullptr : &found->target;
}

void SessionAttachments::end_unrunnable(
    const std::function<const GameProfile *(std::string_view)> &profile,
    const std::function<bool(std::string_view)> &removed) {
  std::erase_if(entries_, [&](const SessionAttachment &entry) {
    const auto *current = profile(entry.profile_key);
    if (current == nullptr) return removed(entry.profile_key);
    return attach_profile_error(current).has_value() || current->id != entry.profile_id;
  });
}

void SessionAttachments::end_closed(const std::function<bool(const AttachWindow &)> &exists) {
  std::erase_if(entries_, [&](const SessionAttachment &entry) { return !exists(entry.target); });
}

bool attach_request_valid(const AttachRequest &request) noexcept {
  return !request.profile_key.empty() && request.profile_key.size() <= attach_profile_key_bytes &&
         is_valid_utf8(request.profile_key) &&
         (!request.target || (request.target->window != 0 && request.target->pid != 0));
}

std::string serialize_attach_request(const AttachRequest &request) {
  using json::Value;
  Value::Object object{{"attachVersion", Value(std::int64_t{attach_control_version})},
                       {"profileKey", Value(request.profile_key)}};
  if (request.target) {
    object.emplace("window", json::decimal_unsigned_value(request.target->window));
    object.emplace("pid", json::exact_unsigned_value(request.target->pid));
  }
  std::string output;
  json::append_value(output, Value(std::move(object)));
  return output;
}

std::optional<AttachRequest> parse_attach_request(const json::Value &value) {
  using json::Required;
  json::Reader fields;
  AttachRequest request;
  if (!fields.exact_fields(value, {"attachVersion", "profileKey", "window", "pid"}, "$") ||
      !fields.integer(value, "attachVersion", "$", attach_control_version,
                      attach_control_version) ||
      !fields.string(value, "profileKey", "$", request.profile_key))
    return std::nullopt;
  // A target needs both of its fields; neither of them detaches.
  if (value.find("window") != nullptr || value.find("pid") != nullptr) {
    const auto window =
        fields.unsigned_integer(value, "window", "$", std::numeric_limits<std::uint64_t>::max(),
                                Required::yes, 0, json::IntegerEncoding::decimal_string);
    const auto pid = fields.unsigned_integer(
        value, "pid", "$", std::numeric_limits<std::uint32_t>::max(), Required::yes);
    if (!window || !pid) return std::nullopt;
    request.target = AttachWindow{*window, static_cast<std::uint32_t>(*pid)};
  }
  if (!attach_request_valid(request)) return std::nullopt;
  return request;
}

} // namespace layerc::core
