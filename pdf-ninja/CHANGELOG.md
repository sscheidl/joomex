# Changelog

## 0.1.0-alpha.2 – 2026-12-03 – internal test build, not released

* Branding (owner's decision of 2026-12-03, graphics in `assets/`, listed in `branding-assets.json`): icon of the
  EXE (Explorer, taskbar), window icon, hero picture in the About dialog, brand block (icon and name with "PDF" in
  the logo red) at the start of the tool bar, red accent for the active redaction tool and the redaction count.
  All graphics are embedded; nothing is loaded from files at run time.

## 0.1.0-alpha.1 – 2026-12-03 – internal test build, not released

First version.

* Single Windows x64 executable: static Qt 6.11.3, static PDF4QT 1.7.1.0 engine (`Pdf4QtLibCore`), static C/C++
  runtime; no installation, no administrator rights, no network, no settings file.
* Page organization: numbered thumbnails, multi-selection, drag-and-drop reorder with insert marker and auto scroll,
  rotate left/right, duplicate, delete (with confirmation, never the last page), insert pages of other PDFs at the
  selection or by dropping files, undo/redo.
* Page view: zoom (fit width, whole page, 50–400 %, Ctrl+wheel), Page Up/Down.
* Anonymization tool: white rectangles, select/move/resize/delete, shown in the view and the thumbnails, stored in
  page coordinates.
* Export: complete new PDF; masked pages rasterized (≥ 300 dpi, up to 600 dpi for finer scans), mask pixels
  overwritten with opaque white and verified, lossless image as the only content of a new page; unchanged pages
  taken over without rasterization; anonymizing clean-up of document data; leak check; temporary file + re-open
  check + atomic rename; the opened original is never overwritten.
* Warnings: shared images, unmasked duplicate of a masked page (blocks), signatures, encrypted files (cannot be
  saved), oversized pages.
* Tests: unit, offscreen interface (also with scale factor 2) and export tests with independent tools (Poppler, qpdf)
  on synthetic files; Windows CI with import, isolated-start, read-only and UNC checks.
* Interface in English (owner's decision of 2026-12-03). Saving without an information dialog: only problems that
  block saving and errors are reported. Compact About dialog (version, license note, "Licenses …" for all texts).
  Windows version information in the EXE; PDF Ninja icon for the EXE and the windows and a hero picture in the About
  dialog when the approved branding graphics are in `assets/`.
* Licenses: PDF Ninja stays MIT; LGPL-3.0 material for the static Qt (license texts, notices in the About dialog,
  Qt third-party attributions, corresponding-source archive built by the CI) – `docs/LICENSES.md`.

### Backlog (not in alpha.1)

* P1: selecting/copying/searching existing text; adding or editing text with the engine's content editor.
* Optional lossless mode based on the native redaction of the engine (needs its own tests).
* Translation files (texts are `tr()`; the interface is English).
* Own icon and logo; name check before any public release.
