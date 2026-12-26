# ShortcutsDialog

Help > Keyboard shortcuts (F1): a message Dialog with a primary OK.

- **Groups**, each under a semibold heading: Menus first, since they lead to every command, then in menu order File, Edit, In a list, In a field or the preview, View, tools and help.
- **One shortcut per row:** the keys in one column as wide as its longest entry, the action in `text` beside them. "Ctrl+S / Ctrl+Shift+S" becomes two rows.
- **Key chips:** each key in a square chip, `panel` fill inside a 1 px `border`, 20 px tall with 6 px side padding, body text; "+" and "/" between chips in `secondary`.
- A `subtext` line under the list for input that isn't a key: "The mouse wheel steps a focused number like Up and Down."
- **Source:** both FLTK editors use `shortcut_help` in `editor_commands.cpp`. Menu commands are grouped by their home menu.
- **Keyboard and screen readers:** the arrow keys, Page Up / Page Down and Home / End scroll the read-only reference. Each row reads as one item, "Ctrl+Shift+S, Save as..."; chips are drawn, not separate controls.

The consumer supplies the command table.
