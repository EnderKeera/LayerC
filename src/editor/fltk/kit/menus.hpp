#pragma once

#include "editor_geometry.hpp"

#include <FL/Enumerations.H>
#include <cstdint>

class Fl_Window;

namespace layerc::editor {
enum class EditorRole : std::uint8_t;

namespace kit {

struct MenuInk {
  std::uint32_t fill, text, hover_fill, disabled, border, divider, secondary, accent;
  bool state_outline;
};

struct MenuLabel {
  const char *text;
  Fl_Font font;
  Fl_Fontsize size;
  const Fl_Window *window{};
};

enum class MenuMark { none, check, radio };
// `hover`: a title under the pointer. `current`: what the keyboard acts on, which
// is an open menu's title and row, or a title in menu-bar keyboard mode.
enum class MenuHighlight { none, hover, current };

struct MenuRow {
  const char *shortcut{};
  MenuMark mark{};
  bool enabled{true}, highlighted{}, submenu{}, mark_slot{};
  const char *reason{}; // Disabled-only trailing reason; never shortcut-styled.
};

[[nodiscard]] MenuInk menu_ink(EditorRole role);
[[nodiscard]] int menu_item_pitch(int label_height) noexcept;
[[nodiscard]] int menu_title_width(MenuLabel label);
[[nodiscard]] int menu_row_width(MenuLabel label, const MenuRow &row, int &label_height);

void paint_menu_strip(const EditorBounds &box, const MenuInk &ink);
void paint_menu_title(const EditorBounds &box, const MenuInk &ink, MenuLabel label, bool enabled,
                      MenuHighlight highlight);
void paint_menu_frame(const EditorBounds &box, const MenuInk &ink);
void paint_menu_row(const EditorBounds &box, const MenuInk &ink, MenuLabel label,
                    const MenuRow &row);
void paint_menu_divider(const EditorBounds &box, const MenuInk &ink);

} // namespace kit
} // namespace layerc::editor
