# DropDown

A drop-down list painted like an Edit: square, `input` fill, 1 px `border` outline, text inset 8 px, with a chevron centered in a `win-chevron-zone` (26 px) zone at its right.

- **Height:** scaled `win-combo-height` (23 px at a 12 px body), not `win-control-height`.
- **Hover and open:** `row_hover` fill.
- **Focused or open:** a 2 px `accent` ring (`focus-width`) in place of the 1 px outline, as on an [Edit](../../../DesignSystem.md#edit).
- **Disabled:** the window's fill (`background`), `divider` outline, `disabled` text and chevron.
- **The list itself** keeps the dark theme.
- **System and contrast in FLTK:** in System and [contrast themes](../../../DesignSystem.md#contrast-themes), the fill stays and hover uses an `accent` outline.

The consumer supplies the options, the current value, a label and the enabled state. Painted by `kit::paint_dropdown` (FLTK on Windows and Linux; [`painters.hpp`](../../../../src/editor/fltk/kit/painters.hpp)) and `paint_flat_combo` (LayerC Calibration).

The preview is a static HTML rendition of these rules; the painters named above are the source of truth. The Screens pages show it in place.
