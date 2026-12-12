# Advanced OCR – design (PDF Ninja 1.2.0-rc.2)

Changes since 1.2.0-rc.1 (review GPT-01 to GPT-08): `ADVANCED_OCR_CORRECTIVE_ACTIONS.md`.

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
letter or digit). Since rc.2 the science words must also reach a confidence of 1 (words read from drawings, specks and
diagram lines come out near 0), a group whose standard words span more than one line keeps them, and a place only the
science model read is placed by line membership (review GPT-04, GPT-06). Prose therefore stays as Standard reads it;
the science model alone would lose prose quality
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
  grayscale image and combines the words (`combineReadings()` in `ocrengine.cpp`, declared in `ocrengine.h` for the
  unit tests in `tests/core/tst_core.cpp`; `tools/science-ocr-playground/engines/combine.py` is the offline prototype
  of the rc.1 rule and is not kept in step). About 1.9× the OCR time of Standard.
* `OcrSettings { profile, replaceOwnLayers }` in `ExportOptions::ocr`.
* **Recognize again**: pages with a current PDF Ninja layer are skipped as before unless `replaceOwnLayers` is set.
  Every searchable export (since rc.2, not only anonymizing ones) first removes the layers it rewrites
  (`prepareOcrLayers`): stale layers, with the option also current ones. Duplicated pages share their layer, and PDF4QT
  deletes the data stream of a rewritten layer even when another page uses it. Since rc.4 the objects of the old
  layers are put back before the file is built (`restoreLayerObjects`), so a sharing page that is not rewritten keeps
  its layer unchanged; before, sharing pages were rewritten together. Old layer objects that no page references any
  more are then removed, so no old words stay behind in unreachable objects (GPT-07).
* **What "own layer" means.** PDF4QT recognizes its layer by metadata in `/PieceInfo` (a SHA-256 of the stream, a font
  key, a data stream) and by the form of the stream. A hash binds the metadata to the stream; it does not prove who
  wrote it – there is no authentication. Since rc.2 PDF Ninja removes or replaces a layer only when its stream shows
  every text in rendering mode 3, following the mode through `q`/`Q` from the visible default; before, a crafted file
  could claim visible text as a layer and have it removed (GPT-08, also in 1.1.0). A truly invisible foreign text layer
  with matching metadata can still be taken for an own layer and replaced; the visible page does not change. Foreign,
  flattened or doubtful layers are left untouched and named in a warning. The check after writing is unchanged and
  covers all pages with a new layer.
* Interface: *File → Save as searchable PDF …* (and the **OCR** button) first asks for the pages (all, current,
  page numbers), the profile – *Science & Technology* preselected since rc.3 – and the option *Recognize again pages
  that PDF Ninja already made searchable*. The choice is remembered for the session only (no settings file). The
  status bar names the profile and the pages that kept their earlier layer.
* Page choice (rc.3, `OcrSettings::pages`): pages outside it are skipped by `addOcrLayers`; with *recognize again*
  only their own current layers are replaced. Stale layers are refreshed on every page; a page that shares its layer
  with a chosen page keeps it (rc.4, review RC3 A1-H1). Chosen pages are recognized also with 40 or more characters of their own text.
* Test tool: job keys `ocrProfile`, `ocrReplaceOwn`, `ocrPages`; command `ocr-image`. Tests O06–O10 (export), core tests of
  `combineReadings` and of cancelling, GUI test `searchableSaveWithScienceProfileReplacesEarlierLayers`, and a science
  save in the packaging smoke test.
