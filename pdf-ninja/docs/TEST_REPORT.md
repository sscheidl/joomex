# Test report – PDF Ninja 0.1.0-alpha.1

Only synthetic files were used (`tests/fixtures/make_fixtures.py`, markers such as `TEST_NAME_9A_XYZ`,
`TEST_GRADE_123`). Status per ID: **PASS / FAIL / NOT RUN**. "Linux" means the cloud development environment
(offscreen, no window system); it does not replace a test on Windows. "Windows CI" means a GitHub-hosted
`windows-2022` runner (administrator account, no school policies); it does not replace the school-computer test
(`docs/SCHOOL_PC_ACCEPTANCE.md`).

## Environments

| | Linux (MEASURED 2026-12-03) | Windows CI (MEASURED 2026-12-03) |
|---|---|---|
| System | Ubuntu 24.04.5, x86_64, Intel Xeon 2.3 GHz, 2 vCPU, 7 GB RAM | GitHub-hosted `windows-2022`, image 20261129.381.1, administrator account, network available |
| Build | GCC 13.3, CMake 3.28, Ninja, Release; Qt 6.10.2 (shared, conda-forge), engine static | MSVC 14.44.35207 (VS 17.14), vcpkg baseline `84297877`, Qt 6.11.3 static, `/MT` |
| Commit | `a7a62e7` (tests rerun on later commits, see the pull request) | `aa157e6`, run [47097568647](https://github.com/sscheidl/joomex/actions/runs/47097568647) |
| Tools | Poppler 24.02 (pdftotext, pdfimages, pdftoppm, pdfinfo), qpdf 11.9.0, Python 3.13 | Poppler and qpdf from conda-forge, Python 3.14 of the runner |

Commands (Linux):

```sh
ctest --test-dir build/linux-dev --output-on-failure                     # core, fixtures, gui, gui-hidpi
python3 tests/run_export_tests.py build/linux-dev/tests/pdf-ninja-testtool --report report.json
```

## Results

| ID | Test | Linux | Windows CI | Evidence / notes |
|---|---|---|---|---|
| B01 | Windows release build x64 | NOT RUN (no Windows) | PASS – `PDF-Ninja.exe` 36 410 368 bytes, SHA-256 `77da0be554b180096bb25441cd5105942e22e8d69d86a26432eb33050650cef0`; PE imports only Windows system DLLs (allow-list) | CI log; artifacts `…-win-x64-internal`, `…-win-x64-reports` (14 days) |
| B02 | start from a folder containing only the EXE | NOT RUN | PASS – opened and rendered, first page 45 ms after opening, start to end 373 ms, peak working set 52 MB; 72 loaded modules, all except the EXE under `C:\Windows`; no file created next to the EXE | `ci-package.ps1`, `smoke.json` |
| B03 | standard user, read-only EXE folder, offline | NOT RUN | PASS (partial) – EXE folder read-only through a deny ACL (write data, append, attributes, delete); **administrator** account; runner has network | standard user and offline: school-PC test |
| B04 | Unicode/space paths, other working directory | PASS (unit test `safeWrite…` with "Zieldatei mit Ümlaut.pdf") | PASS – data folder "PDF Ninja Prüfung äöü ß", file "Klassenarbeit Muster ä.pdf", working directory ≠ EXE folder; unit test as on Linux | |
| B05 | USB / mapped drive / UNC / real school PC | NOT RUN | UNC PASS – started from `\\localhost\C$\…`, opened and rendered (first page 83 ms, 54 MB); USB, mapped drive, school PC: NOT RUN | school-PC test |
| U01 | thumbnails, page numbers, zoom, High-DPI | PASS (offscreen; `gui` and `gui-hidpi` with `QT_SCALE_FACTOR=2`; page drawing vs. Poppler: max. mean difference 0.21/255 over 7 geometries) | PASS – ctest `gui`, `gui-hidpi` (offscreen), U01 export check vs. Poppler | not interactive; real Windows scaling 100–200 % in the school-PC test |
| U02 | multi reorder, rotation, import, delete; undo/redo | PASS (model unit tests, `gui` reorder/drop tests, export path U02) | PASS – ctest + export test U02 | drag-and-drop simulated (drop handler and model; no real mouse drag) |
| U03 | edit/delete rectangles before export, no accidental page loss | PASS (`gui`: create, tiny click ignored, move, resize, undo/redo, Delete, Esc order; model: last page cannot be deleted) | PASS – ctest | Delete of pages asks for confirmation (dialog not automated) |
| R01 | scan with visible name and grade | PASS – new image 2480 × 3509 px (300 dpi), every pixel of both marker areas 255, original image (decoded) not in the file | PASS – export tests | `pdfimages` |
| R02 | scan + invisible OCR text | PASS – masked page: no extractable text at all; the unmasked page keeps its OCR layer; decoded objects contain the marker once (kept page) | PASS – export tests | `pdftotext`, `qpdf --qdf` |
| R03 | native text/vector page, form XObject, annotations, field | PASS – masked page = one image, no `/Annots`, `/Font`, `/DPart`; secrets of the page and of the document absent from all decoded objects; pages 2–3 keep text and form XObject | PASS – export tests | shared form XObject requires the confirmation (also tested: refused without it) |
| R04 | CropBox/MediaBox, origin, UserUnit, 90/180/270 | PASS – 7 geometries: rotation kept, size equal, target area white, red/blue corners at the expected place, mean difference outside the mask 0.56–0.90/255 | PASS – export tests | independent Python mapping + Poppler |
| R05 | overlapping masks, moved/duplicated pages | PASS – union white; each duplicate has its own masks; rotation of a moved page kept; an unmasked duplicate of a masked page blocks | PASS – export tests | |
| R06 | mixed document, one page anonymized | PASS – unchanged page: same image data (100 ppi), identical text extraction, pixel-identical rendering | PASS – export tests | |
| R07 | old revision, orphans, old streams, metadata, attachments | PASS – one `%%EOF`, no `/Prev`; `TEST_OLD_REVISION_77`, Info, XMP, outline, destinations, catalog and page-level attachments, field value, page labels absent | PASS – export tests | mutation test: without step 6a of the clean-up the leak check refuses the export (2 streams, 4 strings, 1 page object) |
| R08 | shared images / repeated markers | PASS – reported before export (page numbers), refused without confirmation, with confirmation page 1 rasterized and page 2 unchanged (logo stays – documented) | PASS – export tests | |
| R09 | re-open and render, outside masks | PASS – page count, sizes, orientations as planned across two sources; mean difference outside the mask 2.46/255 | PASS – export tests | 300 dpi image vs. original rendered at 40 dpi |
| S01 | cancel, write error, locked target, network loss | PASS (partial) – missing folder, existing target without confirmation, original as target (also with confirmed overwrite, and through another path spelling – unit test), unwritable path: refused, sources unchanged, no temporary file left | PASS (partial) – same checks as on Linux, incl. confirmed overwrite of a non-source target; locked target and network loss NOT RUN | locked target (`ERROR_SHARING_VIOLATION`) and network loss: Windows/school only, NOT RUN; cancel: implemented (flag checked per band and before writing), not automated |
| S02 | damaged/encrypted PDFs, large pages, limits | PASS – broken and non-PDF files refused without crash; password-protected file not opened without password; encrypted file: saving blocked; signature warning; 200-inch page refused with a message, nothing written | PASS – export tests | |
| R10 | review A1-C1: kept page shares a painting content stream (marker hidden by its CropBox) | PASS – analysis blocks, export refused, nothing written | PASS – run 47109815695 (`116ccbe`) | review fixture, standard library |
| R11 | review A1-C1/A1-C2: image only in inherited resources / differently encoded undrawn copy | PASS – decoded original pixels absent from the output (qpdf), kept page renders identically | PASS – run 47109815695 (`116ccbe`) | before the fix the pixels were in the output (MEASURED) |
| R13 | scanner layout: one `Do`-only content stream for all pages | PASS – allowed, kept page unchanged | PASS – run 47109815695 (`116ccbe`) | guards against over-blocking |
| R14 | review A1-H2: render error on a redacted page | PASS – refused with a message, nothing written; no crash | PASS – run 47109815695 (`116ccbe`) | the engine threw on the damaged stream before the guard |
| R15 | page lower than one band (< 16 px) | PASS | PASS – run 47109815695 (`116ccbe`) | |
| S03 | review A1-C3: originals protected after a save | PASS – refused also with overwrite and when named replaceable; own output saved again | PASS – run 47109815695 (`116ccbe`) | GUI flow not automated |
| P01 | 50–100-page scan | MEASURED – 60 pages, 5 masked: export 1.2 s, 0.56 MB; 60 thumbnails (160 px) 2.4 s in separate processes; peak RSS 94 MB | PASS – 60 pages, 5 masked; whole test 4.99 s (export, re-open and thumbnails; detailed values in `export-tests-windows.json` of the reports artifact) | Linux, 2 vCPU; Windows values: `build-manifest.json` and Windows report |

Windows CI (run 47097568647): ctest 4/4 (`core` 19 passed, `gui` and `gui-hidpi` 9 passed and 1 skipped each – the
optional screenshot test), export tests 14 of 14 passed, packaging checks passed (imports, isolated start, read-only
folder, UNC start, no files next to the EXE, only Windows modules loaded).

### Problems found by the Windows CI and fixed

* The static Qt had no offscreen platform plugin (qtbase without the vcpkg feature `freetype`); all headless test
  programs stopped at start-up with a Qt error shown as a message box. Fixed in `vcpkg.json`; configure now fails
  when the plugin is missing.
* Saving failed on Windows for every export: `QTemporaryFile` keeps its handle open after `close()`, and Windows
  cannot move an open file. Fixed in `src/core/safefile.cpp` (handle closed before the move, short retries while a
  virus scanner holds the new file).
* CI scripts: a read-only ACL that also blocked starting the EXE, and a relative report path for the smoke start.

## Manual test on Windows by the owner (2026-12-03)

With the CI build of run 47097568647 on the owner's Windows PC, using one real document of the owner (9 pages;
the document stays outside the repository, the CI and this report): start of the portable EXE, opening, display
of thumbnails and pages, anonymizing one page and saving – no error messages, no display problems. An independent
analysis of the original and the exported file outside PDF Ninja (by the owner, with another AI tool) reported:
9 pages kept; only page 1 rasterized (300 dpi, 2550 × 3300 px); masked areas white in the image; text layer and
content stream of page 1 removed; no earlier revision; pages 2–9 pixel-identical with identical decoded content
streams, text and links; document metadata removed; file size +5.7 %. These values are the owner's report, not
measured by this project's tests. Still open: school-computer acceptance test (owner), error cases in live operation
(owner), independent code review (`docs/CODEX_REVIEW.md`).

## Review on a Windows PC, 0.1.0-alpha.2 (2026-12-03)

Independent review with the CI executable of run 47112969500 (`1c3fb67`) on Windows 26H2 x64:
`docs/reviews/CODEX_REVIEW_2026-12-03_ALPHA2.md`. Measured there: start from a folder holding only the EXE, branding
(Explorer icon, window icon, tool bar, About), the review cases through the interface with an independent PyMuPDF
check (shared content refused, other cases without leak, geometry correct), render error refused, second Save As onto
the original refused (hash unchanged), cancel and window close during a 60-page export, target locked by another
process (refused, unchanged), mouse editing of masks and pages, undo/redo. Not measured there: display scaling,
taskbar icon, races between confirmation and move. The interface session that "disappeared" during that review was
closed by the owner (no scaling tests wanted) – not a crash.

## A1 object matrix (2026-12-04)

The object classes the review of 2026-12-03 listed as not measured ("A1 detailed source assessment"), each as a
two-page fixture of its own (`tests/fixtures/make_fixtures.py`, `a1-*.pdf`). Page 1 is redacted completely, page 2 is
kept. Checked per fixture: every `TEST_A1_` string (page 1 or document level) is absent from the result – decoded
objects (qpdf QDF) and raw bytes –, every `KEEP_A1_` string of the kept page is still there, page 1 has no text, and
page 2 renders identically (Poppler, 72 dpi).

MEASURED 2026-12-04 on a Windows 11 PC (Build Tools 2026, MSVC 14.51, local build of this branch; Poppler 26.09.0,
qpdf 12.4.2): ctest 4/4, export tests 33 of 33.

| ID | Object class | Result |
|---|---|---|
| M01 | links: URI with `/Next` chain, GoTo and `/Dest` between the pages | PASS – links of the kept page keep their web address; destinations into the redacted page point nowhere |
| M02 | named destinations: `/Dests`, `/Names /Dests` | PASS |
| M03 | form fields: parent field over both pages, tooltip, keystroke script | PASS – the kept widget keeps its appearance |
| M04 | comments: popups, `/IRT` replies, also from the kept page to the redacted one | PASS |
| M05 | structure tree: `/Pg`, `/Alt`, `/ActualText`, IDs, role map; marked content | PASS – marked content of the kept page stays |
| M06 | article threads and beads | PASS |
| M07, M07b | optional content: shared layer, hidden layer of page 1 only, hidden layer of page 2 only; `/OCProperties` direct and as an object | PASS after the fix – before it, the hidden layer of the kept page became **visible** (FAIL, MEASURED) |
| M07c | optional content in a normal export from two files | PASS after the fix (same cause; before: hidden layer visible) |
| M08 | object streams, cross-reference streams, an older revision of the kept page | PASS |
| M09 | XMP of the document, both pages, an image on each page and a form | PASS |
| M10 | JavaScript: `/OpenAction`, document and page actions, `/Names /JavaScript`, link scripts on both pages | PASS after the fix – before it, the script of a link on the kept page stayed (FAIL, MEASURED) |
| M11 | private data (`/PieceInfo`), thumbnails, associated files, base URI | PASS |

Cause of M07: the engine's assembly of several documents (PDF4QT 1.7.1.0, `PDFDocumentManipulator`) merges the
`/OCProperties` of the sources but never writes them into the result, and a redaction always assembles at least two
documents (the source and the new raster pages). PDF Ninja now writes a default configuration for the layers that
the kept pages use, with their default states (`restoreOptionalContent`). The same engine step also drops the form
field tree and the name tree in normal exports from several files (not changed; anonymizing exports remove both
anyway). The rasterized page itself was not affected: it is drawn with the default layer states.

## Release 1.0.0 (2026-12-04)

Promotion of 1.0.0-rc.2; the program is unchanged, only the version number and the release packaging differ
(`CHANGELOG.md`). MEASURED 2026-12-04, Windows CI run 47280279828 (pull request #50, `windows-2022`): build, ctest,
export tests 33 of 33, packaging checks (imports, isolated start, UNC start, manifest, licenses) all passed; manifest
version 1.0.0, status "stable release build", no failures. Corresponding-source archive: 562 entries, 74 MB unpacked
(rc.2: 1400 entries, 111 MB). `python scripts/check_publication.py --zip <source archive>` on that archive:
0 findings **without** the private deny-list. NOT MEASURED: the deny-list run (the list was not available to the
release session), a school-computer retest of rc.2 or 1.0.0.

Published release (2026-12-04): the assets come from the `workflow_dispatch` run 47302318769 on `main` (`eee0fa7`,
which is also the commit in `build-manifest.json` and `SOURCE.txt`), assembled with `scripts/make-release-assets.py`.
MEASURED on a Windows 11 PC: `scripts/check_publication.py --zip` on the corresponding-source and the licenses
archive **with** the private deny-list: 0 findings; `scripts/test_check_publication.py`: 16 tests passed; the
downloaded release assets match `SHA256SUMS.txt`.

## OCR: page selection and the check after writing (2026-12-04)

Fixes of two findings of an internal review of the OCR commit `93836d4` (branch `feature/pdf-ninja-ocr`):

* H1 – one digital text block (a page number, a header, a stamp outside the crop box, a single white character) kept
  the whole scan from being recognized. Now the PDF4QT page analysis decides; a scan with fewer than 40 characters of
  its own text is recognized and the words over that text are dropped.
* M1 – a redacted page with a text layer was compared only with the document in memory, so text put on the page
  after the recognition was written without notice (reproduced by the review with a mutated build). Now the page is
  checked on the written file alone.

Found while fixing M1: the engine's text layout (`PDFTextLayoutGenerator`) returns no characters for the glyphless
font of an OCR layer, so a comparison based on it would have accepted any layer text. The check reads the characters
from the content processor instead (`PageDrawContext::extractText`); test O03 covers it.

MEASURED 2026-12-04 on a Windows 11 PC (Build Tools 2026, MSVC 14.51, local build of the branch with vcpkg Tesseract;
Poppler 26.09.0, qpdf 12.4.2): ctest 4/4, export tests 36 of 36.

| ID | Case | Result |
|---|---|---|
| O01 | German OCR on a redacted native page, mixed file, repeat export | PASS |
| O02 | one scan image with: page number "4"; a 26-character header; a white "x"; a stamp outside the crop box; 88 characters of foreign invisible OCR | PASS – the first four pages are recognized (scan text found), "4" and the header occur once each, the page with foreign OCR is unchanged, all pages render identically (Poppler, 72 dpi), a repeat export adds nothing |
| O03 | the check after writing (test tool `verify`) on a redacted OCR page: the written file; an unchanged incremental update; visible text after the layer; invisible text in an extra stream; text in the raster stream; layer characters that were not recognized | PASS – the first two are accepted, the other four refused |

NOT MEASURED: the CI run of this state, the searchable export through the interface, a first start without network,
time and memory on a school computer.

Licence inventory of the OCR build (finding L1), MEASURED 2026-12-04 on the same PC: the link line of the local build
contains `gif.lib`, `libwebp.lib`, `libwebpmux.lib`, `libsharpyuv.lib`, `tiff.lib` and `lzma.lib`, none of them named in
`THIRD_PARTY_NOTICES.md` before; `libspng` is installed (dependency of the libjpeg-turbo port) but not linked. After the
fix `scripts/ci-package.ps1` on the local build: no failures, 42 licence files; with the giflib row removed from a copy
of the notices: exit 1, "Not named in THIRD_PARTY_NOTICES.md: giflib".

## OCR 1.1.0: open findings of the Codex review (2026-12-04)

The Codex review of `267f7aa` (PR #51) left four Medium findings open; the notices (M3/L1) were fixed in `3a3c560`.
Fix commit: `6b8bfaa` on `feature/pdf-ninja-ocr`. Finding L2 of the internal review (OCR export never run through the
interface in the smoke and interface tests) is fixed in the same commit.

| Finding | Fix | Test | Result |
|---|---|---|---|
| M1 – the check after writing compared only a set of characters | The expected words are recorded exactly as they are handed to the layer writer (`makePageRequest`). On every page with a new layer, `/PieceInfo` must hold these words in order, quad points within 0.01 pt (`layerDataMatches`). On a redacted page, the characters the page shows must be these words' characters in order, each text origin inside its word's quad ± 0.5 pt (`shownTextMatches`). Allowed normalization, and nothing else: UTF-16 code units compared exactly, no Unicode normalization, white space between words ignored. The image, content-stream and resource checks stay. | O03: the written file and an unchanged incremental update are accepted; visible text after the layer, invisible text in an extra stream, text in the raster stream are refused; and with expected words that differ from the layer: a word missing, an extra word, two words swapped, a word 1 pt away, a decomposed umlaut, another character. O02: a word 1 pt away on an unredacted scan page is refused. | PASS (local and Windows CI) |
| M2 – scan pages with 40 or more characters of own text were left out silently | `addOcrLayers` reports pages with images that it leaves out for their own text, with the counts (`OcrSkippedPage`). After a searchable save the main window lists them and offers "Recognize these pages too"; the file is saved again with `ExportOptions::ocrForcePages`. The status bar names the count. | O04: scan text below a digital header of 39, 40 and 41 characters. Interface test `searchableSaveRedactsReportsAndRecognizesSkippedPages` (answer "close" and answer "recognize"). Smoke test of the packaging step. | PASS – 39: recognized; 40 and 41: left out, reported as page 2 with 40 and page 3 with 41 visible characters; forced: scan text searchable, header once, pixels unchanged; a repeat export keeps the three layers. Interface: page 2 (41 characters) offered; with "recognize" a second export recognizes it, with "close" it stays unsearchable. |
| M5 – an outdated own layer kept the page from being recognized | A PDF Ninja layer counts only while `readLayerInfo` reports it as complete and its fingerprint matches the page (`ownLayerCurrent`); otherwise (`ownLayerStale`) the page is recognized again and the writer replaces the layer. If another tool merged the old layer into its own content, its invisible text counts as existing text, so it is not written twice. | O05: an exported scan page with a layer, then an incremental update that draws a second scan with other words below the text and before the layer stream. | PASS – the test tool reports the layer as stale; the re-export recognizes the page (1 stale layer), the new words are searchable, the old words occur once, pixels unchanged; the next export keeps the new layer. |
| M4 – the archive's `SOURCE.txt` claimed a self-contained rebuild | `scripts/make-source-archive.ps1` writes a new `SOURCE.txt`: contents; what the build fetches (vcpkg commit, the direct dependencies with their versions at the baseline, the OCR models with revision, URLs and SHA-256); how each input is verified; the rebuild with a modified Qt step by step. `licenses/SOURCE.txt`, `docs/LICENSES.md` and `docs/BUILD_WINDOWS.md` (new section D) say the same. | Archive of `6b8bfaa` made locally and its `SOURCE.txt` read; rebuild with a modified Qt from that archive by the documented steps. | PASS – see "Rebuild with a modified Qt" below; the first attempt found a path-length limit, now documented. |
| L2 – searchable export never run through the interface in automated tests | `--smoke-test <pdf> <folder> <scan> <rectangle>` opens the scan in the main window, redacts the rectangle on page 1, saves through `MainWindow::save` with OCR (file dialog and question replaced by test hooks), answers "recognize" and reads the written file back; `scripts/ci-package.ps1` checks the result. New fixture `ocr-ui.pdf` (pixel-font scan, reliably read by the bundled models). | Packaging step locally and in CI; interface test as above. | PASS locally: 2 exports, page 1 redacted and searchable without the name, page 2 offered with 41 characters and recognized after the question, header once. |

MEASURED 2026-12-04 on the Windows 11 PC of the earlier sections (local build of `6b8bfaa`): ctest 4/4 (`gui` and
`gui-hidpi` with the new interface test, both data rows), export tests 38 of 38, `scripts/ci-package.ps1` without
failures (smoke test with the searchable save 2.97 s), `scripts/check_publication.py` with the private deny-list:
0 findings.

Windows CI, run [47411630136](https://github.com/sscheidl/joomex/actions/runs/47411630136) (push of `6b8bfaa`,
conclusion success): ctest 4/4 (`core` 20 passed; `gui` and `gui-hidpi` 11 passed and 1 skipped each – the optional
screenshot test), export tests 38 of 38 (O01–O05 PASS), packaging checks without failures; isolated smoke test with
the searchable save through the main window: 2 exports, OCR on page 1 (redacted) and then on page 2, page 2 offered
with 41 visible characters, 3.5 s; UNC start exit 0. `PDF-Ninja.exe` 47 059 456 bytes, SHA-256
`9564433132a083f57b72c81dacc88deea1e5ceab8e451aca9a0f739373d325a8`.

Searchable export with the verified CI EXE (MEASURED 2026-12-04, this PC): the artifact
`PDF-Ninja-1.1.0-dev-win-x64-internal` of that run was downloaded; its SHA-256 equals `SHA256SUMS.txt` and
`build-manifest.json` of the run (commit `6b8bfaa`). `PDF-Ninja.exe --smoke-test` with a fresh `ocr-ui.pdf` copied to a
folder and file name with umlauts, the name `TEST_NAME_9A_XYZ` redacted on page 1: exit 0, Qt 6.11.3, 4.8 s for both
saves. Checked independently with Poppler 26.09.0 and qpdf 12.4.2: page 1 is one 2480 × 3509 image (300 ppi), every
pixel of the redacted box is 255, `pdftotext` finds "MITOCHONDRIEN UND RIBOSOMEN", and the name is absent from the raw
file and from all decoded objects; page 2 keeps its scan (1240 × 1754) and header, and `pdftotext` finds
"CHLOROPHYLL" once the skipped page was recognized after the question; the header occurs once. The opened file is
byte-identical afterwards; no temporary file is left in the target folder. The window is driven by the program
(file dialog and question replaced by the test hooks); a click-through by a person is not part of this measurement.

Rebuild with a modified Qt from the corresponding-source archive (finding M4), MEASURED 2026-12-04 on this PC: the
archive of `6b8bfaa` made by `scripts/make-source-archive.ps1` was unpacked; `vcpkg/ports/qtbase` was copied into an
own port folder with a patch that makes `qVersion()` return "6.11.3-relink-check", listed in the port's patch list;
then `cmake --preset windows-release -DVCPKG_OVERLAY_PORTS="<own ports>;<archive>/pdf4qt/vcpkg/overlays/general"`
and `cmake --build --preset windows-release` in the archive's `pdf-ninja` folder, with `PDF4QT_SOURCE_DIR` pointing at
the archive's `pdf4qt` folder and the vcpkg checkout at the baseline commit. vcpkg applied the patch and built qtbase
and qtsvg anew (about 13 minutes); the other 30 packages came from the local binary cache, so their download and
checksum steps did not run again here. First attempt: the archive was unpacked 90 characters deep, and linking the
test tool failed with `LNK1181` on a 262-character path; the steps now ask for a short path. Second attempt, the same
archive in a shorter folder: build complete; `PDF-Ninja.exe --smoke-test` reports Qt "6.11.3-relink-check", opens and
renders the file. Not measured: a rebuild on a machine without any vcpkg cache, and without network.

Recognition quality, seen in passing (not a finding of the review): the pixel font is read with a few character
errors ("ZELLEH", "PHOTOSYHTHESE", "UNO"); the tests check only words that are read reliably.

OPEN – not run in this round:

* First start without network on a computer that never ran PDF Ninja (offline first start). The program has no
  network code path for OCR (models from Qt resources), but no run with the network disabled was made.
* Cancel during writing: cancel at the moment the temporary file is written or moved into place. Not automated and
  not run by hand in this round; the earlier tests cover cancel before writing (S01, partial).
* A click-through of the searchable save by a person on Windows (real file dialog and question box).

## School computer

2026-12-03, owner, build 0.1.0-alpha.1: passed as reported (start, open, edit, delete pages, clear documents, save;
display scaling 100 % and 120 %); details in `docs/SCHOOL_PC_ACCEPTANCE.md`.

## Unit and interface tests (ctest)

* `core` (19): quarter normalization, user→device mapping for all four orientations (corners, round trip),
  UserUnit sizes, clipping, outward pixel rounding, mask pixel rectangle, model move/rotate/delete/duplicate/insert,
  masks follow pages, undo/redo, last page protected, safe write (no overwrite, verification failure keeps the target,
  no temporary file left, missing folder), same file through other spellings.
* `gui` / `gui-hidpi` (8 each, plus the searchable save with two data rows since 1.1.0-dev): numbered thumbnails
  rendered, reorder keeps selection and masks, file drop inserts pages, rectangle tool, masks hide content in the view
  also after rotation, Esc cancels drawing, zoom modes and Page Down; the searchable save through the main window
  with a redacted page and the question about skipped scan pages. Optional `screenshots` (environment variable
  `PDF_NINJA_SCREENSHOTS`).

## Open risks

* Windows interaction with a real mouse, Windows display scaling, AppLocker/WDAC/SmartScreen, network drives and
  standard accounts are only covered by the manual school-computer test.
* The leak check compares raw stream data and strings ≥ 4 bytes; a leak in a different encoding or in very short
  strings would not be found by it (the structural clean-up is the primary protection).
* Shared images can only be confirmed, not removed partially.
* One passed test is no proof for all PDFs.
