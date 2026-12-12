# Advanced OCR – corrective actions after GPT's review (PDF Ninja 1.2.0-rc.2)

Review: GPT, source-level review of `sscheidl/joomex@63107079` (PR #77, 1.2.0-rc.1), 2026-12-11. That commit stays
the immutable reference of the rc.1 build (CI run 48820539770, `PDF-Ninja.exe` SHA-256 `71c4a0ce…c033b`). Corrective
commits: `f479020` (GPT-07), `1095c1f` (GPT-08), `3c3fd5f` and later (C1–C7). No Codex review of rc.1 had been
submitted when the work started. Everything below is MEASURED on 2026-12-11 in the Linux development container
(Ubuntu 24.04, GCC 13, Qt 6.11.3, Tesseract 5.5.4, Leptonica 1.82.0, PDF4QT `ad154731`) unless marked otherwise;
Windows results come from the GitHub Actions build (`ADVANCED_OCR_HANDOVER.md`).

## Summary

| Finding | Reproduced | Severity (revised) | Correction | Regression test | Status |
|---|---|---|---|---|---|
| GPT-07 orphaned OCR streams | yes, dynamically (normal export; also a second, pre-existing defect: shared layer data deleted) | Medium (not reachable in redacting exports) | rewritten layers removed before recognition together with every layer sharing objects; unreachable old layer objects deleted | export test O08 | fixed |
| GPT-08 forged ownership metadata | yes, dynamically: **visible** text removed by a crafted file, also in 1.1.0 | High | a layer is removed or replaced only when every text in it is shown in mode 3 (mode followed through q/Q) | export test O09 (fails on 1.1.0) | fixed; limit documented |
| GPT-01 training/test separation | yes (source) and quantified | Medium | generators fixed; overlap measured and reported per unit; new independent sets | `analysis/overlap.py`; report columns | fixed for future data; existing model evaluated with overlap shown |
| GPT-02 unassigned text not in CER/WER | yes (isolated reproduction) | Medium | whole-page metrics, spurious and false-science-symbol rates | `tests/test_scoring.py` | fixed |
| GPT-03 missing results skipped | yes (isolated reproduction) | Medium | fail-closed runs and scoring | `tests/test_scoring.py` | fixed |
| GPT-04 placement of science-only words | yes (source; unit test) | Medium | line-membership placement, missing-line handling, two-line groups keep standard words | 5 core tests of `combineReadings` | fixed |
| GPT-05 extraction fidelity metrics | yes (isolated reproduction) | Low–Medium | sequence metrics for pdftotext, PDF.js and PDF Ninja | `tests/test_scoring.py` | fixed |
| GPT-06 unconditional science-only words | yes (source); measured on a false-positive set | Medium | science words below confidence 1 never taken (both paths); punctuation-only science-only groups dropped | core test; false-positive set | fixed; trade-off documented |

Not one previously published rc.1 number is silently replaced: the before/after comparison below re-measures rc.1
with the corrected tools on the same pages.

## GPT-07 – orphaned OCR streams (security question)

* **Source behaviour (confirmed).** `removeLayerFromPage()` keeps a content stream when `isContentUsedByOtherPage()`
  finds another page using it – in the *original* document. It sets the data stream to null unconditionally.
* **Dynamic reproduction.** A page made searchable, duplicated three times (PDF Ninja's duplication shares the layer's
  content stream `12 0` and data stream `17 0`), then saved with Science and "recognize again": the written file held
  the old content stream with the old words as an object no page referenced (found with a reader that lists every
  object of the cross-reference data; a qpdf rewrite hides such objects). Anonymizing export: clean, because
  `PDFOptimizer::RemoveUnusedObjects` runs after the old layers are removed.
* **Second defect found while testing (pre-existing in 1.1.0).** When only one of the sharing pages is rewritten
  (a stale layer), the shared data stream is deleted and the other pages keep a layer without data: they turn "stale"
  in the written file (1.1.0 reproduces this: pages 1 and 2 current → stale after an export that rewrote page 3).
* **Actual impact.** Old OCR words of the same page image remain hidden in a normal (not redacting) export; a retained
  page's layer metadata is damaged. Redaction guarantees are not affected (redacting exports were clean).
* **Correction.** `prepareOcrLayers()` (all searchable exports, formerly only anonymizing ones) removes the layers the
  export rewrites before recognition, expanded to every page whose layer shares a content or data object with one of
  them; afterwards, of the objects of exactly those layers, the ones no longer reachable from the trailer are deleted.
  Foreign objects are never considered. The writer then writes fresh layers; its idempotency short-cut can no longer
  see a shared object.
* **Test O08.** Three sharing pages replaced in a normal and in an anonymizing export: no object of the file contains
  the old words; one sharer stale: all three recognized again, each with its own current layer.
* **Remaining limit.** Sharing pages are recognized together (a little more OCR time when one duplicate changed).
  *Superseded in rc.4:* this also changed pages the user had not chosen (review RC3 A1-H1); sharing pages are now
  separated instead (`ADVANCED_OCR_RC4.md`).

## GPT-08 – forged ownership metadata (security question)

* **Source behaviour (confirmed).** `isBoundOwnContentStream()` = stored SHA-256 equals the decoded stream and
  `isInvisibleTextStream()`. The latter accepts only text operators and requires every `Tr` operand to be 3 – but text
  shown before any `Tr` (mode 0, visible) or after a `Q` that restores mode 0 passes. A stale layer is removable on
  `isContentOwn` alone (1.1.0: `ocrlayer.cpp`, stale branch; rc.1: also `prepareOcrForAnonymization`).
* **Dynamic reproduction.** Synthetic page: image + visible "STEMPEL GEPRUEFT" in its own stream + `/PieceInfo`
  claiming that stream (correct SHA-256, a font key, wrong fingerprint). 1.1.0 and rc.1: export succeeded without a
  warning, the visible text was gone, the rendered page changed. Same with "q BT 3 Tr … ET Q BT (visible) Tj ET".
* **Actual impact.** A crafted file can make a searchable export silently delete visible text. Requires deliberate
  construction; no confidentiality impact (nothing hidden is revealed); integrity impact on the visible page.
* **Correction.** `isRemovableOwnLayer()` in PDF Ninja: PDF4QT's checks **and** a strict pass over the stream that
  follows the rendering mode through `q`/`Q` from mode 0 and requires mode 3 for every text-showing operator. Used for
  every removal and replacement. Otherwise the page is not touched and the export warns ("Outdated OCR text could not
  be safely replaced on these pages").
* **Test O09.** No `Tr`, text after `Q`, clip mode 7, wrong hash: text and pixels unchanged, page named in a warning,
  with and without "recognize again" (fails on 1.1.0).
* **Remaining limit (documented, not fixable by metadata).** The metadata is not authenticated. A truly invisible
  foreign text layer with forged, self-consistent metadata is indistinguishable from an own layer and may be replaced
  by new OCR text; the visible page cannot change. No document claims cryptographic provenance any more
  (`ADVANCED_OCR_DESIGN.md`).

## GPT-01 – training/test separation

* **Confirmed.** `make_training_lines.py` table rows took ions of `ION_NAMES_DE` without `split_of()`/`FIXED_TEST`;
  the benchmark generator did the same for test tables; expression fragments inside training lines are not separated
  by the hash split of whole expressions.
* **Quantified** (`analysis/overlap.py`, the 60,000 training lines of the shipped model, unit text found as a
  whole-token sequence inside a training line):

  | Set | Formulas | Ions | Equations | Math/units | Table ions | Reserved test expressions found in training |
  |---|---:|---:|---:|---:|---:|---:|
  | test, seed 20261211 | 66/315 | 65/269 | 0/229 | 15/225 | 34/64 | 51 of 99 (e.g. `H₂O` 828×, `Na⁺` 144×) |
  | test, seed 20261213 | 54/315 | 67/269 | 0/229 | 9/225 | 41/61 | – |
  | chem (realistic) | 44/86 | 52/76 | 0/83 | 16/87 | 93/93 | – |

  Definitions used from now on: *unseen expression* = its text does not occur in any training line; *seen* = it does
  (as a whole line or inside one). Characters, fragments and fonts are not counted as "seen". Test books and the three
  test-only fonts never occur in training (unchanged).
* **Corrections for future data.** Training table rows use only generated species that pass the split and the
  reserved check; the table ions are reserved for tests; benchmark table cells from the textbook list are marked
  `known`; the `["H", "2O"]` group (rendered "2O" as normal text – an accident, not an intended invalid case) is fixed;
  lines that would be clipped at the page edge are no longer rendered (one such unit existed in the seed 20261211 test
  set: page 48; the scoring now excludes and counts such units).
* **New independent data:** seed 20261213 test set (fixed generator), `chem` (realistic worksheets from a first-party
  list), `prose` (held-out books, capital headings), `fp` (false-positive pages). The model was **not retrained**.

## GPT-02, GPT-03, GPT-05 – benchmark integrity

* **GPT-02.** Reproduced: "Wasser" + "HALLUZINATION" outside the region gave CER 0 %. Now additionally: page CER
  including unassigned text, page CER/WER in output order with insertions/deletions/substitutions, spurious character
  and word rates, false science symbols overall and per 1000 prose characters. Region metrics are kept.
* **GPT-03.** Reproduced: two expected pages, one result, no error. Now `run_benchmark.py` empties the run folder,
  records failed pages as failed (never omits them) and writes `run.json` (dataset hash, seed, pages, engine and model
  hashes); `score_results.py` refuses missing, failed, corrupted, stale or foreign results and comparisons over
  different page sets. A valid empty OCR result (status ok, no words) is distinguished from a failed run.
* **GPT-05.** Reproduced: "H₂O + CO₂" vs "CO₂ + H₂O" = 0 lost characters, edit distance 6. Now every extractor is
  compared with the layer as a sequence (insertions, deletions, substitutions, edit distance, word distance, exact
  pages) plus the multiset for reference.
* Tests: `tools/science-ocr-playground/tests/test_scoring.py`, 10 cases.

## GPT-04, GPT-06 – combination of the two readings

* **GPT-04 confirmed** (unit test: a missing first word was put after its neighbour). New placement in
  `combineReadings()`: a science-only group goes into the standard line it shares the height with (nearest line
  horizontally, for columns), after the last word to its left or before the first word; a group on no standard line is
  a missing line after the nearest line above in the same column (or before the nearest below) and starts a line;
  groups at one place keep the science order; a group whose standard words span two lines keeps the standard words.
  Five deterministic core tests (missing first/middle/last word, missing line, empty standard reading, two columns,
  table row, two-line group, confident prose, punctuation noise).
* **GPT-06 measured.** On 18 false-positive pages (blank, structure drawings, diagrams, empty grids, marks, noise) the
  rc.1 rule added 249 false science symbols (Standard: 0). Most came through the *replacement* path (standard garbage
  with low confidence replaced by science garbage), not through science-only groups. Science words read from graphics
  have a confidence near 0: on the fp pages all 27 science words with science characters had confidence 0 in every
  decile (none reached 20); on the dev split 36 of 405 correct science words were below 20.
* **Rule chosen on dev + fp only:** every science word that replaces standard words or fills a science-only place
  needs confidence ≥ 1; science-only groups need a letter, digit or science character. Thresholds 1, 10, 20 tried
  (higher removes more correct characters, no further false positives). Result (dev): false science symbols 450 → 261,
  fp pages 249 → 1, exact expressions 22.4 → 22.1 %, but character rates lower (charges 81 → 67 %, subscripts
  74 → 64 %, Greek 54 → 30 %). Chosen because avoiding fabricated text ranks above formula recognition
  (owner's priorities of 2026-12-11).
* **Alphabet check (12.3).** `scienceCharacters()` equals the science model's alphabet minus the alphabets of the
  bundled `deu`/`eng` models exactly (69 characters; nothing missing, nothing extra). The science model cannot write
  `~¢¥§é™`; the combination keeps the standard reading there.
* **Cancellation and cost (12.4).** Source: Tesseract's monitor checks the cancel flag in each reading;
  `recognize()` returns before the second reading when cancelled; combination takes milliseconds; writing keeps its
  existing cancel point. Core test: cancelled before recognition → no words, both profiles. Dense page: 2400 + 2400
  words combined in 20 ms – the pairwise comparison is not a problem.

## Before/after comparison (C5)

Product pipeline (`run_benchmark.py --backend pdfninja`), held-out sets only. "1.1.0" = build of `5afcd25`; "rc.1
Science" = build of `6310707`; "rc.2" = corrected code with the unchanged model `9d58df10…`. Standard rc.2 gives
identical results to 1.1.0 on every set (0 changed units).

**Test set, seed 20261211 (62 pages; the set of the rc.1 report)**

| Metric | 1.1.0 = rc.2 Standard | rc.1 Science | rc.2 Science |
|---|---:|---:|---:|
| Prose CER | 0.187 % | 0.381 % | 0.245 % |
| Prose WER | 1.12 % | 1.38 % | 1.20 % |
| Scientific CER | 26.49 % | 16.95 % | 16.66 % |
| Exact molecular formulas | 5.1 % | 21.0 % | 21.6 % |
| Exact isolated ions | 0.0 % | 27.9 % | 27.5 % |
| Exact reaction equations | 0.0 % | 3.9 % | 3.9 % |
| Exact expressions (all) | 2.4 % | 17.5 % | 17.5 % |
| – seen in training / unseen | 3.6 / 2.2 % | 29.5 / 15.2 % | 29.0 / 15.4 % |
| Exact known textbook expressions | 2.1 % | 18.8 % | 20.8 % |
| Ionic charges | 0 % | 82.6 % | 68.3 % |
| Subscript / superscript characters | 0 / 0 % | 75.8 / 82.1 % | 62.8 / 68.1 % |
| Reaction arrows | 0 % | 43.5 % | 41.5 % |
| Greek letters | 0 % | 44.1 % | 29.0 % |
| Operators | 1.1 % | 44.4 % | 33.2 % |
| Unauthorized corrections | 0/52 | 0/52 | 0/52 |
| Page CER incl. unassigned text (new) | 9.03 % | 6.01 % | 5.81 % |
| Spurious characters (% of reference) | 0.069 % | 0.070 % | 0.069 % |
| False science symbols (new) | 61 | 1807 | 919 |
| … per 1000 prose characters | 0 | 1.07 | 0.64 |
| Units correct in 1.1.0 that became wrong / fixed | – | 30 / 229 | 12 / 224 |
| Reading-order errors | 0 % | 0 % | 0 % |
| Extraction vs layer, PDF.js | exact 62/62 | NOT MEASURED | 2 word gaps joined, 0 characters lost |
| Extraction vs layer, PDF Ninja | exact 62/62 | exact 62/62 | exact 62/62 |
| Extraction vs layer, pdftotext | 2252 edits, 0 lost | 3275, 0 lost | 2679, 0 lost (word regrouping) |
| Seconds per page, median (export incl. OCR, 4 parallel) | 1.68–1.98 | 2.74 | 2.74 |
| Peak RAM of the export process | 266 MiB | 289 MiB | 289 MiB |

**Further held-out sets** (rc.2 Science vs rc.1 Science vs Standard)

| Set | Prose CER Std / rc.1 / rc.2 | Exact expressions Std / rc.1 / rc.2 | False science symbols rc.1 / rc.2 | Regressions vs 1.1.0 rc.1 / rc.2 |
|---|---|---|---|---|
| test seed 20261213 (59 pages) | 0.272 / 0.442 / 0.340 % | 1.3 / 19.8 / 19.2 % | 1622 / 793 | 23 / 15 |
| chem, realistic (18 pages) | 0.461 / 0.461 / 0.461 % | 8.2 / 27.5 / 27.1 % | 438 / 183 | 7 / 3 |
| prose only (12 pages) | 0.182 / 0.366 / 0.258 % | – | 49 / 28 | 13 / 7 |
| false-positive pages (18) | spurious chars 171 / 392 / 172 | – | 249 / 1 | – |

Seed 20261213: Standard also produced 1 of 52 "unauthorized corrections" (a dropped subscript turned a wrong formula
into the textbook one); Science 0/52. Chem: exact formulas 25.6 → 38.4 % (+12.8 pp; the realistic set contains many
formulas without subscripts that Standard already reads), equations 0 → 7.2 %, scientific CER −21 % relative.

Numbers (very high priority for the owner): table number cells exact, 1.1.0 vs rc.2 Science – 96.9 → 94.5 % (seed
20261211), 91.8 → 91.0 % (seed 20261213), 82.8 → 81.7 % (chem). The Science profile reads numbers slightly worse; a
rule that keeps the standard reading for pure number words is a candidate for the next step (NOT MEASURED).

### Gates

| Gate | rc.2 Science |
|---|---|
| Prose CER regression ≤ 0.2 pp | met on all sets: +0.058 / +0.068 / 0.000 / +0.076 pp |
| Exact formulas +15 pp | met on both synthetic test sets (+16.5 / +20.3 pp); **not met** on the realistic chem set (+12.8 pp) |
| Scientific CER materially lower | −37 % / −41 % / −21 % relative |
| Unauthorized corrections | 0 on all trap sets |
| Fabricated text | spurious characters at Standard level; false science symbols halved vs rc.1, ≈0 on graphics |
| Standard unchanged | yes, 0 changed units on all sets |
| Desired targets of the original assignment (≥ 95 % etc.) | not met (unchanged assessment) |

## Milestones

| Milestone | Status | Evidence |
|---|---|---|
| C0 security questions | PASS | GPT-07 and GPT-08 reproduced and fixed; O08, O09 |
| C1 benchmark integrity | PASS | fail-closed runs, whole-page and extraction metrics, 10 scoring tests |
| C2 overlap and challenge data | PASS | overlap measured; generators fixed; 4 new sets |
| C3 combination and reading order | PASS | `combineReadings()` with 5 core tests; reading-order errors 0 on all sets |
| C4 science-only false positives | PASS | fp pages 249 → 1; trade-off in character rates documented |
| C5 re-evaluation | PASS (quality HOLD on the original desired targets) | tables above |
| C6 regression/security/packaging | PASS | Linux: ctest 4/4, core 27/27, export 42/42, scoring 10/10; Windows CI run 48867768322 green (42/42 export tests, packaging checks); generic publication check 0 findings (private deny-list not available: NOT MEASURED) |
| C7 Windows executable | PASS | `PDF-Ninja.exe` 1.2.0-rc.2, SHA-256 `7651b991…7944066`, 52,529,664 bytes (`ADVANCED_OCR_HANDOVER.md`) |

## Recommendations

1. **Owner acceptance test with a non-confidential chemistry examination:** yes, with rc.2 (the security corrections
   apply to every searchable export). Compare Standard and Science on the same file; check copied formulas.
2. **Confidential documents:** redaction and OCR guarantees are intact (GPT-07 was not reachable in redacting exports;
   GPT-08 is fixed). Use rc.2, not rc.1 or 1.1.0, for searchable exports of files from unknown sources. The Science
   profile remains a reading aid: a recognized formula can be wrong.
3. **Merging PR #77:** not before the owner's practical test and an independent review of the corrective commits
   (`CODEX_REVIEW_ADVANCED_OCR.md`). The security corrections (`f479020`, `1095c1f`) are worth merging even if the
   Science profile is not kept; they also fix 1.1.0 behaviour.
4. **Further Science model training:** not now. The corrected measurements confirm the earlier picture (whole
   formulas ~20 %, equations ~4 %); the combination, not the model, is where prose quality and false symbols were
   decided. Revisit only with real, transcribed school pages.
5. **Alternative formula recognizers:** a small offline comparison on formula crops only (no integration), as
   proposed in the strategic reassessment of 2026-12-11; nothing in these measurements makes it urgent.
