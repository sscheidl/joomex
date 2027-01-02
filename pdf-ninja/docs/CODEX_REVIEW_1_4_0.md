# Review order for Codex – PDF Ninja 1.4.0-rc.1, everything since 1.3.0

## Done: result of 2027-01-02 and corrections in 1.4.0-rc.2

Report: pull request #92 (HOLD; 6 findings P1, 9 P2). A re-check needs only the corrections:
`git diff 8be5443..<head of 1.4.0-rc.2> -- pdf-ninja/src`, the tests named here, and no full test run.

| Finding | Correction | Test |
|---|---|---|
| A1 P1 | `moveIntoPlace`: `confirm` and the access rights before every attempt | core `safeWriteLooksAgainBeforeEveryAttempt` |
| A2 P2 | own question, bound to identity and revision (`MainWindow::exportOnce`) | interface `saveAsReplacesOnlyTheFileThatWasConfirmed` |
| A3 P1 | `createTemporaryFile`: rights of the target before the first byte | core, same test |
| B1 P1 | `ExportJob::originals`, `analyzeExport`, `checkForLeaks` | E06 (rc.1 saves the secret) |
| B2 P1 | `PageView::closeTextEditor`, commands finish the line first | interface `openTextEditorCountsAsChange` |
| B3 P1 | `dropXObjectsNoLongerDrawn`, `addIndirectlyDrawn`, `PageContent::paintErrors` | E06 (rc.1 drops the image of the glyph) |
| B4 P1 | `operandName` with the lexer, `PageElement::layers` compared | E05 (rc.1 loses the layer) |
| B5 P2 | `readToUnicode` refuses | E06 |
| B6 P2 | depth 64 in `scanResources`, limits in `splitContent` and `changeLineText` | E01 page 27; the limits for size and words NOT tested |
| B7 P2 | `isSeparated` | E06 |
| B8 P2 | `TextFont::markUsed`, `encode` | E06 |
| B9 P2 | `PageView::requestNewText` | interface `newTextsAreMeasuredInPoints` |
| B10 P2 | bit test, face by style | widths of Helvetica, Times and Courier (space to tilde) equal the standard ones within 1; restricted fonts and `.ttc` NOT tested |
| C1, C2 P2 | `editroundtrip.cpp`, `withoutEscapes` | E01 pages 3 and 26 |

Not taken over: a pixel comparison with every edit while working (it takes too long; E02 to E06 do it with Poppler), and a
private file for a *new* name (it has the rights of the folder from the start, as the finished file has). The POSIX branch of `safefile.cpp` is not compiled.

The order as it was given follows.

**One accumulated review** (owner's decision of 2027-01-02). The last review (2027-01-01, pull request #86) covered 1.3.0 and the
design with Phase 0. Nothing after it has had a full review: not 1.3.1, not the corrections to Phase 0, not the editing.
Only the automatic Codex comments on pull requests #89 and #90 exist: four findings (one P1, three P2), corrected in
1.4.0-rc.1 (`CHANGELOG.md`); please check the corrections. This order replaces the separate one for 1.3.1.

| | |
|---|---|
| Object | `main` after the merge of 1.4.0-rc.1; name the commit in the report |
| Part A | 1.3.1 (released, in use): `git diff pdf-ninja-v1.3.0..pdf-ninja-v1.3.1 -- pdf-ninja/src` |
| Part B | editing: `git diff pdf-ninja-v1.3.1..main -- pdf-ninja/src` (pull requests #88, #89, #90) |
| Part C | corrections to Phase 0: commit `3e38879`, `tests/tools/editroundtrip.cpp` and `cmake/Pdf4QtCore.cmake` only |
| Read first | `docs/EDITING_DESIGN.md` §4a to §5 (rules R1 to R13) |
| May be run | export tests `--only E02`, `E03`, `E04`, `E05`; at most ten own small synthetic PDFs with `pdf-ninja-testtool` (`objects`, `texts`, `export`; job format in the head of `tests/tools/pdfninja_testtool.cpp`). Take the programs of an existing build. |
| Not wanted | no full test runs, no GUI scaling test, no reading of files outside the parts except where a path leads there |
| Output | one report `docs/reviews/CODEX_REVIEW_<date>_1_4_0_RC1.md` on a branch of its own, pull request with only the report |

Rules: `RULES.md`; synthetic data only; no merge, no release, no workflow change. Mark every statement READ, MEASURED or
NOT MEASURED. Each finding: part, `file:line`, a PDF or steps that show it, severity, minimal fix. If the quota runs
short, stop after a question and say which ones are open; the order below is the order of importance.

**Decisions it serves:** (1) Does 1.3.1 need a corrective release? (2) May 1.4.0 be released, and what must be corrected first?

## Questions, in this order

1. **Redaction (B; files `exporter.cpp`, `contentedit.cpp`, `documentmodel.cpp`).** Edits and new texts are applied first, then
   the redactions. Can text that was edited, moved, resized, added or deleted reach the file although it is under a
   redaction? Can the unedited page or the page with the new texts (`EditedPage::base`) get into the output?
2. **Saving (A; A1-H1, `exporter.cpp`, `mainwindow.cpp`, `safefile.cpp`).** Is there still a path on which a save replaces
   a version the user has not seen? The time between the last revision check and the move remains; is it stated correctly?
3. **Access rights (A; A1-H2, `carryAccessRights`).** Can a replaced file end with wider access than before, or can the
   temporary file be readable by others before the rights are carried over? Is the refusal right where they cannot be set?
   Not tested: network drives, FAT/exFAT, NAS, files of other users; the POSIX branch was not compiled.
4. **Reload after saving (A; A1-M1).** Can edits be lost or applied twice when the saved file cannot be read back? Also with
   edited pages and new texts (B)?
5. **Damage (B; R13).** Is there a page on which an edit changes something other than the edited object, and
   `holdsExpectedElements` does not notice? Especially: graphics state set inside the cut object and used after it,
   clip paths, unbalanced `q`/`Q`, marked content, inline images, several content streams, shared resources.
6. **Layers (B; R3, §4c).** Can an object leave its layer, can hidden content become visible, or is a page accepted where
   membership is not clear (nested `/OC`, `/OCMD`, `/OC` on a form or image, inside forms, patterns, Type 3 fonts)?
7. **Hostile input (B).** Parsing of content streams and `/ToUnicode`: endless loops, huge counts, deep nesting, reads
   out of range.
8. **Text (B; §4b).** Can a character get a code that shows another glyph than the text says? Can a line be joined with a
   neighbouring column, or the following text move wrongly (turned, scaled, raised text, `Tz`, `Tw`, `TJ`)?
9. **New texts (B; §4c).** Undo, redo, copied pages, the same page twice, turned pages, `UserUnit`, a second new text after
   edits: does every edit still refer to the right object?
10. **Fonts (B; R7).** Is an installed font used although its `fsType` forbids it? Are the `/Widths` of the standard
    fonts right?
11. **Unedited pages (B).** Does an unedited page stay as in 1.3.1 when another page is edited?
12. **Measurement (C; A3-H1 to A3-H3, A6-M1).** Can a page with an error still count as equal? Is there a place where optional
    content, a soft mask or a spot colour is reached and the page is neither refused nor reported as not fully examined?
    Does a changed patch file always reach the compiled engine?

## Known, not to be reported again

* Text without `/ToUnicode` and text inside forms cannot be changed; no reflow; an edit of a page's own objects drops its
  invisible text layer (R2); deleting is not redacting (R5); text as a clip path is refused; a space added to a justified line
  is narrower than its neighbours.
* Open from earlier reviews: A1-M2, A1-M3, A2-M1, A2-M2, A3-M4 to A3-M6, A4-H1 (E14), A4-M1, A4-M2, A6-M2, A6-L1. Say so only
  if one of them is worse with the editing than before.

Not tested by the author: real screen and school computer, printing, viewers other than Poppler and the engine.
