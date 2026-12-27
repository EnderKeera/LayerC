# ShortcutsDialog

Help > Keyboard shortcuts (F1): a message Dialog with a primary OK.

- **Groups**, each under a semibold heading: Sections, Text size, In a list, In a field or the preview. They sit in two columns side by side, without scrolling at standard size. Shortcuts the menu bar shows, menu navigation and universal form keys are left out; a menu command's second key (Ctrl+Y for Redo) is listed.
- **One shortcut per row:** the keys in one column as wide as its longest entry, the action in `text` beside them.
- **Key chips:** each key in a square chip, `panel` fill inside a 1 px `border`, 20 px tall with 6 px side padding, body text; "+" and "/" between chips in `secondary`.
- A `subtext` line under the list for input that isn't a key: "The mouse wheel steps a focused number like Up and Down."
- **Source:** both FLTK editors use `shortcut_help` in `editor_commands.cpp`.
- **Keyboard and screen readers:** the arrow keys, Page Up / Page Down and Home / End scroll the read-only reference. Each row reads as one item, "Ctrl+Shift+S, Save as..."; chips are drawn, not separate controls.

The consumer supplies the command table.
