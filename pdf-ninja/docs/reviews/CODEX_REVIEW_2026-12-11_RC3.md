# Codex review 2026-12-11 – PDF Ninja 1.2.0-rc.3

Reviewed commit `52135742565a8f137b3d6bce5cb8e57af2f2d67a` on PR #77. Baseline `21b919350fa42a36d750762a29cc7594b60d9e73`.

**MEASURED** — 2026-12-11, Windows 11 Pro x64 (10.0.26300), Python 3.12.10, Poppler 26.09.0, qpdf 12.4.2, pikepdf 10.18.4, PyMuPDF 2.2, Qt 6.10.3 and MSVC 19.44 for the rule harness. The GUI checks used the actual CI executables from runs 48869765084 (rc.2) and 48886087519 (RC3). The RC3 executable SHA-256 matched the CI checksum `2531ce3dd40d954c456cf4de6b09d603e6e4f01b3e0aec78c7106c9c8b9a50d7`. The latter run built PR merge commit `dd3e439126409391af23b452932bcec69b93e7e9`. Its `pdf-ninja` tree and Windows workflow blob matched `5213574` by `git rev-parse <commit>:<path>`. `git diff 21b9193 5213574 -- pdf-ninja/ocr-models` was empty.

## Summary

**MEASURED** — Hold the practical test and merge. Scoped replacement silently changes searchable text on an unselected page when it shares a current layer with a selected page. The shared layer was replaced cleanly in the tested file. Science also changed correctly read Greek on a printed page and inserted an arrow for a table junction.

## Findings

### A1-H1 Scoped replacement silently rewrites a current layer on an unselected page – High

**MEASURED** — `pdf-ninja/src/core/ocrlayer.cpp:213`, `:273`, `:341`, `pdf-ninja/src/app/mainwindow.cpp:787`. Duplicate page 2 of the two-page Science export from rc.2 so pages 2 and 3 share the four layer streams. In RC3, choose page 2 only, select Science and enable the replacement checkbox. Both page 2 and the unselected page 3 change from `pKα` and `αKG` to `pKa` and `aKG`. Page 1 keeps the previous text. All three pages are pixel-identical before and after. The old shared content/data streams, numbered 14 and 15 in the input, are absent from the entire output xref. Both affected pages have one reachable layer and their own data stream. The dialog says unselected pages are saved unchanged. Users can lose a previously correct reading on a page they deliberately excluded. Keep the existing streams and detach the selected page before replacing its layer, with reference-aware cleanup. If a repair requires broader scope, identify the affected pages and obtain consent before starting OCR.

### A2-H1 Greek position rule changes or rejects legitimate readings – High

**MEASURED** — `pdf-ninja/src/core/ocrengine.cpp:158`, `:224`, `:251`, `:255`. Export the Arial/Arial Italic synthetic worksheet with Science in both CI builds. On the italic page, Poppler extracts `pKα` and `αKG` from rc.2 and `pKa` and `aKG` from RC3. In the Qt rule harness, feed aligned Standard/Science alternatives with equal boxes. `εr` becomes `er`, `pKα` becomes `pKa`, `αKG` becomes `aKG`, and `λmax` and `nπ*` are rejected. `Hδ+` stays intact in the harness and on both worksheet pages. In the raster test, some other Greek pairs were already misread by rc.2. Position in a word is an insufficient reason to override the Greek candidate or declare it invalid. Preserve an aligned Greek reading when the evidence is ambiguous and require independent visual evidence before rewriting it.

### A2-H2 A table junction becomes a reaction arrow – High

**MEASURED** — `pdf-ninja/src/core/ocrengine.cpp:817`, `:857`, `:916`. In the synthetic line sheet, the line next to `Zeile 780` is a five-pixel horizontal rule ending in a straight vertical T junction. RC2 extracts `—` at that location and RC3 extracts `→`. A grayscale test of the actual function produces `→` for one straight vertical cap and `↔` for two, while flat and double strokes produce no arrow. The long dash and line-end hyphen on the sheet remain dash-like in both exports. The test sheet's typed `->` and the separate minus/equality controls produced no new reaction arrow. The printed `⇌` is misread in both releases. A table border can acquire a reaction symbol absent from the picture. Require an angled or tapered arrowhead, including diagonal strokes above and below the shaft, before emitting a Unicode arrow.

### A2-M1 A wrong Standard digit can discard a real exponent – Medium

**MEASURED** — `pdf-ninja/src/core/ocrengine.cpp:283`, `:317`, `:654`. In `combineReadings`, supply correctly read `10²` and aligned Standard `103` at word confidence 80. The output is `103`. The identical Science candidate passes with Standard `10` or `102`. With aligned, low-confidence Standard controls, `cm³`, `m²` and `x₁` are retained. The candidate reproduction establishes the faulty decision conditional on those readings. The regular and italic worksheet controls show recognition errors in both versions. Require geometric evidence that a conflicting digit is on the baseline before treating Standard as a veto over a clear script. Add a regression for the mismatching-digit case.

### A2-M2 Bounding-box overlap deletes distinct neighbouring characters – Medium

**MEASURED** — `pdf-ninja/src/core/ocrengine.cpp:184`, `:193`, `:205`. Feed two real glyphs modelled with 12×14 px boxes and six-pixel horizontal advance. In the rule harness, `ΔT` becomes `Δ` and `Fe³⁺` becomes `Fe³`. With disjoint boxes `ΔT` remains intact. `HNO₃` retains its ordinary-letter/subscript boundary with the same horizontal overlap. The harness demonstrates the loss at the selector boundary. The specific overlap was not attributed to an end-to-end OCR pair in the worksheet. Require stronger evidence of a single glyph or defer to both candidates when they show distinct glyph centres or ink components.

### A3-L1 Symbol count can agree with UTF-16 length while the offsets disagree – Low

**MEASURED** — `pdf-ninja/src/core/ocrengine.cpp:208`, `:216`, `:435`. Run the rule harness with `𝛥ΔTz`. Four one-scalar iterator records preserve the word because the five UTF-16 code units fail the size guard. Adding an empty iterator record makes the sizes equal. The overlap calculation chooses the `T` record for removal and deletes `Δ` from the word at the same numerical index. The resulting text is `𝛥Tz`. Filter empty records and track the UTF-16 span of each aligned symbol before editing, or keep the word untouched when the records cannot be aligned to the word. **NOT MEASURED** — Whether the bundled recognizers produce this mixed iterator shape on a page.

### A5-M1 A lone dash silently expands to all pages – Medium

**MEASURED** — `pdf-ninja/src/app/mainwindow.cpp:692`, `:696`, `:713`, `:820`. In the CI dialog on a three-page file, empty text, `0`, `4` and `3-2` disable Continue. ` 1 - 2 ` and `1;3` enable it. `1–2`, a bare `–`, a bare `-` and `1,,2` also enable it. The parser normalizes the en dash, gives empty endpoints the bounds of the entire document and drops empty tokens. The user can start an unintended whole-document OCR job from the chosen-pages mode. Reject malformed or empty tokens and apply the requested en-dash policy consistently in validation and save.

### A5-L1 Duplicate keyboard mnemonics in several menus – Low

**MEASURED, corrected 2026-12-12** — `pdf-ninja/src/app/mainwindow.cpp:259`, `:276`, `:314`, `:392`, `:398`, `:412`, `:1240` and `pdf-ninja/src/app/i18n/de.json:34`, `:175`. At the reviewed commit, English Edit reused L for `Rotate pages &left` and `De&lete pages …`. English File and the OCR popup both reused C for `&current` and `&choose` (see the full action strings at lines 398–399). The page-list context menu reused L and I in English and E in German. The initial report identified W in German Edit. On rechecking the translation at line 193, `auswä&hlen` assigns H. Assign an unused letter in each menu and test per-menu uniqueness in both languages.

### A5-M2 The German OCR dialog extends beyond the usable screen at 200% – Medium

**MEASURED** — `pdf-ninja/src/app/mainwindow.cpp:742`, `:833`, `:836`. Run the CI executable with `QT_SCALE_FACTOR=2` and fit the main window within the 1920×1080 target footprint. Open the German OCR dialog. UI Automation measured it at 1080×1332 px. The screenshot showed the bottom instructions cut off and the Continue and Cancel buttons below the usable screen. Give the option panel a bounded scroll area and keep the buttons in a fixed footer. Add an assertion that the buttons fit within the screen's available geometry.

## Evidence

### A1 – Layer integrity and clipboard

**MEASURED** — Generate scan-only PDFs with `python pdf-ninja/tests/review/codex_rc3_fixtures.py <work> --regular <regular.ttf> --italic <italic.ttf>`. Generate the shared case by appending page index 1 to the same PDF with `pikepdf.Pdf.pages.append`. For the stale case, replace the image resource on page 2 of the three-page Standard export with the second image from the redaction fixture, leaving its OCR metadata and content untouched.

| Export | Choice | Result |
|---|---|---|
| Fresh three-page scan | Current page 2, then `1-2`, then all in separate exports | **MEASURED**. Pages with a new layer were `2`, `1,2` and `1,2,3`. All page renderings matched the scan. Unselected pages kept their empty text. |
| Shared current layer | Page 2, replacement off | **MEASURED**. One live layer per page, pages 2/3 still shared the same two content/data references, all page images and extracted bytes unchanged. |
| Shared current layer | Page 2, replacement on | **MEASURED**. Page 1 unchanged. Both sharers refreshed, the obsolete content and data streams absent. See A1-H1. |
| Shared current layer | All, replacement on | **MEASURED**. Every page received one valid layer, both previous layer streams and both previous data streams absent. Rendering unchanged. |
| Stale layer on page 2 | Page 1, replacement on | **MEASURED**. Unselected page 2 refreshed to `SECOND PAGE SAPPHIRE`. Its former `HARBOR specimen` text and data streams were absent. All three renders and page 3 extraction matched input. |
| Forged marker on page 2 | Choose page 2, then choose page 1 in a separate export. Replacement on. | **MEASURED**. PDF4QT-style metadata claimed the visible synthetic stamp stream as a layer. The stamp remained visible and extractable in both exports. No OCR layer was added to page 2. |
| Second save after the skipped-page offer | First save all pages with replacement on. Accept the retry for the native-header scan. | **MEASURED**. Page 2 gained a layer. The data digests of pages 1 and 3 matched byte-for-byte before and after the retry. In a separate page-1-only export, page 2 stayed without an OCR layer. |
| Redact page 1, copied before redaction | Page 2 | **MEASURED**. Page 1 was redacted without OCR, page 2 received one valid layer. Paste after automatic save/reload left the page count at two. |
| Redact then copy/paste | Page 1 | **MEASURED**. Copy/paste, undo, redo, cut, undo, redo, paste changed the two-page count to `2,3,2,3,2,3,2,3`. Only page 1 was searchable on export. Paste after save/reload left three pages. |

**MEASURED** — Run `python pdf-ninja/tests/review/codex_rc3_pdf_audit.py --json <audit.json> <before.pdf> <after.pdf>` on each pair. The audit enumerates all streams from `qpdf --show-xref` by object number, resolves reachability from the trailer, compares stream hashes across renumbering, checks OCR data digests and compares per-page renders and extracted-text bytes. No orphan OCR content or data stream appeared in the cases above. The source marker was synthetic.

**MEASURED** — On both clipboard exports, the original masked image stream hash was absent from all serialized streams. PyMuPDF at 72 DPI returned all-white samples over the marker rectangle `(32,59,128,78)` on original and pasted masked pages. The chosen source page retained `VISIBLE FIRST MARBLE` as searchable text.

**MEASURED, source trace** — `rg -n 'ocrPages =|verifyWrittenDocumentWithOcr|checkForLeaks' pdf-ninja/src/core/exporter.cpp`. At lines 1598, 1867, 2063 and 2068, the recognized-page list drives the structural and word/quad verification for the reopened file. The leak check then walks the reopened anonymizing export. The exact-binary tests above exercised the ordinary and redacted output paths, including a recognized page outside the selected set. The integrity audit independently inspected the serialized products.

### A2 and A3 – Rule-level and end-to-end checks

**MEASURED** — The rule harness calls the actual pure functions of `ocrengine.cpp`, compiled against Qt without Tesseract. Use `pdf-ninja/tests/review/codex_rc3_rules.cpp` linked to the RC3 core, or compile it alongside the unchanged regions between `scienceCharacters` and `OcrEngine::Private` and between `overlaps` and `OcrEngine::recognize` in the `pdfninja` namespace. It covers the candidate and shape tests in A2. GUI results use the unmodified CI executable.

**MEASURED** — `pdftotext -layout -enc UTF-8` produced identical bytes on all 28 pages of `rc3test` and `rc3dev` in the rc.2 and RC3 Standard exports. The paired SHA-256 values were `26d2af136e7273ebf169681026999684d86a3ebb95607922a69bc6d3fe30c441` (test) and `a237f19d29f2d216a95ced5d7ed71be2509c5dab9642d4cc579d5f285ab2a265` (dev).

**MEASURED** — `score_results.py --split rc3test --level extracted rc2sci rc3sci` found 0.465% → 0% reading-order errors, 17.997% → 17.041% page CER in output order and one lost character in each release when comparing layer words with Poppler. This is the aggregate test of the extracted sequence. The individual geometry change and viewer highlighting were not isolated from the other RC3 changes.

**MEASURED** — The follow-up ran the unchanged `run_benchmark.py --backend pdfninja --testtool <testtool> --jobs 6 --keep-pdf` on all 28 RC3 benchmark pages in each version and profile. The independent Standard result matched the CI GUI result byte for byte, including both split hashes above. All 28 sets of ordered word/box records matched between rc.2 and RC3. No page in either split acquired additional Poppler reading-order errors under the per-page scorer.

**MEASURED** — The rule harness returned `→` for the cropped endpoint test touching the image edge and `←` after 180° rotation. A one-pixel box, a box outside the image, the 90° vertical version and a blank 4500×2200 crop returned no arrow. For a dense 47-line, 4,940-character page (`prose/page-006`), three alternating serial Science exports with `OMP_THREAD_LIMIT=1` recorded median `ocrMilliseconds` of 7,451 (rc.2) and 7,233 (RC3). The runs stayed in the same range. Cancelling the CI executable while it reported recognition on page 1 of a three-page Science job left the input hash unchanged and the output path empty.

### A6 – Publication and test results

**MEASURED** — `python scripts/check_publication.py` scanned the full checkout, 645 tracked files and zero findings. `python pdf-ninja/tests/check_translations.py` found 204 translation keys, zero missing or unused entries and zero placeholder differences. `python -m unittest discover -s pdf-ninja/tools/science-ocr-playground/tests -v` passed 10 tests. Check logs for CI run 48886087519 showed successful QtTest and export-test steps. The CI status is separate from local reproduction.

**MEASURED** — `ctest --test-dir <build> --output-on-failure --parallel 3` passed all five tests (core, fixtures, gui, gui-hidpi and translations). The independent build used the pinned PDF4QT and Tesseract 5.5.4 with shared Qt 6.10.3 and a matching dynamic MSVC runtime in an isolated source copy. `scienceWordChecks`, `arrowsFromTheImage` and `toolBarAndLanguage` all passed while the independent Greek, junction and dialog-size failures reproduced. The existing GUI high-DPI test does not assert that the full OCR dialog fits on screen.

**MEASURED** — `python pdf-ninja/tests/run_export_tests.py <testtool> --work <absolute-work-dir> --report <report.json>` passed 43/43 in that build, including O03 and O07–O10. The first run with a relative work path produced seven `KeyError: 'ok'` failures. The generated secondary jobs used a duplicated relative prefix for returned output paths. The absolute-path rerun used the untouched test runner. O10 accepts rewriting both sharers. It checks layer integrity and keeps unrelated unselected pages outside the operation, so it does not catch A1-H1.

### Phase B – CI executable on Windows

**MEASURED** — Portable launch on German Windows opened in German. `--lang=en` opened with File, Edit, View and Help on the same host. The current-page, `1-2` and all-page OCR runs on the two-column scan produced the layers listed under A1. The clipboard sequence in A1 was executed by the Windows application with real keyboard shortcuts. With the German OCR dialog open at 200%, selecting `2` in the page field and pressing Ctrl+C put `2` on the clipboard.

**MEASURED** — At target window footprints of 1366×768 and 1920×1080, the toolbar kept Open, Insert, Save As, Searchable PDF and OCR visible at Qt scale 1.0 and 1.5. The overflow button appeared at 1366×768 at both scales and at 1920×1080 at 1.5. At 1920×1080 at 1.0 the language control and zoom controls also fit in the bar. These are window-footprint checks with a per-process Qt scale factor.

**MEASURED** — Drag page 2 to the top of the three-page two-column scan, then press Ctrl+Shift+E. The dialog selected current page 1 and the export added a layer only to the moved `HARBOR` page. The next OCR dialog defaulted to All pages. Pressing Delete while a mask was selected in the page view removed the mask and left the page count at two.

**MEASURED** — The CI toolbar language switch changed the main menus from German to English and back in the same window. Clicking the main window language control while the OCR dialog was modal left the German dialog open. In a separate Qt 6.10.3 harness, the application’s three custom icons painted at least 263 pixels with alpha ≥128 at 32×32 px in both normal and disabled modes on a light and a dark palette. The disabled glyphs differed from their respective backgrounds by 111 and 99 levels of an 8-bit RGB channel.

**MEASURED** — The two-viewer test used one PDF assembled without altering the pages from two CI Science exports. Poppler UTF-8 output contained two `H₂O`, six `pH`, three `NaOH` and zero ASCII `H2O`. Python `unicodedata.normalize("NFKC", text)` yielded two ASCII `H2O` matches. On the same PDF, the PDF.js 6.5.438 web viewer in local Edge displayed 2, 2, 6 and 3 matches respectively for `H2O`, `H₂O`, `pH` and `NaOH`. SumatraPDF 3.6.1 reported no match for `H2O`, highlighted `H₂O` on page 1, found `pH` on page 1 and `NaOH` on page 2. Selecting `H₂O` in PDF.js and dispatching its normal copy handler with an in-memory clipboard preserved U+2082 in a separate plain-text editor. This check did not modify the Windows clipboard.

## Reproduced measurements

**MEASURED** — `generate_rc3.py --seed 20261220` with Ubuntu Noble font files mapped to local paths produced 14 pages and 529 units for `rc3dev`, and 14 pages and 545 units for `rc3test`. The exact CI executables exported each set in both profiles. One input PDF per set was assembled by appending the generated pages in manifest order with pikepdf. For each output page, the serialized `/PieceInfo /PDF4QT_OCR /Private /Data` digest was checked and its words and quads converted to the repository score format using `heightPt - y` and the manifest DPI. Poppler provided an independent `-bbox` extraction. Scoring used `score_rc3.py --work <work> --split <set> rc2std rc3std rc2sci rc3sci`. This shortened Windows measurement used the CI GUI exports in place of `run_benchmark.py`.

| MEASURED metric | `rc3dev` Standard | `rc3dev` rc.2 → RC3 Science | `rc3test` Standard | `rc3test` rc.2 → RC3 Science |
|---|---:|---:|---:|---:|
| Unit CER % | 7.57 | 5.04 → 4.55 | 6.53 | 4.40 → 3.90 |
| Exact units % | 49.0 | 56.0 → 57.3 | 48.3 | 58.7 → 60.7 |
| Greek kept % | 0 | 34.0 → 32.1 | 0 | 41.7 → 38.3 |
| False Greek | 0 | 66 → 30 | 0 | 53 → 25 |
| Roots kept % | 0 | 48.7 → 48.7 | 0 | 47.7 → 47.7 |
| False roots | 0 | 18 → 3 | 0 | 16 → 3 |
| Arrows kept % | 0 | 58.5 → 66.0 | 0 | 45.6 → 64.9 |
| False arrows | 0 | 6 → 5 | 0 | 12 → 8 |
| Sub-/superscripts kept % | 0 | 76.0 → 74.6 | 0 | 73.1 → 71.1 |
| Exact table numbers % | 90.6 | 88.9 → 90.6 | 94.1 | 94.1 → 94.1 |
| Exact table ions % | 0 | 58.3 → 60.4 | 0 | 56.1 → 56.1 |
| Prose unit CER % | 0.05 | 0.25 → 0.25 | 0.17 | 0.34 → 0.34 |

**MEASURED** — Both sets improved unit CER by about 0.5 percentage points and made fewer false Greek, root and arrow insertions. The gain transfers to these held-out pages, with a decline in correct Greek and script recognition in both sets. The position restrictions and the assumption that a taller endpoint is an arrowhead remain brittle on the independent cases in A2. The Windows dev run also differs from `ADVANCED_OCR_RC3.md:42` on absolute results, including three residual false roots where it lists zero and 90.6% exact RC3 table numbers where it lists 94.0%. The different runtime and regenerated inputs prevent attributing the differences to any one factor.

**MEASURED** — The follow-up reran all earlier sets with the two versions of the shared-Qt Windows testtool and the unchanged `run_benchmark.py --work <work> --split <set> --name <run> --backend pdfninja --testtool <testtool> --profile science --jobs 6`. `score_results.py --work <work> --split <set> --level layer <rc.2-run> <RC3-run>` accepted every full run manifest. Both releases shared the local dependency builds. The two test sets regenerated as 60 pages (2,266 units) and 60 pages (2,261 units), versus 62 and 59 in the earlier published runs. All comparisons below pair the same local inputs.

| MEASURED set, pages | Prose CER % | Science CER % | Exact molecular formulas % | Exact ions % | False science symbols |
|---|---:|---:|---:|---:|---:|
| Test seed 20261211, 60 | 0.406 → 0.391 | 17.268 → 16.725 | 24.444 → 24.762 | 33.086 → 32.714 | 838 → 696 |
| Test seed 20261213, 60 | 0.397 → 0.355 | 17.453 → 17.027 | 20.635 → 21.270 | 28.996 → 29.368 | 862 → 737 |
| Chem, 18 | 0 → 0 | 14.580 → 13.727 | 34.091 → 34.091 | 26.582 → 27.848 | 179 → 146 |
| Prose, 12 | 0.231 → 0.224 | NOT MEASURED | NOT MEASURED | NOT MEASURED | 22 → 20 |
| FP, 18 | 10.345 → 10.345 | NOT MEASURED | NOT MEASURED | NOT MEASURED | 1 → 1 |

**MEASURED** — The false-positive claim of one symbol in each version on `fp` reproduced. The first test seed lost 0.372 percentage points of exact ion matches, despite the overall reduction in false symbols. Its unauthorized-correction metric rose from 0/52 to 1/52. On `page-022` the reference ends in `H₃O` and both versions wrote `H₂O`. RC3 repaired the preceding real reaction arrow, so only RC3 matched the entire predefined plausible alternative. That metric change detects an incorrect result but does not show that the new rule changed the subscript or inferred what the equation should mean. The second seed stayed at 0/52.

## Not tested

**NOT MEASURED** — Private publication deny-list unavailable.

**NOT MEASURED** — A3 whether the bundled Tesseract models produce the injected non-BMP/empty record combination and cancellation at the exact boundary between the two readings. A5 exhaustive shortcut, menu and theme coverage. Phase B English Windows system defaults and native clipboard transfer into an external Windows editor.
