#pragma once

#include <cstdint>
#include <string_view>

namespace layerc::editor {

// How a status line message reaches a screen reader. `announced` is the
// outcome of an explicit action or a failure. `changed` is a failure that
// repeats while its cause stays, such as autosave after every edit: it is
// spoken once, then again only after a different announcement. `silent`
// follows every edit or reports background progress.
enum class StatusVoice : std::uint8_t { announced, changed, silent };

// Whether `text` is spoken, given the last message that was (DesignSystem.md,
// Screen readers).
[[nodiscard]] inline bool
status_is_announced(const std::string_view last_announced,
                    const std::string_view text,
                    const StatusVoice voice) noexcept {
  if (text.empty() || voice == StatusVoice::silent) return false;
  return voice == StatusVoice::announced || text != last_announced;
}

} // namespace layerc::editor
