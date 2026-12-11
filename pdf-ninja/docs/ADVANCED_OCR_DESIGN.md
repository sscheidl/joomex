# Advanced OCR – design (PDF Ninja 1.2.0-rc.1)

Status of the milestones, measurements and evidence: `ADVANCED_OCR_BENCHMARK.md`, `ADVANCED_OCR_TEST_REPORT.md`,
`ADVANCED_OCR_HANDOVER.md`. Tools: `tools/science-ocr-playground/`.

## Starting point (verified, M0)

Baseline `sscheidl/joomex@5afcd25` (PDF Ninja 1.1.0; Windows build of CI run 47656692845 from commit `8350b912`:
Tesseract 5.5.4, Leptonica 1.87.0, Qt 6.11.3, EXE 47,064,576 bytes).

* `src/core/ocrengine.cpp`: Tesseract `deu+eng` from `tessdata_fast` (commit `87416418…`, SHA-256 pinned),
  `OEM_LSTM_ONLY`, `PSM_AUTO`, grayscale image, only word boxes and the start of a line are kept.
* `src/core/ocrlayer.cpp`: pages rendered at up to 300 dpi (10 MP, 4500 px), words written with the PDF4QT
  `PDFOCRTextLayerWriter` (glyphless CID font, Identity-H, identity `/ToUnicode`: every UTF-16 code unit is written
  and extracted as is), verified after writing.
* **Confirmed: the alphabet is the limit.** The LSTM unicharsets of `deu` (116 entries) and `eng` (112) of both
  `tessdata_fast` and `tessdata_best` contain none of `→ ⇌ ← ↔ − × ÷ · ± ≤ ≥ ≈ ≠ Δ α β γ μ π ₀–₉ ⁰–⁹ ⁺ ⁻ –`
  (checked with `combine_tessdata -u`). `°` and `—` are present. Subscript digits come out as `,` `;` letters or
  normal digits (`CaCO,`, `Fe,S,Fe,`), charges as `*`, `’`, `”`.
* The engine does not keep symbol boxes, baselines, confidences or alternatives (Tesseract 5 offers them in
  LSTM mode through `ResultIterator`, but they cannot restore characters the model cannot output).
* `tessdata` `equ` is a legacy (non-LSTM) model; it cannot run with `OEM_LSTM_ONLY` (M2: not pursued).

## Decision

One first-party Tesseract model `sci.traineddata` in a new profile **Science & Technology**, which reads every page
twice – with the unchanged standard models and with the science model – and combines the readings per group of
overlapping words: the science words are taken where they contain characters the standard models cannot write
(`±²³·¹×÷`, Greek, `–‰`, superscript and subscript digits and signs, arrows, `−√∞≈≠≤≥`) and the standard reading is
not confident there (a standard word is "confident" with a Tesseract word confidence of at least 92 and at least one
letter or digit). Prose therefore stays as Standard reads it; the science model alone would lose prose quality
(`ADVANCED_OCR_BENCHMARK.md`). The **Standard** profile is unchanged (same models, same settings, same code path).
No second runtime, no Python, no network, no GPU.

Rejected after measurement (`ADVANCED_OCR_BENCHMARK.md`):

| Approach | Result | Decision |
|---|---|---|
| `tessdata_best` deu+eng instead of fast (M2) | no gain on formulas, prose not better, 2.6× slower | no "High Accuracy" profile |
| Upscaling ×1.5, PSM 4 (M2) | no gain | not used |
| Geometric sub/superscript reconstruction on the standard output (M2) | impossible: the digits themselves are misread | not used |
| Multi-language `sci+deu+eng` (Tesseract's per-word vote) | prose kept, but most formula gains lost | not used |
| Science model alone | prose CER +1.7 pp on dev | replaced by the combination |
| Combination with a confidence comparison or a minimum science confidence | most formula gains lost | not used |
| Separate formula recognizer (M4, ONNX) | not needed for one-dimensional chemistry notation; adds a runtime | SKIPPED |

## The science model (M3)

* Start: `tessdata_best` `deu.traineddata` (commit `e12c65a9…`, Apache-2.0), network
  `[1,36,0,1 Ct3,3,16 Mp3,3 Lfys64 Lfx96 Lrx96 Lfx384 O1c…]`.
* Alphabet: the German alphabet plus the characters of the training text: subscripts `₀–₉ ₊ ₋ ₍ ₎`, superscripts
  `⁰–⁹ ⁺ ⁻ ⁽ ⁾ ⁿ`, arrows `→ ⇌ ⇄ ← ↔`, Greek `α β γ δ ε η θ κ λ μ ν π ρ σ τ φ χ ψ ω Δ Σ Ω Φ Θ Λ Π`, operators
  `− × ÷ · ± ≤ ≥ ≈ ≠ √ ∞ ‰`, `–`. Tesseract's training normalization is NFC (no compatibility folding), so `₂` stays
  `₂`. µ (U+00B5) and μ (U+03BC) look the same; the model writes U+03BC.
* Training data (`training/make_training_lines.py`): single lines rendered with typographic subscripts and
  superscripts (smaller digits, lowered or raised, like a word processor) and sometimes the precomposed glyphs;
  randomly composed formulas, ions, equations, units, mathematics and symbol sequences (valid and invalid alike, so
  the model learns the picture, not chemistry), public-domain German and English prose with and without embedded
  expressions, table rows; ten freely licensed fonts; 150–400 dpi with blur, noise, JPEG, low contrast. Only
  expressions whose hash puts them in the training split; never the benchmark's test books, test fonts, trap or
  textbook expressions, and never the owner's examination.
* Fine-tuning `lstmtraining --continue_from deu.lstm --old_traineddata deu.traineddata` (existing outputs keep
  their weights, new outputs are added), then `--convert_to_int`. Word list: union of the German and English
  word lists of tessdata_best.
* The model file is committed (`ocr-models/sci.traineddata`, pinned in `ocr-models.json` and
  `cmake/OcrModels.cmake`; owner's decision of 2026-12-11) and embedded into the EXE like the other models.

## Fidelity

Nothing in PDF Ninja edits recognized text: no dictionary of formulas, no balancing, no replacement rules. The
only "knowledge" is the trained network, and the training text deliberately contains random and invalid formulas
in equal measure. The benchmark's trap set (52 deliberately wrong textbook expressions) counts every output that
equals a "corrected" version.

## Product integration (M5)

* `OcrProfile { Standard, Science }` (`ocrengine.h`); the engine reads only the files of its profile from the
  embedded resources (one reader function per model set). Science runs two `TessBaseAPI` instances on the same
  grayscale image and combines the words (`combine()` in `ocrengine.cpp`; offline prototype with the same rule:
  `tools/science-ocr-playground/engines/combine.py`). About 1.9× the OCR time of Standard.
* `OcrSettings { profile, replaceOwnLayers }` in `ExportOptions::ocr`.
* **Recognize again**: pages with a current PDF Ninja layer are skipped as before unless `replaceOwnLayers` is set.
  Then the verified own layer is replaced by the writer (or removed when nothing is recognized); in an anonymizing
  export, `prepareOcrForAnonymization` removes it before the metadata is dropped. Foreign or flattened layers are
  handled as before (never removed; warned). A result identical to the old layer is accepted (the writer keeps the
  page unchanged). The check after writing is unchanged and covers these pages.
* Interface: *File → Save as searchable PDF …* first asks for the profile and the option *Recognize again pages
  that PDF Ninja already made searchable*. The choice is remembered for the session only (no settings file). The
  status bar names the profile and the pages that kept their earlier layer.
* Test tool: job keys `ocrProfile`, `ocrReplaceOwn`; command `ocr-image`. Tests O06, O07 (export), GUI test
  `searchableSaveWithScienceProfileReplacesEarlierLayers`, and a science save in the packaging smoke test.
