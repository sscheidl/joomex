# Advanced OCR – RC4: corrections after the review of RC3

RC4 corrects the defects that the independent review of RC3 named as release blockers (report `CODEX_REVIEW_2026-12-11_RC3.md`,
commit `b2829d9` on `review/pdf-ninja-codex-2026-12-11-rc3`, pull request #78). The science model, the training data and the
profile *Standard* are unchanged. This is an internal test build; the merge and the practical test at school wait for
the re-check.

## Corrections

| Finding | Cause | Correction | Regression test |
|---|---|---|---|
| **A1-H1** recognizing a chosen page again also changed an unchosen page that shares its layer (a duplicated page) | pages sharing a layer were rewritten together, because PDF4QT deletes the shared data stream | only the chosen pages are rewritten; the objects of their old layers are put back unchanged before the file is built (`restoreLayerObjects`), and objects no page uses any more are then deleted | O10, O08 |
| **A2-H1** printed `pKα`, `αKG` became `pKa`, `aKG` | a Greek letter next to a Latin one counted as misread, and the standard reading (which has no Greek) decided | rule 1 below | `printedGreekStaysNextToLatin`, `pageImageDecidesBetweenGreekAndLatin` |
| **A2-H2** a table rule ending in a T junction became `→` | only the height at the end of the stroke was measured | rule 5 below | `tableRulesAreNotArrows`, `printedArrowHeads` |
| **A2-M1** `10²` became `103` when the standard model read the raised digit as another one | the digits of both readings had to agree | rule 4 below | `exponentsOfPlainNumbers` |
| **A2-M2** characters printed close together lost a letter (`ΔT`, `Fe³⁺`) | overlapping boxes always counted as one glyph read twice | rule 2 below | `overlappingCharacters` |
| **A3-L1** characters without text or outside the BMP shifted the positions | position in the list taken for position in the text | positions are counted in the text | `overlappingCharacters` |
| **A5-M1** a lone `–` or `-`, and `1,,2`, were accepted as page lists | empty ends meant first and last page | a dash alone and nothing between two commas are rejected; `4-`, `-2` and `2–3` stay valid | `ocrDefaultsAndPageNumbers`, `ocrDialogFitsOnTheScreen` |
| **A5-M2** the OCR dialog was higher than the screen at 200 % | all options and the buttons in one fixed column | the options scroll, the buttons stay below them, the dialog is never higher than the usable screen | `ocrDialogFitsOnTheScreen` (also in `gui-hidpi`) |
| **A5-L1** a letter underlined twice in one menu | see below | letters changed | `mnemonicsAreUnique` |

About A5-L1: the report names two German *Edit* entries with W. In the source one of them underlines H (`auswä&hlen`),
so the German *Edit* menu had no repeated letter. Repeated letters did exist elsewhere and are corrected: English *Edit*
(L), English *File* and the OCR menu (C), and the context menu of the page list (English L and I, German E). The new
test covers every menu and the OCR dialog in both languages.

## Rules that changed (numbers as in `ADVANCED_OCR_RC3.md`)

1. **Greek letters.** Usual places (alone, before a hyphen or bracket, μ as a prefix, Hδ⁺) as before. **Between** two
   Latin letters (NαOH, Lδösung) the standard reading decides as before. Next to a Latin letter **on one side** (pKα,
   αKG, εr, λmax, nπ* – but also the misread ρH, αus) the position proves nothing, and the standard reading is no
   witness, because it cannot write Greek. The Greek letter now stays unless there is evidence against it:
   * the **page image** shows the Latin letter: the glyph matches the same letter elsewhere on this page about as well
     as those prints match each other (`PageEvidence`; samples come from the inside of confident lowercase words or
     from places where both models agree); or
   * the science model itself wrote **both** letters for the one glyph (`(αaq)`) and the standard model the Latin one; or
   * the standard reading has a letter there that is no look-alike at all: then the science word is not taken.
2. **One glyph read twice.** Two characters of about the same size whose centres are at least 40 % of their width
   apart are two characters, also when their boxes overlap; so are two characters the standard reading has at their
   places. A sliver on the edge of a wide glyph (`⇌f`) still belongs to it.
4. **Numbers.** The science reading of a plain number may differ from the standard one in the subscripts or superscripts
   that end it (10² for 103). The ordinary digits must be the same, and the page image must not show the differing
   character as an ordinary digit on the baseline.
5. **Arrows.** An arrowhead is ink that moves away from the stroke step by step, above **and** below it, and ends at
   the barb. A straight crossing line is none.

## Results

MEASURED on 2026-12-12 on Windows 11 x64 with a local build (pinned PDF4QT, Tesseract 5.5.4, shared Qt 6.10.3) against
the RC3 code built the same way. `rc3dev` was used for tuning; the other sets were run once, after the last change of
the rules, and were not used for tuning. The sets are the ones the review generated on Windows; their pages differ
slightly from those behind the table in `ADVANCED_OCR_RC3.md` (other font files), so only the columns here compare.

| `rc3dev` (14 pages, tuning) | Standard | Science rc.3 | Science rc.4 |
|---|---:|---:|---:|
| CER all % | 7.57 | 4.55 | 4.54 |
| Exact units % | 49.0 | 57.3 | 57.3 |
| Greek letters kept % | 0 | 32.1 | 34.0 |
| False Greek letters | 0 | 30 | 30 |
| Arrows kept % | 0 | 66.0 | 66.0 |
| False arrows | 0 | 5 | 5 |
| Sub-/superscripts kept % | 0 | 74.6 | 74.6 |
| Exact table numbers % | 90.6 | 90.6 | 90.6 |

| `rc3test` (14 pages, held out) | Science rc.3 | Science rc.4 |
|---|---:|---:|
| CER all % | 3.90 | 3.89 |
| Exact units % | 60.7 | 60.6 |
| Exact equations % | 18.6 | 16.3 |
| Greek letters kept % | 38.3 | 41.7 |
| False Greek letters | 25 | 29 |
| Arrows kept % | 64.9 | 63.2 |
| False arrows | 8 | 6 |
| Sub-/superscripts kept % | 71.1 | 73.1 |
| Exact table numbers % | 94.1 | 94.1 |

On the held-out set the rules keep more Greek letters and exponents and write fewer false arrows, at the price of four
more false Greek letters and one arrow less. Words that changed against rc.3 on the earlier sets: `test` 16 places on 60
pages, `chem` 3 on 18, `prose` 1 on 12, `fp` none on 18.

**Standard is unchanged:** the text of both review PDFs (`rc3dev`, `rc3test`) extracted with `pdftotext -layout` is
byte-identical in rc.3 and rc.4; the SHA-256 values equal those of the review report.

The reproductions of the review: `shared-layers.pdf` with page 2 chosen changes page 2 only – page 3 keeps its words and
its layer streams byte for byte, all pages look the same; `science.pdf` page 2 reads `pKα und αKG`; the line next to
`Zeile 780` in `lines.pdf` stays `—`.

## Known limits

* Page 1 of `science.pdf` (regular style) still reads `pKa und aKG`: the science model does not recognize these Greek
  letters there, so no selection rule can keep them. The same in rc.2 and rc.3.
* A misread Greek letter stays when the page has no clear print of the Latin letter to compare with (fewer than two
  samples in the same size and style).
* Not measured: the private examination used for RC3, school hardware.
