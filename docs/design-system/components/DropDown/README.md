# DropDown

A drop-down list painted like an Edit: square, `input` fill, 1 px `border` outline, text inset 8 px, with a chevron centered in a `win-chevron-zone` (26 px) zone at its right.

- **Height:** scaled `win-combo-height` (23 px at a 12 px body), not `win-control-height`.
- **Win32 hover and open:** `row_hover` fill.
- **Win32 focused or open:** a 2 px `accent` ring (`focus-width`) in place of the 1 px outline, as on an [Edit](../../../DesignSystem.md#edit).
- **Disabled:** the window's fill (`background`), `divider` outline, `disabled` text and chevron.
- **The list itself** keeps the dark theme.
- **FLTK:** hover and an open list tint the field `row_hover`; focus and an open list draw the same ring. In System and [contrast themes](../../../DesignSystem.md#contrast-themes), the fill stays and hover uses an `accent` outline.

The consumer supplies the options, the current value, a label and the enabled state. Painted by `paint_flat_combo` (Win32 editor) and `kit::paint_dropdown` (FLTK on Windows and Linux; [`painters.hpp`](../../../../src/editor/fltk/kit/painters.hpp)).

The preview is a static HTML rendition of these rules; the painters named above are the source of truth. The Screens pages show it in place.
