# Science OCR playground

Development tools for the advanced OCR of PDF Ninja (profile "Science & Technology"): a reproducible synthetic
benchmark, the scoring, and the training of the first-party science model. Not part of the application; Python is
needed only here, never at run time. Results and decisions: `docs/ADVANCED_OCR_BENCHMARK.md`,
`docs/ADVANCED_OCR_DESIGN.md`.

Everything generated (pages, training lines, checkpoints, models, reports, downloaded texts) goes into a work
directory **outside the repository**. Real documents never go there as training data.

## Requirements

* Python 3.11+ with `pillow numpy rapidfuzz fonttools` (`pip install -r requirements.txt`)
* fonts (Ubuntu 24.04 packages): `fonts-liberation fonts-dejavu fonts-noto-core fonts-crosextra-carlito
  fonts-crosextra-caladea fonts-inter fonts-stix fonts-texgyre` – all OFL, Apache-2.0, Bitstream Vera or GUST licensed
* Tesseract 5.5.4 built with the training tools (`-DBUILD_TRAINING_TOOLS=ON`), `pdftotext` (Poppler), `/usr/bin/time`
* for the PDF pipeline: a Linux build of PDF Ninja with tests (`pdf-ninja-testtool`)
* for training: `tessdata_best` `deu.traineddata` and `eng.traineddata` (commit `e12c65a9…`) and the `langdata_lstm`
  files `Latin.unicharset`, `Greek.unicharset`, `radical-stroke.txt`, `deu/deu.{punc,numbers}`,
  `eng/eng.{punc,numbers}` (commit `07930fd9…`)

## Benchmark

```sh
python generate_cases.py --work $W                      # dev (23 pages) and held-out test (62 pages), seed 20261211
python run_benchmark.py --work $W --split test --name standard --backend pdfninja --testtool <pdf-ninja-testtool>
python run_benchmark.py --work $W --split test --name science  --backend pdfninja --testtool <...> --profile science
python score_results.py --work $W --split test standard science                  # level 2: words in the text layer
python score_results.py --work $W --split test --level extracted standard science # level 3: pdftotext of the PDF
```

* `generate_cases.py`: pages with prose (public-domain books, downloaded and SHA-256 checked), random chemical
  formulas, ions, equations, units and mathematics with typographic subscripts and superscripts, inline formulas,
  mineral-water tables, small diagram labels, deliberately wrong "trap" expressions, at 150–400 dpi with blur, noise,
  JPEG, rotation, low contrast and uneven background. Every expression is assigned to a split by the hash of its text;
  the test split uses its own books and three fonts never used in training.
* `run_benchmark.py`: backend `cli` (Tesseract command line, engine level, for parameter sweeps) or `pdfninja` (the
  real export of PDF Ninja; level 2 are the words handed to the text layer, level 3 the text that `pdftotext -bbox`
  and PDF Ninja's own extraction read from the written PDF).
* `score_results.py`: CER/WER, exact-match rates per category, subscript/superscript/charge/arrow/Greek/operator
  character rates, unauthorized corrections on trap expressions, reading order, extraction losses, time, peak RAM.
  No normalization beyond white space: `H₂O`≠`H²O`, `Fe²⁺`≠`Fe³⁺`, `→`≠`⇌`≠`=`, `−`≠`+`, `≤`≠`<`.

## Training (science model)

```sh
python training/make_training_lines.py --work $W --count 60000 --out $W/lines-a
BEST=<tessdata_best dir> LANGDATA=<langdata dir> training/train.sh $W $W/lines-a runA <iterations> <learning rate>
```

`train.sh` follows tesstrain: packed line images (`training/pack_lines.py`), unicharset of the start model merged
with the ground truth, `combine_lang_model` with the German and English word lists, `lstmtraining --continue_from
deu.lstm --old_traineddata deu.traineddata`, then `--stop_training --convert_to_int`. Only training-split expressions,
training books and training fonts are used.

## Combination prototype and training mixes

* `engines/combine.py`: the selection rule of the profile "Science & Technology" applied offline to two `cli` runs
  (standard and science), for tuning on the dev split (`--confident 92 --punct` is the product rule).
* `engines/pdfjs_text.mjs`: PDF.js text extraction (`run_benchmark.py --pdfjs <node_modules/pdfjs-dist>`).
* `make_training_lines.py --mix a|prose|headings`; `train.sh` honours `PROTO` (keep the alphabet of an earlier run so
  its checkpoint fits) and `EXTRA_PACKS` (more pack folders). The final model is run B (`ocr-models.json`).

## Since the corrective review (rc.2)

* `run_benchmark.py` empties the result folder of a run, records failed pages as failed and writes `run.json`
  (dataset hash, seed, pages, engine and model hashes); `score_results.py` refuses incomplete, failed, stale or foreign
  results and comparisons of different page sets (`--allow-partial` only for exploration, marked in the report).
* New metrics: page CER including text outside every reference region, page CER/WER in output order with insertions,
  deletions and substitutions, spurious character and word rates, false science symbols (overall and per 1000 prose
  characters); units clipped at the page edge are excluded and counted; extraction is compared as a sequence for
  pdftotext, PDF.js and PDF Ninja.
* `analysis/overlap.py` measures which benchmark units also occur in the training lines of a model; `score_results.py
  --seen <file>` reports seen and unseen expressions apart.
* `generate_challenge.py`: `chem` (realistic worksheets, `sciocr/realistic.py`), `prose` (prose only, capital
  headings), `fp` (blank pages, structure drawings, diagrams, empty grids, marks, noise).
* `generate_rc3.py` / `score_rc3.py` (RC3): `rc3dev` (tuning) and `rc3test` (held-out) worksheet pages with
  legitimate Greek, italic lines, check marks, roots, equations, calculations, bordered tables and structure drawings
  (italic faces only here, so the earlier sets are unchanged); scored for Greek, roots, arrows and numbers kept and
  inserted falsely (`docs/ADVANCED_OCR_RC3.md`).
* `tests/test_scoring.py`: regression tests of the scoring (`python -m unittest discover -s tests`).
