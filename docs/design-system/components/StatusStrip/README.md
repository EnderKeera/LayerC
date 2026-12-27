# StatusStrip

The main window's bottom strip: `background` fill, a 1 px `divider` line along its top, `secondary` text, `win-status-strip` (28 px) tall. It is outside the scrolling content, so it always shows.

- **Left:** the outcome of the last action ("Ready — connecting to LayerD."). A failure or a warning leads with its glyph; a result that worked is only text.
- **Above it:** a notice for each standing fault, in full and wrapped: an unreadable module, a capture or timer warning, or missing accessibility support. It goes when its cause does and never hides the outcome.
- **Right:** on Windows the visual recognition state, then LayerD state ("Visual recognition: connecting", "LayerD: not running"). A live draft that is paused, unavailable or failed comes before them. "LayerD: connected, limited" means a capability is degraded. The states take the width they need, up to three fifths of the strip.
- **One line each.** Text that does not fit ends in an ellipsis. The tooltip, Ctrl+C and a screen reader give the full message, LayerD's capability report included. Opening or refreshing Tools > Runtime diagnostics asks LayerD again and updates the strip.

- **With the status colors:** each state leads with its glyph and status word: ✕ LayerD: not running in `no`, ✓ LayerD: connected in `yes`, … Visual recognition: connecting in `accent_2`. The action outcome on the left stays `secondary`. StatusText shows it.

The consumer supplies the messages and each state's `StatusKind` (see StatusText). On Windows the strip follows LayerD's visual recognition state while the editor is connected; a change LayerD sends by itself is not announced. Explicit outcomes and failures are announced (Screen readers). `status_strip.cpp` paints the strip in both FLTK editors.

The preview is a static HTML rendition of these rules; the painters named above are the source of truth. The Screens pages show it in place.
