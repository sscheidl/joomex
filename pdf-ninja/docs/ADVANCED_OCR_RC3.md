# Advanced OCR – RC3: selection rules and geometry

RC3 improves how the profile *Science & Technology* chooses between the standard and the science reading. The
science model (`ocr-models/sci.traineddata`) is unchanged; no training, no new runtime, no new model. All rules are in
`src/core/ocrengine.cpp` (`normalizeScienceWord`, `combineReadings`, `arrowFromImage`) and covered by the core tests
`scienceWordChecks` and `arrowsFromTheImage`.

**Corrected in RC4:** the review of RC3 found printed cases that rules 1, 2, 4 and 5 below got wrong (`pKα`, `ΔT` set
tightly, `10²` read as 103, table rules). `ADVANCED_OCR_RC4.md` describes the rules as they are now; this document stays
as the record of RC3.

## Findings that shaped the rules

Measured on the new synthetic set `rc3dev` (`tools/science-ocr-playground/generate_rc3.py`: legitimate Greek in
chemistry, italic lines, check marks, roots, equations with states, calculations, bordered tables, structure drawings).

* Character confidence does **not** separate wrong from right Greek letters: wrong ones reach 93–98 (`αus` 97.7),
  right ones the same (`ΔT` 98.2, `μg` 97.9). No per-class threshold was adopted.
* The standard reading is no neutral witness: it cannot write Greek and reads a Latin look-alike with 98–99 %
  confidence also where the print shows real Greek (`σ-Bindung` → `o-Bindung`, `Hδ⁺` → `Hö`, `μg` → `ug`).
* What separates the cases is the **position** of the letter in the word, and the **geometry** of the characters.

## Rules

1. **Greek letters where printed science puts them.** A lowercase Greek letter stands alone (α, λ = 589 nm), before
   a hyphen or bracket (σ-Bindung, β-Carotin, ρ(H₂O)), as the unit prefix μ (μmol, μg), or after an atom symbol as a
   partial charge with its sign (Hδ⁺, Clδ⁻). It does not stand between Latin letters (NαOH, Lδösung), before a Latin
   capital (ρH), before the rest of a Latin word (αus) or after a Latin letter without a sign. Uppercase Greek (ΔH, kΩ)
   is not restricted. Out of place, the letter becomes the Latin letter the standard reading has at the same place
   when that is its look-alike (visual evidence of the second reading); otherwise the science word is not taken.
2. **One glyph read twice.** The science model sometimes writes two labels for one glyph (`σg`, `βB`, `→+`, `→↔`,
   `⇄⇌`, `₂₀`). Their character boxes lie on top of each other; the science character (or the more confident of two
   subscripts, or the wider of two arrows) is kept. A letter with its subscript tucked under it (HNO₃) and two
   non-science characters are never merged.
3. **Root or check mark.** A root sign at the end of a word is kept only when its radicand follows on the same line
   within one word height; a printed check mark (✓) therefore stays as the standard reading has it (as in 1.1.0).
4. **Numbers.** Where the standard reading is a plain number, the science reading is taken only when it has the same
   digits with or without its subscripts and superscripts (10²³ for 1023, 10⁻⁴ for 10); `3 / δ` next to a table
   border for 37,5 is not. Plain numbers inside a taken group are written as the standard reading has them.
5. **Arrows from the page image (experiment).** A word read as a dash, `>` or a wrong arrow is measured on the page
   image: a long stroke that is much higher at one end is `→` or `←`, at both ends `↔`; dashes, minus signs, `=` and
   two-stroke symbols stay as read.
6. **Line height.** A science word placed in a standard line gets the height of the standard word next to it, so
   viewers that build lines from positions (selection, copy, pdftotext) keep `≈`, `±`, `·` in their line.

## Results (dev set `rc3dev`, 14 pages, 529 units; tuning data)

| Measure | Standard | Science rc.2 | Science rc.3 |
|---|---:|---:|---:|
| CER all % | 7.69 | 5.10 | **4.62** |
| Exact units % | 49.3 | 56.3 | **58.6** |
| Greek letters kept % | 0 | 34.0 | 34.0 |
| False Greek letters | 0 | 56 | **23** |
| Roots kept % | 0 | 48.7 | 48.7 |
| False roots (mostly check marks) | 0 | 13 | **0** |
| Arrows kept % | 0 | 56.6 | **66.0** |
| False arrows | 0 | 5 | 3 |
| Sub-/superscripts kept % | 0 | 75.1 | 74.8 |
| Exact table numbers % | 94.0 | 89.7 | **94.0** |
| Exact ions in tables % | 0 | 52.1 | 54.2 |
| Prose CER % | 0.14 | 0.32 | 0.25 |

False-positive pages (`fp`): 1 false science symbol, as in rc.2. The held-out set `rc3test` and the earlier
held-out sets were **not** re-run for this build (owner's request to shorten testing); they remain to be measured.

Private validation on one real scanned chemistry examination (not in the repository, not used for tuning): every
change against rc.2 was checked against the scan and is a correction – `ρH`/`ρOH` → pH/pOH, `Lδösung` → Lösung,
`c(NαqOH)` → c(NaOH), `CO₂₀` → CO₂, `(αq)` → (aq), `114` → 14, nineteen check marks no longer written as `√`, and
eight arrows read as `—`, `>` or `+↔+4` now `→` (one resonance arrow `↔`). Misreadings that remain: some formula
fragments in dense equations, bold words inside sentences (shared with Standard), table-border and drawing debris.

## Not done in RC3

* No filter for debris from table borders, diagrams and structure drawings (Standard and Science produce about the
  same amount; only words with science characters dropped from 24 to 11 on `rc3dev`).
* Arrows inside a word (`O←H` for O–H) are not checked against the image.
