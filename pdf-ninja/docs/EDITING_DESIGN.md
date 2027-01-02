# Design: editing text and objects of digital PDFs (PDF Ninja 1.4.0)

Status: **Phase 1 (objects, §4a) implemented on 2027-01-01, Phase 2 (text, §4b) and Phase 3 (new texts, sizes, layers,
§4c) on 2027-01-02, all with another method than first designed: rule R13.** Sections 2 to 4 describe the first design, with the page content editor of the
engine; they stay as the reasons for the change. Statements about the engine
are from reading the sources of PDF4QT 1.7.1.0 as built by PDF Ninja (`Pdf4QtLibCore`, source archive of
1.3.0-rc.2); they are **NOT MEASURED** unless marked otherwise. Phase 0 measures them.

**Phase 0, first part (2026-12-31):** `docs/EDITING_PHASE0.md` – E1, E2 and E3 confirmed on a synthetic fixture, new
risk E7; a generated embedded TrueType font passes. **Second part:** 26 files of the owner (sections 9 and 10 of
the report): Word exports keep text, fonts and images; new risks E8 to E12 (gradient fills dropped, rules thinner,
soft masks and blend modes, running time, line width of stroked text lost). The risks E8 to E15 are described in the
report only. E12 and E13 (small matrix entries rounded to zero) are corrected by patches of the engine
(`patches/pdf4qt`, report sections 10.6 and 10.7).

**Owner's decisions of 2027-01-01 (§9):** defects of the engine that can be identified on ordinary documents are
corrected (E12, E13); for designed documents the engine is not corrected further – pages with a soft mask (R9)
and pages with a spot colour (R12) are refused (§5).

## 1. Scope (owner's decisions of 2026-12-16)

* **Documents:** ordinary digital PDFs as one receives them (exports from Word, LibreOffice and similar programs,
  forms, letters, worksheets). **Not** scans: a scan is one image per page; there is nothing to edit.
* **Text:** change and delete words and sentences of the existing text.
* **Objects:** text blocks, vector objects (lines, shapes) and bitmaps: select, move, change their order
  (front/back) and remove.
* **Redaction stays as it is.** Deleting an object is an edit, not a removal that PDF Ninja guarantees; the only
  guaranteed removal remains *Redact* (rasterized page, clean-up, leak check).

Not in 1.4.0: scans, reflow of paragraphs, changing the font of existing text, rotating objects,
editing annotations or form fields, editing several pages at once.

## 2. What the engine provides (read, not measured)

All of it is in `Pdf4QtLibCore` (MIT), which PDF Ninja already links statically. No new dependency.

| Part | What it does |
|---|---|
| `PDFPageContentEditorProcessor` (`pdfpagecontenteditorprocessor.*`) | Runs the content stream of a page and returns `PDFEditedPageContent`: a list of elements – text (one `BT … ET` object), path, image, shading – each with graphic state, transformation, clip path and transparency group. Form XObjects and tiling patterns are decomposed into elements. |
| `PDFEditedPageContentElement::setTransform` | Moving an element = changing its transformation. |
| `PDFEditedPageContentElementText::getItemsAsText` / `setItemsAsText` | The text object as markup: the characters as plain text, state changes as tags (`<tf font=… size=…/>`, `<tpos/>`, `<tmatrix/>`, `<space advance=…/>`, colors, `<character cid=…/>` for glyphs without Unicode). |
| `PDFPageContentEditorContentStreamBuilder` (`pdfpagecontenteditorcontentstreambuilder.*`) | Writes the elements back into a new content stream with font, XObject, ExtGState and shading dictionaries; reports errors. |
| `PDFEditorFallbackFontManager` (`pdfeditorfallbackfont.*`) | A character that the selected font cannot encode (typical for subset fonts) is drawn with a Type 3 font built from the outlines of a similar system font. |

The upstream editor's user interface (selection, handles, text editor) is in `Pdf4QtLibWidgets`/`Pdf4QtLibGui`,
which PDF Ninja does not build (`docs/ARCHITECTURE.md`, "Decision"). PDF Ninja writes its own tool in the page view,
as it did for redaction.

### Risks found in the sources

| # | Risk | Consequence for the design |
|---|---|---|
| E1 | The builder writes no marked content (`BDC`/`BMC`/`EMC` are only named, not written). | Optional content (`/OC`) membership is lost: hidden content of an edited page would become **visible**. Tags of tagged PDFs no longer reach the edited page. → §5 rules R3, R4. |
| E2 | Form XObjects are decomposed; the page is written as one flat stream. | Shared forms (letterheads) are copied into the edited page; size can grow. Other pages are not affected. |
| E3 | Tiling patterns with more than 512 tiles are not painted (`MAXIMUM_TILING_PATTERN_TILE_COUNT`). | Content can disappear silently. → visual check (§6). |
| E4 | The XObject dictionary of the original page is carried over. | A deleted image would stay in the file. → leave out what is no longer drawn (`dropXObjectsNoLongerDrawn`, §4a). |
| E5 | Fallback glyphs come from Windows system fonts; the engine does not look at the font's embedding permission (no `fsType` check in `pdfeditorfallbackfont.cpp`). A character missing in every substitute font becomes an empty glyph with an error message. | Rule R7. |
| E6 | A text object is whatever the producer put into one `BT … ET`: a word, a line fragment or a whole paragraph. | Editing works per text object; a sentence across lines can be two objects. No reflow. |
| E7 | **Measured in Phase 0:** the engine anchors the tiles of a tiling pattern at the filled path, not at the pattern origin, and draws the original the same way. | The rebuilt page (tiles as paths) is shifted for other viewers while the engine's own comparison calls it equal: the visual check of §6 cannot see it. → pages that paint with a tiling pattern are not editable until this is solved (proposed rule R8, `docs/EDITING_PHASE0.md` §3). |

## 3. Data model

`PageEntry` gets a list of edits; nothing else changes. The source documents stay immutable.

```text
PageEntry { uid, source, sourcePage, userQuarter, masks, edits }
ContentEdit =
  Move      { element, dx, dy }            // default user space of the source page
  Delete    { element }
  Order     { element, newIndex }          // painting order (front/back)
  SetText   { element, markup }            // new getItemsAsText() markup of a text element
```

* `element` is the index in the element list of the **unedited** source page. The decomposition of an immutable
  source page is deterministic, so the index is stable; Phase 0 checks this.
* Undo/redo, duplicate, copy/paste of pages: unchanged mechanism (snapshot of the page list); the edits travel with
  the page like the masks.
* A page with edits is shown as modified; *Close* discards edits like any other change.

## 4. One function for view and export

```text
EditedPage buildEditedPage(source document, page index, edits)
    1. PDFPageContentEditorProcessor → PDFEditedPageContent (cached per source page)
    2. apply the edits in order to a copy of the element list
    3. PDFPageContentEditorContentStreamBuilder → content stream + resource dictionaries, errors
    4. a one-page document: the original page dictionary with new /Contents and /Resources, undrawn XObjects
       pruned, everything else (boxes, /Rotate, /Annots, /UserUnit) copied
```

The page view and the thumbnails render this one-page document; the export assembles the same document. What the
user sees is what is saved. The render cache key gets the edits (hash), so edits do not disturb other pages.

Export order on one page: edits first, then masks. A page with edits **and** masks is rasterized from its edited
version (unchanged redaction path, `renderMaskedPage` on the edited document). A page without edits keeps today's
path: taken over unchanged, not rewritten.

## 4a. What is built (2027-01-01): the page keeps its bytes

The owner asked for a rule for E14 (a character written back with another code) and for the editing to be built.
Phase 0 had shown that E1, E2, E7 to E10 and E12 to E15 have one cause: the engine's editor writes *every* object of
an edited page again from what it understood. Phase 1 does not use that editor (`src/core/contentedit.*`):

* **Reading.** The content streams of the page are split into instructions; each keeps its bytes. The engine runs the
  same page and reports what each instruction paints (`PaintRecorder`). Both must read the same instructions in the
  same order, else the page is not editable. An object is one text object (`BT … ET`), one painted path, one image,
  one shading or one form XObject as a whole. Its area is cut to the clip path.
* **Deleting** takes the painting instructions of the object out. A path becomes `n`, so a clip path stays.
* **Moving** deletes at the old place and repeats the object's own bytes there, in `q … Q`, with the graphics state
  and the clip path that were valid for it, shifted as a whole. A picture moves together with its frame.
* **Order** is the same, written in front of or behind the whole page.
* `/Resources` stay, except XObjects that the page drew itself and does not draw any more, neither directly nor through a
  form, font, pattern or soft mask (`dropXObjectsNoLongerDrawn`). Objects that other pages may share are not changed. No font, colour, code or form is written anew.
* **Check of every edit:** the edited page is read again and must hold exactly the expected objects at the expected
  places, in the same layers, and the engine must report no paint error that was not there before; else the edit is refused and nothing changes. This takes the place of the visual check of §6.
* **Model:** `PageEntry::edited` is an immutable version of the page with its edits; undo, copies of pages, view and
  thumbnails use it. The export puts all edited pages of a file into one copy of it; then redactions, as before.

What this means for the rules: R8, R10 and R11 are not needed (an object filled with a pattern can be deleted and
ordered, not moved, because a pattern is fixed to the page). R3 was applied as decided until §4c. **R9 and R12 are lifted for this
method** (owner's decision of 2027-01-01, on the condition that the measurement shows no damage): their reason, that
the engine does not write masks and spot colours back, does not hold where nothing is written anew. MEASURED
2027-01-01, Poppler at 72 dpi, 29 pages (the fixture of Phase 0 and the editable pages of 7 files of the owner):
objects taken out and put back at the same place, all at once and one at a time, and objects moved; 171 comparisons,
0 pixels differ by more than 8 of 255 levels. R9 and R12 stay valid for any use of the engine's editor. R4: tags of untouched objects stay.

## 4b. Changing text (2027-01-02)

Built on §4a (`src/core/textedit.*`); the engine's text editor is not used.

* **What the user edits is a line**, not a text object: Word and LibreOffice write one text object for every change of
  the format, so "Name: **bold** and more" is three. A line is what follows on the same baseline with a gap of less
  than 0.8 of the font size (raised and lowered figures included). What follows on the line moves by as much as the text
  in front of it became longer or shorter; a column further away and all other lines stay. Closer pieces are separate
  when the clip path of one ends before the other, or when the edge of a line, frame or filled area runs through the gap
  between them (cells of a table). Not seen: a grid that is one single path, and cells with nothing at all between them. There is no reflow.
* **Reading.** Codes, widths and `/ToUnicode` come from the font dictionary. The engine's own table keeps one
  character per code: it reads a "fi" or "tt" ligature as one letter, and a new "i" could get the code of the ligature. A wide
  gap in a `TJ` array reads as a space. Characters with an `/ActualText` of their own (LibreOffice puts "ä" together
  from "a" and two dots) are one letter and keep that note, also when the object is only moved.
* **Changing (R13).** Old and new text are compared by words, then by letters at both ends of a changed word.
  Characters that stay keep code, font and spacing; instructions without a change keep their bytes. New characters
  take the format of what they replace, else of what is in front of them.
* **New characters** get a code of the font only when it is certain: the page uses exactly one code for it (or several that
  look the same), or exactly one code has that text, a width and an outline (a subset keeps the place of glyphs it does not contain). Else R7.
* **R7 as built:** the outline of an installed font goes into a Type 3 font of the page; no font program is embedded.
  First the same family, then Arial, Times New Roman or Courier New by kind, then Segoe UI and Segoe UI Symbol; a
  font whose `fsType` has the bit *restricted* (also together with others) or *bitmap only* is not used. The status bar names the font and the characters.
  No permitted font has it: refused, the character is named.
* **Check:** the page is read again; every character of every text must be there with its text at the calculated place.
* **Not possible:** text the file gives no letters for (no `/ToUnicode`, only glyph numbers), text in a form XObject,
  vertical text, text filled with a pattern. A line that gets longer than its frame is cut off there; the status bar says so.

MEASURED 2027-01-02 (Poppler, 72 dpi): 7 files of the owner, 74 changes of lines on the editable pages, none refused, no
pixel outside the line differs by more than 8 of 255 levels; 14 of them needed a substitute font. Two of the files give no
letters for part of their text. A worksheet made for the test, written by Word and by LibreOffice: every line can be changed.

## 4c. New texts, sizes, layers (2027-01-02)

Requested by the owner ("new text boxes anywhere, for example for notes in the document").

* **New text** (`AddedText`, `addTextToPage`). The user draws a rectangle or clicks; a dialog asks for text, font
  (Arial, Times New Roman, Courier New), size, bold, italic and colour. Lines are broken at the width of the rectangle
  when the text is inserted; afterwards it is ordinary text of the page: one object, changed line by line (§4b), no
  reflow, not an annotation. On a turned page it is upright as the page is shown.
* It is written with the standard fonts every viewer has (Helvetica, Times, Courier; `WinAnsiEncoding`, `/Widths`
  from the installed font of the same metrics); no font program is embedded. Other characters follow R7.
* **Model:** the new texts are put at the end of the page first (`EditedPage::base`), in the graphics state of its
  start, also where the page has unbalanced `q`/`Q`; edits refer to that page, so a new text can be moved, resized,
  changed and deleted like any object. A new text alone leaves an invisible text layer (R2) in place: a note on a
  scan leaves the scan searchable.
* **Resizing** (`ElementEdit::scale`): the four corners of the selected object; the opposite corner stays, and so do the
  proportions. Written as one matrix in front of the object's own bytes (R13). Objects with a fixed pattern cannot be resized.
* **Layers (R3 lifted for this method).** The reason of R3, that the engine does not write `/OC` back, does not
  hold where nothing is written anew. A moved object stays inside its marked part; an object brought to the front or
  back takes the `/OC` parts around it along. What a switched-off layer holds is not shown, not selectable and not
  touched. A page with a layer that begins or ends inside a text object is refused.

MEASURED 2027-01-02: synthetic fixtures with Poppler at 72 dpi (export tests E04, E05; the layers also switched the
other way round): 0 different pixels outside the edited places. 7 files of the owner, 13 pages, Poppler at 50 dpi: all objects
(up to 40) put back at their places, one object at half the size, one new text; 39 exports, no pixel outside the changed
place differs by more than 8 of 255 levels. The file with layers (20 pages), refused before, can be edited; one page is
still refused (text as a clip path). NOT MEASURED: layers switched in other viewers, printing.

## 5. Rules

* **R1 – only edited pages are rewritten.** Every other page stays byte-for-byte as today.
* **R2 – invisible text is not editable.** Text with rendering mode 3 or 7 (OCR layers, PDF Ninja's own layer
  included) is neither shown as an element nor selectable. When a page with such a layer is edited, the layer is
  dropped from that page (it would no longer match) and the status bar says that the page needs OCR again.
* **R3 – pages with optional content cannot be edited** with the engine's editor (E1). Lifted for the method of §4a on
  2027-01-02, because it keeps `/OC` membership (§4c).
* **R4 – tagged PDFs:** an edited page loses its structure tags (E1). Allowed without a question: PDF Ninja is used by
  the owner alone (owner's answer of 2026-12-16). Mentioned in the help text only.
* **R5 – deleting is not redacting.** Text deleted from a page can still be in the file elsewhere (other pages,
  annotations, bookmarks, metadata, structure tree, an OCR layer of another page). The tool and the help say: to
  remove content for sure, use *Redact*.
* **R6 – encrypted files** cannot be edited (as they cannot be saved); signed files: existing note (signatures become
  invalid).
* **R7 – characters the document's font cannot encode** follow common practice of PDF editors (owner's answer of
  2026-12-16: "use common practice"): the character is drawn with a similar installed font, and only when that
  font's embedding permission allows it (OpenType `OS/2` table, `fsType`: not *Restricted License* (bit 1), not
  *Bitmap embedding only* (bit 9)); otherwise the next font of the cascade is tried. If no permitted font has the
  glyph, the edit is refused with a message naming the character – never an empty glyph. The status bar says when
  a substitute font was used. Implementation: a check in PDF Ninja before the builder runs (the characters of each
  `SetText` against the document's font and the cascade, `QRawFont::fontTable("OS/2")`); if the engine's choice of
  substitute font cannot be steered from outside, a small patch of `pdfeditorfallbackfont.cpp`, kept like the
  existing vcpkg patches and listed in the corresponding source.
* **R9 – pages with a soft mask in the graphics state cannot be edited** (E10; owner's decision of 2027-01-01;
  **lifted the same day for the method of §4a**).
  The engine's editor does not write such a mask back: what it faded out is painted in full, and the engine's own
  rendering does not show the difference (report section 10.8). A page is refused when an `/ExtGState` dictionary
  that can be reached from its resources has an `/SMask` entry other than `/None`. "Reached" means: the resources
  of the page, of its form XObjects, patterns and Type 3 fonts at any depth, and of the transparency groups of the
  soft masks themselves; the graphics state of a shading pattern counts as well. The test reads the resources before the engine's editor runs. It does not look at the content, so a
  mask that is defined and never set, or that fades nothing out, refuses the page as well (measured: 2 of the 4
  pages of one flyer, report section 10.9) – the rule errs to the safe side. Not part of R9: the `/SMask` of an
  image XObject (the image object is reused as it is) and blend modes (written back; pages with a blend mode and
  without a soft mask came back equal in the measurement). The tool says so on that page, as for R3.
* **R12 – pages with a spot colour cannot be edited** (E15; owner's decision of 2027-01-01; **lifted the same day for
  the method of §4a**). The engine's editor
  writes every colour as a device colour; a `/Separation` colour came back as another colour, again unseen by the
  engine's own rendering (report section 10.9). A page is refused when a colour space that can be reached from
  its resources is of the family `/Separation` or `/DeviceN` – directly in a `/ColorSpace` dictionary or as the
  colour space of a shading, as the base of an `/Indexed` space or as the underlying space of a `/Pattern` space;
  "reached" as in R9. Measured on the fixture: the colour is wrong with a `/Lab` alternate and right with a
  `/DeviceRGB` alternate (report section 10.10); the rule does not make that distinction. The test reads the
  resources, so a space that is defined and never used refuses the page as well. Not part of R12: the colour
  space of an image XObject (the image object is reused as it is) and `/ICCBased` spaces (also written as device
  colours; no visible change on the measured pages, print and colour-managed viewers NOT MEASURED – open).

* **R13 – an edit never writes an object again from what was understood of it** (E14; asked for by the owner on
  2027-01-01). Untouched objects keep their bytes, the edited object is repeated with its own bytes. So a character
  keeps its code and its width. Text that is used as a clip path, and instructions where they do not belong (in a
  text object or a path), refuse the page. Phase 2 must keep to it: in a changed text the unchanged characters keep
  their codes; a new character may use only a code whose glyph and width are known and unambiguous, else the edit is
  refused. Built: §4b.

The numbers R8, R10 and R11 are proposals of the report (tiling patterns, shading patterns, graphics state in text
that cannot be written back) and not decided. R9 and R12 are applied by the test tool (`PageScan`, report sections 10.10 and 10.11),
as are R3 and the proposals R10 and R11; nothing of it is in the application. Since the review of 2027-01-01 the
scan refuses a page it cannot examine completely (an unresolved reference, an object of the wrong kind, a limit
reached), and R3 also covers optional content inside patterns and Type 3 fonts, `/OC` in any content stream and
annotations that belong to a layer. **Open:** E14 (a character written back with another code, report section
10.8) has no rule of its own; on the measured files every page with it also had a soft mask, which is no
guarantee for other files. The independent review of 2027-01-01 (finding A4-H1) names this the first prerequisite of
Phase 1: an untouched run of text must keep its character codes and advances, and an edited run must not use a code
whose glyph or width differs → R13. The other open points of
that review are listed at the end of report section 10.11.

## 6. Checks before saving

In addition to today's checks (re-open, structure, leak check for masked pages, atomic replace):

* **Visual check of every edited page:** the original and the edited page are rendered at 150 dpi; outside the
  union of the old and new bounding boxes of all edited elements (plus 2 px), the pixels must be equal within a
  small tolerance for antialiasing. A difference stops the save with the page number ("the page would change outside
  your edits"). This catches E3, lost optional content, missing fonts and builder errors in one place.
  **Limit measured in Phase 0:** this check uses the engine's renderer, which draws the original with the same
  gaps the editor has. It does not see E7, E9, E10, E14 and E15. That is why R9 and R12 are tests of the page's
  resources before the editor runs and not results of this check.
* **Builder errors** (`PDFPageContentEditorContentStreamBuilder` error list) stop the save.
* **Text check:** for each `SetText`, the re-opened file's text of that element equals the requested text (as for
  the OCR verification).

## 7. User interface

* New tool **Edit** next to *Redact* in the tool bar and in the Edit menu (the tools exclude each other; Esc ends).
* Hover outlines the element under the mouse; click selects the top-most one (Alt+click: the one below); Tab cycles.
* Drag or arrow keys (Shift: 10×) move; Del removes; *Bring to front* / *Send to back* in the context menu.
* Double-click on a text element opens an inline editor with its visible text. Glyphs without Unicode are shown as
  □ and kept. On Enter the change is mapped back into the markup: unchanged prefix and suffix keep their tags, the
  changed middle is replaced and inherits the state at its start. Characters the font cannot encode use the fallback
  font (E5); the status bar says so.
* Every action is one undo step; the status bar shows the number of edited pages like the number of redactions.

## 8. Phases

| Phase | Content | Done when |
|---|---|---|
| **0 – measurement** | `pdf-ninja-testtool edit-roundtrip <in> <out>`: decompose and rebuild every page **without** edits, apply the visual check, list element counts, builder errors, size change, pages refused by R3; for R7, which substitute font Windows supplies for a few test characters and its `fsType`. Synthetic fixtures (standard font, embedded subset TrueType, vectors, image, form XObject, form fields, optional content, tagged page, tiling pattern). The owner runs it on about 20 everyday PDFs – **letters, forms and worksheets** (owner's answer of 2026-12-16) – on the owner's own computer and reports only the numbers (no file leaves the computer). | Results in `docs/EDITING_PHASE0.md`, **MEASURED**; the owner decides go / no-go. |
| **1 – objects (built 2027-01-01, §4a)** | Model, `buildEditedPage`, Edit tool: select, move, order, delete; export and checks; tests. | 1.4.0-rc.1 |
| **2 – text (built 2027-01-02, §4b)** | Inline text editor, markup mapping, fallback font; tests. | 1.4.0-rc.2 |
| **3 – new texts, sizes, layers (built 2027-01-02, §4c)** | New text boxes, resize, optional content (R3). | 1.4.0-rc.1 |

Tests follow the existing split: `tests/core` (edit list, markup mapping, `buildEditedPage`), `tests/gui` (tool,
undo), `tests/run_export_tests.py` (Poppler: `pdftotext` shows the new words, `pdfimages` no longer lists a deleted
image, rendering outside the edits unchanged).

## 9. Owner's answers (2026-12-16)

* **Q1 – fallback font:** "use common practice" → rule R7 (substitute font only with embedding permission; else the
  edit is refused).
* **Q2 – tagged PDFs:** irrelevant, PDF Ninja is for the owner's own use → R4 (allowed, no question).
* **Q3 – real-world sample for Phase 0:** letters, forms, worksheets.
* Open: whether 1.4.0 gets its own pull request after 1.3.0 (proposed) – this draft is on the branch of 1.3.0 for now.

### Owner's decisions of 2027-01-01 (after Phase 0)

* A defect inside the engine is to be found and corrected rather than worked around by refusing pages → patches
  `0001` and `0002` (E12, E13; `docs/UPSTREAM.md`).
* An object that is not edited must come back as it was. The editor is not meant to compete with a full PDF
  editor: where the engine cannot write a kind of content back, and correcting it would be out of proportion, the
  page is refused and stays unchanged → R9 (soft masks) and R12 (spot colours). Such documents are edited with
  another program.
* The remaining differences on Word exports (single pixels at edges, below the 2 × 2 rule) are accepted.
