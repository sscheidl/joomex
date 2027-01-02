# Review order for Codex – PDF Ninja 1.4.0, editing

One review of everything built for 1.4.0, after the implementation is complete (owner's decision of 2027-01-02). **Read the diff and
run only what is named here.** No full test runs, no GUI scaling test.

| | |
|---|---|
| Object | `git diff pdf-ninja-v1.3.1..main -- pdf-ninja/src pdf-ninja/tests` after the merge of Phase 3 (pull requests #88, #89 and the one of Phase 3) |
| Read first | `docs/EDITING_DESIGN.md` §4a to §5 (rules R1 to R13) |
| Main files | `src/core/contentedit.*`, `src/core/textedit.*`, `src/core/documentmodel.*`, `src/core/exporter.cpp`, `src/app/pageview.*`, `src/app/newtextdialog.*` |
| May be run | export tests `--only E02`, `E03`, `E04`, `E05`; own small synthetic PDFs with `pdf-ninja-testtool` (`objects`, `texts`, `export`) |
| Output | one report `docs/reviews/CODEX_REVIEW_<date>_1_4_0.md` on a branch of its own, pull request with only the report |

Rules: `RULES.md`; synthetic data only; no merge, no release, no workflow change. Mark every statement READ, MEASURED or
NOT MEASURED. Each finding: `file:line`, a PDF or steps that show it, severity, minimal fix.

## Questions, in this order

1. **Damage (R13).** Is there a page on which an edit changes something other than the edited object, and
   `holdsExpectedElements` does not notice? Especially: graphics state set inside the cut object and used after it,
   clip paths, unbalanced `q`/`Q`, marked content, inline images, several content streams, shared resources.
2. **Redaction.** Edited pages and new texts are redacted after the edits. Can text that was edited, moved, resized, added or
   deleted reach the file although it is under a redaction? Can the unedited version of the page or the page with the new
   texts (`EditedPage::base`) get into the output?
3. **Layers (R3, §4c).** Can an object leave its layer, can hidden content become visible, or is a page accepted where
   membership is not clear (nested `/OC`, `/OCMD`, `/OC` on a form or image, inside forms, patterns, Type 3 fonts)?
4. **Text (§4b).** Can a character get a code that shows another glyph than the text says? Can a line be joined with a
   neighbouring column, or the following text move wrongly (turned, scaled, raised text, `Tz`, `Tw`, `TJ`)?
5. **Fonts (R7).** Is an installed font used although its `fsType` forbids it? Are the `/Widths` of the standard fonts right?
6. **New texts.** Undo, redo, copied pages, pages twice in the document, turned pages, `UserUnit`, a second new text after
   edits: does every edit still refer to the right object?
7. **Hostile input.** Parsing of content streams and `/ToUnicode`: endless loops, huge counts, deep nesting, out-of-range reads.
8. **Saving.** Does an unedited page stay as in 1.3.1 when another page is edited?

Known, not to be reported again: text without `/ToUnicode` and text inside forms cannot be changed; no reflow; an edit
of a page's own objects drops its invisible text layer (R2); deleting is not redacting (R5); text as a clip path is refused; a space added to a
justified line is narrower than its neighbours. Open from earlier reviews: A1-M2, A1-M3, A2-M1, A2-M2, A3-M4 to
A3-M6, A6-M2, A6-L1.

Not tested by the author: real screen and school computer, printing, viewers other than Poppler and the engine.
