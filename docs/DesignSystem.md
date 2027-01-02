# LayerE Design System

The visual language of LayerE. Windows `layere.exe` and Linux `layere` share
one FLTK kit. LayerC Calibration on Windows (`layercal.exe`) is a native Win32
program that follows the same rules with its own painters. This document owns
the look of both; source owns exact behavior. Behavior, support claims and
evidence stay in [`README.md`](../README.md) and [`Linux.md`](Linux.md).

**Version:** v2.5.0 (2026-12-28), one-sentence automation rules.
v2 is in the code at `design-v2-accessible`; see
[Not yet in the code](#not-yet-in-the-code) for remaining screen changes.
**Previous look:** v1, tagged `design-v1-square-native`; before it
`design-v0-rounded`. See [Revert or reimplement](#revert-or-reimplement).
**Visual reference:** [`design-system/`](design-system/) holds the tokens,
each component's notes and an HTML preview of every control and screen; open
[`design-system/index.html`](design-system/index.html) in a browser. This
document wins when the two disagree.

**Scope:** editor chrome only — the main window, dialogs, the calibration
window and their controls. Out of scope: the in-game overlay
([`src/daemon/overlay_render.cpp`](../src/daemon/overlay_render.cpp), Linux
overlays), whose shape follows each profile's own `corner_radius`
([Overlay](#overlay) sets only its readability rules); the editor preview of
that overlay (it must stay faithful to the profile); and the Game Bar XAML
widgets.

## Changes from v2.4.0

- **Automation sentence** ([Dialog](#dialog)): a simple rule reads and edits
  as one sentence with labelled blanks, Try it and wiring warnings. Rules that
  need more keep their text fields, with the reason, so nothing is hidden.
- **Automate...** joins the panel item buttons, the Edit menu and the item
  context menu, and opens that sentence for the selected item.
- The capture dialog also serves rules: it keeps one input and names the ones
  it drops before Use input.
- **Sound cues...** joins the Edit menu and the cooldown context menu
  ([Dialog](#dialog)). Options > Interface gains Sound volume and Mute sound
  cues in builds that can play sound.

## Changes from v2.3.3

- Tools > Options (Ctrl+,) is the single home for settings. Interface contains
  Text size, Theme preset (Copper, Teal, Plum, Slate or System), Customize
  colors..., Show advanced settings (Ctrl+Shift+A), and Sound volume and Mute
  sound cues where the build can play sound. Behavior & capture
  groups supported recognition, overlay and editor capture exclusion, and
  launcher update settings. Omit unsupported switches.
- At 1920 × 1080 with standard desktop settings, Advanced at 90 % and 100 %
  fits through Add mouse and Direct drag in game. Give controls their measured
  space before growing lists. Pair short fields and arrange the color buttons
  and hex edits in two columns when they fit. Keep the application path readable.
  Stack or scroll when constrained rather than clipping controls.
- Double-buffer menus and avoid repaints on repeated moves within a row.
  Selectable prose such as About uses the dialog background without a field
  border, with a focus ring on keyboard focus. Data fields remain distinct.
- Keyboard shortcuts uses two columns and omits menu-bar and universal keys.

## Changes from v2.2.1

- **Main window:** both FLTK editors use the same scrolling, three-slot
  [layout](#main-window). View commands move focus to a group and bring it
  into view. Neither the main window nor Appearance uses tabs. Every region has
  a heading, field captions share a column, and the [status
  strip](#statusstrip) stays at the bottom while the content scrolls.

## Changes from v2.1

- **Kit metrics:** both FLTK editors scale one set of control and layout
  metrics from the body font. Buttons and edits share a height; drop-downs
  use the combo height ([Geometry](#geometry)).
- **Kit dialog layout:** FLTK Options on Windows uses the shared form and button row.
  Its side label focuses the drop-down with an access key and names it for
  screen readers ([Dialog](#dialog)).
- **Kit control painters:** both FLTK editors share painters for buttons, edits,
  drop-downs and number fields, with hover and pressed states. Disabled outlines
  use `divider`; hooked disabled labels and menu items use their role's Disabled
  color ([Roles](#roles)).
- **Per-role parts:** both FLTK editors let you override Fill, Text, Border,
  Hover, Selection and Disabled in Appearance. They check disabled text on
  the surfaces they measure and the painted hover fills of neutral buttons
  and drop-downs ([Roles](#roles)).
- **Menus and keyboard:** both FLTK editors draw the menus, share menu-bar
  and focused-list navigation, and offer the same text-size keys. Windows
  follows system access-key cues ([MenuBar](#menubar), [Keyboard](#keyboard)).
- **Lists and scrolling:** shared row painters draw selection, hover and
  focus. Both axes use the same flat scrollbar ([ListRow](#listrow),
  [Scrollbar](#scrollbar)).
- **Numbers:** shared fields handle keyboard and wheel steps and expose
  the same accessible range ([NumberField](#numberfield)).
- **Tooltips, status and key chips:** the kit draws wrapped tooltips, status
  marks and shortcut chips ([Tooltip](#tooltip), [StatusText](#statustext),
  [ShortcutsDialog](#shortcutsdialog)). Both FLTK editors use those chips in
  the grouped Keyboard shortcuts dialog.

## Changes from v2

- **Overlay preview:** Add overlay item and Edit overlay item show the item at
  actual size, drawn by the overlay's own painter over a Dark or Bright
  backdrop, with Show for its state, readability lines, an item Color and Add
  item / Save item ([OverlayPreview](#overlaypreview)). Use panel fill follows
  future panel color changes. Accepting Color pins the selected RGB even if
  it matches the panel. Check Use panel fill to restore inheritance.
  The main window's preview corner uses the same painter.
- **Lit cards:** text on a lit indicator card follows the `on_accent` rule
  ([Overlay](#overlay)).
- **Keyboard shortcuts** grouped by menu, one shortcut per row, keys as chips
  ([ShortcutsDialog](#shortcutsdialog)).
- **Runtime diagnostics** with status marks, an empty state and Summary / Raw
  JSON ([DiagnosticsDialog](#diagnosticsdialog)).
- **Choose color** names its target, shows current and new in use and checks
  every pair ([ColorPicker](#colorpicker)); **Appearance** lists a role's
  colors with their contrast ([AppearanceRoles](#appearanceroles)).
- **Menus:** one home per command, context menus that mirror the menu bar,
  Text size in View only, unique access keys ([Menus](#menus)).

## Changes from v1

- **Status and information colors:** `yes`, `no`, `warning` and `on_status`,
  and a per-preset `accent_2`, each paired with a drawn glyph or a word; text
  roles `subtext` and `verbose`.
- **Contrast floors per surface** ([Where each color may
  go](#where-each-color-may-go)), Appearance's refusal minimums written down,
  and a live warning line while picking.
- **Named blends:** `primary_hover` and `primary_pressed`; Linux outlines
  blend 91/255 instead of 84/255.
- **New sections:** [Writing](#writing), [Iconography](#iconography),
  [Keyboard](#keyboard), [Screen readers](#screen-readers), [Contrast
  themes](#contrast-themes), [Overlay](#overlay) and [Known
  deviations](#known-deviations-in-the-shipped-editor).
- **One control height** in every dialog, flat frames for bordered statics,
  and one dialog button order: OK · Cancel · Apply.
- **New components:** NumberField, Tooltip, ContextMenu, Scrollbar,
  EmptyState, Dialog and OverlayBar.
- **Main window layout:** a preview corner over three settings slots that
  every overlay kind fills ([Main window](#main-window)).
- **Accessibility fixes adopted from the Proposed page:** an overlay contrast
  line (1), disabled buttons that say why (2), a drag hint that names the
  arrow keys (3), a full `accent` outline on focused fields (4), one key
  column in Keyboard shortcuts (7), [Screen readers](#screen-readers) (10),
  [Contrast themes](#contrast-themes) (12), the `accent` focus ring on
  Linux (14), Linux text that
  follows the desktop size (16) and overlay flashing capped at 3 Hz (17).

## Principles

1. **Square.** Use `radius-none` on every control, focus ring and window
   frame. Only radio buttons take `radius-radio`, because roundness is their
   meaning.
2. **Native type.** Set text in the platform's own interface font at its own
   size. Never bundle or load a face.
3. **Flat.** Solid fills inside a 1 px `outline`; no bevels, gradients or
   shadows, and no Win32 client edge: every frame is a flat 1 px outline
   (`kit::paint_control_outline`; `paint_flat_frame` in LayerC Calibration).
   Depth comes from the neutral ramp, not effects.
4. **One accent.** `accent` marks state — the primary action, selection, focus
   and checked state — and nothing decorative. The status colors and
   `accent_2` carry meaning in text and glyphs only; they never take over the
   accent's jobs.
5. **One rhythm.** One control height in every window and dialog, and an 8 px
   spacing grid per platform.
6. **Same product on both platforms.** Linux uses the same ramp, presets and
   roles as Windows; toolkit differences stay in the platform adapters.

## Writing

The editor's wording is plain and consistent. Keep it that way:

- **Sentence case** for every label, button, heading and menu item: "Add
  cooldown", "Show advanced", "Visual trigger for Dash".
- **"..." (three periods)** ends a button that opens another window or picker:
  Browse..., Calibrate..., Add..., Edit.... A button that acts at once has
  none: Capture key, Save.
- **Status lines** name the state, then what is happening: "Ready — connecting
  to LayerD.", "Autosaved — LayerD updated live.", "Not autosaved — finish the
  invalid field." A spaced em dash, a period at the end.
- **Errors** say what happened, why, and what to do, in that order, after the
  `no` glyph. The editor writes "Could not", not "Couldn't": "Could not save
  the selected options." is today's form; add the why and the fix after it.
- **Hints** are a fragment or one sentence in `subtext`: "0 = off", "Drag the
  bar in the preview, or nudge it with the arrow keys."
- **One name per thing on both platforms.** The daemon is "LayerD" in
  everything a person reads, including transport-error summaries. Runtime
  diagnostics shows the snapshot; "LayerD status and capability faults" is the
  accessible name of the status strip's right half.
- **Delete or remove:** "Delete" takes a file off disk (profiles); "Remove"
  takes something out of a profile (cooldowns, panel items).
- **Buttons that close a dialog** name what they do: Add item, Save item.
  "Apply" only keeps a settings dialog open.
- **Reasons** for a disabled button are one sentence naming what holds it:
  "A profile needs at least one cooldown.", "A panel needs at least one
  item." ([Button](#button)).
- **Units** follow a space: "6.5 s", "130 %", "Duration (s)". Keys are written
  as pressed: Ctrl+Shift+S, Up / Down, Alt+letter.
- No exclamation marks, no emoji.

## Color

The themes are the Appearance presets. Every preset shares one neutral dark
ramp (Windows 11 dark values) and differs only in `accent`:

| Theme | `accent` |
| --- | --- |
| Graphite / Copper — the default on both platforms | `preset-copper` #d88e4b |
| Graphite / Teal | `preset-teal` #5ab6aa |
| Graphite / Plum | `preset-plum` #b382e2 |
| Graphite / Slate (`dark` in code) | `preset-slate` #8fa3b8 |

A fifth preset, **System**, uses the Windows accent color on Windows and
FLTK's own palette on Linux, so it has no fixed values here. Keep it working
on both platforms: it is the escape hatch. Its `accent_2` follows the same
hue rule as the presets: violet when the accent's hue lies within 45° of the
blue's (the default Windows blue), else blue.

Pick fills by surface:

- `background` — window, menu bar, status strip, behind labels.
- `input` — edits, lists, the profile sidebar, the overlay preview.
- `panel` — neutral buttons.
- `button_hover` / `pressed` — neutral button under the pointer / while
  pressed; `button_hover` also for menu-bar items.
- `row_hover` — list rows and drop-downs under the pointer, and an open
  drop-down.
- `selection` — a selected row.

Pick text by role, brightest first: `text` for primary text; `secondary` for
labels, status text, "Off" tags and executable names; `subtext` for hints
beside or under a field; `verbose` for diagnostics and trace lines, always in
the mono face; `disabled` only for disabled text and glyphs. Use `on_accent`
on any `accent` fill. LayerC Calibration outlines enabled controls in
`border`; the editor uses `control_border` of the fill (below). Use
`divider` for disabled outlines and the menu-bar and status-strip lines.
In FLTK, hooked disabled labels and menu items draw their role's Disabled
color in every preset and use the palette's `disabled` under a contrast theme.
In System without a contrast palette, they keep FLTK's own inactive label
ink unless their role overrides Disabled.

Derived colors are computed from `accent` and the ramp, never hard-coded
anywhere else:

- `selection` = blend(`background`, `accent`, 60/255): a quiet tint that keeps
  `text` above 7:1. List rows add a 3 px `accent` rail (`accent-rail`).
- `on_accent` = #141414 when the accent's luma (299R + 587G + 114B) is at
  least 140000, else #ffffff. All four presets give #141414.
- Primary button: fill `accent`; hover `primary_hover` = blend(`accent`,
  `text`, 40); pressed `primary_pressed` = blend(`accent`, `panel`, 60), the
  button's own fill. A checked check box uses the same hover, and
  blend(`accent`, its fill, 60) while pressed.
- blend(a, b, t) = a + (b − a) × t / 255 per channel, truncated toward zero
  (`blend_color`).
- Editor outlines, on both platforms: `control_border(fill)` blends the fill
  91/255 toward white when its luma is below 128, else toward black, so every
  outline clears 3:1 against its fill — `linux-outline-background` on
  `background` (the same #6e6e6e as `border`), `linux-outline-panel` on
  `panel`. A disabled control's outline is `divider`.

### Status and information

Mark outcomes with three status colors and one secondary color. Each pairs
with a glyph or a word every time: under red–green color blindness the three
statuses turn into similar yellows, and `no` has the same lightness as
Copper's accent, so the shape is what carries the meaning.

| Token | Glyph | For |
| --- | --- | --- |
| `yes` #00e676 | ✓ | Worked or healthy: LayerD running, validation passed, saved |
| `no` #ff5a5a | ✕ | Failed or stopped: LayerD not running, rule errors, capability faults |
| `warning` #ffd740 | ! | Works but needs a look: low overlay contrast, unsaved draft, degraded XWayland |
| `accent_2` (blue on Copper and Plum, violet on Teal and Slate) | … | Neither good nor bad: in progress ("connecting"), notes, links |

- Use them for text, glyphs and small marks (pips, a status square). Never
  fill a button, show focus or selection, or mark the primary action with
  them: that stays `accent`.
- Set the status word semibold, in the body size.
- On a selected row, the message turns `text` and only the glyph keeps its
  status color.
- Put `on_status` (#141414) on any status fill.
- Don't tint backgrounds with a status color: a red tint reads like Copper's
  `selection`.

#### Where each color may go

What the contrast tests assert, in every preset (`layerc_native_theme_tests`
for the native theme; `layerc_windows_fltk_model_tests` and
`layerc_linux_editor_model_tests` for the editor and its outlines):

| Color | Needs | `background` | `input` | `panel` | `selection` |
| --- | --- | --- | --- | --- | --- |
| `text`, `secondary` | 4.5:1 | ✓ | ✓ | ✓ | ✓ |
| `subtext`, `verbose` | 4.5:1 | ✓ | ✓ | ✓ | not used |
| `yes`, `warning`, `accent_2` | 4.5:1 | ✓ | ✓ | ✓ | ✓ |
| `no` | 4.5:1 | ✓ | ✓ | ✓ | glyph only, 3:1 |
| `accent` as a mark (rail, ring, edge, tick fill) | 3:1 | ✓ | ✓ | ✓ | ✓ |
| `border`, editor outlines | 3:1 against their own fill | ✓ | ✓ | edge against `background` | not used |
| `on_accent` on `accent`, `on_status` on a status fill | 4.5:1 | | | | |
| `disabled` | 3:1 against its role's fill (Appearance's floor) | ✓ | ✓ | ✓ | |

### Roles

People can override each role's fill, text, border, hover, selection and
disabled colors in Tools > Options > Customize colors. The roles: `window`,
`toolbar` (menu bar and status strip), `sidebar` (profile list), `label`,
`button`, `edit`, `list`, `checkbox`, `preview`, `status`. Check boxes
and radios keep their `accent` and `on_accent` inks for checked indicators.
A `selection` override does not recolor them. Read role fill and text through
the role, so the overrides reach every control.

On Windows, Appearance shares its saved record with LayerC Calibration. When
you press Apply or OK it checks every role in that record and refuses to save
below these minimums, naming the role, the pair and the ratio: Text / Fill
4.5:1, Disabled / Fill 3:1, Text / Hover 4.5:1 (buttons and check boxes),
Text / Selection 4.5:1 (buttons, check boxes, lists and the profile list).

On both platforms, FLTK checks Text / Fill at 4.5:1 and Disabled / Fill at 3:1
on each role's own colors and on the surfaces it measures for painted text. A
label or check box can draw on the fill beneath it; a disabled drop-down draws
on the Window fill, not its Text fields fill. Text / Selection uses 4.5:1.
A refusal names another role's surface when
it fails there: "Labels: Text / Fill contrast is 1.3:1 on the Window fill; at
least 4.5:1 is required." FLTK checks Text / Hover at 4.5:1 for Buttons,
Text fields (drop-downs), Menu bar (including its popups), Lists and Profile
list. Menu shortcuts use `secondary`, checked at 4.5:1 on the normal and
hover fills independently of the role's Text. In System, these controls keep
their rest fill on hover unless Hover is overridden, and only then is the
separate hover pair checked. System checks a pair only when an override
affects it. The check box label does not sit on its hover fill. On Windows,
the merged shared record is checked again before it is written. Border
contrast remains advisory.

Primary actions must also clear 4.5:1 on the accent and their painted hover
and pressed fills, including the FLTK primary label on the primary hover
fill. A contrast palette keeps the [contrast theme bypass](#contrast-themes).
These checks use each painter's actual ink, so a custom accent can be refused
without changing the preset rule.
Appearance checks open tool windows, including the verbose ink shared by both
Diagnostics text modes. It also checks the fixed ink a control paints on its
fill or the fill beneath it: empty-list titles and hints (including the dimmed
list fill with no profile open), disabled-button reasons, Options hints and
Diagnostics' fixed labels, status words and empty-state text. These inks ignore Text
overrides; System checks them only when that fill is overridden. The
positioning caption uses Preview text. In System, an untouched desktop pair
never refuses, but each pair that uses an overridden color is checked. The
refusal never comes as a surprise:

- **While picking,** the FLTK Choose color dialog shows each pair that uses
  the color, nearest its minimum first (lowest ratio divided by minimum).
  A Border color is measured against its role's fill and warns below 3:1,
  without a refusal.
- **In Appearance,** while any role is below a minimum, a `warning` line
  above the buttons (under the role list while advanced colors show) names
  the first failing role, pair and ratio, the same words the refusal uses.
  The line keeps its row while empty, so the dialog does not jump. A draft
  that leaves the line's own text below 4.5:1 cannot hide it: the message
  then takes the better of `text` and `on_status` on its fill.
- Choose color opened from the main window's overlay color buttons measures
  against the bar's colors instead ([OverlayBar](#overlaybar)).

### Token values

Every value, from the design system's `tokens.json` (also in
[`design-system/`](design-system/tokens.json)).

| Token | Value | Use |
| --- | --- | --- |
| `background` | #1f1f1f | Window, menu bar, status strip and the fill behind labels. The ground for `text`, `secondary` and `accent`. |
| `panel` | #2d2d2d | Neutral button fill. `text` and `secondary` read on it. |
| `input` | #171717 | Edits, lists, the profile sidebar and the overlay preview's ground. |
| `border` | #6e6e6e | 1 px outline of enabled controls in LayerC Calibration, and the editor's scrollbar thumb and key chip outlines: 3.2:1 on `background`, 3.5:1 on `input`. On a `panel` button it reads 2.7:1 against its own fill; the button's edge against `background` carries the 3:1. |
| `divider` | #333333 | Disabled control outlines and the menu-bar and status-strip lines. Decorative only (1.3:1 on `background`): never the only edge of something that can be clicked. |
| `text` | #f3f3f3 | Primary text on `background`, `panel`, `input`, `button_hover`, `row_hover`, `pressed` and `selection` (at least 9.7:1 on each). |
| `secondary` | #b8b8b8 | Labels, status text, "Off" tags and executable names, on `background`, `input`, `panel` and `selection` (at least 5.4:1). Above `subtext` and `verbose` in the text ladder. |
| `subtext` | #a3a3a3 | Hints beside or under a field ("0 = off", the drag hint, why a button is disabled): 6.5:1 on `background`, 7.1:1 on `input`, 5.5:1 on `panel`. Not on selected rows (4.3:1 at worst); never smaller than the body size. |
| `verbose` | #9a9a9a | Diagnostics and trace lines, always in `win-mono` / `linux-mono` so the face sets them apart from `subtext`: 5.9:1 on `background`, 6.4:1 on `input`, 4.9:1 on `panel`. Not on selected rows. |
| `disabled` | #808080 | Disabled text and glyphs only. Appearance refuses an override below 3:1 against the role's fill; the defaults give 4.2:1 on `background` and 3.5:1 on `panel`. |
| `button_hover` | #383838 | Neutral button, menu-bar item and check box fill under the pointer (a check box's outline turns `text` too). |
| `row_hover` | #2a2a2a | List row, drop-down and edit-role hover fill, and an open drop-down. |
| `pressed` | #262626 | Neutral button fill while pressed. |
| `yes` | #00e676 | Worked or healthy (LayerD running, validation passed, saved), always with a ✓ or a word: 9.9:1 on `background`, 10.7:1 on `input`, 8.3:1 on `panel`, 6.4:1 or more on `selection`. Text and glyphs only, never a control fill. |
| `no` | #ff5a5a | Failed or stopped (LayerD not running, rule errors, capability faults), always with a ✕ or a word: 5.4:1 on `background`, 5.9:1 on `input`, 4.5:1 on `panel`. On a selected row (3.5:1 at worst) only the glyph keeps this color and the message turns `text`. Same lightness as Copper's accent, so never rely on hue. |
| `warning` | #ffd740 | Works but needs a look (low overlay contrast, unsaved draft, degraded XWayland), always with a ! or a word: 11.8:1 on `background`, 12.8:1 on `input`, 9.9:1 on `panel`, 7.7:1 or more on `selection`. |
| `on_status` | #141414 | Text on a `yes`, `no` or `warning` fill (a badge or pip): 6.0:1 on `no`, 11.0:1 on `yes`, 13.2:1 on `warning`. Fixed rather than the `on_accent` luma rule, which would put white on `no` (3.1:1). |
| `preset-copper` | #d88e4b | Graphite / Copper's accent as a fixed value, for showing presets side by side (Appearance swatches, the cover). In UI, use `accent`. The default preset on both platforms. |
| `preset-teal` | #5ab6aa | Graphite / Teal's accent as a fixed value, for showing presets side by side (Appearance swatches, the cover). In UI, use `accent`. |
| `preset-plum` | #b382e2 | Graphite / Plum's accent as a fixed value, for showing presets side by side (Appearance swatches, the cover). In UI, use `accent`. |
| `preset-slate` | #8fa3b8 | Graphite / Slate's accent as a fixed value, for showing presets side by side (Appearance swatches, the cover). In UI, use `accent`. Called `dark` in code. |
| `linux-outline-background` | #6e6e6e | Linux outline on a `background` fill: `control_border` blends the fill 91/255 toward white, which lands exactly on Windows' `border`. 3.2:1 on `background`. A disabled control's outline is `divider`. |
| `linux-outline-panel` | #777777 | Linux outline on a `panel` fill (buttons): 3.1:1 on `panel` at 91/255. An edit's outline on `input` is #696969, 3.3:1. |

| Token | Copper | Teal | Plum | Slate | Use |
| --- | --- | --- | --- | --- | --- |
| `accent` | #d88e4b | #5ab6aa | #b382e2 | #8fa3b8 | The one accent: primary button fill, selection rail, focus ring and edge, checked boxes. Never decorative. At least 4.7:1 on `background`, `input` and `panel` in every preset. |
| `on_accent` | #141414 | #141414 | #141414 | #141414 | Text and the check tick on an `accent` fill: #141414 when the accent's luma (299R + 587G + 114B) is at least 140000, else white. Every preset lands on #141414 (6.3:1 or more). |
| `selection` | #4a3929 | #2c423f | #41364c | #393e43 | Selected list row: `background` blended 60/255 toward `accent`. `text` reads 9.7:1 or more on it; list rows add a 3 px `accent` rail. |
| `primary_hover` | #dc9d65 | #72bfb5 | #bd93e4 | #9eafc1 | Primary button, and a checked check box, under the pointer: `accent` blended 40/255 toward `text`. `on_accent` stays the label. |
| `primary_pressed` | #b07844 | #50968d | #946eb8 | #788898 | Primary button while pressed: `accent` blended 60/255 toward the button's fill (`panel`), as `paint_native_button` does. `on_accent` stays the label, 4.6:1 or more. |
| `accent_2` | #60b0ff | #b99bff | #60b0ff | #b99bff | The secondary color: information that is neither good nor bad (in progress such as "connecting", notes, links). Blue in the Copper and Plum presets, violet in Teal and Slate, so its hue never matches the accent. 7.2:1 on `background`, 6.0:1 on `panel`, 4.7:1 or more on `selection`. Text and glyphs only; it never marks focus, selection or the primary action. |

## Typography

Use the platform's interface face. Never introduce Segoe UI Variable, Inter,
Roboto or any other bundled face.

- **Windows** — the system message font (`NONCLIENTMETRICS.lfMessageFont`,
  normally Segoe UI), else Segoe UI. Set everything in `win-body` (12 px, 9 pt
  at 96 DPI); section headings in `win-heading` (the body face, semibold);
  titles in `win-title` (16 px semibold); paths and code in `win-mono`
  (Cascadia Mono, else Consolas, at body size). Sizes scale with DPI, the
  Windows text size and Options > Text size (90 / 100 / 115 / 130 %).
- **Linux** — the XSETTINGS `Gtk/FontName` family (from a GNOME or KDE
  settings manager), else fontconfig `sans`, at the desktop size. Forms are
  authored at 14 px: `linux-body`, `linux-heading` (FLTK bold of the same
  face), `linux-mono` (`FL_COURIER`, fontconfig `mono`); every label uses
  them, the status strip included. A desktop size of 11 to 14 px sets
  the text size directly, and anything smaller stays 11 px. Above 14 px the
  text stays 14 px and FLTK's screen scale grows by size / 14, so the fixed
  layout grows with the text instead of clipping it. FLTK's own screen
  scaling multiplies in.

FLTK uses the current body font to scale the kit metrics, with a 12 px floor
for geometry. DPI and app-local screen scaling still apply on top.

| Style | Size | Weight | Use |
| --- | --- | --- | --- |
| `win-title` | 16px | 600 | Window and page titles. |
| `win-heading` | 12px | 600 | Section headings: the body face, semibold. |
| `win-body` | 12px | 400 | All other text: 9 pt at 96 DPI. |
| `win-mono` | 12px | 400 | Monospace at body size: Cascadia Mono, else Consolas. |
| `linux-heading` | 14px | 700 | Headings: FLTK bold of the same face. |
| `linux-body` | 14px | 400 | Body text at the authored size, the status strip included. A desktop size of 11–13 px brings it down; above 14 px the screen scale grows instead. |
| `linux-mono` | 14px | 400 | FL_COURIER (fontconfig mono) at body size. |

## Iconography

LayerE has no icon set and loads no icon font. Controls draw their own marks
(the check tick, the drop-down chevron), and the four status glyphs are drawn
the same way: on a 12 px grid with 2 px square strokes, painted in their
token's color, never taken from a font, so they look the same on Windows and
Linux. The SVGs are in
[`design-system/assets/Glyphs/`](design-system/assets/Glyphs/): `yes` ✓, `no`
✕, `warning` !, `accent_2` …. Pair each with its word; never use emoji.

The app icons ([`design-system/assets/Logos/`](design-system/assets/Logos/))
are a cooldown ring: a `preset-copper` arc over a #3e444e track on a #1e232a
rounded square. The editor's icon adds a #50bac8 pencil and the calibration
helper's a crosshair; at 16 px all three are the bare ring. Copy the files;
never redraw the mark.

## Geometry

Windows values are 96-DPI logical pixels, scaled by DPI and text size: by the
[kit metrics](#size-and-spacing-tokens) in the editor, by `window_base_dpi` in
LayerC Calibration.

- **Controls.** Buttons, check boxes, radio buttons, edits and number fields
  share the scaled `win-control-height` (26 px at a 12 px body) on both
  platforms. Drop-downs use `win-combo-height` (23 px at a 12 px body).
  A disabled edit keeps the `input` fill so it still reads as a field; only
  its outline turns `divider` and its text `disabled`.
- **Rows.** Windows rows step by `win-row-pitch` (control + 8 = 34); a section
  heading takes `win-heading-pitch` (28). Both platforms place each label
  left of its field.
- **Spacing.** Main window: `win-margin` (12), `win-gap-main` (16)
  between columns, `win-section-gap` (12) between groups in the profile
  column. Dialogs and LayerC Calibration use `win-margin` (12) and
  `win-gap-dialog` (8).
- **Focus.** One signal on both platforms: a 2 px ring (`focus-width`) inside
  the focused control's edge, `accent` everywhere except on the primary
  button, where it is `text`. On an edit or drop-down the ring replaces the
  1 px outline, so the focused field is one 2 px `accent` frame on every
  surface; on a check box it wraps the box and its label. A focused list
  takes a 2 px `accent` bottom edge and rings its focused row, so two rings
  never stack. Linux draws the same ring in place of FLTK's dotted focus box
  on every focusable widget. The ring is the whole signal: no fill or tint
  changes on focus.
- **List rows** are `win-list-row` (27) in item lists and `win-profile-row`
  (21) in the profile list, inset 1 px inside the list's outline.
- **Check boxes** are 16 px squares (`checkbox`). In FLTK the kit scales the
  box and label gap with the body size.
- **Corners** are `radius-none` everywhere. Windows windows set
  `DWMWCP_DONOTROUND`.

<a id="windows-main-window"></a>

### Main window

The profile sidebar is clamp(width / 5, `win-sidebar-min`, `win-sidebar-max`).
Right of it are two bands; the [Layout
page](design-system/components/MainWindowLayout/preview.html) draws them.
The menu bar and the [status strip](#statusstrip) stay in place; what is between
them is one scrolling client. `main_window_layout.cpp` places its regions from
`editor_layout_rules.hpp`, and `RowFlow` (`main_layout.cpp`) places each
group's rows. Show advanced, in the top band and Options, adds the
profile's ID and matching fields; the cooldown's ID, charges, retrigger, recovery,
groups and HID binding; the Bindings group; Isolate capture; and the bar's layout,
style, X/Y and hex colors. The panel list with its name field shows then too, and
whenever a profile has several panels. Lists scroll vertically only; Save, Turn on, Import and Export live in
the File menu, Undo and Redo in the Edit menu.

- **Headings** name every region: Profiles, Panel items, Cooldowns, Preview,
  Timing and key, Visual trigger for Dash, Bindings and Overlay bar.
- **Sidebar:** the profile list over +, − and ..., then the panel items over
  Add..., Edit..., Remove, Move up, Move down and Automate..., which takes a
  row of its own where three buttons do not fit. The two lists share the
  visible height their buttons leave, so both show without scrolling and stay
  put when the settings beside them get taller or shorter.
- **Notices:** a module fault, a capture or timer warning, or unavailable
  accessibility takes a line above the status strip, only while there is
  something to say.

- **Top band:** the profile title and fields, the item list with its buttons,
  and the **preview corner** on the right. The list and the preview end on one
  line.
- **Settings row:** three equal slots across the full width, `win-gap-main`
  apart, anchored to the status strip. Slot 1 is what drives the item (Timing
  and key for a cooldown), slot 2 how LayerC sees it start (Visual trigger),
  slot 3 its look (Overlay bar). The row is as tall as its tallest group, and
  the list and preview take the rest; the list keeps at least 84 px. Show
  advanced adds rows: the window grows to its needed height, capped to the
  work area and moved up to stay inside it, and a smaller window scrolls
  rather than overlap. Hide advanced, or a smaller text size, gives back the
  height and place the window had before, except what the user changed
  meanwhile. An error, reason or notice that appears during an edit
  grows only a window that showed all its content; one the user made smaller
  scrolls, and none of them changes the minimum width. While it scrolls, the
  content keeps its right margin beside the scroll bar.
- **The preview corner** is as wide as slot 3 and sits right over it; it
  frames the target at its own shape (1920 × 1080 without a live game) with
  the Actual size bar under the frame. The FLTK positioning caption fits
  inside the target frame: it shortens the title before dropping to the
  dimensions alone, is omitted when even that cannot fit, and the full
  target stays in the tooltip and accessible description. A bar's text
  shrinks with the bar in the frame; below 5 px it is left out, and the
  Actual size bar shows it whole.
- **Slots keep their place.** A kind with no group for a slot leaves it empty,
  so the look stays under the preview. Each overlay kind fills the same slots:
  [Overlay](#overlay) has the kinds, the [Layout
  page](design-system/components/MainWindowLayout/preview.html) the table.
- **Narrow windows.** Three slots need `win-slot-min` (260) each. Below
  `win-preview-from` (1100 px), or when they don't fit, the preview hides,
  slots 1 and 2 stack in the first column, and Position on window moves into
  the look slot. Changing text size grows a retained narrow window to the
  same scaled minimum extent as interactive resizing, capped to its monitor's
  work area. When stacked rows would exceed the usable height, the minimum
  width keeps the three slots side by side instead of clipping bottom rows.
- **Tab order** follows reading order: fields, list, preview corner, then
  slots 1 to 3.
- **The look slot** ends with the drag hint in `subtext` ("Drag the bar in
  the preview, or nudge it with the arrow keys.") and the overlay contrast
  line ([OverlayBar](#overlaybar)). Append "Direct drag works during
  Position on window." only where the Direct drag control is available. While
  the preview is hidden the hint says to widen the editor instead, after
  Position on window where that edits on the game itself. Esc during a drag in
  the preview puts the bar back where it was.
- **Reasons** for disabled buttons sit under their buttons in `subtext`, such
  as "A profile needs at least one cooldown." under Remove cooldown
  ([Button](#button)). In Detected tasks the line under Attach for this session
  and Detach always shows: it says what Attach does, or why it is disabled,
  then why Detach is.

Fields stop at `win-field-cap` (480), except that a full row in the timing or
look slot ends where the paired fields beside it do. Capture key and HID move
under the Binding field when they would leave it too little room for its keys.
The timing label is `win-timing-label` (84); the status strip is
`win-status-strip` (28) at the bottom. Single-line edits center their text
vertically, and row labels share the row height
(`kit::RowLabel`; `DialogLayout::row_label` in LayerC Calibration). The error
line under a number field or a text field (`kit::FieldError`) takes room only
while it shows. A caption above a
control keeps 4 px (half of `win-gap-dialog`) between its text and the control.

### Size and spacing tokens

Kit values are at a 12 px body. The kit scales every metric by
`round(value × body / 12)` with a body floor of 12; Linux’s 14 px body gives
30 px controls and a 40 px row pitch. Radius tokens are not kit metrics.

| Token | Value | Use |
| --- | --- | --- |
| `outline` | 1px | Every control outline, on both platforms. |
| `focus-width` | 2px | 2 px focus on both platforms (`paint_focus_ring`): an `accent` ring inside the edge of the focused button, edit, drop-down, list row or check box (around box and label); on the primary button the ring is `text`. On edits and drop-downs it replaces the 1 px outline. A focused list takes a 2 px `accent` bottom edge and rings its focused row. |
| `accent-rail` | 3px | The `accent` rail on a selected list row. |
| `list-text-inset` | 10px | The distance from the rail to the label in an item list row. |
| `checkbox` | 16px | Check box and radio size in `native_check_box_size` and `kit::paint_check_box`; the label starts 8 px after it, and the whole width is the click area. |
| `swatch` | 16px | Square color chip in `kit::paint_color_swatch`. |
| `palette-swatch-width` | 44px | Width of a Choose color palette swatch. |
| `palette-swatch-height` | 26px | Height of a Choose color palette swatch. |
| `color-sample-width` | 200px | Width of a Current or New color sample. |
| `color-sample-height` | 44px | Height of a Current or New color sample. |
| `color-channel-width` | 48px | Width of an RGB NumberField in Choose color. |
| `color-hex-width` | 80px | Width of the Hex field in Choose color. |
| `win-control-height` | 26px | Base height for all single-line controls except drop-downs. In code: `kit::metric(Metric::control_height)`, and `native_control_height` (`src/calibration/dialog_layout.hpp`) in LayerC Calibration. |
| `win-combo-height` | 23px | Base drop-down height. In code: `kit::metric(Metric::combo_height)`. In LayerC Calibration, Windows sets it from the font. |
| `win-row-pitch` | 34px | One form row (control height + 8). In code: `kit::metric(Metric::row_pitch)`. LayerC Calibration adds the same 8 px gap to `native_control_height`. |
| `win-list-row` | 27px | Windows: one row in an item list (cooldowns, panel items, control roles). Measured from screenshots; not named in the source document. |
| `win-profile-row` | 21px | Windows: one row in the profile list. Measured from screenshots; not named in the source document. |
| `win-heading-pitch` | 28px | A section heading's row. In code: `kit::metric(Metric::heading_pitch)`. |
| `win-chevron-zone` | 26px | The drop-down's chevron zone at its right. In code: `kit::metric(Metric::chevron_zone)`, and `paint_flat_combo` (`native_controls.cpp`) in LayerC Calibration. |
| `win-status-strip` | 28px | Status strip height at the bottom of the main window. In code: `kit::metric(Metric::status_strip)`. |
| `win-sidebar-min` | 200px | Main window: profile sidebar width is clamp(width / 5, 200, 280). In code: `kit::metric(Metric::sidebar_min)`. |
| `win-sidebar-max` | 280px | Main window: the sidebar's widest. In code: `kit::metric(Metric::sidebar_max)`. |
| `win-preview-from` | 1100px | Main window: the preview corner shows from this window width, as wide as slot 3; below it the settings slots stack. In code: `kit::metric(Metric::preview_from)`. |
| `win-slot-min` | 260px | Main window: the narrowest a settings slot gets; below it slots 1 and 2 stack in one column. See the Layout page. |
| `win-field-cap` | 480px | The widest a field grows. In code: `kit::metric(Metric::field_cap)`. |
| `win-timing-label` | 84px | Main window: the timing label's width. In code: `kit::metric(Metric::timing_label)`. |
| `menu-item` | 24px | Menu and context menu item height. |
| `scrollbar-track` | 12px | Scrollbar track width. |
| `scrollbar-thumb` | 6px | Scrollbar thumb width. |
| `tooltip-max` | 360px | Maximum tooltip width. |
| `key-chip` | 20px | Keyboard shortcut chip height. |
| `button-min-width` | 88px | Minimum dialog action button width. |
| `status-glyph` | 12px | Size of a status glyph. |
| `win-diagnostics-label` | 120px | Label column in Runtime diagnostics. |
| `win-diagnostics-details` | 120px | Minimum detail box height in Runtime diagnostics. |
| `win-gap-dialog` | 8px | Between controls in dialogs, and the gap that makes the row pitch (control + 8). In code: `kit::metric(Metric::gap_dialog)`. LayerC Calibration's layout uses the same value. |
| `win-margin` | 12px | Main window and dialog margin. In code: `kit::metric(Metric::margin)`. LayerC Calibration's layout uses the same value. |
| `win-gap-main` | 16px | Between groups in the main window. In code: `kit::metric(Metric::gap_main)`. LayerC Calibration's layout uses the same value between its columns. |
| `win-section-gap` | 12px | Between groups in the profile column (Timing and key, Overlay bar, Visual trigger). In code: `kit::metric(Metric::section_gap)`. |
| `swatch-inset` | 8px | Left inset and label gap for the swatch in `kit::ColorButton`. |
| `palette-swatch-gap` | 6px | Gap between Choose color palette swatches. |
| `key-chip-padding` | 6px | Horizontal padding in a keyboard shortcut chip. |
| `button-text-pad` | 24px | Total horizontal padding to add to a dialog button’s text width. |
| `radius-none` | 0px | Every control, focus ring and window frame (Windows sets DWMWCP_DONOTROUND). |
| `radius-radio` | 50% | Radio buttons and their dot, nothing else. |

## Keyboard

On Windows, field labels and buttons carry an access key (the n of Profile
name, the B of Browse..., the S of Show text), and Alt+letter moves to it.
Give each new control a letter that is unique on its surface. Access-key
underlines follow Windows' keyboard cues: hidden until Alt is pressed, unless
"Underline access keys" is on (`SPI_GETKEYBOARDCUES`). On Linux the
underlines are always shown. In the FLTK main window a letter without Alt runs
nothing, whatever has the focus.

In FLTK, tapping Alt or pressing F10 enters menu-bar keyboard mode on both
platforms. Left and Right move between titles; Down, Enter, Space or the title's
access key opens its menu. Esc returns focus to the previous control. The table
lists the Windows bindings and notes shared bindings; F1 shows the exact
shortcuts for the running editor.

| Keys | Action |
| --- | --- |
| Ctrl+N | New profile |
| Ctrl+S / Ctrl+Shift+S | Save / Save as |
| Ctrl+Z / Ctrl+Y | Undo / Redo |
| Ctrl+D | Duplicate the selected cooldown on Windows or the selected profile on Linux |
| Ctrl+1 / 2 / 3 / 4 / 6 | Focus Profile / Cooldowns / Bindings / Panels / Visual (FLTK); Ctrl+1 also returns to the top of the form |
| Ctrl+Shift+A | Show or hide advanced settings |
| Ctrl+, | Options |
| Ctrl+Plus / Ctrl+Minus / Ctrl+0 | Increase / decrease / reset text size (both FLTK platforms) |
| F2 | Rename the selected profile or cooldown |
| Del | Delete the selected profile, or remove the selected cooldown (Windows only) |
| F2 / Del in the panel items list | Edit / remove the selected item (Windows and Linux) |
| Home / End, or typing a name, in a list or closed drop-down | Move to the first or last row, or the next one that starts with the typed text (FLTK) |
| F4 / Alt+Down / Space | Open the focused drop-down (FLTK) |
| Shift+F10 / Menu | Open the focused list's context menu (Windows and Linux); nothing elsewhere |
| Up / Down, mouse wheel | Step the focused number: Duration 0.1 s (Shift: 1 s), bar width and height 1 px (Shift: 10 px); Windows and Linux |
| Arrow keys | Nudge the selected bar in the preview 1 px (Shift: 10 px) |
| Alt+letter | Jump to the underlined field |
| F1 | Keyboard shortcuts (Help menu) |

Use Tools > Options > Text size. Ctrl+Minus steps from 100 % to 90 %;
Ctrl+0 resets to 100 %, also the default and fallback for invalid settings.
At 90 % a 1 px line can fall between device pixels, so editor outlines and
divider lines are drawn with `kit::paint_rect` and `kit::paint_rule`, which keep
every edge visible and inside its box.

Help > Keyboard shortcuts (F1) lists editor-specific actions without a
menu-bar hint ([ShortcutsDialog](#shortcutsdialog)).

## Screen readers

What a sighted person reads, a screen reader says: UI Automation on Windows
(Narrator, NVDA), AT-SPI on Linux (Orca, through `EditorAccessibility`'s
own D-Bus adaptor).

- **Names** are the visible label without its access-key marker ("Profile
  name", "Browse..."). A button without a word (+, −, ...) takes its
  tooltip's words: "New profile", "Delete profile", "More profile actions".
- **Color buttons** add their color to the name: "Fill, color #DDBC17".
  Choose color's palette swatches carry their name and position ("Copper
  #D88E4B, 7 of 24") and the arrow keys move between them.
- **Descriptions:** the hint, reason or warning line that belongs to a
  control, and its tooltip, are its accessible description, so the reader
  says "Active (ms), edit, 0. 0 = off". That covers "0 = off", a disabled
  button's reason, the drag hint and the contrast lines.
- **Announcements:** the outcome of an explicit action (Save, Save as,
  reload, import, export) and every failure, autosave included, are
  announced as they appear in the status line: a UI Automation notification
  on Windows, an AT-SPI announcement on Linux. A successful autosave stays
  silent, since it follows every edit; one whose reload LayerD did not take is a
  warning and is announced. A failure that repeats is announced once, and again
  after the editor has recovered from it, even if the recovery was silent.
- **Order:** a screen reader walks the tab order ([Keyboard](#keyboard)), and
  no information exists only as color, position or a tooltip.

## Contrast themes

With a Windows contrast theme on (`SPI_GETHIGHCONTRAST` reports
`HCF_HIGHCONTRASTON`), the editor sets the preset and Appearance's overrides
aside and paints every role in the theme's system colors, then repaints on
`WM_SYSCOLORCHANGE` and `WM_SETTINGCHANGE`. The overrides stay saved for when
the theme is off.

| Tokens | System color |
| --- | --- |
| `background`, `input` | `COLOR_WINDOW` |
| `panel` (buttons) | `COLOR_BTNFACE` |
| `text`, `secondary`, `subtext`, `verbose`, `border`, and the status colors | `COLOR_WINDOWTEXT` (`COLOR_BTNTEXT` on a button) |
| `disabled` and `divider` (disabled outlines, menu-bar and status-strip lines) | `COLOR_GRAYTEXT` |
| `button_hover`, `row_hover`, `pressed`, and `on_status` | The role's own fill |
| `accent`, `selection`, the focus ring, hover and pressed outlines | `COLOR_HIGHLIGHT` |
| `on_accent`, text on a selected row, and the focus ring on a `COLOR_HIGHLIGHT` fill | `COLOR_HIGHLIGHTTEXT` |

- The primary button, a checked check box and a selected row fill with
  `COLOR_HIGHLIGHT`. Hover and pressed keep the fill and outline in
  `COLOR_HIGHLIGHT`.
- Status glyphs and words carry their meaning alone, as they already must.
- Appearance says "A contrast theme is on, so Windows colors are in use." and
  keeps its controls working.
- The overlay preview stays faithful to the profile.
- The contrast floors are the theme's to meet, so the floor tests run on the
  presets only. The contrast-theme path is tested through a seam that
  reports the theme on, never by changing the system setting.

Linux has no contrast-theme signal; the System preset takes FLTK's palette,
which follows the X resources.

## Components

Each component below carries its rules: Button, Edit, NumberField, DropDown,
CheckBox (and radio), ListRow, EmptyState, Scrollbar, MenuBar,
ContextMenu, Tooltip, StatusStrip, StatusText, Dialog and WindowFrame (Windows
11), and from v2.1 [OverlayPreview](#overlaypreview),
[ShortcutsDialog](#shortcutsdialog), [DiagnosticsDialog](#diagnosticsdialog),
[ColorPicker](#colorpicker), [AppearanceRoles](#appearanceroles) and
[Menus](#menus). One primary button per surface; Dialog has the button order
for each kind of dialog: OK · Cancel · Apply, the Windows order Options
already uses. New controls reuse the existing painters. New FLTK surfaces
use kit metrics; LayerC Calibration uses `native_control_height` and
`DialogLayout`.

The **Screens** pages in [`design-system/`](design-system/index.html) rebuild
four pre-refit Windows surfaces from 96 DPI screenshots, pixel for pixel, out
of these components: the main window with a profile open, Automation, Keyboard
shortcuts, and Appearance with Choose color open. The original screenshots are
in [`design-system/assets/Screenshots/`](design-system/assets/Screenshots/).
Those captures are historical visual references, not the v2 acceptance
baseline. Match the rules above and the Layout and adopted Proposed fixes
instead. The Screens pages still show the pre-v2 editor; new
screenshots will replace them.

The [**Layout** page](design-system/components/MainWindowLayout/preview.html)
draws the main window as it should be laid out: the preview corner over three
settings slots, the grid at half size, and how each overlay kind fills the
slots. The Screens page preserves the earlier layout; v2 main-window work
follows the Layout page.

The [**Proposed** page](design-system/components/ProposedFixes/preview.html)
applies 17 accessibility fixes to those screens, with before-and-after
examples of the rest. Thirteen remain part of the rules in this
document: 1 the overlay contrast line, 2 disabled buttons that say why, 3 the
drag hint, 4 the focus ring on fields, 7 one key column, 8 flat frames, 9 one
control height, 10 screen readers, 12 contrast themes, 14 the Linux focus
ring, 15 Linux outlines, 16 Linux text size and 17 the flash cap. The
selected-tab bar (13) retired with the Tabs component.
5 (access keys in Automation) and 11 (the check box's click
area) were in the code already; 6 (disabled fields) was withdrawn, since the
code keeps the input fill on purpose.

The [Overlay](#overlay) section sets the rules for the in-game overlay, which
follows each profile rather than these tokens.

### AppearanceRoles

Tools > Options > Customize colors... opens the role editor with advanced
colors visible. Reset all is at the left; OK · Cancel at the right. OK returns
the draft to Options. Only Apply or OK in Options saves it.

- **Preset** drop-down at the top left; Show / Hide advanced colors at the
  right.
- **Preview:** a small editor drawn in the current colors: menu bar, profile
  list with a selected row, a labelled field, primary, neutral and disabled
  buttons, a checked box and a status strip with a mark. Clicking a part
  selects its role.
- **Roles and colors:** the Control role list (168 px) at the left; at the
  right, "<Role> colors" with one row per color part the role has (Fill, Text,
  Border, Hover, Selection, Disabled): its label, a color button with swatch
  and hex (132 px), and its contrast as StatusText ("✓ 14.8:1 on fill"). Parts
  a role doesn't have aren't shown. A part that differs from the preset adds
  `accent_2` "Changed". Reset selected sits under the rows.
- **Floors** as in Roles: Text / Fill 4.5:1, Disabled / Fill 3:1, Text / Hover
  4.5:1, Text / Selection 4.5:1. Apply and OK refuse below them, naming the
  role, the pair and the ratio; a contrast theme sets the overrides aside.

The consumer supplies the preset, the roles and their overrides.

Preview:
[`components/AppearanceRoles/preview.html`](design-system/components/AppearanceRoles/preview.html).

### Button

A square fill inside a 1 px outline, label centered; at most one primary per
surface.

- **Neutral:** `panel` fill, `border` outline, `text` label; `button_hover`
  under the pointer, `pressed` while pressed.
- **Primary:** the dialog's default button (`DM_GETDEFID` in LayerC
  Calibration), one per surface (OK, Close). `accent` fill and outline,
  `on_accent` label; `primary_hover` under the pointer, `primary_pressed`
  while pressed (see the blends in [Color](#color)).
- **Pressed in FLTK:** the pressed fill shows while the pointer is held
  down over the button or briefly after Space, Enter or an access key.
  Dragging off a held button shows its rest or hover fill. In System, hover
  and pressed keep the role fill with an `accent` outline, as in
  [Contrast themes](#contrast-themes).
- **Disabled:** `panel` fill kept, `divider` outline, `disabled` label.
- **Why disabled:** when the reason isn't visible nearby, a one-sentence
  `subtext` line under the button says what holds it ("A profile needs at least one
  cooldown.", "A panel needs at least one item."), and the same
  sentence is the button's tooltip and accessible description. The line goes
  when the button is enabled. Never only a tooltip: a disabled control may
  not show one.
- **Color button:** neutral, never primary. The square `swatch` is at most
  16 px before scaling. A 1 px `border` frames it; disabled, the frame is
  `disabled`. The swatch starts `swatch-inset` from the left edge. The
  single-line, left-aligned label starts another `swatch-inset` after it.
  `kit::ColorButton` uses `kit::paint_button` and
  `kit::paint_color_swatch`. Its accessible name reports the swatch color.
- **Focus:** a 2 px ring inside the edge (`paint_focus_ring`): `accent` on
  neutral buttons, `text` on the primary one.
- **Access key:** one letter (`&Browse...`), underlined when Windows shows
  keyboard cues (after Alt, or always with "Underline access keys" on).
- **Size:** scaled `win-control-height` on both platforms. Linux buttons are
  outlined in `linux-outline-panel`.

The consumer supplies the label with its access key, whether it is the
surface's default action, its enabled state and, for a color button, the
color. Real labels: Show advanced, Browse..., Choose running..., Add cooldown,
Remove cooldown, Capture key, Calibrate..., Add..., Edit..., Remove, Move up,
Move down, Position on window, Validate, Close.

Painted by `kit::paint_button` (FLTK on Windows and Linux;
[`painters.hpp`](../src/editor/fltk/kit/painters.hpp)) and
`paint_native_button` (LayerC Calibration). At rest, neutral buttons use
`control_border` of the rest fill in FLTK on both platforms and `border` in
LayerC Calibration.

The preview is a static HTML rendition of these rules; the painters named
above are the source of truth. The Screens pages show it in place.

Preview:
[`components/Button/preview.html`](design-system/components/Button/preview.html).

### CheckBox

A 16 px square box (`checkbox`) with its label 8 px after it; the whole
control, label included, is the click area. Labels that cannot fit on one
line wrap, and the control grows to show every line; the box and focus-ring
metrics stay unchanged.

- **Unchecked:** `input` fill, `border` outline. Under the pointer the fill
  turns `button_hover` and the outline `text`; pressed, the fill is `pressed`.
  In FLTK, System and contrast keep the `input` fill and outline in
  `accent` on hover and press. In System, LayerC Calibration uses the hover
  fill and `text` outline on hover. This is a known difference between the two
  programs.
- **Checked:** `accent` fill and outline with an `on_accent` tick: a 2 px
  mitred line through (4, 9), (7, 12) and (12, 5) in the 16 px box. Under the
  pointer, `accent` blended 40/255 toward the check box role's `text`;
  pressed, `accent` blended 60/255 toward the role's fill. Contrast and FLTK
  System keep the checked fill and outline in `accent`.
- **Disabled:** the role's fill (`background`), `divider` outline, `disabled`
  label; a checked one fills with `divider` and draws its tick in `disabled`.
- **Focus:** a 2 px `accent` ring around the box and its label, on both
  platforms.
- **Radio:** a 16 px circle with an 8 px `accent` dot; disabled, the dot turns
  `disabled`. Runtime diagnostics' Summary / Raw JSON pair uses it
  ([DiagnosticsDialog](#diagnosticsdialog)).

The consumer supplies the label with its access key (&Show text), the checked
state and the enabled state. On Windows and Linux, `kit::CheckBox` and
`kit::RadioButton` use `kit::paint_check_box`. LayerC Calibration uses
`paint_native_check_box` through `NM_CUSTOMDRAW`. The indicator sits beside
the first line of a wrapped label.

The preview is a static HTML rendition of these rules; the painters named
above are the source of truth. The Screens pages show it in place.

Preview:
[`components/CheckBox/preview.html`](design-system/components/CheckBox/preview.html).

### ColorPicker

Choose color, opened from a color button in Appearance, the main window or Add
overlay item. A Dialog with OK · Cancel.

- **Target line** at the top: what is being picked, semibold, then where in
  `secondary`: "Window fill · Graphite / Copper", "Fill · panel iwcs".
- **Palette:** 24 swatches, 8 × 3, 44 × 26 px, 6 px apart, each with a 1 px
  `border`. The chosen swatch takes a 2 px `accent` ring 1 px outside it.
  Arrow keys move between swatches, and each is named for screen readers
  ("Copper #D88E4B, 7 of 24").
- **Custom color:** Red, Green and Blue as NumberFields (0–255, Up and Down
  step) and Hex in the mono face, with the hint "0 to 255 each, or #RRGGBB. Up
  and Down step a value."
- **Current and New:** two 200 × 44 samples side by side showing the role's
  real text on its fill, before and after.
- **Contrast:** one StatusText line for each pair the color takes part in,
  with its ratio and floor: "✓ Text 12.4:1 needs 4.5:1". Below an editor floor
  the line is `warning` and ends "Appearance won't save it."; for an overlay
  color the floors are the Overlay rules and the line only warns.

The consumer supplies the target, its current color and the pairs to check.

Preview:
[`components/ColorPicker/preview.html`](design-system/components/ColorPicker/preview.html).

### ContextMenu

The menu opened by right-click or Shift+F10 on a list row: a flat box drawn
by LayerE on both platforms, with a 1 px `border` outline on `background`
and each item's shortcut right-aligned in `secondary`.

- Items are 24 px tall and `disabled` when unavailable; a 1 px `divider`
  separates groups.
- The current item takes `button_hover` inside a 1 px `accent` outline, as in
  [MenuBar](#menubar).
- Offer the menu bar's group for the row, in the same order, with the same
  verbs and shortcuts but without the noun, because the row is the object:
  Rename (F2), Duplicate and Remove.... Show Ctrl+D on the cooldown row on
  Windows and on the profile row on Linux. Show Del only on Windows, except
  on the panel item row, whose list takes it on both.
- F2 and Del act on the focused list, so they appear here rather than in the
  menu bar.
- Every item has a shortcut or access key, and the menu closes with Esc.

The consumer supplies the items, their shortcuts and enabled states. The items
shown are an example.

The preview is a static HTML rendition of these rules.

Preview:
[`components/ContextMenu/preview.html`](design-system/components/ContextMenu/preview.html).

### DiagnosticsDialog

Tools > Runtime diagnostics: a resizable tool window with a primary Close.

- **Intro** in `subtext`: "LayerD’s health and a one-time snapshot. Nothing is
  kept after this window closes."
- **Summary** as label / value rows, labels in `secondary` in a 120 px column:
  LayerD, Active profile, Visual worker, Last error. LayerD and Visual worker
  lead with a StatusText mark and word: ✓ Connected, ! Quarantined or
  Degraded, ✕ Not connected or Stopped. Not connected adds what to do: "Start
  LayerC to run LayerD, then refresh." A value that doesn't exist yet reads
  "Unavailable" in `disabled`.
- **Details:** a semibold heading with Summary / Raw JSON radio buttons,
  disabled until a snapshot arrives, over a read-only box in mono `verbose`
  (Services, Sessions, Automation faults, overlay item diagnostics and, on
  Linux, X11, capabilities and display). Without a snapshot the box holds an
  EmptyState: "No snapshot yet." and "LayerD reports one while it runs."
- **Buttons:** Refresh snapshot, Retry visual (only while a helper is
  quarantined or a capture is unavailable) and Copy raw JSON (disabled without a snapshot) at the left;
  Close at the right.
- **Source:** `runtime_diagnostics_view` returns each summary row with its
  `StatusKind`, so the marks never come from parsing the text.

The consumer supplies the connection state and the snapshot. The values shown
are sample data.

Preview:
[`components/DiagnosticsDialog/preview.html`](design-system/components/DiagnosticsDialog/preview.html).

### Dialog

The frame every dialog shares: a caption, content with `win-margin` (12 px)
margins and `win-row-pitch` rows, and one row of buttons along the bottom.

- **Order:** OK · Cancel · Apply at the right, the Windows order and the one
  Options uses; a reset button alone at the left. One primary button: the
  default action.
- **Buttons:** 12 px from the bottom and side edges, 8 px apart, every one
  `win-control-height` (26 px) and at least 88 px wide (text plus 24 px when
  longer).
- **Layout:** new and migrated FLTK dialogs use the
  [kit layout](../src/editor/fltk/kit/layout.hpp), starting with Options.
  LayerC Calibration implements these Dialog rules with the native
  `DialogLayout`, which lays out the controls after the resource template
  loads and refits on text-size and DPI changes: measured side labels, native
  control heights, a work-area cap, and a scrollable content viewport with
  the action row fixed below it when the form cannot fit. FLTK refits when
  the body font, effective screen scale or monitor work area changes.
  If the form cannot fit, it scrolls to keep the focused
  control visible while the action row stays in place below it. Hints sit
  under their control in `subtext`, indented to its label. Options measures
  labels and wrapped hints in their own font. Resizable
  dialogs derive their minimum extent from the layout that places their
  content, including wrapped validation text and, where the content has to
  scroll, room for the vertical scroll bar. Import, Export, Automation,
  Detected tasks, Cooldown groups and the Linux calibration window can also
  grow taller. They keep the size the user chose when their content changes.
- **Placement:** content fitting preserves the user's position while the
  visible frame fits its monitor's work area; otherwise it moves only as far
  as needed to keep the frame on that work area. Expanding Appearance must
  keep its bottom actions visible when its content fits the work area.
- **By kind:** Options uses OK · Cancel · Apply,
  with OK · Cancel and a leading Reset all in the nested color editor; tool windows (Automation) use a
  primary Close; messages (Keyboard shortcuts) use a primary OK; a
  confirmation puts its action first as primary, then the alternative, then
  Cancel; an editing dialog names its primary for what it does (Add item, Save
  item, Save cues) before Cancel.
- Enter presses the primary button and Esc presses Cancel or Close.
- **Automation:** Close, Esc and the title-bar button ask "These automation
  changes are not applied yet." (Apply changes · Discard · Cancel) while typed
  text is unapplied. The caption ends in "live trace on" while it records.
- **Automation sentence:** a rule with one trigger, one action and plain values
  shows as a sentence ("When E is pressed, add 1 to Attempts.") over labelled
  rows, one blank each. An empty blank reads "…" in the sentence and "Choose an
  input" in its list; ids and key codes never show. Any other rule keeps its
  text fields under a `subtext` line that says why ("This rule has a
  condition."), and Edit as text fields shows them for a sentence too. Below
  come Try it, its result as a [StatusText](#statustext) line, and a `subtext`
  line that calls it a simulation; then a wiring warning as a `warning` line
  with Jump to binding or Jump to rule. A warning never blocks Apply.
- **Sound cues:** Edit > Sound cues... edits the cues of one cooldown, and the
  caption names it: "Sound cues for Dash — LayerE". Remove cue stands at the
  left; Preview, Save cues (primary) and Cancel at the right.
  - **Lists only select.** Cue picks the cue the fields below belong to, and
    Sound its waveform. What adds or opens something is a button in the field
    column under its list: Add cue, Add rising tone and Add warning and chime
    under Cue, Browse for WAV file... under Sound. The WAV file entry stays
    disabled until a file is chosen, so keys on the closed list skip it.
  - **Hints** under those buttons say what holds: why a full cooldown takes no
    more cues, how long the WAV file is, or that a missing or damaged one plays
    a sine tone instead. Saving keeps the reference to a missing file.
  - **Unsupported cue:** one from a newer LayerC keeps its row. Its fields are
    blank and disabled, the hint says why, and Remove cue still works.
  - **Refusals** name the field and what it takes ("Offset (ms) must be a whole
    number from -600000 to 0."), then return to it with its text selected.
  - **Preview** failures say why the sound did not play and what to do, never a
    fault code, and appear on their own. Closing the dialog stops the sound.
- **Sound settings:** Sound volume (0 to 100 %) and Mute sound cues apply to
  every profile on the computer and to Preview. When the saved values are
  unusable, Options and Preview say why and which values LayerC uses instead.
  Only Repair settings writes them; after Cancel, Options leaves both out.

The consumer supplies the caption, the content and which kind of dialog it is.
The preview is the real Options dialog laid out by these rules.

The preview is a static HTML rendition of these rules; the painters named
above are the source of truth. The Screens pages show it in place.

Preview:
[`components/Dialog/preview.html`](design-system/components/Dialog/preview.html).

### FilePathDialog

When capture exclusion is requested, the Windows FLTK editor offers a
typed path before opening the separate Windows file dialog. Use the request
title as the caption. The warning names what screen capture can show and
offers the two ways to choose a file; a warning mark leads the measured
wrapped text. The warning describes the empty File path input. Do not put a
start directory or example containing a user path anywhere in the dialog.

- **Layout:** use the editor's input and button heights. Keep the warning
  and inline reason rows in place, including when there is no reason. Right
  align the request action (primary) · Open file dialog... · Cancel.
- **Refusal:** until capture exclusion is verified, typing and the primary
  action are off. On refusal, keep the reason visible and use it for the
  disabled action's tooltip and both disabled controls' accessible
  descriptions. Focus Cancel on refusal and File path on verification.
- **Interaction:** all actions and File path have access keys. Enter invokes
  the enabled primary; Esc cancels. Opening the Windows file dialog requires
  explicit consent. An invalid path gets an inline reason led by the `no`
  glyph; the reason and its announcement never repeat the path, and the
  announcement carries no glyph character. Replacing a file keeps the path in the
  same dialog and uses Replace (primary) · Back · Cancel.

No static preview: the Windows dialog's verified and refused states depend
on capture exclusion at runtime.

### DropDown

A drop-down list painted like an Edit: square, `input` fill, 1 px `border`
outline, text inset 8 px, with a chevron centered in a `win-chevron-zone` (26
px) zone at its right.

- **Height:** scaled `win-combo-height` (23 px at a 12 px body), not
  `win-control-height`.
- **Hover and open:** `row_hover` fill.
- **Focused or open:** a 2 px `accent` ring (`focus-width`) in place
  of the 1 px outline, as on an [Edit](#edit).
- **Disabled:** the window's fill (`background`), `divider` outline,
  `disabled` text and chevron.
- **The list itself** keeps the dark theme.
- **System and contrast in FLTK:** in System and
  [contrast themes](#contrast-themes), the fill stays and hover uses an
  `accent` outline.
- **Closed list in FLTK:** Up, Down, Home, End and typing a name change the
  value without opening the list and skip disabled entries. Space, F4 and
  Alt+Down open it. Tab leaves the field.

The consumer supplies the options, the current value, a label and the enabled
state. Painted by `kit::paint_dropdown` (FLTK on Windows and Linux;
[`painters.hpp`](../src/editor/fltk/kit/painters.hpp)) and `paint_flat_combo`
(LayerC Calibration).

The preview is a static HTML rendition of these rules; the painters named
above are the source of truth. The Screens pages show it in place.

Preview:
[`components/DropDown/preview.html`](design-system/components/DropDown/preview.html).

### Edit

A single-line text field: `input` fill in a 1 px `border` outline, text inset
6 px and vertically centered.

- **Focus:** a 2 px `accent` ring (`focus-width`) in place of the 1 px
  outline, on every surface and both platforms.
- **Disabled:** `input` fill kept, so it still reads as a field; `divider`
  outline, `disabled` text. Read-only edits keep the same fill.
- **Long values** such as an application path show their end, so the file name
  stays visible; the tooltip carries the full value.
- **Hint in an empty field** (FLTK `HintedInput`): one line in `subtext` where
  the text would start, cut with "…" when it does not fit. Application keeps it
  beside the caret; the Automation fields and Hex hide it on focus. On a custom
  fill where `subtext` falls below 4.5:1 it uses the field's own text color.
  Disabled fields show none. It is never the value, and the tooltip says the
  same or more.
- **Size:** scaled `win-control-height` on both platforms; in the main window,
  at most `win-field-cap` wide.
- **Label:** in FLTK Options and the Add/Edit overlay item dialogs, the row
  label sits to the left in `secondary`, shares the row height and carries the
  field's access key (such as Profile &name). The FLTK side label also names
  its field for screen readers. The remaining Linux dialogs keep their labels
  above the fields (`FL_ALIGN_TOP_LEFT`); the main window uses label-left
  rows. LayerC Calibration also puts its labels to the left, sharing the row
  height.

The consumer supplies the value, the label and the enabled state. Never round
the corners or change the fill on focus: the ring is the whole focus signal.
Painted by `kit::paint_field` (FLTK on Windows and Linux;
[`painters.hpp`](../src/editor/fltk/kit/painters.hpp)) and `paint_flat_frame`
(the frame in LayerC Calibration). At rest, FLTK uses `control_border` of the
rest fill on both platforms; LayerC Calibration uses `border`.

The preview is a static HTML rendition of these rules; the painters named
above are the source of truth. The Screens pages show it in place.

Preview:
[`components/Edit/preview.html`](design-system/components/Edit/preview.html).

### EmptyState

What an empty list shows: centered inside the list, one `secondary` line
saying what is missing and one `subtext` line saying how to add it.

- Use the words of the control that adds the thing: "Choose a preset above and
  press New."
- Never leave a list blank, and never put the explanation beside the list
  instead of in it.

The consumer supplies the two lines.

The preview is a static HTML rendition of these rules.

Preview:
[`components/EmptyState/preview.html`](design-system/components/EmptyState/preview.html).

### ListRow

A row in a list on `input`: `row_hover` under the pointer, `selection` with a
3 px `accent` rail (`accent-rail`) on its left edge when selected.

- **Keyboard focus:** the focused list gets a 2 px `accent` bottom edge, and
  its focused row a 2 px `accent` ring in place of the rail.
- **Profile rows** (`win-profile-row`, 21 px): a square CheckBox, the profile
  name in `text`, its executable in `secondary`, and an "Off" tag in
  `secondary` at the right when the profile is switched off. "Off" is a state,
  so it never uses `disabled`. The executable shows only where it fits beside
  the name. Clicking the check box, or Space on the focused row, turns that
  profile on or off without opening it; the rest of the row opens it. Rows
  sort by name and then executable, ignoring case, on start and after Save,
  import and delete. An autosave or a check box leaves them in place.
- **Item rows** (`win-list-row`, 27 px): cooldowns ("Dash · 6.5 s · Shift +
  C"), panel items ("Cooldown: Dash"), control roles. Text starts at
  `list-text-inset` from the rail.
- **Cut text** ends in "…" in both FLTK editors, and the pointer over a cut
  row shows the whole row as its [Tooltip](#tooltip).
- **Panel items:** a double-click or F2 opens the item, and Del removes it.
  While the matching button is disabled, the key does nothing.
- The list is inset 1 px inside its `border` outline.
- `text` reads at 9.7:1 or more on `selection` in every preset.

The consumer supplies the rows, the selected row, the focused row and the
hovered row. Both FLTK editors use `kit::paint_list_row`, and
`kit::paint_check_row` for profile rows, through
[`kit::ListBrowser`](../src/editor/fltk/kit/list_browser.hpp). In System and
contrast themes, hover draws an `accent` outline and keeps the fill unless
System has an authored Hover. Contrast themes ignore color overrides.

The preview is a static HTML rendition of these rules; the painters named
above are the source of truth. The Screens pages show it in place.

Preview:
[`components/ListRow/preview.html`](design-system/components/ListRow/preview.html).

### MenuBar

A `background` strip with a 1 px `divider` line along its bottom: File, Edit,
Tools, Help. A title under the pointer takes `button_hover`.

- **The menus:** File, Edit, Tools, Help, each command in one of them;
  Menus lists their contents and the context menus. Sentence case throughout.
- **Shortcuts** sit right-aligned in each item, in `secondary`.
- **What the keyboard acts on** also takes a 1 px `accent` outline, in every
  theme: the open menu's title, a title in keyboard mode, and the current item
  of an open menu, which the pointer and the arrow keys share. `button_hover`
  is 1.4:1 on `background`, too little to follow by keyboard; the outline is at
  least 3:1 on both fills in every preset. A check mark says that a setting is
  on, never that its row is current.
- **System and contrast themes:** hover draws an `accent` outline and
  keeps the fill unless System has an authored Hover.
- **Drop-down menus:** LayerE draws outlined flat boxes on both platforms. A
  check mark or radio dot keeps 8 px (`win-gap-dialog`) before the text, as a
  check box does. A menu with a check or radio item keeps that column in every
  row, checked or not, so no label moves when a setting changes; menus without
  one don't have it.
- **Titles** keep 8 px (`win-gap-dialog`) on each side of the text, room for the
  fill and the outline. They sit wider apart than on a native Win32 bar.
- **Reasons:** where a disabled command's button gives a reason, its menu item
  gives the same one in its accessible description. The menu also shows it at the
  right where the item has no shortcut there.
- **Text:** `text`, in the body style.

The consumer supplies the menu titles and their commands.

The preview is a static HTML rendition of these rules; the painters named
above are the source of truth. The Screens pages show it in place.

Preview:
[`components/MenuBar/preview.html`](design-system/components/MenuBar/preview.html).

### Menus

Every command has one home in the menu bar; a context menu is that command's
group for the row you clicked.

- **File:** every profile command, since the profile is the document: New
  profile (Ctrl+N), Duplicate profile, Rename profile, Turn on / Turn off
  profile, Delete profile... · Save (Ctrl+S), Save as... (Ctrl+Shift+S) ·
  Import pack or JSON..., Export JSON..., Export pack... · Open profiles
  folder · Exit.
- **Edit:** Undo (Ctrl+Z), Redo (Ctrl+Shift+Z or Ctrl+Y) · Add cooldown,
  Duplicate cooldown, Rename cooldown, Remove cooldown..., Sound cues..., Edit
  groups... ·
  Add item..., Edit item..., Automate item..., Move up, Move down, Remove
  item... · Split grouped bars · Bindings and Panels. Bindings contains Add key,
  Add mouse, Capture key..., HID binding... (Windows only) and Remove binding.
  Panels contains Add panel, Remove panel..., Choose colors... and Position on
  window.
- **Tools:** Options... (Ctrl+,), Automation... · Detected tasks...,
  Runtime diagnostics....
- **Help:** Keyboard shortcuts (F1) · About LayerC Editor.
- **Context menus** for profile, cooldown, binding, panel and panel item rows,
  and empty profile space (New profile, Import pack or JSON...). They use the menu bar's
  verbs, order and shortcuts, without the noun, because the row is the object:
  Rename, Duplicate, Remove....
- **Shortcuts shown:** keys that always do the same thing appear in the menu
  bar; F2 and Del act on the focused list, so they appear in context menus and
  in Keyboard shortcuts. Ctrl+D duplicates a cooldown on Windows and a
  profile on Linux. Group focus shortcuts appear only in Keyboard shortcuts.
- **Access keys** are unique within each menu (Duplicate cooldown takes C,
  since U is Undo's).
- **Words:** Delete takes a file off disk (profiles); Remove takes something
  out of a profile (cooldowns, panel items). "..." marks an item that opens a
  window or a confirmation.

The consumer supplies the commands and their enabled states. Both FLTK
editors build the menus from the same command registry.

Preview:
[`components/Menus/preview.html`](design-system/components/Menus/preview.html).

### NumberField

An Edit that holds a number: same fill, outline, focus ring and size, with no
spin arrows.

- **Stepping:** Up/Down or the mouse wheel. Duration steps 0.1 s (Shift: 1 s);
  bar width and height step 1 px (Shift: 10 px). The control's tooltip and
  accessible description give the step and its Shift multiplier.
- The unit goes in the label, not the field: "Duration (s)", "Active (ms)".
- Explain a special value with a `subtext` hint after the field: "0 = off".
- On an invalid value, keep the person's text and say why in a `no` line under
  the field; the status line says "Not autosaved — finish the invalid field."
  An explicit step with no usable number starts from the stepping minimum.

The consumer supplies the value, its step, range and unit. Both FLTK editors
use [`kit::NumberField`](../src/editor/fltk/kit/number_field.hpp) and expose the
valid edited value and its range to UI Automation or AT-SPI.
Painted by `kit::paint_field` (FLTK on Windows and Linux;
[`painters.hpp`](../src/editor/fltk/kit/painters.hpp)).

The preview is a static HTML rendition of these rules; the painters named
above are the source of truth. The Screens pages show it in place.

Preview:
[`components/NumberField/preview.html`](design-system/components/NumberField/preview.html).

### OverlayBar

The in-game bar in a profile's own colors, checked against the Overlay rules:
text 4.5:1 on fill and background, marks 3:1 on the background.

- **Example profile** (from the repository README): fill #50BAC8, background
  #202A31, border #80D8E8, text #F1F5F7. Its text is 2.08:1 on the fill;
  #141414 is 8.07:1.
- **iwcs:** text #F1F5F7 on fill #DDBC17 is 1.70:1; #141414 is 9.90:1.
- **Contrast line:** under the Fill, Background, Border and Text buttons, while
  a pair is below its minimum, one `warning` line names the pairs and the
  target: "! Low contrast. Text is 1.7:1 on Fill and 1.9:1 on Background;
  aim for 4.5:1." A Border below 3:1 on Background adds "Border is 1.4:1 on
  Background; aim for 3:1." The line goes once every pair passes; it never
  changes the profile or blocks a save. Turning Show text off ends the text
  warning but keeps its room, so the settings row stays under the pointer.
- **Choose color** opened from those buttons shows the lowest ratio the color
  makes against its partners: Text against Fill and Background, Fill and
  Background against Text, Border against Background. "! Contrast with Fill:
  1.7:1; aim for 4.5:1."

The consumer is the overlay renderer; the profile supplies every color and
size. Item shapes in the preview are illustrative.

The preview is a static HTML rendition of these rules.

Preview:
[`components/OverlayBar/preview.html`](design-system/components/OverlayBar/preview.html).

### OverlayPreview

How the editor shows the overlay: in Add overlay item and Edit overlay item,
at actual size, and in the main window's preview corner. It draws like
`overlay_render.cpp`, not in the editor's tokens, so what you see is what the
game shows, vivid colors included.

- **One painter.** The preview uses the overlay's own geometry
  (`panel_geometry`, `bar_geometry`, `item_pip_layout`) and metrics: Segoe UI
  Semibold 14 pt labels on one line, centered and cut with an ellipsis; bar
  corners `corner_radius` 8 and fills `fill_radius` 6 (RoundRect ellipse
  sizes); cards 78 × 72; pips 8 px apart by 3 px; a grouped bar as a track
  with a 2 px inset fill; the selected panel outlined 2 px #E0A15A, the
  renderer's edit-mode pen. Never a second drawing of the overlay.
- **Item dialog.** Fields in one column at the left: Kind, Source, Label
  (Custom check box and its edit), the kind's own fields (Timer source,
  Counter max and Display, Flash (Hz), Interval), then Color. The preview sits
  at the right in a 300 × 150 well at 1:1, with the panel named under it
  ("Panel “Buffs” · card · row").
- **Show** picks the state: Ready or Cooling (cooldown); Running or Stopped
  (timer); a value (counter); Lit, Lit flashing or Off (indicator);
  Unavailable for every kind. **Backdrop** picks Dark or Bright, to check the
  overlay over a light game.
- **Motion.** A cooldown plays its duration and an indicator flashes at
  min(flashHz, 3) Hz. Both stop when Windows' Show animations is off
  (`SPI_GETCLIENTAREAANIMATION`); Linux starts still. Show still picks any
  state by hand.
- **Readability lines** under the preview, one StatusText line each, warning
  but never blocking ([Overlay](#overlay)): text against fill and against
  background at 4.5:1, marks against background at 3:1, and a label cut to fit
  ("“Shield up” is cut to fit the 78 px card.").
- **Color:** a color button showing the item's hex, starting as the panel's
  fill (`OverlayItem::color`); Choose color opens with the overlay floors.
- **Buttons:** Add item when adding, Save item when editing, as the primary;
  then Cancel.
- **Preview corner:** the same painter scaled into the target frame, with the
  selected item at actual size under it.
- **Screen readers:** the preview is one image whose description names the
  item, its state and any readability line.

The consumer supplies the profile, the panel, the item and the state to show.
The overlay colors in the preview are sample profiles.

Preview:
[`components/OverlayPreview/preview.html`](design-system/components/OverlayPreview/preview.html).

### Scrollbar

A thin, square scrollbar inside lists and the preview: a 12 px track in
`input` with a 1 px `divider` edge, and a 6 px `border` thumb (3.5:1 on
`input`) that turns `secondary` under the pointer. In a Windows contrast
theme, hover uses `COLOR_HIGHLIGHT`; if it matches the track or resting
thumb, a `COLOR_WINDOW` outline inside the thumb marks hover instead.

- No visible arrow buttons and no rounded thumb. On both FLTK platforms, the
  shared scrollbar painter keeps the toolkit's line-step hit areas at the ends
  of long tracks and uses the same thumb position as its drag handling.
- Lists scroll rather than overlap when the window is small, as the Linux main
  window already does.
- Keyboard: arrow keys move the selection and the list follows it; Page Up and
  Page Down move a page, and Home and End go to the first and last row.

The consumer supplies the scroll range and position.

The preview is a static HTML rendition of these rules.

Preview:
[`components/Scrollbar/preview.html`](design-system/components/Scrollbar/preview.html).

### ShortcutsDialog

Help > Keyboard shortcuts (F1): a message Dialog with a primary OK.

- **Groups:** Main window, Text size, In a list, In a field or the preview.
  Use two side-by-side columns without scrolling at standard size; reflow
  when constrained. Align actions after the widest keys in each column.
  Do not repeat menu navigation, shortcuts the menu bar shows or universal
  form keys. A menu command's second key (Ctrl+Y for Redo) is listed.
- **Key chips:** each key in a square chip, `panel` fill inside a 1 px
  `border`, 20 px tall with 6 px side padding, body text; "+" and "/" between
  chips in `secondary`.
- A `subtext` line under the list for input that isn't a key: "The mouse wheel
  steps a focused number like Up and Down."
- **Source:** both FLTK editors use `shortcut_help` in `editor_commands.cpp`.
- **Keyboard and screen readers:** the arrow keys, Page Up / Page Down and
  Home / End scroll the read-only reference. Each row reads as one item,
  "Ctrl+Shift+S, Save as..."; chips are drawn, not separate controls.

The consumer supplies the command table.

Preview:
[`components/ShortcutsDialog/preview.html`](design-system/components/ShortcutsDialog/preview.html).

### StatusStrip

The main window's bottom strip: `background` fill, a 1 px `divider` line along
its top, `secondary` text, `win-status-strip` (28 px) tall. It is outside the
scrolling content, so it always shows.

- **Left:** the outcome of the last action ("Ready — connecting to LayerD.").
  A failure or a warning leads with its glyph; a result that worked is only
  text.
- **Above it:** a notice for each standing fault, in full and wrapped: an
  unreadable module, a capture or timer warning, or missing accessibility
  support. It goes when its cause does and never hides the outcome.
- **Right:** on Windows the visual recognition state, then LayerD state
  ("Visual recognition: connecting", "LayerD: not running"). A live draft that is
  paused, unavailable or failed comes before them. "LayerD: connected, limited"
  means a capability is degraded. The states take the width they need, up to
  three fifths of the strip.
- **One line each.** Text that does not fit ends in an ellipsis. The tooltip,
  Ctrl+C and a screen reader give the full message, LayerD's capability report
  included. Runtime diagnostics requests a snapshot on open and on Refresh
  snapshot, and brings the strip up to date with it.

- **With the status colors:** each state leads with its glyph and status word:
  ✕ LayerD: not running in `no`, ✓ LayerD: connected in `yes`, … Visual
  recognition: connecting in `accent_2`. The action outcome on the left stays
  `secondary`. StatusText shows it.

The consumer supplies the messages and each state's `StatusKind` (see
StatusText). On Windows the strip follows LayerD's visual recognition state while
the editor is connected; a change LayerD sends by itself is not announced.
Explicit outcomes and failures are announced ([Screen readers](#screen-readers)).
`status_strip.cpp` paints the strip in both FLTK editors.

The preview is a static HTML rendition of these rules; the painters named
above are the source of truth. The Screens pages show it in place.

Preview:
[`components/StatusStrip/preview.html`](design-system/components/StatusStrip/preview.html).

### StatusText

A status or information message: a glyph and a semibold status word in `yes`,
`no`, `warning` or `accent_2`, then the message.

- **yes ✓** worked or healthy; **no ✕** failed or stopped; **warning !** works
  but needs a look; **accent_2 …** neither good nor bad (in progress, notes,
  links).
- **Glyphs** are the drawn ones from the Glyphs group, `status-glyph` (12 px
  at a 12 px body), in the status color; never font characters.
- The glyph or word is required: the hue alone is not enough under red–green
  color blindness, and `no` matches Copper's accent in lightness.
- **In a validation or log box:** glyph in the status color, the message in
  `text`, detail lines in `verbose` (mono).
- **On a selected row:** only the glyph keeps its color; the message is
  `text`.
- **As a fill** (a pip or badge): the status color with `on_status` text.
  Never a control fill, focus or selection.
- **Hints** next to fields use `subtext`, not a status color.

The consumer supplies a `StatusKind` (`src/editor/common/status_kind.hpp`:
`success`, `failure`, `warning`, `information` or `none`) and the message. The
kind is assigned where the outcome is known and carried beside the message;
renderers never read it back from the text. LayerD sends its visual
recognition state as text only, so the Windows editor reads that one known
vocabulary in `visual_runtime_status_kind`, and anything it does not know is
`information`. In both the Windows and Linux FLTK editors, `EditorStatusMark`
draws the kind with `kit::paint_status_glyph`. The adjacent text carries the
accessible message; the decorative glyph is not a second tab stop or
announcement.

The preview is a static HTML rendition of these rules.

Preview:
[`components/StatusText/preview.html`](design-system/components/StatusText/preview.html).

### Tooltip

FLTK draws the tooltip in both the Windows and Linux editors. It uses the
`toolbar` role's fill and text and the current body size. The wrapping budget
includes the scaled margins: `tooltip-max` is 360 px at a 12 px body. The
preview approximates the toolkit's drawing.

- **Where it is used today:** New profile (Ctrl+N), Delete profile, More
  profile actions, Show advanced (what it reveals, Ctrl+Shift+A), the
  application path (the full path), Browse... ("Choose the game's .exe file"),
  Choose running..., Duration ("Up/Down or the mouse wheel step 0.1 s (Shift:
  1 s)"), Capture key, HID binding, Position on window, the preview ("Drag the
  selected bar. Arrow keys nudge it 1 px (Shift: 10 px).") and bar width and
  height.
- **Cut list rows** show their whole text while the pointer is over them.
- **Disabled buttons** carry their reason as the tooltip ("A profile needs at
  least one cooldown."), with the same sentence shown under the button
  ([Button](#button)).
- Write it as one sentence or a fragment; shortcuts in parentheses. Never put
  the only copy of an instruction in a tooltip.
- Give the same text to the control as its accessible description.

The consumer supplies the text and the control it belongs to.

The Screens pages show the tooltip in place.

Preview:
[`components/Tooltip/preview.html`](design-system/components/Tooltip/preview.html).

### WindowFrame

On Windows, DWM draws the frame. LayerE requests a dark caption with menu
role colors, a `divider` border and square corners (`DWMWCP_DONOTROUND`).
On Linux, the window manager draws the frame. Neither has a kit preview.

The main window's caption on Windows starts with the profile, so a narrow
taskbar button still shows it: "* Raid (unsaved) — LayerE — Windows editor".
On Linux it ends with it: "LayerE — Linux editor — Raid (unsaved) *". The star
marks unsaved changes; "(unsaved)" marks a profile that has no file yet.

## Overlay

The in-game overlay draws each profile's panels in that profile's own colors,
sizes and corner radius, not in the editor's tokens. These rules keep any
profile readable; the editor checks them while colors are picked and warns,
without blocking. They cover the Win32 and X11 overlays, Wayland/GNOME frames
and the editor's overlay preview, which must stay faithful to the profile.

### Readability

- **Text** reads at 4.5:1 or more against the bar's `fillColor` and against
  its `backgroundColor`. When a light text color fails, suggest #141414. The
  repository [README](../README.md)'s example profile shows the problem:
  #F1F5F7 on #50BAC8 is 2.08:1, and #141414 on it is 8.07:1.
- **Marks** (counter pips, indicators, the bar's edge) reach 3:1 against
  `backgroundColor`.
- **Size:** text at least 12 px at the 1920 × 1080 reference the preview uses
  without a live target.
- **Flashing:** an indicator flashes at 3 Hz at most, the limit WCAG 2.3.1
  sets at three flashes per second. Profiles keep loading and saving
  `flashHz` 0 or 0.5–4 unchanged, so no profile breaks; every renderer
  flashes at min(`flashHz`, 3) through one core helper. The editor's field
  accepts 0 or 0.5–3; a loaded value above 3 stays in the profile and shows
  a drawn `warning` glyph beside "Flashes at 3 Hz; faster flashing is capped."
- **Lit cards:** text on a lit indicator card is #141414 when the item color's
  luma (299R + 587G + 114B) is at least 140000, else the card text #E4E8EC:
  the `on_accent` rule, so a light item color stays readable (#141414 on
  #60B0FF is 8.0:1).
- **Missing data** shows an unavailable row, never a made-up zero.

### What a profile sets

| Field | Meaning |
| --- | --- |
| `width`, `height` | Bar size in device-independent pixels, scaled with the target's client area |
| `fillColor` | The filled part of a bar |
| `backgroundColor` | The unfilled part, behind text |
| `borderColor` | The bar's edge |
| `textColor` | Labels and values on the bar |
| `hideWhenReady` | Hide a cooldown bar when it is ready |
| `anchorX`, `anchorY` | Panel position as a fraction of the target window |
| `corner_radius` | The panel's corners; the only rounded drawing the editor makes |

### Item kinds

| Kind | Source | Shows |
| --- | --- | --- |
| `cooldown` | `cooldownId` | Remaining time and charges |
| `timer` | an automation `timerId`, or `cooldownActive` with a `cooldownId` | Time left, or a stopped row |
| `counter` | a numeric `variable`, optional `max` | A number, or pips when `max` is a whole number from 1 to 8 |
| `indicator` | a boolean or number `variable` | Lit while true or nonzero; may flash |

A typed panel holds 1 to 32 items; a profile holds at most 64 panels. In the
editor's main window every kind fills the same three settings slots (source,
detection, look) under the preview corner; the [Layout
page](design-system/components/MainWindowLayout/preview.html) has the table.
The [OverlayBar preview](design-system/components/OverlayBar/preview.html)
shows these rules on the example profile.

### Editor preview

The editor draws the overlay with the renderer's own painter and metrics, at
actual size in Add overlay item and scaled in the main window's preview corner
([OverlayPreview](#overlaypreview)). Two backdrops stand in for a game: Dark,
a vertical blend #152029 → #1F2D27 → #3A3324, and Bright, #A9CBE5 → #DCE8D4 →
#CDB88B. They are preview constants, not editor tokens. The selected panel
takes the renderer's edit-mode outline, 2 px #E0A15A.

## Known deviations in the shipped editor

- Stock input text does not use kit disabled ink. The editor uses the kit's
  editor fields when it deactivates a field.
- Kit color-button labels fall back to the Labels role's Disabled color.
  The main window's are inactive only while no panel is selected.
- A lit indicator card keeps #E4E8EC text: 1.9:1 on #60B0FF. Don't copy it;
  the rule is under [Overlay](#overlay).

The other v2 changes are in the code. Platform and physical evidence limits are
listed under [Verification](#verification).

## Implementation map

The paths below are under `src/editor/fltk/`. LayerC Calibration on Windows
paints with the shared native painters in
`src/platform/win32/native_controls.cpp` and `native_theme.cpp`, and lays out
its window with `src/calibration/dialog_layout.hpp`.

| Concern | Shared FLTK editor |
| --- | --- |
| Tokens, roles and themes | `editor_appearance.cpp` resolves tokens and role parts; `appearance_window.cpp` applies them. `platform/win32/window_chrome.cpp` applies DWM colors; Linux keeps its window manager's frame. |
| Fonts, metrics and layout | `editor_style.cpp` applies the desktop font. `kit/metrics.cpp` scales the Windows metrics from that body size, and `kit/text_scale.cpp` owns text-size choices. `kit/layout.cpp` supplies the grid and button row. |
| Main window | `main_window_layout.cpp` places the regions and sizes the window, `editor_pages_layout.cpp` places each group's rows, and `status_strip.cpp` owns the status strip and the notices above it. |
| Control painting | `kit/painters.cpp`, `kit/check_box.cpp`, `kit/color_button.cpp`, `kit/list_browser.cpp`, `kit/number_field.cpp`, `kit/scrollbar.cpp` and `kit/tooltip.cpp`; the widget adapters use the painters through `editor_style.cpp`. |
| Menus and keyboard | `editor_menus.cpp` builds the five menus, `kit/menus.cpp` paints them and `editor_popup.cpp` tracks them. `editor_commands.cpp` owns the commands and shortcut rows. `kit/access_keys.cpp` and `kit/dialog_keys.cpp` own cue visibility and dialog keys. |
| Contrast checks | `editor_appearance.cpp` checks role parts and painted pairs; `appearance_window.cpp` applies refusal and focus. `editor_color_chooser.cpp` previews a candidate without committing it and shows the consumer's contrast pairs. Windows contrast-theme colors come from the platform; Linux retains the System preset. |
| Status and shortcuts | `kit/status.cpp` draws status marks. `diagnostics_window.cpp` presents typed status rows and snapshot details. `shortcuts_window.cpp` groups the registry’s shortcut rows and draws their keys with `kit/key_chip.cpp`. |
| Overlay preview | `editor_preview.cpp` draws the profile using shared overlay geometry, not editor chrome colors. `panel_item_dialog.cpp` holds the item preview with its Show, Backdrop and Color choices and its readability lines. |
| Startup | `main.cpp` calls `install_editor_style()` before any widget. |

Both platforms use `src/editor/common/editor_color.hpp` for color calculations
(`rgb_contrast_ratio`, `rgb_hue_degrees`, `rgb_accent_2`, `rgb_on_accent`); toolkit
color conversion and resources stay in their platform adapters.

## Not yet in the code

The v2 changes are in the code except this one:

- **Lit cards ([Overlay](#overlay)):** `overlay_render.cpp`, the X11 overlay
  and the editor preview pick #141414 for a lit card's text when the item
  color's luma is at least 140000, through one core helper.

The implementation map identifies the production helpers; the tests and
rendered checks below cover each change.

## Rules for changes

- Change a token or metric at its single source; never hard-code a color,
  radius or control height in a dialog.
- New controls reuse the painters. New FLTK surfaces use
  [kit metrics](../src/editor/fltk/kit/metrics.hpp) and
  [kit layout](../src/editor/fltk/kit/layout.hpp). In LayerC Calibration, use
  `native_control_height` and `DialogLayout`; never a local control height.
- No `RoundRect`, rounded regions or rounded FLTK box types in editor chrome.
  The overlay preview is the only rounded editor drawing, and it follows the
  profile.
- Accessibility names, tab order and keyboard paths are part of the design:
  restyling must not rename, reorder or hide controls.
- A visual change updates `DesignSystem.md` and its version in the same
  commit, and is checked against these rules in rendered screenshots of both
  platforms.
- Keep the System theme working on both platforms; it is the escape hatch.
- Give every status message its `StatusKind` where the outcome is known and
  pass it with the text. Never pick a glyph or status color by searching the
  message text: a message can mention "saved" or "active" while reporting a
  failure.
- Check contrast by test, not by eye: the floors in [Where each color may
  go](#where-each-color-may-go) belong in `layerc_native_theme_tests` for the
  native theme and in the editor model tests for the editor and its outlines
  (`layerc_windows_fltk_model_tests`, `layerc_linux_editor_model_tests`).

## Verification

1. Build: `cmake --build build/vs2026 --config Release --target layere
   layercal layerc_native_theme_tests layerc_appearance_contrast_tests
   layerc_calibration_tests layerc_windows_fltk_model_tests
   layerc_windows_fltk_widget_tests`; Linux through
   `tools/linux-gui/build.sh` (see [`Linux.md`](Linux.md)).
2. Tests: the Windows suites above,
   `layerc_linux_editor_model_tests` (tokens, outlines, font parsing) and
   `layerc_linux_editor_widget_tests` under an X display (layout, System theme
   restore, small-window scrolling, offscreen focus/tab/glyph painting).
3. Rendered check with cua-driver window screenshots: main window empty and
   populated, Automation, Appearance, Options, Detected Tasks; on Linux the
   main window and Appearance under WSLg or a real X11 desktop. Compare
   against the rules above and the previews in
   [`design-system/`](design-system/index.html), not against memory.
   - If WSLg host input is unavailable or a verified no-op, drive keyboard
     input from inside the distribution (`xdotool windowactivate <id>;
     xdotool key <keys>`). `windowfocus` alone is not sufficient. Inspect
     each modal transition before sending the next action.
4. Run `python tools/check_design_system.py` and
   `python -m unittest discover -s tools/tests -p test_design_system.py`.
   The first command checks token agreement, color and square-chrome rules,
   control metrics and Writing rules; the tests plant violations to check
   that those classes fail. CI runs both in `ci.yml`'s `workflow-lint` job.
5. The XSETTINGS font path needs a desktop with a settings manager (GNOME,
   KDE); WSLg and Xvfb exercise only the fontconfig fallback. Real Narrator or
   Orca speech, actual contrast-theme settings and GitHub CI need their own
   observed evidence; seam tests and local captures do not establish it.

## Revert or reimplement

- **Inspect:** `git show design-v1-square-native` is the complete v1
  implementation; once v2 lands, `git diff design-v1-square-native
  design-v2-accessible -- src/` is its source delta.
- **Revert the look:** `git revert` the v2 commit restores v1; resolve
  conflicts in the files of the implementation map, then rerun the
  verification above.
- **Reimplement elsewhere** (a new toolkit, branch or rewrite): apply the
  tokens, typography and geometry tables and the component rules; port the
  painters listed in the implementation map; keep the tests named above
  passing, including the Linux helper tests for outlines and font parsing.
- **Evolve:** bump the version here, describe what changed and why under a
  "Changes from" section, tag the commit `design-vN-<name>`, keep the previous
  tag for comparison, and re-export [`design-system/`](design-system/) from
  the design system.
