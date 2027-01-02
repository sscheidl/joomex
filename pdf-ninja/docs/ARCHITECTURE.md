# Architecture of PDF Ninja 1.4.0-rc.2

## Decision

One small Qt Widgets front end of its own, linked against the PDF engine of PDF4QT (`Pdf4QtLibCore`), compiled as a
static library. No second process, no second application, no new PDF parser, no browser engine, no Python runtime.

Considered and rejected:

* **Reduced PDF4QT Editor with built-in PageMaster** – the Editor is built from `Pdf4QtLibGui` (program controller,
  plugins loaded at run time as DLLs, text-to-speech, OCR dialogs, signatures, network). Reducing it would mean
  deep changes in upstream code and a much larger executable; plugins as separate DLLs contradict the single EXE.
* **PDF4QT native redaction** – rewrites every page (see `docs/UPSTREAM.md`); not compatible with "unchanged pages
  are not rasterized".
* **`PDFDocumentManipulator` image pages** – lossy (QPdfWriter, DCT) – replaced by own lossless image pages.

## Layers

```text
src/app/   (Qt Widgets)       MainWindow · ThumbnailView/PageListModel/ThumbnailDelegate · PageView · RenderService
              │ uses
src/core/  (no Widgets)       DocumentModel · PageGeometry · PageDrawContext/loadPdfFile · renderMaskedPage
              │                ExportJob/analyzeExport/buildExportDocument/exportPdf · writeFileAtomically
              │ narrow adapter
pdf4qt_core (static)          PDFDocumentReader · PDFRenderer/PDFPrecompiledPage · PDFAnnotationManager
                              PDFDocumentManipulator · PDFDocumentBuilder · PDFDocumentSanitizer · PDFOptimizer
                              PDFDocumentWriter
```

`src/core` is tested without a window (`tests/core`, `tests/run_export_tests.py` via `pdf-ninja-testtool`);
`src/app` is tested offscreen (`tests/gui`).

## Document model (`src/core/documentmodel.*`)

* `SourceDocument`: a loaded file (immutable `pdf::PDFDocument` in a `shared_ptr`, page geometries, flags
  `encrypted`, `signatures`). Sources stay loaded for the whole session of a document (undo can return to pages of
  an imported file). Files are read completely into memory and closed; they are never written.
* `PageEntry { uid, source, sourcePage, userQuarter, masks, edited }`. The uid is independent of the visible page number.
  Masks, rotation and undo refer to the uid, so they follow the page through reordering, import, deletion and
  duplication; a duplicate gets a new uid and copies of the masks with new mask ids.
* Undo/redo: every edit stores the page list before and after (snapshot). Page lists are small (no images), so this
  is simple and exact. `isModified()` compares with the saved page list.
* **Undo boundary:** after a successful save, the saved file is loaded as the new document and the history is
  cleared. Removed content of the new file can therefore not be "undone" back into it; the original file is still
  unchanged on disk.

## Editing (`src/core/contentedit.*`, `textedit.*`; design: `docs/EDITING_DESIGN.md` §4a to §4c)

* `PageContent`: the content streams of a page as instructions with their own bytes, and the objects they paint.
* `EditedPage`: immutable version of one page (`PageEntry::edited`; null: as in the source) with its edits, new texts and a
  document for the view. `buildEditedPage` cuts out and repeats only the edited object (rule R13), reads the result
  again and refuses an edit that does not give exactly the expected objects.
* `textedit`: lines of text, codes and fonts, substitute letters of installed fonts, new texts.
* The export puts the edited pages of a source into one copy of it before anything else; redaction works on that copy.

## Coordinates (`src/core/pagegeometry.*`)

* Masks are stored in the **default user space of the source page** (PDF units, y upwards), not in screen pixels.
* Visible area = CropBox ∩ MediaBox (normalized). `/UserUnit` is kept as a factor for physical sizes.
* Display orientation = (`/Rotate` + rotation chosen by the user) mod 4, clockwise.
* `PageGeometry::userToDevice(target, quarter)` is the only mapping from user space to pixels. The page view, the
  thumbnails, the mouse tool (inverse) and the export image use it. It is tested in `tests/core` (all four
  orientations, offsets) and against Poppler (`run_export_tests.py`, U01 and R04, independent Python implementation).
* Mask pixels are rounded outwards (`outwardPixelRect`): never a thin remaining strip.

## Interface (`src/app`)

* `RenderService`: page images on a thread pool (2 threads), priority for the page view, a 256 MB cache, results of
  a closed document are dropped (generation counter). A `PageDrawContext` per source keeps font cache, colour
  management, optional content and the annotation manager, and serializes drawing with a mutex.
* `ThumbnailView`: list of numbered thumbnails, extended selection, internal drag-and-drop (drop indicator, auto
  scroll) → `DocumentModel::movePages`; PDF files dropped from the file manager are inserted at the drop position.
  The selection is kept by uid across all model changes. Delete asks before deleting pages; the last page cannot be
  deleted.
* `PageView`: one page, zoom (fit width, whole page, 50–400 %, Ctrl+wheel), rectangle tool, select/move/resize with
  eight handles, delete, Esc (cancel drag → deselect → end tool), Page Up/Down. Drags smaller than 4 screen pixels
  are ignored.
* `MainWindow`: menus, tool bar with text labels, status bar ("Page x of y", "n redactions – applied permanently when
  saved"), unsaved-changes prompt on open/close, password dialog, save flow. Saving shows no information dialog
  (owner's decision of 2026-12-03): only problems that block saving and errors are reported; graphics shared with
  unmasked pages are accepted by the interface (what those pages show stays as shown). The About dialog shows the
  version, a license note and a button for all license texts; with the branding graphics present (`assets/`,
  `branding-assets.json`) it also shows the hero picture, and the EXE and windows carry the PDF Ninja icon.
* No settings are stored; `QApplication` has no organization name; file dialogs start in the folder of the current
  file. (The Windows file dialog itself may remember recent folders in the user profile; this is Windows behaviour.)

## Export (`src/core/exporter.*`, `rasterpage.*`, `safefile.*`)

1. **Snapshot**: `ExportJob::fromModel` copies pages, masks, absolute orientation and the source documents
   (`shared_ptr`) in the interface thread. The worker thread uses only the snapshot.
2. **Analysis** (`analyzeExport`): blocking findings (encrypted sources; a masked page whose original appears again
   unmasked; a kept page that shares a *painting* page content stream with a masked page – same object, or the same
   decoded data – because it shares everything that stream draws, also what the kept page's boxes hide, review
   finding A1-C1; content streams that only place XObjects, like the `q … cm /Im0 Do Q` of scanners, do not count),
   confirmations (image or form XObjects of a masked page that also appear on an unmasked page – same
   object or same data ≥ 256 bytes), notes (signatures become invalid). Pages are compared as they were opened and as
   they are after edits (`ExportJob::originals`, `Page::original`): an edit writes the content again, which must not hide
   that two pages hold the same (review of 2027-01-02, B1). The leak check looks for both versions as well.
3. **Masked pages** (`renderMaskedPage`): resolution = max(300 dpi, effective resolution of the page's images),
   at most 600 dpi; refused with a message above 65 535 px per side or 1.5 · 10⁹ pixels. The visible area is drawn
   unrotated in horizontal bands (16 Mpx per band) with page content and visible annotations; the mask pixels are
   filled with opaque white (no antialiasing) and then verified pixel by pixel. Rows are filtered with the PNG Paeth
   predictor and compressed with Flate while rendering (DeviceGray when all pixels are grey, else DeviceRGB). No
   alpha channel, no lossy compression, nothing from under a mask reaches the output. When the engine reports a
   rendering error for a masked page (error, not supported, not implemented), the export stops and writes nothing
   (review finding A1-H2): content next to the masks could be missing.
4. **Raster document**: one page per masked page, MediaBox = visible size in the source page's user units, `/UserUnit`
   of the source page, resources = only `/Im0`, content = `q w 0 0 h 0 0 cm /Im0 Do Q`.
5. **Assembly** with `PDFDocumentManipulator`: unchanged pages come from their source documents (objects copied,
   content not touched; `/Rotate` set to the absolute orientation), masked pages from the raster document with the
   absolute orientation as `/Rotate`. A single source without masks stays on the manipulator's single-document path
   (outline, names etc. are kept).
6. **Anonymizing clean-up** (only when masks exist):
   * every page object that is not a page of the result (the replaced originals, reachable through link
     destinations, outlines, field trees, …) → all references to it become `null`;
   * catalog: `Outlines DPartRoot Names Dests AcroForm OpenAction AA StructTreeRoot Metadata PieceInfo Perms
     Collection AF SpiderInfo Threads Legal PageLabels URI` removed;
   * pages of the result: `Thumb PieceInfo Metadata AA B DPart AF` removed; their annotations lose `Parent`, `IRT`
     and `AF` (so the form field tree with values of removed pages is unreachable; widgets keep their appearance),
     their additional actions `AA`, and every action `A` except plain navigation (`GoTo`, `URI`, `Named`, without
     a `/Next` chain) – no scripts, launches or form submissions remain;
   * kept pages keep only the XObjects that their content streams draw (`Do`, found with the engine's lexer, inline
     image data skipped like the renderer does) or that fonts, patterns and soft masks without resources of their own
     draw with the page's resources; forms are pruned the same way, recursively; forms without own
     resources count with the resources they use. Images or forms that are only inherited from the page tree or
     listed but never drawn could otherwise carry content of a masked page (review findings A1-C1, A1-C2). When a
     content stream cannot be parsed, nothing of that page is pruned;
   * `PDFDocumentSanitizer`: document information, metadata streams, outline, embedded files, search index,
     thumbnails, page labels;
   * `PDFOptimizer`: remove null entries and unreachable objects, shrink the storage;
   * optional content (also in normal exports from several files): the engine never writes the merged
     `/OCProperties` of an assembly of several documents, so hidden layers of kept pages would become visible.
     `restoreOptionalContent` finds the copies of the layers the kept pages use (source and result page walked in
     parallel) and writes `/OCProperties` with their default states (`/OFF`), order, radio-button groups and locks;
     names of configurations, usage settings and alternative configurations are left out, and in anonymizing
     exports also the labels of the order. Layers used only by redacted pages are not listed.
7. **Leak check**: streams (SHA-256 of the raw **and of the decoded** data, ≥ 32 bytes) and strings (≥ 4 bytes)
   reachable from a replaced source page must not occur in the result, except where a page *of the result* holds
   them (a kept page after pruning, or a new raster page that shows the same data); no orphan page object may remain.
   Otherwise the export stops ("Internal check failed") and writes nothing. (Before review finding A1-C1 the kept
   set came from the kept *source* pages, which can hold more than the result keeps.) The traversal from a page does
   not follow `/Parent` and `/P` and stops at other pages. A mutation test (clean-up step 6a disabled) showed that the
   check catches the link-destination leak (2 streams, 4 strings, 1 page object).
8. **Writing** (`writeFileAtomically`): a temporary file `.pdf-ninja-XXXXXX.tmp` in the target folder, the complete
   new PDF (no incremental update, no old bytes), flush to disk (`FlushFileBuffers`/`fsync`), close, re-open with
   `PDFDocumentReader` (strict mode) → `verifyWrittenDocument` (page count, orientation, physical size, masked pages
   contain only the new image and content stream; with OCR, every new layer's data in `/PieceInfo` hold exactly the
   words handed to the layer writer, with their quads to 0.01 pt, and a masked page contains exactly the image and
   content stream plus the writer's `q`/`Q` isolation and the invisible text layer, has no other text, and shows
   exactly those words: the same characters (UTF-16, no Unicode normalization; only white space between words is
   ignored) in the same order, each with its text origin inside its word's quad ± 0.5 pt – checked on the written
   file, not against the document in memory, review findings M1 of both OCR reviews) and the leak
   check again on the re-opened file → one rename
   (`MoveFileExW` with `MOVEFILE_WRITE_THROUGH`, with `MOVEFILE_REPLACE_EXISTING` only after the user confirmed
   overwriting). The temporary file is removed on every error; there is no fallback to direct overwriting.
   Protected files: every file opened or inserted in the session (the main window keeps this list independent of
   the document and its undo history, review finding A1-C3) and every source of the job, except the file of the
   current document (`replaceableOutput`): since 1.3.0 Save writes over it and Save as may choose it (owner's
   decision of 2026-12-16). The main window leaves that file out of `protectedPaths`; any other protected file
   always wins.
   The check runs before the export and again as the last step before the move (A1-H1). Only the target the user
   confirmed may be replaced: its identity (volume serial and file index on Windows, device and inode on POSIX) is
   recorded at the confirmation and compared again right before the move; a target created, changed or replaced
   meanwhile is not overwritten. An identity that cannot be read identifies nothing (two empty identities are not
   the same file).
   Since 1.3.1 the content is bound as well (review of 2027-01-01, A1-H1): every loaded file gets a revision (its
   size and the SHA-256 of the bytes the engine parsed, `SourceDocument::revision`). Save over the document's own
   file passes the revision of the bytes it was read from, Save as over another file the revision of that file at
   the confirmation (`ExportOptions::confirmedTargetRevision`); the target is replaced only while it still holds
   these bytes, checked before the export starts and again as the last step before the move. A version that another
   program wrote into the file since it was opened is kept, and the window offers Save as (`ExportResult::
   targetChanged`). The move is repeated up to five times while another program holds the file (1.5 s in total); all of
   these checks run again before every attempt (review of 2027-01-02, A1). Between the last check and the move, which follows at
   once, Windows offers no way to keep another program from writing; that gap remains.
   Save as asks itself whether an existing file is replaced, not the dialog of the system: identity and revision are
   taken before the question, so the answer is about that version (A2). A target that did not exist is never replaced.
   A replaced file keeps its access rights (A1-H2). The temporary file is created empty and without sharing, gets the rights of the
   target and only then its content, so nobody can read it who cannot read the target (A3); a file with a new name has the
   rights of the folder from the start, like the finished file. Before every move the rights are compared again: `writeFileAtomically` compares
   the access control list of the target with that of the new file (entries in order, protection from inheritance).
   In the usual case both have the rights of the folder and nothing is done. Otherwise the list of the target is
   written to the new file as it is (`SetFileSecurityW`, entries inherited earlier included) and read back; when it
   cannot be carried over, nothing is replaced. Volumes without access control lists (FAT, exFAT) are left out.
   The owner of the file is not carried over. POSIX: the permission bits, and a read-only target is not replaced.
   When the saved file cannot be read back for display (three attempts), the document is closed instead of going on
   with the old pages (A1-M1). Cancelling is checked after writing, before and after the verification; the move is the commit point
   (A1-M1), where the interface removes its cancel button. Residual: between the last check and the rename that
   follows it a path-based race remains possible. Exceptions of the engine during analysis or export become error messages.
9. PDF version of the result: 1.7, or 2.0 when a source is 2.x.

## Threads

The interface thread owns the model and the widgets. Rendering runs on the `RenderService` pool, the export on
`QtConcurrent::run` with a cancel flag. Engine objects are shared only immutably (`PDFDocument`) or behind the
`PageDrawContext` mutex; the export creates its own contexts.

## Security and privacy properties

* No network code is called; Qt Network is linked (required by the engine) without TLS; no telemetry, no updates.
* PDF JavaScript, actions, links and attachments are never executed or opened (the core library does not run them;
  the page view does not handle link clicks; the About dialog does not open links).
* No document contents, file names or passwords are logged; there is no log file. Passwords are only passed to the
  engine. Temporary files exist only during a save, in the target folder, and are removed on errors.
* Memory of closed documents is released by the shared pointers; PDF Ninja makes no claim about wiping RAM, OS
  caches or files.

## Known limits

* Masks are rectangles in the orientation of the source page; rotated rectangles do not exist.
* Shared images (logos, repeated scans) stay on unmasked pages as they are; the export API reports them, the
  interface does not ask (a part of such an image that is hidden on an unmasked page would also stay in the file).
* Pruning covers XObjects (images, forms). Other resources a kept page lists without using them (fonts, patterns,
  shadings, color spaces) and hidden parts of a drawn image or form (outside the kept page's boxes, or clipped) are
  kept; the leak check counts them as held by the kept page. The structural clean-up is the primary protection;
  the leak check is defense in depth, not a proof.
* A kept page that shares a painting content stream with a masked page blocks saving, also when the shared part is
  fully visible on both (e.g. a letterhead stream shared by all pages): redact or delete that page as well.
* Annotations of masked pages are rendered as pixels (as visible on screen); hidden annotations are not drawn.
* Very large pages are refused instead of tiled vertically; horizontal bands keep memory bounded for normal sizes.
