# Advanced OCR – benchmark and milestone evidence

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
