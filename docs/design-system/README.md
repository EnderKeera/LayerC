# LayerE design system: visual reference

Static HTML previews were exported from the LayerE design system on 2026-11-16 (v2.1 draft); the token table and component READMEs match [`../DesignSystem.md`](../DesignSystem.md) v2.4.0 (2026-12-27). The HTML previews still show the earlier View menu, Tools > Appearance and the one-column Keyboard shortcuts. [`../DesignSystem.md`](../DesignSystem.md) is the source of truth; this folder shows it. When the two disagree, the document wins.

- [`index.html`](index.html) — every control and screen, with a Copper / Teal / Plum / Slate switch. Open it in a browser; it works offline.
- [`tokens.json`](tokens.json) — every color, size, spacing and type token with its use. [`tokens.css`](tokens.css) is generated from it for the previews.
- `components/<Name>/` — `preview.html` and, for controls, `README.md` with the rules.
- `assets/` — the app icons (Logos), the four status glyphs (Glyphs) and the 96 DPI screenshots the Screens previews are measured from.

Limits:

- Previews are static HTML, not the GDI or FLTK painters; text renders in the viewer's own Segoe UI, or a fallback sans where it is missing.
- The System preset follows the OS or FLTK, so it has no tokens.
- The Layout preview shows the shared three-slot main window. The Screens and Proposed examples are historical; the selected-tab example no longer applies.

Change these files only together with the matching `DesignSystem.md` change, in the same commit: export again where the design tool is available, otherwise edit the tokens, the README rules and the previews to match the document.
