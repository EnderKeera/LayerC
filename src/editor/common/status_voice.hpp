#pragma once

#include "status_kind.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace layerc::editor {

// How a status line message reaches a screen reader. `announced` is the
// outcome of an explicit action or a failure. `changed` is a failure that
// repeats while its cause stays, such as autosave after every edit: it is
// spoken once, then again only after a success or a different announcement.
// `silent` follows every edit or reports background progress.
enum class StatusVoice : std::uint8_t { announced, changed, silent };

// Decides which status messages are spoken (DesignSystem.md, Screen readers).
// It follows the current failure rather than the last words: a success ends the
// failure even when that success is silent, so its next occurrence is news.
class StatusAnnouncer final {
public:
  // Whether `text` is spoken now. Call once for each message.
  [[nodiscard]] bool announces(const StatusKind kind, const std::string_view text,
                               const StatusVoice voice) {
    if (kind == StatusKind::success) recovered();
    if (text.empty() || voice == StatusVoice::silent) return false;
    if (voice == StatusVoice::changed && text == current_) return false;
    if (kind != StatusKind::success) current_ = text;
    return true;
  }
  // The cause went without a message of its own.
  void recovered() noexcept { current_.clear(); }

private:
  std::string current_;
};

} // namespace layerc::editor
