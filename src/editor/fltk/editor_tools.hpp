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
[[nodiscard]] std::optional<PanelColorValues>
edit_panel_colors(Fl_Window &owner, const PanelColorValues &current,
                  std::string location, bool show_text);

// The Options dialog body, owned here so the command table stays data-only.
[[nodiscard]] const char *options_text();

// Where the panel-colours dialog places its #RRGGBB inputs and choosers: the
// widest "<Name> #RRGGBB" label, both columns and the resulting window width.
struct PanelColorsLayout {
  int label_width{};
  int input_x{};
  int button_x{};
  int button_width{};
  int window_width{};
};

// Measures with the inputs' default label font and size (FL_HELVETICA /
// FL_NORMAL_SIZE).
[[nodiscard]] PanelColorsLayout panel_colors_layout();

} // namespace layerc::editor
