# NumberField

An Edit that holds a number: same fill, outline, focus ring and size, with no spin arrows.

- **Stepping:** Up/Down or the mouse wheel. Duration steps 0.1 s (Shift: 1 s); bar width and height step 1 px (Shift: 10 px). The control's tooltip and accessible description give the step and its Shift multiplier.
- The unit goes in the label, not the field: "Duration (s)", "Active (ms)".
- Explain a special value with a `subtext` hint after the field: "0 = off".
- On an invalid value, keep the person's text and say why in a `no` line under the field; the status line says "Not autosaved — finish the invalid field." An explicit step with no usable number starts from the stepping minimum.

The consumer supplies the value, its step, range and unit. Both FLTK editors use [`kit::NumberField`](../../../../src/editor/fltk/kit/number_field.hpp) and expose the valid edited value and its range to UI Automation or AT-SPI. Painted by `paint_flat_frame` (Win32 editor frame) and `kit::paint_field` (FLTK on Windows and Linux; [`painters.hpp`](../../../../src/editor/fltk/kit/painters.hpp)).

The preview is a static HTML rendition of these rules; the painters named above are the source of truth. The Screens pages show it in place.
