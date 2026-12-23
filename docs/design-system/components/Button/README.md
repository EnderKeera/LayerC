# Button

A square fill inside a 1 px outline, label centered; at most one primary per surface.

- **Neutral:** `panel` fill, `border` outline, `text` label; `button_hover` under the pointer, `pressed` while pressed.
- **Primary:** the dialog's default button (`DM_GETDEFID`), one per surface (OK, Close). `accent` fill and outline, `on_accent` label; `primary_hover` under the pointer, `primary_pressed` while pressed (see the blends in [Color](../../../DesignSystem.md#color)).
- **Pressed in FLTK:** the pressed fill shows while the pointer is held down over the button or briefly after Space, Enter or an access key. Dragging off a held button shows its rest or hover fill. In System, hover and pressed keep the role fill with an `accent` outline, as in [Contrast themes](../../../DesignSystem.md#contrast-themes).
- **Disabled:** `panel` fill kept, `divider` outline, `disabled` label.
- **Why disabled:** when the reason isn't visible nearby, a one-sentence `subtext` line under the button says what holds it ("A profile needs at least one cooldown.", "A panel needs at least one item."), and the same sentence is the button's tooltip and accessible description. The line goes when the button is enabled. Never only a tooltip: a disabled control may not show one.
- **Color button:** neutral, never primary. The square `swatch` is at most 16 px before scaling. A 1 px `border` frames it; disabled, the frame is `disabled`. The swatch starts `swatch-inset` from the left edge. The single-line, left-aligned label starts another `swatch-inset` after it. Win32 uses `paint_native_button` with the swatch color. On Windows and Linux, `kit::ColorButton` uses `kit::paint_button` and `kit::paint_color_swatch`. Its accessible name reports the swatch color.
- **Focus:** a 2 px ring inside the edge (`paint_focus_ring`): `accent` on neutral buttons, `text` on the primary one.
- **Access key:** one letter (`&Browse...`), underlined when Windows shows keyboard cues (after Alt, or always with "Underline access keys" on).
- **Size:** scaled `win-control-height` on both platforms. Linux buttons are outlined in `linux-outline-panel`.

The consumer supplies the label with its access key, whether it is the surface's default action, its enabled state and, for a color button, the color. Real labels: Show advanced, Browse..., Choose running..., Add cooldown, Remove cooldown, Capture key, Calibrate..., Add..., Edit..., Remove, Move up, Move down, Position on window, Validate, Close.

Painted by `paint_native_button` (Win32 editor) and `kit::paint_button` (FLTK on Windows and Linux; [`painters.hpp`](../../../../src/editor/fltk/kit/painters.hpp)). At rest, neutral buttons use `border` in Win32 and `control_border` of the rest fill in FLTK on both platforms.

The preview is a static HTML rendition of these rules; the painters named above are the source of truth. The Screens pages show it in place.
