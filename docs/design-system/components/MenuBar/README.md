# MenuBar

A `background` strip with a 1 px `divider` line along its bottom: File, Edit, View, Tools, Help. A title under the pointer takes `button_hover`.

- **The menus:** File, Edit, View, Tools, Help, each command in one of them; Menus lists their contents and the context menus. Sentence case throughout.
- **Shortcuts** sit right-aligned in each item, in `secondary`.
- **What the keyboard acts on** also takes a 1 px `accent` outline, in every theme: the open menu's title, a title in keyboard mode, and the current item of an open menu, which the pointer and the arrow keys share. `button_hover` is 1.4:1 on `background`, too little to follow by keyboard; the outline is at least 3:1 on both fills in every preset. A check mark says that a setting is on, never that its row is current.
- **System and contrast themes:** hover draws an `accent` outline and keeps the fill unless System has an authored Hover.
- **Drop-down menus:** LayerE draws outlined flat boxes on both platforms. A check mark or radio dot keeps 8 px (`win-gap-dialog`) before the text, as a check box does. A menu with a check or radio item keeps that column in every row, checked or not, so no label moves when a setting changes; menus without one don't have it.
- **Titles** keep 8 px (`win-gap-dialog`) on each side of the text, room for the fill and the outline. They sit wider apart than on a native Win32 bar.
- **Reasons:** where a disabled command's button gives a reason, its menu item gives the same one in its accessible description. The menu also shows it at the right where the item has no shortcut there.
- **Text:** `text`, in the body style.

The consumer supplies the menu titles and their commands.

The preview is a static HTML rendition of these rules; the painters named above are the source of truth. The Screens pages show it in place.
