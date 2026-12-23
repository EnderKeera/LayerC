# StatusStrip

The Windows main window's bottom strip: `background` fill, a 1 px `divider` line along its top, `secondary` text, `win-status-strip` (28 px) tall.

- **Left:** the outcome of the last action ("Ready — connecting to LayerD.").
- **Right:** visual recognition state, then LayerD state ("Visual recognition: connecting", "LayerD: not running").

- **With the status colors:** each state leads with its glyph and status word: ✕ LayerD: not running in `no`, ✓ LayerD: connected in `yes`, … Visual recognition: connecting in `accent_2`. The action outcome on the left stays `secondary`. StatusText shows it.

The consumer supplies the three messages and each state's `StatusKind` (see StatusText). The FLTK editors show the same information in fixed regions instead (Save / reload outcome; LayerD status, in the body size). On Windows, LayerD status includes LayerD's visual recognition state and follows it while the editor is connected. One mark shows the most severe state, and a change LayerD sends by itself is not announced. Explicit outcomes and failures are announced (Screen readers).

The preview is a static HTML rendition of these rules; the painters named above are the source of truth. The Screens pages show it in place.
