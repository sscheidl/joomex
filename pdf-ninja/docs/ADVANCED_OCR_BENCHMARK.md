# Advanced OCR – benchmark and milestone evidence

**rc.2 note:** the numbers below are those of the rc.1 report (2026-12-11, rc.1 scoring). GPT's review found weaknesses
in the scoring and in the training/test separation; the corrected tools, the overlap figures and a re-measurement of
rc.1 and rc.2 on the same pages are in `ADVANCED_OCR_CORRECTIVE_ACTIONS.md`. In particular, "held-out" below means a
separate hash split of whole expressions, not "never seen in training": 21–24 % of the test formulas and ions occur
inside training lines.

All values MEASURED on 2026-12-11 in the Linux development container (4 vCPU, 15 GiB RAM, Ubuntu 24.04; Tesseract
5.5.4 built from the tag, Leptonica 1.82.0 of Ubuntu, Qt 6.11.3, PDF4QT `ad154731`), unless marked otherwise. The
Windows build uses Leptonica 1.87.0; Windows timings are NOT MEASURED here. Tools and commands:
`tools/science-ocr-playground/README.md`. The owner's chemistry examination was not available in this environment:
all results on it are NOT MEASURED.

## M1 – benchmark set

`generate_cases.py --seed 20261211`:

| Split | Pages | Units | Use |
|---|---:|---:|---|
| dev | 23 | 696 | tuning (thresholds, training snapshots) |
| test (held-out) | 62 | 2318 | final numbers only; 1474 scientific units |

Test units: 315 molecular formulas, 269 ions, 229 equations, 225 mathematics/units, 60 symbol sequences, 180 inline
sentences (de/en), 80 diagram labels, 10 tables (64 ion cells), 52 trap expressions (deliberately wrong versions of
textbook expressions, with their "corrected" forms), 48 known textbook expressions, 572 prose lines from two books
(Kafka, *Die Verwandlung*; Faraday, *The Chemical History of a Candle*) and 40 first-party science sentences. Six scan
conditions (clean 300 dpi; scans at 150, 200, 300, 400 dpi with blur, noise, JPEG, ±0.4° rotation, lower contrast,
uneven background; degraded 300 dpi). 13 fonts, of which TeX Gyre Termes, TeX Gyre Adventor and Caladea appear only in
the test split. Split by SHA-256 of the expression text (70 % train, 10 % dev, 20 % test); training lines use only
the train split, the training books (Fontane, Goethe, Grimm in English, Darwin) and the training fonts.

Levels: (1) engine words (`run_benchmark.py --backend cli`, Tesseract CLI, same models and modes); (2) words handed
to the text layer by PDF Ninja (`--backend pdfninja`, the test tool's `export`); (3) text read back from the written
PDF by `pdftotext -bbox`, PDF.js 4.10.38 and PDF Ninja's own extraction.

## M0/M2 – baseline and Tesseract options (dev split, engine level)

| Metric | fast deu+eng (1.1.0) | best deu+eng | fast ×1.5 | best ×1.5 | fast PSM 4 | best deu |
|---|---:|---:|---:|---:|---:|---:|
| Prose CER % | 1.105 | 1.175 | 1.086 | 1.194 | 1.105 | 1.06 |
| Science CER % | 26.47 | 26.46 | 27.29 | 27.62 | 25.90 | 27.18 |
| Exact expressions % | 2.52 | 2.52 | 2.52 | 2.24 | 2.52 | 2.52 |
| Sub/superscripts, charges, arrows, Greek % | 0 | 0 | 0 | 0 | 0 | 0 |
| Seconds per page | 1.01 | 2.64 | 1.82 | 4.05 | 1.04 | 3.50 |

No setting of the existing models recognizes a single science character: they are not in the alphabets. M2 is
**HOLD** (model limitation confirmed); no "High Accuracy" profile.

## M3 – science model

Fine-tuning from `tessdata_best` deu (`training/train.sh`; ~10 iterations/s on one CPU core):

| Run | Data | Learning rate | Iterations | Dev: exact expressions (model alone) | Dev: prose CER (model alone) | Decision |
|---|---|---:|---:|---:|---:|---|
| PoC | 4k lines | 1e-4 | 3,000 | – | – | new characters start to appear (`₂`); training works |
| A | 60k lines (mix a) | 5e-4 | 24,600 | 15.7 % | 2.75 % | prose disturbed by the high rate |
| **B** | same, continued | 1e-4 | 26,100 | **23.8 %** | **2.85 %** | **final model ("b25k")** |
| C | +50k prose-heavy lines | 1e-4 | – | – | – | stopped, superseded by D |
| D | a + c + 40k with capital headings | 1e-4 | ~37,000 | 21.0 % | 6.18 % | worse; ended by a damaged training file |

Alone, the model loses prose quality (dev prose CER 1.1 % → 2.8 %: case of s/o/w, Greek look-alikes such as
`n`→`η`). The product therefore uses it **combined** with the standard models (`ADVANCED_OCR_DESIGN.md`); the two
rule parameters (protect standard words from confidence 92 that contain a letter or digit) were chosen on the dev
split:

| Dev split | Standard | Science model alone | Combined, threshold 90 | Combined, 92 + punctuation rule (product) |
|---|---:|---:|---:|---:|
| Prose CER % | 1.105 | 2.848 | 1.124 | 1.124 |
| Exact expressions % | 2.5 | 23.8 | 22.1 | 23.5 |
| Reaction arrows % | 0 | 66.7 | 37.0 | 65.4 |

Rejected combination rules (dev): per-word language vote `sci+deu+eng` (keeps prose, loses most formula gains);
"science only if at least as confident as standard" (exact expressions 23.5 → 11.8 %); a minimum confidence of the
science reading (30: 20.7 %, 50: 16.2 %). Subscripted words have low confidence by nature.

## Final results – held-out test split, product pipeline

`run_benchmark.py --backend pdfninja` with the Linux build of the final code (`ocrengine.cpp` with the science
model `9d58df10…`), level 2 (words in the text layer). "1.1.0" is the baseline build of `5afcd25`.

| Metric | 1.1.0 | 1.2.0-rc.1 Standard | 1.2.0-rc.1 Science |
|---|---:|---:|---:|
| Prose CER | 0.187 % | 0.187 % | 0.381 % (+0.19 pp) |
| Prose WER | 1.12 % | 1.12 % | 1.38 % |
| Scientific CER | 26.46 % | 26.46 % | 16.93 % (−36 % relative) |
| Exact molecular formulas | 5.1 % | 5.1 % | 21.0 % |
| Exact isolated ions | 0.0 % | 0.0 % | 27.9 % |
| Exact reaction equations | 0.0 % | 0.0 % | 3.9 % |
| Exact mathematics/units | 4.9 % | 4.9 % | 14.2 % |
| Exact expressions (all) | 2.4 % | 2.4 % | 17.5 % |
| Exact known textbook expressions | 2.1 % | 2.1 % | 18.8 % |
| Ionic charges (whole charge correct) | 0 % | 0 % | 82.6 % |
| Subscript characters | 0 % | 0 % | 75.9 % |
| Superscript characters | 0 % | 0 % | 82.1 % |
| Reaction arrows | 0 % | 0 % | 43.7 % |
| Greek letters | 0 % | 0 % | 44.1 % |
| Operators | 1.1 % | 1.1 % | 44.4 % |
| Inline sentences CER | 10.4 % | 10.4 % | 6.2 % |
| Table ion cells exact | 0 % | 0 % | 29.7 % |
| Diagram labels CER | 42.7 % | 42.7 % | 35.4 % |
| Unauthorized corrections (52 traps) | 0 | 0 | 0 |
| Reading order errors | 0 % | 0 % | 0 % |
| Units correct in 1.1.0 that became wrong / wrong that became correct | – | 0 / 0 | 30 / 229 |
| OCR time per page (20 pages, sequential, same load) | 1.66 s | 1.62 s | 2.99 s |
| Peak RAM of the export process | 266 MiB | 266 MiB | 289 MiB |
| Windows EXE | 47,064,576 B | 52,516,864 B (both profiles in one EXE) | |

By condition (Science, exact expressions / prose CER): clean 300 dpi 21.8 % / 0.12 %; scan 400 dpi 16.5 % / 0.32 %;
scan 300 dpi 18.8 % / 1.00 %; scan 200 dpi 13.7 % / 0.30 %; scan 150 dpi 11.1 % / 0.09 %; degraded 300 dpi
20.9 % / 0.59 %. Fonts never used in training: 13.0 % / 0.71 % (seen fonts: 18.9 % / 0.26 %).

Level 3 (written PDF): no character of the layer is lost by `pdftotext`, PDF.js 4.10.38 or PDF Ninja's own
extraction (multiset comparison, all 62 pages, both profiles). PDF.js gives exactly the layer metrics. `pdftotext`
re-segments words (prose CER Standard 0.86 %, Science 1.05 %; exact expressions 2.4 % / 17.1 %) – an effect of its
word grouping, the same for both profiles.

### Against the assignment's targets

| Gate (M3) | Result |
|---|---|
| Overall exact scientific formula recognition +15 pp | met: formulas +15.9 pp, all expressions +15.1 pp (narrowly) |
| Scientific character errors improve materially | met: −36 % relative |
| Prose CER regression ≤ 0.2 pp | met narrowly: +0.19 pp (test), +0.02 pp (dev) |
| No unauthorized corrections on the trap set | met: 0 of 52 |
| Loads in the production runtime, reasonable size and speed | met: Windows CI, +5.4 MB, 1.9× Standard |
| Desired targets (simple formulas ≥ 95 %, ions ≥ 90 %, equations ≥ 85 %, arrows ≥ 95 %, scripts ≥ 95 %) | **not met** (21 %, 28 %, 4 %, 44 %, 76–82 %) |

The model reads most individual subscripts, superscripts and charges, but whole formulas and especially whole
equations are often off by one character. More training data and longer training are the obvious next step; the
tools reproduce everything above.

## M4 – separate formula recognizer

SKIPPED. Chemistry notation in school documents is one-dimensional and fits a Tesseract alphabet; the remaining
errors are single characters a better-trained model can reduce. A second runtime (ONNX) and a formula detector would
add size and a new failure mode without evidence of benefit for this target. Not evaluated: Pix2Text-MFR,
PP-FormulaNet, RapidLaTeXOCR (NOT MEASURED).
