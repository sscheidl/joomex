# Advanced OCR – test report (PDF Ninja 1.2.0-rc.1, rc.2 additions at the end)

MEASURED 2026-12-11. Linux: development container (4 vCPU, Ubuntu 24.04, GCC 13, Qt 6.11.3, Tesseract 5.5.4,
Leptonica 1.82.0, Poppler `pdftotext`, qpdf, PDF.js 4.10.38). Windows: GitHub Actions run of PR 77 (`windows-2022`,
MSVC, static Qt 6.11.3, Tesseract 5.5.4, Leptonica 1.87.0) – results in `ADVANCED_OCR_HANDOVER.md`. Not tested: the
owner's chemistry examination (not available here), school hardware, a clean Windows PC outside CI.

## Regression (Linux)

| Suite | Baseline 1.1.0 (`5afcd25`) | 1.2.0-rc.1 |
|---|---|---|
| `ctest`: core, fixtures, gui, gui-hidpi | 4/4 pass | 4/4 pass (gui with the new test `searchableSaveWithScienceProfileReplacesEarlierLayers`) |
| `tests/run_export_tests.py` | 38/38 pass | 40/40 pass (38 + O06, O07) |
| Smoke test `--smoke-test` with the packaging fixtures | – | standard save as before; science save: 2 layers replaced, no doubled text, redacted name absent |

New export tests:

* **O06** profile science on a 300-dpi scan with typographic subscripts and superscripts (`H₂SO₄`, `Fe³⁺ und SO₄²⁻`,
  `Calcium und Wasser`): the Unicode characters are in the words handed to the layer and in `pdftotext` output of the
  written file; the standard profile writes none of them; visible pixels unchanged; an unknown profile name is
  refused.
* **O07** recognizing earlier PDF Ninja layers again: kept by default (`ocrCurrentLayers` 1, text unchanged); with
  the option replaced once (`ocrReplacedLayers` 1, the word once, the new layer is a current PDF Ninja layer, the
  check after writing passes, pixels unchanged); in an anonymizing export with another page redacted the same, the
  redacted text absent.

## Security and integrity (unchanged guarantees)

* OCR still runs on the final page images after redaction (`exporter.cpp`, the redaction invariant is checked before
  OCR); both readings of the science profile get the same image.
* Replacing a layer goes through PDF4QT's own-layer verification (`readLayerInfo`: content, font, data and
  fingerprint); foreign or flattened layers are never removed (O05 still passes).
* The check after writing (`verifyWrittenDocumentWithOcr`) is unchanged and covers replaced pages, including pages
  whose new layer equals the old one (accepted only for pages recognized again on request).
* No new file access: the science model is read from the embedded resources by a reader that accepts only
  `sci.traineddata`; no temporary files, no logging of recognized text, no network code was added.

## Windows (GitHub Actions, PR 77)

| Run | Commit (PR head) | Result |
|---|---|---|
| 48815556845 | `9f15452` | build, unit/GUI tests, packaging checks passed; export runner ended at a Unicode message on the cp1252 console (fixed) |
| 48818233493 | `022148e` | all 40 export tests passed; the runner could not write its report as cp1252 (fixed) |
| **48820539770** | **`8d51e87`** | **green: build, QtTest (core, gui, gui-hidpi), 40/40 export and anonymization tests, packaging checks (imports only Windows DLLs, isolated and UNC start, read-only folder, licences, manifest), smoke test with a standard and a science save, corresponding-source archive** |

Smoke test of the final run (isolated folder): standard save as in 1.1.0; science save of the same window: 2 pages
recognized, 2 earlier layers replaced, 0 kept, redacted name absent, no text doubled; peak working set 52 MB.
The `pull_request` build uses GitHub's merge ref, so `build-manifest.json` names the merge commit; the code is that
of `8d51e87` on top of `main` `5afcd25`.

## Not tested

* The owner's chemistry examination; school computers; a Windows PC outside GitHub Actions.
* The private publication deny-list (not available here): only the generic publication checks ran (0 findings).

## Additions for 1.2.0-rc.2 (MEASURED 2026-12-11, Linux)

| Suite | Result |
|---|---|
| `ctest` | 4/4 pass |
| `pdf-ninja-coretests` | 27/27 pass, among them 5 cases of `combineReadings` (missing first/middle/last word, missing line, empty standard reading, two columns, table row, two-line groups, confident prose, punctuation-only noise), cancelling in both profiles, a dense page (2400 + 2400 words combined in 20 ms) |
| `tests/run_export_tests.py` | 42/42 pass (40 + O08, O09); O09 fails on the 1.1.0 build `5afcd25` as intended |
| `tools/science-ocr-playground/tests/test_scoring.py` | 10/10 pass |

* **O08** (GPT-07): three pages sharing one layer: replaced in a normal and in an anonymizing export – no object of
  the file (read by number from the cross-reference data, reachable or not) holds the old words; with one sharer
  stale, all sharers are recognized again and each gets its own current layer.
* **O09** (GPT-08): forged `/PieceInfo` metadata claiming visible text (no `Tr`; text after `Q`; clip mode 7; wrong
  hash) – the text and the rendered page stay, a warning names the page, with and without "recognize again". A truly
  invisible foreign layer with matching metadata may be replaced (documented limit).
