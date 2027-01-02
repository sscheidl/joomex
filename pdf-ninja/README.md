# PDF Ninja

A small offline Windows program to arrange scanned school documents, permanently redact selected areas, and add
searchable text.

## Download for Windows x64

[Download PDF Ninja 1.3.1 (EXE)](https://github.com/sscheidl/joomex/releases/download/pdf-ninja-v1.3.1/PDF-Ninja.exe)
 · [GitHub release with source, licenses, and SHA-256 checksums](https://github.com/sscheidl/joomex/releases/tag/pdf-ninja-v1.3.1)

**Version 1.3.1** corrects saving over the opened file: a version that another program wrote into the file meanwhile
is not overwritten, and the replaced file keeps its access rights. Version 1.3.0 introduced saving over the opened
file (*Save*, Ctrl+S), *File → Close*, a new tool bar order, and lets a file made searchable by PDF Ninja be redacted
again. Version 1.2.0 added the OCR profile *Science & Technology*, OCR
of chosen pages and a German interface. Check every result yourself before passing it on.
PDF Ninja makes no claim of GDPR compliance or certified anonymization.

**License:** PDF Ninja is MIT. The executable contains Qt, linked statically under the LGPL-3.0; whoever passes the
EXE on passes on the corresponding-source archive of the same build with it (`docs/LICENSES.md`). The GitHub release
of each version carries the EXE, that archive, the licence texts and `SHA256SUMS.txt`.

## What it does

* Opens PDF files (dialog, drag-and-drop, command line). Encrypted files can be viewed, not saved.
* Left: numbered page thumbnails. Drag-and-drop to reorder (also several pages at once), rotate left/right,
  duplicate, delete (never the last page), insert pages of other PDFs. Undo/redo for everything.
* Centre: the page. Zoom (Ctrl+wheel, fit width, whole page, 100 %).
* **Redact**: drag white rectangles over what must disappear. Rectangles can be selected, moved, resized and
  deleted until the file is saved; they are also shown in the thumbnails.
* **Objects** (release candidate 1.4.0-rc.1, not in the download above; `docs/EDITING_DESIGN.md`): select texts, drawings and pictures of a digital PDF;
  move, resize, order and delete them; double-click a text to change its line; *Insert text* (Ctrl+T) puts a new text
  anywhere on the page. Deleting an object is not redacting: use *Redact* for what must be gone for sure.
* **Saving** always writes a new, complete PDF. *Save* (Ctrl+S) writes it over the opened file, under the same name;
  *Save as* suggests the same name and lets you choose another one. Other files opened or inserted in the session are
  not overwritten. The new file replaces the old one only after it was written and checked (see below), so an error
  leaves the old file unchanged. The opened file is replaced only while it still holds what was opened: when another
  program changed or replaced it meanwhile, PDF Ninja keeps that version and offers *Save as*. The replaced file keeps
  its access rights (not its owner: the new file belongs to the user who saves). Redactions written over the opened file cannot be taken back – use *Save as* with
  another name to keep the unredacted original:
  * pages **with** rectangles are rendered at ≥ 300 dpi (higher for higher-resolution scans, up to 600 dpi), the
    rectangle pixels are overwritten with opaque white, and the page is replaced by a new page that contains only this
    lossless image. Text, OCR layers, annotations, links and form fields of that page are gone;
  * pages **without** rectangles are taken over unchanged (not rasterized, not recompressed); their text stays
    searchable;
  * for such an anonymizing export, document information, XMP metadata, bookmarks, named destinations, attachments,
    page labels, thumbnails, form field data and older revisions are removed, and a leak check makes sure that
    nothing that belongs only to a replaced page is left in the file;
  * the file is written next to the target as a temporary file, re-opened and checked, and only then moved into
    place in one step.
* Tool bar: open, save as, insert pages, rotate left/right, redact, **OCR** (all pages, the current page or chosen
  page numbers), zoom, and the language of the interface (**EN / DE**). Searchable PDF and undo/redo are in the menus.
* *File → Close* (Ctrl+W) closes the document without saving and without a question; the window stays open.
* Keyboard: Ctrl+O open, Ctrl+I insert pages, Ctrl+S save (over the opened file), Ctrl+Shift+S save as, Ctrl+W close, Ctrl+E save as searchable PDF,
  Ctrl+Shift+E recognize the current page, Ctrl+Z / Ctrl+Y undo/redo, Ctrl+X / Ctrl+C / Ctrl+V cut, copy and paste
  pages (with their redaction rectangles; pasted after the current page), Ctrl+A select all pages, Ctrl+D duplicate,
  Ctrl+L / Ctrl+R rotate, Del delete pages (page list) or the selected rectangle (page view), Ctrl+1 / Ctrl+2 / Ctrl+0
  whole page, width, 100 %, Ctrl+Q exit, F1 about.
* The interface is English or German: it follows the language of Windows, can be switched at any time
  (*View → Language* or **EN/DE** in the tool bar) and started with `--lang=de` or `--lang=en`. The choice is not
  stored.
* No installation, no administrator rights, no network access, no telemetry, no settings file, no document history.

## Limits

* Only rectangles in the marked areas are removed. Information elsewhere on the page or on other pages (also the
  same image on another page – PDF Ninja warns) stays. PDF Ninja does not claim that a document is anonymous.
* Replaced pages are lossless images and can increase file size. The searchable export adds OCR to those images.
* Encrypted PDFs cannot be saved; digital signatures become invalid (warning before saving).
* OCR targets printed German and English. The profile *Science & Technology* adds chemical
  formulas, charges, arrows, Greek letters and operators; it reads many but not all of them correctly (see
  `docs/ADVANCED_OCR_BENCHMARK.md`). Structural formulas, two-dimensional mathematics (fractions, roots), handwriting
  and labels inside graphics are not recognized reliably. Check every result.
* Editing (1.4.0) works line by line without reflow of paragraphs. Text for which the file gives no letters, text inside
  form XObjects and encrypted files cannot be changed; an edited page loses an invisible OCR layer (recognize it again).

## Searchable export

Use **File → Save as searchable PDF** to add an invisible text layer to scanned pages. Existing searchable pages keep
their text. A scan with a little digital text of its own (a page number, a header, a stamp; fewer than 40 characters) is
recognized; the recognized words over that digital text are left out, so nothing is found twice. A page with 40 or more
characters of text of its own counts as searchable and is not recognized. If such a page contains images, PDF Ninja
lists it after saving, with the number of characters, and offers **Recognize these pages too**: the file is saved
again, and the scanned text on those pages becomes searchable while the words over the existing text are still left
out. A text layer PDF Ninja added earlier is kept only while the page is unchanged; if the page was edited since (for
example another scan pasted on it), PDF Ninja refreshes its text layer even when another page is redacted in the
same export. It names pages whose old OCR text cannot be safely separated from other page content. The recognizer
works on the finished pages, including pages after redaction, and keeps the visible PDF intact.
Before saving, PDF Ninja asks which pages to recognize (all, the current page, or page numbers such as `1-3, 5`; the
other pages are saved as they are), the recognition profile – **Science & Technology** (preselected: printed German
and English text plus formulas such as H₂SO₄, SO₄²⁻, reaction arrows, Greek letters, units; takes longer) or
**Standard** (printed German and English, as in 1.1.0) – and whether pages that PDF Ninja already made searchable are
recognized again (their earlier text layer is replaced). The **OCR** button and the *File* menu open the same dialog
with the current page or the page numbers preselected.
The German and English models and the science model are bundled, so OCR runs locally without a network connection. The export can be cancelled,
and the status bar reports how many pages received text and how long recognition took.

## Start

Copy `PDF-Ninja.exe` anywhere (local folder, USB stick, network drive, UNC path) and start it. Nothing else is
needed. The program folder may be read-only. If school policies (AppLocker, WDAC, SmartScreen) block it, ask the IT
department; do not try to work around them.

## Build

* Windows (deliverable): `docs/BUILD_WINDOWS.md` – GitHub Actions workflow `PDF Ninja (Windows)` or
  `scripts/build-windows.ps1` on a development PC.
* Linux (development and tests only): preset `linux-dev` with Qt ≥ 6.9, see `docs/BUILD_WINDOWS.md`, section "Linux".

## Documents

`docs/ARCHITECTURE.md` · `docs/UPSTREAM.md` · `docs/BUILD_WINDOWS.md` · `docs/TEST_REPORT.md` ·
`docs/SCHOOL_PC_ACCEPTANCE.md` · `docs/CODEX_REVIEW.md` · `docs/LICENSES.md` · `THIRD_PARTY_NOTICES.md` ·
`CHANGELOG.md`

The user interface is in English.
