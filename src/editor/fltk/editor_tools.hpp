#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

class Fl_Window;

namespace layerc::editor {

// The four bar colours the panel-colours dialog edits.
struct PanelColorValues {
  std::array<std::uint32_t, 4> values{};
};

// Modal panel colours (#RRGGBB fields plus a chooser per colour); nullopt when
// the user cancels.
[[nodiscard]] std::optional<PanelColorValues> edit_panel_colors(Fl_Window &owner,
                                                                const PanelColorValues &current,
                                                                std::string location,
                                                                bool show_text);

// The Options dialog body, owned here so the command table stays data-only.

} // namespace layerc::editor
