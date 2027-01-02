# Changelog

## 1.4.0-rc.2 – not released

Corrections after the review of 2027-01-02 (Codex, pull request #92: HOLD, 6 findings P1, 9 P2). All findings were
confirmed in the source; those that show in a file were reproduced with 1.4.0-rc.1 first. Table with the tests:
`docs/CODEX_REVIEW_1_4_0.md`. A1 to A3 and the last point of B3 also concern the released 1.3.1.

* Version 1.4.0-rc.2 in the Windows workflow (owner's approval of 2027-01-02).
* **Redaction (B1, P1).** A redacted page whose original appears again without the redaction blocks the save also when one
  of the two was edited. 1.4.0-rc.1 saved such a file with the redacted text on the other page. The same for two pages
  that share their content.
* **Saving (A1, A3, both P1; A2).** Content, identity and access rights of the target are looked at again before every
  attempt to replace it, not only before the first. The temporary file has the access rights of the target before the
  first byte is written. *Save as* asks itself whether a file is replaced, and the answer is valid only for the file
  as it was when the question was asked.
* **Typed text (B2, P1).** A change that is not possible leaves the editor open with the typed text until it is corrected
  or dropped with Esc; saving, closing, another page and another tool wait. Commands apply an open line first. The
  dialog for new texts comes back with the text when it could not be inserted.
* **Resources (B3, P1).** An edit takes an image out of the page's resources only when the old content drew it and the new
  one does not, also counting fonts, patterns and soft masks without resources of their own. Shared forms are not changed.
  An edit after which the engine reports a new paint error is refused. The clean-up of a redacting save counts
  the same indirect uses on the pages that stay.
* **Layers (B4, P1).** A comment in front of the name of a layer does not hide it any more, and every edit is checked for the
  layers around every object.
* **Text.** `/ToUnicode` maps against the rules or of unreasonable size make a text not editable (B5); cells of a table are
  separate lines when a rule, a frame or a clip path separates them (B7); a character with several codes on the page is
  reused only when they look the same (B8); sizes of new texts are points on pages with `/UserUnit`, too (B9);
  a font with the *restricted* bit is not used, whatever other bits it has (B10).
* **Limits (B6).** Resources nested deeper than 64, pages with more than 256 MB or 3 million instructions of content are
  not editable; a line with too many words is not compared but refused.
* Test tool (C1, C2): a page whose decomposition reports an error is not counted as compared; names with escapes are found.
* Tests: fixture `edit-review.pdf`, export test E06, two more pages in `edit-roundtrip.pdf`, comments in
  `edit-layers.pdf`, core and interface tests.

## 1.4.0-rc.1 – not released

Release candidate for the owner's tests and the review (`docs/CODEX_REVIEW_1_4_0.md`): editing of digital PDFs. The download stays 1.3.1.

* Version 1.4.0-rc.1 in the Windows workflow (owner's approval of 2027-01-02).
* Corrections after the automatic Codex comments on pull requests #89 and #90:
  * A line that is typed but not finished with Return is applied before saving and before the question about unsaved
    changes; it was lost (P1). If the change is not possible, the window stays open and says why.
  * A layer whose name is written with an escape (`/O#43`) is recognized; an object brought to the front or back
    could leave such a layer.
  * Invisible text between visible text of the same object is not offered for editing.
  * The note that a page loses its invisible text layer is no longer overwritten at once when a text is changed.

**New texts, sizes, layers (Phase 3 of 1.4.0; requested by the owner on 2027-01-02).**

* *Edit → Insert text* (Ctrl+T, or the right mouse button with the *Objects* tool): draw a rectangle or click, type the
  text, choose font, size, bold, italic and colour. Lines are broken at the width of the rectangle. The text becomes an
  ordinary part of the page (not a comment) and can be moved, resized, changed and deleted.
* The corners of a selected object make it larger or smaller; the proportions stay.
* Pages with layers can be edited. An object stays in its layer; hidden objects are not shown and not touched.
* The status bar says when a page loses its invisible text layer by an edit. A new text alone keeps the layer.
* Tests: fixture `edit-layers.pdf`, export tests E04 and E05, interface test. Review order: `docs/CODEX_REVIEW_1_4_0.md`.

**Changing text (Phase 2 of 1.4.0; requested by the owner on 2027-01-02).** With the *Objects* tool, a double-click on a
text (or Return, F2, the right mouse button) opens its line for editing; Return or a click elsewhere applies, Esc
cancels. What follows on the line moves along; other lines stay, there is no reflow.

* Characters that stay keep their codes, font and spacing (rule R13, `docs/EDITING_DESIGN.md` §4b).
* Characters the font in the file does not contain are drawn with an installed font, the same family if there is one; the
  status bar says which. If no font may be used for it, the change is refused.
* Not possible: text the file gives no letters for, text inside a form XObject.
* Moving an object now keeps the note how a composed letter reads (`/ActualText`).
* Tests: fixture `edit-text.pdf`, export test E03, interface test, test tool command `texts`.

**Editing objects (Phase 1 of 1.4.0; requested by the owner on 2027-01-01).** New tool *Objects* in the tool bar and
the Edit menu: click a text, drawing or picture of a digital PDF, drag it or use the arrow keys (Shift: ten points),
Del deletes it, the right mouse button brings it to the front or the back, Alt+click takes the object below, Tab goes
through the objects. Every action is one undo step.

* An edit changes the bytes of the edited object only (rule R13, `docs/EDITING_DESIGN.md` §4a); the page is not
  written again by the engine's editor, whose losses Phase 0 had measured. Every edit is checked before it is applied.
* Not editable, with a message: encrypted files, pages that cannot be read completely. Pages with
  soft masks or spot colours can be edited (the owner's decision, after a measurement without damage; design §4a). Objects filled with a pattern can be deleted and ordered, not moved.
* An edited page loses its invisible text layer (run OCR again). Deleting is not redacting.
* A form XObject is one object, however much it holds.
* Tests: fixture `edit-objects.pdf`, export test E02 (Poppler: 8 objects moved one at a time, 0 different pixels
  elsewhere, same character codes), interface test, test tool command `objects`.

Editing design for 1.4.0, Phase 0 (measurement only; the application is unchanged):

* `docs/CODEX_REVIEW_1_4_0.md`: one review order for everything since 1.3.0 (1.3.1, the corrections below, the editing);
  it replaces the separate order for 1.3.1.
* After the independent review of 2027-01-01 (Codex, pull request #86; report section 10.11): the page scan of the
  test tool is one walk over everything a page can reach, without a depth limit, and refuses a page it cannot
  examine completely (findings A3-H2, A3-H3); a page with a builder or render error is no longer counted as equal
  (A3-H1); rectangles are written as `re` only where filled or clipped (A6-M3); a changed patch file starts a new
  configuration of the build (A6-M1). Fixture 25 pages: the five new ones went through the scan as it was. Open
  points of the review are listed in the report.

* Test tool: `edit-roundtrip` (every page taken apart by the engine's page content editor and written back without
  an edit, compared with the original) and `fallback-fonts` (substitute fonts of the system and their embedding
  permission). Fixture `edit-roundtrip.pdf`, export test E01.
* `docs/EDITING_PHASE0.md`: results on the synthetic fixture. Confirmed: marked content is not written back, form
  XObjects are flattened, tiling patterns with more than 512 tiles are dropped. New: tiling patterns are shifted and
  the engine's own comparison does not see it (risk E7 in `docs/EDITING_DESIGN.md`). An embedded TrueType
  font generated by the fixture script passes. 26 files of the owner are measured (numbers only, sections 9
  and 10 of the report): Word exports keep text, fonts and images; new risks E8 to E11 (gradient fills dropped,
  table rules thinner in Poppler, soft masks and blend modes, running time of the check). The test tool corrects
  three of the findings around the engine's builder (rectangles stay `re`, pages with a shading pattern are refused,
  unused and duplicated resources are removed); the Word exports measured again: 197 of 207 pages equal for Poppler
  (before: 91 of 210), no growth of the files (before: +62 %). The pages that differed for the engine are explained
  (section 10.5): 15 by rounding at clip edges (one pixel thin), 7 by a defect of the builder (new risk E12: the
  line width of filled and stroked text is lost, the text gets heavier). The test tool counts differences of at least
  2 × 2 pixels beside the strict count (200 of 207 pages equal). The fixture has 12 pages.
* Engine: first patches of PDF Ninja to PDF4QT (`patches/pdf4qt`, report sections 10.6 and 10.7).
  `0001-text-graphics-state.diff` (risk E12): the page content editor writes back the parameters of the graphics
  state that change inside a text object (line width, cap, join, miter limit, dash pattern, alpha, blend mode,
  overprint, stroke adjustment); before, text that is filled and stroked got heavier and transparent text opaque.
  `0002-coordinate-precision.diff` (new risk E13): matrices and coordinates below 1 are written with nine
  significant digits; before, the small shear Word writes for drawings was rounded to zero and Poppler drew their
  strokes differently. With both, all 207 rebuilt pages of the Word exports are equal for the engine and for
  Poppler by the 2 × 2 rule (before: 200 and 192). The build applies patches to copies in the build directory
  (`cmake/Pdf4QtCore.cmake`, `docs/UPSTREAM.md`); the checkout of the pinned commit stays unmodified. The patched
  classes are not used by the application yet. The test tool counts the parameters that change inside text objects
  and refuses pages with one the editor cannot write back (proposed rule R11); the fixture has 15 pages.
* Cause of the damaged InDesign pages measured, not corrected (report section 10.8): the engine's editor does not
  write back soft masks of the graphics state (risk E10), and it writes a bullet of a WinAnsi font with another code
  whose width is 0 (new risk E14). Both explain all 45 differing pages of 55; the engine's own check sees neither.
* Seven flyers and posters measured (report section 10.9): 20 pages refused for optional content, 8 of 9 rebuilt
  pages without a visible change, 1 with a spot colour that comes back as another colour – the editor writes every
  colour as a device colour (new risk E15, proposed rule R12).
* Editing design: rules R9 (pages with a soft mask in the graphics state) and R12 (pages with a spot colour) are
  decided by the owner – such pages are refused and stay unchanged; the engine is not corrected for them.
* Test tool: `edit-roundtrip` applies R9 and R12 (`softMask`, `spotColour` per page); the fixture has 20 pages. Without
  the rules the new fixture pages show both defects in Poppler (8 to 12 % of the pixels) while the engine's own check
  calls them equal (report section 10.10).
* `docs/CODEX_REVIEW_1_3_0_EDITING.md`: review order for 1.3.0 as released and for the design with Phase 0. Lean version
  since 2027-01-01 (owner's decision): review by reading the sources, no builds, no test suites, no GUI test, at most
  ten synthetic files; covers the engine patches and the rules R9 and R12.

## 1.3.1 – 2027-01-01

Corrections to saving over the opened file, after the independent review of 1.3.0 (Codex, 2027-01-01, report in
pull request #86; findings A1-H1, A1-H2 and A1-M1). Requested by the owner on 2027-01-01.

* **A version written by another program is not overwritten (A1-H1).** 1.3.0 remembered only the name of the opened
  file: when another program wrote a newer version into it, or replaced it, while it was open in PDF Ninja, *Save*
  (Ctrl+S) overwrote that version without a warning. Now every opened file is bound to its content (size and
  SHA-256 of the bytes that were read). *Save* replaces the file only while it still holds these bytes, checked
  before the work starts and again right before the new file is moved into place. Otherwise the file is kept, a
  message says so, and *Save as* is offered for the work. *Save as* over another existing file replaces it only
  while it still holds what it held at the confirmation. A file whose identity cannot be read is no longer taken
  for "the same file" on that ground alone. Not closed: between the last check and the move, which follows at once,
  Windows offers no way to keep another program from writing.
* **A replaced file keeps its access rights (A1-H2).** 1.3.0 put a new file with the rights of the folder in the
  place of the old one; rights set on the file itself were lost (a file readable by fewer people than its folder
  became readable by all of them). Now the access control list of the old file is compared with that of the new
  one. In the usual case both have the rights of the folder and nothing is done. Otherwise the list is written to
  the new file and read back; when that is not possible, nothing is replaced and the message asks for another name.
  Drives without access rights (FAT, exFAT) are left out. The owner of the file is not carried over: the new file
  belongs to the user who saves.
* **A saved file that cannot be read back (A1-M1).** 1.3.0 went on with the pages in the window as if they were the
  saved file; undo, the clipboard and the masks then referred to content that was no longer on the disk, and after
  *Save as* the window still pointed to the earlier file. Now PDF Ninja tries three times, then closes the document
  and says that the file was saved and must be opened again. Nothing is lost: the work is in the saved file.
* Tests: unit tests for the content revision and for the access rights (a file with an entry of its own, one
  protected from inheritance, one moved from a folder with other rights; with the correction switched off the test
  fails, the entry of its own is lost); interface tests for a file changed by another program (kept; *Save as*
  writes the work elsewhere) and for a failed reload (both fail with the corrections switched off); export test
  S03 for a target with other content than confirmed. Local run on Windows 11 on 2027-01-01: unit, interface and
  translation tests 5 of 5, export tests 43 of 43.
* Not tested: network drives, drives of other file systems (FAT, exFAT, NAS), files of other users. There the
  carrying over of access rights can refuse a save that 1.3.0 carried out; *Save as* under another name is not
  affected.
* Not corrected in this version (further findings of the review): replacing a file that has a second name (hard
  link), repeated Delete in the page list, the wider exemption of two metadata entries in the leak check, and the
  checks of the release workflow.
* Version 1.3.1 in the Windows workflow (owner's release decision of 2027-01-01).

## 1.3.0 – 2026-12-16

Release of the test builds 1.3.0-rc.1 and rc.2 (details below), requested by the owner on 2026-12-16:

* **Save writes over the opened file** under its own name (Ctrl+S, no dialog); *Save as* suggests the same name.
  Writing stays atomic (temporary file, check, one rename). Other files opened or inserted in the session stay
  protected. Redactions saved over the opened file cannot be taken back.
* **File → Close** (Ctrl+W) discards the document without a question.
* **Delete pages:** *Yes* is the default button.
* **Tool bar:** open, save as, insert pages, rotate left/right, redact, OCR, zoom, EN/DE; searchable PDF and
  undo/redo in the menus.
* **Fix:** a file made searchable by PDF Ninja can be redacted again (false alarm of the leak check, rc.2).
* Windows CI: unit, interface (four new tests), export and package checks passed for rc.2. Not reviewed
  independently (owner's decision of 2026-12-16).
* Published on GitHub on 2026-12-30. Use on the school computer confirmed by the owner on 2026-12-30 (owner's
  statement; no test record).
* Version 1.3.0 in the Windows workflow (owner's release decision of 2026-12-16).

## 1.3.0-rc.2 – 2026-12-16 – internal test build (not released)

* **Fix:** a file made searchable by PDF Ninja could not be redacted afterwards: saving stopped with "Internal check
  failed: the result still contains data of the redacted original pages (0 streams, 1 strings, 0 old page objects)".
  The leak check counted the engine name (`/Producer`) that the writer puts into every saved file as a leftover of
  the redacted page, whose OCR layer data hold the same text (owner's report of 2026-12-16). The two entries the
  engine writes itself (`/Producer`, `/ModDate`) are no longer compared; everything else stays checked. Visible
  content and the OCR text of a redacted page were not affected: they are replaced by the new image (0 streams).
* Interface test: a file saved as searchable is redacted and saved again.
* Version 1.3.0-rc.2 in the Windows workflow (owner's approval of 2026-12-16).

## 1.3.0-rc.1 – 2026-12-16 – internal test build (not released)

Changes requested by the owner on 2026-12-16:

* **Save writes over the opened file.** *Save* (Ctrl+S) replaces the file of the current document under its own name,
  without a file dialog; *Save as* suggests the document's own name (no `_edited`, `_redacted` or `_searchable`
  suffix any more). The new file is still written next to the target, re-opened and checked, and moved into place in
  one step, so an error leaves the old file unchanged. Other files opened or inserted in the session stay protected
  ("Original is kept"). Before, an opened original was never overwritten.
* **File → Close** (Ctrl+W): closes the document without saving and without a question; the window stays open.
* **Delete pages:** *Yes* is the default button of the question (Enter deletes; Ctrl+Z restores).
* **Tool bar** in a new order: open, save as, insert pages, rotate left, rotate right, redact, OCR, zoom −/+, EN/DE.
  *Searchable PDF* and undo/redo are no longer in the tool bar; they stay in the File and Edit menus with their
  shortcuts (Ctrl+E, Ctrl+Z, Ctrl+Y).
* Interface tests for the tool bar order, saving over the opened file (twice, with a redaction), the protected
  inserted file, Close and the default button of the delete question.
* Version 1.3.0-rc.1 in the Windows workflow (owner's approval of 2026-12-16).

## 1.2.0 – 2026-12-12

Release of the test builds 1.2.0-rc.1 to rc.4 (details below):

* New recognition profile **Science & Technology** for the searchable export: German and English text with chemical
  formulas, ionic charges, subscripts and superscripts as Unicode, reaction and equilibrium arrows, Greek letters,
  operators and units. A first-party model fine-tuned from tessdata_best German, combined with the standard models;
  nothing is corrected by chemical knowledge. Offline, embedded in the EXE. Preselected in the dialog.
* **Standard** is unchanged (the recognizer of 1.1.0).
* The searchable export asks for the pages (all, the current page, page numbers), the profile and whether pages PDF
  Ninja already made searchable are recognized again.
* Security and integrity (also present in 1.1.0): forged layer metadata can no longer make PDF Ninja remove visible
  text (GPT-08); pages sharing one PDF Ninja layer no longer leave orphaned or damaged layers (GPT-07, A1-H1).
* Interface: tool bar with insert pages, searchable PDF, OCR, rotate left/right and EN/DE; German interface; cut, copy
  and paste of pages and further keyboard shortcuts; new icons.
* Reviewed independently (rc.1, rc.3 and the re-check of rc.4); Windows CI with 43 export tests. Acceptance on the
  school computer is pending.

## 1.2.0-rc.4 – 2026-12-12 – internal test build (not released)

Corrections after the independent review of rc.3 (`docs/ADVANCED_OCR_RC4.md`):

* **Integrity:** recognizing a chosen page again no longer changes another page that shares its text layer (a duplicated
  page). The page that was not chosen keeps its words and its layer objects unchanged (A1-H1, tests O08 and O10).
* **Science & Technology** (model unchanged): printed `pKα`, `αKG`, `εr`, `λmax` keep their Greek letters; a Latin letter
  replaces one only when the page image or the science model itself shows it (A2-H1). A table rule that meets another
  rule stays a dash; an arrow needs a slanted head (A2-H2). `10²` stays also when the standard model reads 103 (A2-M1).
  Characters printed close together (`ΔT`, `Fe³⁺`) are no longer merged (A2-M2). Characters without text no longer shift
  positions (A3-L1).
* **Standard** is unchanged (byte-identical text on the review files).
* Page list: a dash alone and an empty entry (`1,,2`) are rejected; they no longer mean all pages (A5-M1).
* The dialog for searchable saves fits on the screen at 200 %: the options scroll, the buttons stay in view (A5-M2).
* No letter is underlined twice in a menu, in both languages (A5-L1).
* Version 1.2.0-rc.4 in the Windows workflow (owner's approval of 2026-12-12).

## 1.2.0-rc.3 – 2026-12-11 – internal test build (not released)

Recognition (*Science & Technology*; model unchanged, `docs/ADVANCED_OCR_RC3.md`):

* Greek letters only where printed science puts them: `ρH` → pH, `NαOH` → NaOH, `Lδösung` → Lösung, while σ-Bindung,
  β-Carotin, μmol, ΔH, Hδ⁺ stay. One glyph read twice (`σg`, `→+`, `₂₀`) is written once.
* A check mark is no longer written as `√`; a root keeps its sign when the radicand follows.
* Plain numbers stay as the standard reading has them (table borders no longer turn 37,5 into `3 / δ`).
* Reaction arrows read as `—`, `>` or junk are recognized from the page image (long stroke with a head).
* Small science characters (≈, ±) keep the height of their line, so viewers keep them in the line.
* Dev set: exact units 56.3 → 58.6 %, false Greek letters 56 → 23, false roots 13 → 0, arrows 56.6 → 66.0 %,
  table numbers 89.7 → 94.0 %. Held-out sets not re-run for this build.
* Version 1.2.0-rc.3 in the Windows workflow (owner's request of 2026-12-11 to build RC3).

Interface (owner's requests of 2026-12-11):

* Tool bar: **Insert pages**, **Searchable PDF** and an **OCR** button (all pages, the current page, chosen page
  numbers), rotate left/right next to undo/redo, and **EN/DE** at the right end.
* The searchable save asks for the pages to recognize: all, the current page, or page numbers (`1-3, 5`). Pages that
  are not chosen are saved as they are; a stale PDF Ninja layer is still refreshed and layers that share objects with
  a replaced layer are rewritten with it (GPT-07). Chosen pages are recognized also when they have text of their own
  (words over that text are still left out). Test O10.
* **Science & Technology** is preselected for searchable saves (chemistry tests); Standard stays available and
  unchanged.
* New icons for rotating (drawn by the program, sharp at every scale and in dark mode) and for OCR.
* Keyboard shortcuts: Ctrl+X / Ctrl+C / Ctrl+V cut, copy and paste pages (with their redaction rectangles), Ctrl+A
  select all pages, Ctrl+I insert pages, Ctrl+E searchable PDF, Ctrl+Shift+E OCR of the current page, Ctrl+Q exit,
  F1 about, Ctrl+Shift+Z redo, besides the existing ones.
* German interface: all texts translated (`src/app/i18n/de.json`, a JSON table embedded in the EXE; no binary
  translation files). It follows the language of Windows, switches at once (*View → Language*, **EN/DE**) and can be
  chosen with `--lang=de|en`; nothing is stored. A test checks that every text is translated.

## 1.2.0-rc.2 – 2026-12-11 – internal test build (not released)

Corrections after GPT's independent review of rc.1 (`docs/ADVANCED_OCR_CORRECTIVE_ACTIONS.md`):

* **Security (also in 1.1.0):** a crafted file whose `/PieceInfo` claimed VISIBLE text as a PDF Ninja text layer
  (text before any `Tr`, or after a `Q` that restores the visible mode, with a matching SHA-256) made a searchable
  export remove that text. PDF Ninja now replaces or removes a layer only when its stream shows every text in rendering
  mode 3; otherwise the page is left as it is and named in a warning (GPT-08, test O09).
* **Integrity:** pages that share one PDF Ninja layer (a duplicated page) no longer leave the old layer behind as an
  unreachable object with the old words when all of them are recognized again, and recognizing one of them no longer
  damages the layer data of the others (PDF4QT deletes the shared data stream; also in 1.1.0). All searchable exports
  now remove the layers they rewrite before recognition, together with every layer sharing objects with them, and
  delete old layer objects no page uses any more (GPT-07, test O08).
* **Science profile:** science words with a confidence below 1 are no longer taken (they came from drawings, specks and
  diagram lines: 249 false science symbols on the false-positive pages of the dev data became 1); a group whose
  standard words span two lines keeps them; words only the science model read are placed by line membership instead
  of after the nearest word (GPT-04, GPT-06). The combination is `combineReadings()` with unit tests.
* **Benchmark tools:** evaluation fails closed on missing, failed, stale or foreign results (GPT-03); whole-page
  metrics count text outside any reference region (GPT-02); extraction is compared as a sequence for pdftotext,
  PDF.js and PDF Ninja (GPT-05); training/test overlap is measured and reported (GPT-01); generators no longer let
  reserved ions into training, render `H₂O` groups correctly and skip lines that would be clipped; new data sets
  (realistic chemistry worksheets, prose only, false-positive pages, a second seed).
* Version 1.2.0-rc.2 in the Windows workflow (owner's approval of 2026-12-11).

## 1.2.0-rc.1 – 2026-12-11 – internal test build (not released)

* New recognition profile **Science & Technology** for the searchable export: German and English text with
  chemical formulas, ionic charges, subscripts and superscripts as Unicode (H₂SO₄, SO₄²⁻, Fe³⁺, 10⁻²), reaction and
  equilibrium arrows (→, ⇌), Greek letters and operators (Δ, ≤, ±, ·). It uses a first-party Tesseract model
  (`ocr-models/sci.traineddata`, fine-tuned from tessdata_best German, Apache-2.0) together with the standard models:
  per group of overlapping words, the science reading is taken where it contains characters the standard models
  cannot write and the standard model is not confident about that place; prose stays as Standard reads it. Nothing
  is corrected or completed by chemical knowledge. Offline, embedded in the EXE; no Python, no GPU, no new runtime.
* **Standard** is unchanged (deu+eng tessdata_fast, the recognizer of 1.1.0).
* *Save as searchable PDF* asks for the profile and offers **Recognize again pages that PDF Ninja already made
  searchable**: verified earlier PDF Ninja text layers are replaced (also in exports with redactions), never
  doubled; foreign or flattened layers are handled as before. Without the option, such pages keep their layer and the
  status bar says so.
* Tests: export tests O06 (science profile, Unicode through layer and extraction) and O07 (replacing layers, normal
  and anonymizing export), GUI test for the profile and replacement, a science save in the packaging smoke test.
* Development tools in `tools/science-ocr-playground` (synthetic benchmark, scoring, training); results in
  `docs/ADVANCED_OCR_BENCHMARK.md`. Publication check: one approved first-party model file (owner's decision of
  2026-12-11). Version 1.2.0-rc.1 in the Windows workflow (owner's approval of 2026-12-11).

## 1.1.0 – 2026-12-05

* Added optional searchable PDF export with bundled German and English Tesseract models. OCR uses the final page
  images after redaction and skips pages with searchable text.
* A little digital text on a scan (page number, header, stamp, a single white character; fewer than 40 characters, the
  threshold of the PDF4QT page analysis) no longer keeps the whole scan from being recognized. Recognized words over
  existing text are dropped. Pages made searchable by PDF Ninja before are still skipped (review finding H1).
* The check after writing covers redacted pages with a text layer again, on the written file alone: one image, the
  generated content stream, the writer's `q`/`Q` isolation and the layer; the layer shows text only in rendering mode
  3, the page has no other text, and every extracted character was recognized on the redacted image (finding M1).
  Before, such pages were only compared with the document in memory.
* `THIRD_PARTY_NOTICES.md` names the libraries the OCR build links for Leptonica: giflib 6.1.3, libwebp 1.6.0 (with
  libsharpyuv and libwebpmux), LibTIFF 4.7.2 and liblzma 5.8.4 (review finding L1). `scripts/ci-package.ps1` now
  fails the build when an installed vcpkg port is not named in the notices (except build helpers, header-only
  registries, the system OpenGL port and libspng, which is installed but not linked). `docs/LICENSES.md`,
  `docs/UPSTREAM.md` and `licenses/SOURCE.txt` describe the OCR build: Tesseract, Leptonica and the models are
  fetched by the build at pinned versions and are not part of the corresponding-source archive.
* Tests O02 (scan with a little digital text) and O03 (the check refuses visible or invisible text added after the
  recognition, text in the raster stream and characters that were not recognized). The test tool has a `verify`
  command for this.
* Codex review of 2026-12-04 (PR #51), finding M1: the check after writing now compares the written layer with the
  words handed to the layer writer, not only with a set of characters. On every page with a new layer, the layer data
  in `/PieceInfo` must hold exactly these words in order, each quad point within 0.01 pt. On a redacted page, the
  characters the page shows must be exactly the words' characters in the same order (UTF-16 code units, no Unicode
  normalization; only white space between words is ignored), each with its text origin inside its word's quad
  ± 0.5 pt. The checks of the image, the content streams and the resources stay.
* Finding M2: after a searchable save, PDF Ninja lists the pages with images that OCR left out because they have 40
  or more characters of text of their own (with the count of visible or invisible characters) and offers to
  recognize them; the file is then saved again with these pages recognized and the words over the existing text left
  out. The status bar names the number of such pages. Export option `ocrForcePages`.
* Finding M5: a text layer added by PDF Ninja is skipped only while it still matches its page (PDF4QT fingerprint of
  the page content). After an edit of the page, the page is recognized again and the writer replaces the old layer;
  the export reports such pages.
* Follow-up finding R1: a searchable export that redacts one page refreshes verified stale OCR on other, edited
  pages. When old OCR text is mixed into other page content and cannot be safely separated, searchable exports
  with or without redaction warn and name the affected pages. Regression test O05 covers both outcomes.
* Finding M4: the `SOURCE.txt` written into the corresponding-source archive no longer claims that the archive
  holds everything for a rebuild. It lists what the build fetches in addition (vcpkg at the baseline commit, the
  other libraries with their versions, the OCR models with revision, URLs and SHA-256), how each input is verified,
  and the steps to rebuild with a modified Qt (checked: a rebuild from the archive with a patched qtbase runs with
  that Qt). `docs/BUILD_WINDOWS.md` has a new section D with the same.
* Finding L2 of the internal review: the smoke test of the packaging step (`--smoke-test` with a scan and a
  rectangle) and a new interface test save a searchable PDF through the main window with a redacted page, answer
  the question about skipped pages, and read the written file back. New fixture `ocr-ui.pdf`.
* Tests O03 (extended: missing, extra and swapped words, a word 1 pt away, a decomposed umlaut, another character),
  O04 (headers with 39, 40 and 41 characters over a scan; report and forced recognition) and O05 (an exported scan
  page edited afterwards by an incremental update). The export runner has `--only` for quick runs.

## 1.0.0 – 2026-12-04 – stable release

Promotion of 1.0.0-rc.2 to the stable version by the owner's decision of 2026-12-04. No functional change and no new
review: the program is the one of rc.2, only the version number differs (`vcpkg.json`, `CMakeLists.txt`, the Windows
workflow, `scripts/ci-package.ps1`, `scripts/make-source-archive.ps1`). The build manifest of a version without a
suffix says "stable release build".

Release packaging (the two corrections that kept rc.2 from being published on GitHub):

* The corresponding-source archive holds only the part of PDF4QT that PDF Ninja builds: `Pdf4QtLibCore` (with its
  fonts, CMaps and their licenses), `config.h.cmake`, `LICENSE` and the overlay ports `vcpkg/overlays/general`.
  Applications, plugins, installer, unit tests, OCR models, CI files and notes of the upstream tree are no longer
  copied; the upstream commit stays named in `SOURCE.txt`. Nothing the executable is built from is missing (all 200
  source entries of the core library lie inside `Pdf4QtLibCore`).
* `scripts/check_publication.py --zip` knows the two release archives of PDF Ninja (`…-corresponding-source.zip`,
  `…-licenses.zip`): `pdf-ninja/` byte for byte as committed, the Qt archives against the SHA-512 of their vcpkg
  ports, the twelve upstream Liberation fonts pinned by SHA-256 (`upstream-binaries.json`), any other binary a
  finding, the private deny-list applied to every text, and e-mail addresses admitted only in third-party licence and
  credit texts. Tests in `scripts/test_check_publication.py`.
* `scripts/make-release-assets.py` assembles the release files from the three CI artifacts (EXE, source archive,
  reports) and writes `PDF-Ninja-<version>-licenses.zip` and `SHA256SUMS.txt`.

## 1.0.0-rc.2 – 2026-12-04 – release candidate, pre-release for the school-computer test

Replaces 1.0.0-rc.1, which has the optional-content fault below.

A1 object matrix: tests for the object classes the review of 2026-12-03 listed as not measured (M01–M11,
`docs/TEST_REPORT.md`). They found two faults, both fixed:

* Hidden layers (optional content) of kept pages became visible in the saved file – after every redaction and in
  normal exports of pages from several files. The engine drops the layer settings when it assembles several
  documents; PDF Ninja now writes them again for the layers the kept pages use.
* Redaction: scripts and other actions of links and form fields on kept pages stayed. Now only plain navigation
  (to a page, to a web address) remains.

Local Windows build (no change to the program or the CI build):

* `scripts/build-windows.ps1` opens the Visual Studio environment first and only then sets `VCPKG_ROOT`, so the
  pinned vcpkg is used and not the one bundled with Visual Studio (that one failed on harfbuzz in a path with
  spaces); a failing configure, build or test now stops the script.
* Export tests run the test tools with `TZ=UTC`: on a German Windows `pdfinfo` printed the time zone name in the
  ANSI code page and five tests failed on decoding it.

## 1.0.0-rc.1 – 2026-12-03 – release candidate, not released

End of the alpha stage (owner's decision of 2026-12-03): school-computer test passed with 0.1.0-alpha.1, second
independent review of 0.1.0-alpha.2 on a Windows PC (`docs/reviews/CODEX_REVIEW_2026-12-03_ALPHA2.md`).

* Saving (from that review, A1-H1/A1-M1): the identity of the target the user confirmed is recorded and checked
  again right before the move – a target created, changed or replaced by another program meanwhile is not
  overwritten; the cancel button disappears at the commit point ("Moving the file into place …").
* Third-party notices without a version number (they named 0.1.0-alpha.1 in the alpha.2 build).

## 0.1.0-alpha.2 – 2026-12-03 – internal test build, not released

Fixes after the review of 2026-12-03 (`docs/reviews/`):

* Redaction: kept pages keep only the images and forms they draw; a kept page that shares a painting content stream
  with a redacted page blocks saving; the leak check compares decoded data and uses the pages of the result
  (review A1-C1, A1-C2 – both reproduced as real leaks before the fix).
* Originals stay protected for the whole session, also after a save (A1-C3); protection checked again right before
  the file is moved into place; suffix added after the dialog asks before replacing (A1-H1); cancel works until
  the move (A1-M1).
* A redacted page with a rendering error is not saved (A1-H2); damaged streams no longer end the program.
* Pages lower than 16 pixels; CI dependency inventory fixed and gated (A3-M1).
* New regression tests R10, R11, R13, R14, R15, S03.

Branding (owner's decision of 2026-12-03, graphics in `assets/`, listed in `branding-assets.json`):

* Icon of the EXE (Explorer, taskbar), window icon, hero picture in the About dialog, brand block (icon and name
  with "PDF" in the logo red) at the start of the tool bar, red accent for the active redaction tool and the
  redaction count. All graphics are embedded; nothing is loaded from files at run time.

## 0.1.0-alpha.1 – 2026-12-03 – internal test build, not released

First version.

* Single Windows x64 executable: static Qt 6.11.3, static PDF4QT 1.7.1.0 engine (`Pdf4QtLibCore`), static C/C++
  runtime; no installation, no administrator rights, no network, no settings file.
* Page organization: numbered thumbnails, multi-selection, drag-and-drop reorder with insert marker and auto scroll,
  rotate left/right, duplicate, delete (with confirmation, never the last page), insert pages of other PDFs at the
  selection or by dropping files, undo/redo.
* Page view: zoom (fit width, whole page, 50–400 %, Ctrl+wheel), Page Up/Down.
* Anonymization tool: white rectangles, select/move/resize/delete, shown in the view and the thumbnails, stored in
  page coordinates.
* Export: complete new PDF; masked pages rasterized (≥ 300 dpi, up to 600 dpi for finer scans), mask pixels
  overwritten with opaque white and verified, lossless image as the only content of a new page; unchanged pages
  taken over without rasterization; anonymizing clean-up of document data; leak check; temporary file + re-open
  check + atomic rename; the opened original is never overwritten.
* Warnings: shared images, unmasked duplicate of a masked page (blocks), signatures, encrypted files (cannot be
  saved), oversized pages.
* Tests: unit, offscreen interface (also with scale factor 2) and export tests with independent tools (Poppler, qpdf)
  on synthetic files; Windows CI with import, isolated-start, read-only and UNC checks.
* Interface in English (owner's decision of 2026-12-03). Saving without an information dialog: only problems that
  block saving and errors are reported. Compact About dialog (version, license note, "Licenses …" for all texts).
  Windows version information in the EXE; PDF Ninja icon for the EXE and the windows and a hero picture in the About
  dialog when the approved branding graphics are in `assets/`.
* Licenses: PDF Ninja stays MIT; LGPL-3.0 material for the static Qt (license texts, notices in the About dialog,
  Qt third-party attributions, corresponding-source archive built by the CI) – `docs/LICENSES.md`.

### Backlog (not in alpha.1)

* P1: selecting/copying/searching existing text; adding or editing text with the engine's content editor.
* Optional lossless mode based on the native redaction of the engine (needs its own tests).
* Translation files (texts are `tr()`; the interface is English).
* Own icon and logo; name check before any public release.
