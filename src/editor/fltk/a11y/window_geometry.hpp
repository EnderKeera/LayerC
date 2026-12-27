#pragma once

#include <optional>
#include <utility>

class Fl_Window;

namespace layerc::editor::a11y {

// Frontend-private toolkit glue, not the toolkit-free platform-services API.
// The client origin is in physical screen pixels. A mapped surface may
// support only client coordinates; distinguish that from an unmapped window.
[[nodiscard]] bool window_is_local_only(Fl_Window &window);
// Whether the window system's own keyboard focus is in this window. False where
// the platform never needs to ask.
[[nodiscard]] bool window_has_system_focus(Fl_Window &window);
[[nodiscard]] std::optional<std::pair<int, int>>
window_screen_origin(Fl_Window &window);

} // namespace layerc::editor::a11y
