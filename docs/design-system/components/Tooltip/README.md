# Tooltip

FLTK draws the tooltip in both the Windows and Linux editors. It uses the `toolbar` role's fill and text and the current body size. The wrapping budget includes the scaled margins: `tooltip-max` is 360 px at a 12 px body. The preview approximates the toolkit's drawing.

- **Where it is used today:** New profile (Ctrl+N), Delete profile, More profile actions, Show advanced (what it reveals, Ctrl+Shift+A), the application path (the full path), Browse... ("Choose the game's .exe file"), Choose running..., Duration ("Up/Down or the mouse wheel step 0.1 s (Shift: 1 s)"), Capture key, HID binding, Position on window, the preview ("Drag the selected bar. Arrow keys nudge it 1 px (Shift: 10 px).") and bar width and height.
- **Disabled buttons** carry their reason as the tooltip ("A profile needs at least one cooldown."), with the same sentence shown under the button ([Button](../../../DesignSystem.md#button)).
- Write it as one sentence or a fragment; shortcuts in parentheses. Never put the only copy of an instruction in a tooltip.
- Give the same text to the control as its accessible description.

The consumer supplies the text and the control it belongs to.

The Screens pages show the tooltip in place.
