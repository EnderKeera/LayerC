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

// The desktop's text size over the forms' own, and the editor's text size
// choice. Both zoom every screen over its own scale.
void set_desktop_text_scale(float ratio);
void apply_text_scale(int percent);
// Both together: how much larger than its screen's own scale the editor draws.
[[nodiscard]] float text_zoom() noexcept;
// Zooms one screen again after FLTK put its own scale back.
void zoom_reset_screen(int screen);

// Keep View zoom shortcuts inactive while Options or its alerts are modal.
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
