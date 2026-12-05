# Codex re-review of PDF Ninja OCR, section 1a

**Date** 2026-12-04. **Reviewed commit** `c4717fd5301ec3a81ad626dffd1479cf34db7361` on `feature/pdf-ninja-ocr`.
The implementation fixes are in `6b8bfaa`. The prior review is PR #51. This report covers M1, M2, M5, M4 and L2
from section 1a of `pdf-ninja/docs/CODEX_REVIEW_OCR.md`.

## Release decision

**Keep 1.0.0 as the published release.** One Medium finding was reproduced. When a searchable export redacts
one page, it can silently retain obsolete search text on a different, edited scan page. Exporting the same
input with OCR alone correctly refreshes that page. M2 and L2 passed the independent reproductions. M1 passed
the tested normal exports and the existing CI tests. M4's corrected archive notice and recipe were inspected,
with a full independent rebuild still outstanding.

## Finding

### R1 — Redaction on one page silently prevents stale OCR replacement on another — Medium (M5)

- **Where** `pdf-ninja/src/core/exporter.cpp:946`, `:1541`, `pdf-ninja/src/core/pdfengine.cpp:250`, and
  `pdf-ninja/src/core/ocrlayer.cpp:100`, `:106`, `:178`. The cleanup removes `/PieceInfo` from every output page.
  The OCR selection then analyzes the assembled document. It can no longer identify the stale own layer on a
  retained page, even though its invisible text remains. The existing-text overlap filter treats that text as
  valid and can drop the newly recognized words.
- **Reproduction — MEASURED** Generate the original mixed PDF with `codex_ocr_fixtures.py` from PR #51.
  Use the first two pages as `ocr-two-input.pdf` (the native page and the plain scan). In PDF Ninja, cover the
  marker on page 1 with rectangle `95,335,390,382` in PDF points and save as searchable PDF. The original scan
  on page 2 reads `ORCHARD HARVEST`. Use `pdf-ninja/tests/review/codex_ocr_recheck_fixture.py` with the searchable
  output, the original two-page input, a TrueType font (Arial was used), and a new output path. This generates
  a document with a native page 1 and an edited scan on page 2. Page 2's updated image reads `GARDENS BLOSSOM`
  and its prior search layer remains. Export that input twice to distinct paths. Use **File → Save as searchable
  PDF** for the control. For the other export, apply the same rectangle on page 1 and use the same save command.
  The packaged `--smoke-test` with the input and rectangle can drive the latter export.
- **Observed — MEASURED** Both exports succeeded. `pdftotext -layout -f 2 -l 2 <output> -` returned
  `GARDENS BLOSSOM` in the control and `ORCHARD HARVEST` in the export with page 1 redacted. Page 2 rendered to
  the same PNG bytes in both outputs and the edited input (`pdftoppm -r 72 -f 2 -l 2 -singlefile -png`).
  The mixed export reported OCR only on page 1 and zero skipped pages. pypdf found `/PieceInfo` on input page 2
  and no `/PieceInfo` on output page 2. The same stale result occurred with the helper's `--flatten` variant,
  which merges the content streams while leaving the old search text in place. The masked marker was absent
  from page 1's extracted text in the mixed export.
- **Expected** Detect and refresh the edited scan's own OCR layer on retained pages in a combined export.
  If a layer that was merged into the page cannot be safely replaced, identify the affected page to the user.
- **Impact** Search and copy can return obsolete words while the exported page visibly contains different words.
  The successful save provides no indication of this mismatch. The same input can be refreshed first with an
  OCR-only save as a workaround for the separately stored layer.
- **Fix proposal** Classify the validated own layer on retained pages before stripping private dictionaries.
  Carry its safely removable content references across assembly, or resolve stale layers on retained pages
  before cleanup. Continue recognizing redacted pages from the final raster. For a merged layer the writer cannot
  safely remove, surface the limitation instead of accepting the old text silently. Add the paired two-page test.

## Section 1a results

### M1 — Written OCR data and redacted-page text

**MEASURED, source and normal export.** `ocrlayer.cpp:38–77` records the same usable words and quads sent to the
writer. `exporter.cpp:1667–1695` compares the reopened private words and their quads. `exporter.cpp:1699–1729`
compares extracted UTF-16 code units in order and checks their origins. The implementation skips extracted
whitespace before every character. The comment describes skipping whitespace between words.

Independently ran the packaged Windows EXE on two synthetic redaction inputs, one scanned and one born digital.
Poppler extracted the surviving text and neither masked marker. pypdf decoded the four page content streams,
the image, the glyphless font and its ToUnicode map, and the private layer JSON on each redacted page. Each
sample had one image, one font, no annotations, and the masked marker was absent from the eight decoded streams.
The JSON contained the surviving ordered words and quads, with review data disabled. The RGB image render of
the mixed fixture showed a blank region at the removed marker.

**MEASURED in CI.** O02 and O03 passed. **NOT MEASURED independently.** The complete post-write variant matrix,
including Unicode and text-placement edge cases, and the effect of internal whitespace on the final comparison.

### M2 — Skipped scan pages and second export

**MEASURED.** Used the synthetic mixed fixture from PR #51 and the verified CI EXE. The first export recognized
the page with 39 visible digital characters and offered document pages 4 and 5, with 40 and 41 characters.
Accepting the offer recognized exactly those two pages in the second export. Poppler extracted the body of all
three and one copy of each digital header. The saved PDF still omitted the masked marker. The CI GUI tests
independently exercised both dialog answers in the normal and high-DPI test targets.

### M5 — Stale layer and page fingerprints

**MEASURED.** Replacing the scan image at the existing resource reference refreshed the layer in the OCR-only
control. The same edit remained stale when another page was redacted, as detailed in R1. CI O05 passed for its
additive image edit. The pinned PDF4QT implementation (`Pdf4QtLibCore/sources/pdfocrpagepreparer.cpp:703–764`,
`:888–915`, commit `ad154731d1a92c4c0c626ec813b7fa8d69d09e7c`) hashes resolved resource stream bytes, annotation
objects and the default optional-content configuration. **NOT MEASURED** at runtime for annotation-only edits
and changes to optional-content visibility.

### M4 — Corresponding source and relinking

**MEASURED, archive and recipe inspection.** The outer archive, inner ZIP and manifest match the reviewed
commit. Both `SOURCE.txt` copies identify the additional build inputs. The archive names the vcpkg baseline,
direct dependency versions and the pinned model revision, URLs and SHA-256 values. Python `zipfile` and
`hashlib.sha512` confirmed both bundled Qt archives against the archived source notice. Both Qt ports expose
the documented patch list. `cmake --list-presets` read `windows-release` from the extracted archive. The preset
takes the vcpkg toolchain from `VCPKG_ROOT` and the recipe explicitly supplies the modified Qt overlay first.
**NOT MEASURED** by a complete independent rebuild and relink against modified Qt. CI builds the normal Qt
configuration and packages the source archive.

### L2 — Packaged application smoke test

**MEASURED.** CI packaging passed. Independently ran the verified EXE through `--smoke-test <open.pdf> <out>
<ocr-ui.pdf> <rect>`, using the mask in the generated fixture manifest. The program returned 0, rendered a page,
saved a redacted searchable PDF and recognized the skipped second scan in a second save. Poppler extracted the
unmasked text and neither the masked marker nor its fragments. The native Windows run used Qt 6.11.3.

## Evidence and tools

| Check | Result | Command or source |
|---|---|---|
| CI checkout, compilation and test evidence | **MEASURED in CI**, Windows Server 2022 build 20348, MSVC 19.44.35230.0, Qt 6.11.3, Tesseract 5.5.4, Poppler 26.11.0, qpdf 12.4.2. Four CTest targets passed, with one internal skip in each GUI target. Export runner reported 38/38 with zero not run. | [Windows CI job 145331012499](https://github.com/sscheidl/joomex/actions/runs/47415788830/job/145331012499) |
| CI artifact identities | **MEASURED**. SHA-256 of all three outer ZIPs matches the GitHub artifact digests. The EXE hash is `4ebf7827c87521027dfedccb038cd53e3b574afa7055f4f7786ce2ffefc96b6e`. The inner source ZIP hash is `ea676405dd77e0c28175656b48319b957c673e7f64e100f0c368b6fdeb69f46c`. Both match `SHA256SUMS.txt`. | `Get-FileHash`, `build-manifest.json`, [Windows CI run 47415788830](https://github.com/sscheidl/joomex/actions/runs/47415788830) |
| Independent Windows measurements | **MEASURED**, Windows 11 build 26300, PowerShell 7.6.9, Python 3.12.10, pypdf 6.9.2, Pillow 12.3.0, Poppler 26.09.0, CMake 4.4.2. | Native GUI, `PDF-Ninja.exe --smoke-test`, `pdftotext`, `pdftoppm`, Python archive and PDF inspection |

## Not tested

- The independent post-write test matrix, annotation-only and optional-content edits, and a complete relink
  against modified Qt, as noted above.
- The remaining first-review Phase A and Phase B cases outside section 1a, including local offline startup,
  cancellation during writing, and system-level write failures.
