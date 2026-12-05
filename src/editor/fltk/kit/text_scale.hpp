#pragma once

#include "editor_text_scale.hpp"
#include "status_kind.hpp"

#include <functional>
#include <optional>
#include <string>

namespace layerc::editor {

// Implemented by the platform settings store; never changes the live scale.
[[nodiscard]] bool save_platform_text_scale(int percent);

namespace kit {

void multiply_screen_scales(float ratio);
void apply_text_scale(int percent);

// A modal settings transaction owns text size, including while showing alerts.
class TextScaleShortcutPause final {
public:
  TextScaleShortcutPause();
  ~TextScaleShortcutPause();
  TextScaleShortcutPause(const TextScaleShortcutPause &) = delete;
  TextScaleShortcutPause &operator=(const TextScaleShortcutPause &) = delete;
};

// One owner for the editor event loop. Only unhandled shortcuts delivered to
// this FLTK process are considered; a popup grab retains its keyboard input.
class TextScaleShortcuts final {
public:
  using Reporter = std::function<void(StatusKind, std::string)>;
  explicit TextScaleShortcuts(Reporter report);
  TextScaleShortcuts(Reporter report, std::optional<int> saved);
  ~TextScaleShortcuts();
  TextScaleShortcuts(const TextScaleShortcuts &) = delete;
  TextScaleShortcuts &operator=(const TextScaleShortcuts &) = delete;

private:
  Reporter report_;
};

} // namespace kit
} // namespace layerc::editor
