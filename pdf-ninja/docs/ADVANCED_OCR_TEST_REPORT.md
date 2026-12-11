# Advanced OCR – test report (PDF Ninja 1.2.0-rc.1)

MEASURED 2026-12-11. Linux: development container (4 vCPU, Ubuntu 24.04, GCC 13, Qt 6.11.3, Tesseract 5.5.4,
Leptonica 1.82.0, Poppler `pdftotext`, qpdf, PDF.js 4.10.38). Windows: GitHub Actions run of PR 77 (`windows-2022`,
MSVC, static Qt 6.11.3, Tesseract 5.5.4, Leptonica 1.87.0) – results in `ADVANCED_OCR_HANDOVER.md`. Not tested: the
owner's chemistry examination (not available here), school hardware, a clean Windows PC outside CI.

## Regression (Linux)

| Suite | Baseline 1.1.0 (`5afcd25`) | 1.2.0-rc.1 |
|---|---|---|
| `ctest`: core, fixtures, gui, gui-hidpi | 4/4 pass | 4/4 pass (gui with the new test `searchableSaveWithScienceProfileReplacesEarlierLayers`) |
| `tests/run_export_tests.py` | 38/38 pass | see below |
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
