#pragma once

#include "editor_geometry.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace layerc::editor {
class EditorApp;

// Menu order is the table order: the bar, the context menus, the shortcut
// dispatch and the help all read this one list.
enum class EditorCommand {
  new_profile,
  duplicate,
  rename_profile,
  toggle_enabled,
  delete_profile,
  save,
  save_as,
  import_profiles,
  export_json,
  export_pack,
  open_folder,
  close,
  undo,
  redo,
  rename,
  add_cooldown,
  duplicate_cooldown,
  rename_cooldown,
  delete_cooldown,
  sound_cues,
  cooldown_groups,
  add_item,
  edit_item,
  automate_item,
  move_item_up,
  move_item_down,
  remove_item,
  split_bars,
  add_keyboard,
  add_mouse,
  capture_binding,
  capture_hid_binding,
  delete_binding,
  add_panel,
  delete_panel,
  panel_colors,
  position,
  profile_page,
  cooldown_page,
  binding_page,
  panel_page,
  visual_page,
  advanced_view,
  options,
  automation,
  tasks,
  diagnostics,
  shortcuts_help,
  about,
  count
};

enum class EditorMenuContext { profiles, cooldowns, bindings, panels, panel_items };

inline constexpr unsigned context_bit(const EditorMenuContext context) noexcept {
  return 1U << static_cast<unsigned>(context);
}

// Both popup tracking and confirmation pump events. A non-final remote
// anchor can change the selected row without changing the edit generation.
struct EditorRowTarget {
  EditorMenuContext context;
  std::filesystem::path path;
  std::uint64_t generation;
  std::string id;

  [[nodiscard]] static std::optional<EditorRowTarget> selected(const EditorApp &app,
                                                               EditorMenuContext context);
  [[nodiscard]] bool current(const EditorApp &app) const;
  bool operator==(const EditorRowTarget &) const = default;
};

[[nodiscard]] constexpr const char *cooldown_removal_reason(std::size_t count) {
  return count <= 1 ? "A profile needs at least one cooldown." : "";
}

inline constexpr const char *new_profile_status =
    "New unsaved profile. Enter an executable name or path.";

inline constexpr const char *profile_loaded_status =
    "Profile loaded. Changes autosave; new profiles need Save once.";

struct EditorCommandSpec {
  EditorCommand command;
  const char *menu_path;    // nullptr when not in the menu bar
  const char *label;        // menu/help label with '&' mnemonics
  int shortcut;             // 0 = none
  int alternate_shortcut;   // e.g. Ctrl+Y for redo; 0 = none; listed in help
  int menu_flags;           // FL_MENU_DIVIDER etc.
  unsigned contexts;        // bitmask of EditorMenuContext rows offering it
  unsigned target_contexts; // contexts where it needs a right-clicked row
  bool (*enabled)(const EditorApp &);
  void (*run)(EditorApp &);
};

struct EditorListShortcut {
  int shortcut;
  const char *keys;
  const char *label;
  unsigned contexts;
  std::optional<EditorCommand> command;
};

[[nodiscard]] std::span<const EditorListShortcut> editor_list_shortcuts();
[[nodiscard]] std::span<const EditorCommandSpec> editor_command_specs();
[[nodiscard]] const EditorCommandSpec &command_spec(EditorCommand command);
[[nodiscard]] bool command_enabled(const EditorApp &app, EditorCommand command);
// Runs the command when it is enabled; a disabled command is a no-op.
void run_command(EditorApp &app, EditorCommand command);
enum class ShortcutGroup { sections, zoom, list, field_or_preview };

struct ShortcutHelpRow {
  ShortcutGroup group;
  std::string keys, action;
};

[[nodiscard]] std::vector<ShortcutHelpRow> shortcut_help();

// Declares the table rows, whose lambdas need EditorApp's private state.
struct EditorCommandRegistry;

} // namespace layerc::editor
