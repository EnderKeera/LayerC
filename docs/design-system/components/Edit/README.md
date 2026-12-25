# Edit

A single-line text field: `input` fill in a 1 px `border` outline, text inset 6 px and vertically centered.

- **Focus:** a 2 px `accent` ring (`focus-width`) in place of the 1 px outline, on every surface and both platforms.
- **Disabled:** `input` fill kept, so it still reads as a field; `divider` outline, `disabled` text. Read-only edits keep the same fill.
- **Long values** such as an application path show their end, so the file name stays visible; the tooltip carries the full value.
- **Size:** scaled `win-control-height` on both platforms; in the main window, at most `win-field-cap` wide.
- **Label:** in FLTK Options and the Add/Edit overlay item dialogs, the row label sits to the left in `secondary`, shares the row height and carries the field's access key (such as Profile &name). The FLTK side label also names its field for screen readers. The remaining Linux dialogs keep their labels above the fields (`FL_ALIGN_TOP_LEFT`); the main window uses label-left rows. LayerC Calibration also puts its labels to the left, sharing the row height.

The consumer supplies the value, the label and the enabled state. Never round the corners or change the fill on focus: the ring is the whole focus signal. Painted by `kit::paint_field` (FLTK on Windows and Linux; [`painters.hpp`](../../../../src/editor/fltk/kit/painters.hpp)) and `paint_flat_frame` (the frame in LayerC Calibration). At rest, FLTK uses `control_border` of the rest fill on both platforms; LayerC Calibration uses `border`.

The preview is a static HTML rendition of these rules; the painters named above are the source of truth. The Screens pages show it in place.
