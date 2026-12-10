# Backlog after 1.0.2

Ideas and findings for the Windows program that are recorded but **not started**, unless an entry says otherwise.
The owner decides (2026-12-10: no further development unless new defects appear; the same day: B-1, B-2, B-4 and
B-5 corrected as 1.0.3, see [STATUS.md](STATUS.md)). Every entry says what was observed and how.

## Ideas

### I-1 "Code aufräumen" (owner's wish, 2026-12-10)

A button that indents the HTML code cleanly (one block element per line, two spaces per level), as long as the
pupil's code is not badly broken. Code written through the page side should look tidy in any case.

What exists:

* The formatter is in the code but not wired to any button: `formatSource` in `ui/js/shared/format.js:16`. It moves
  only white space that HTML treats as insignificant, and copies tags, attributes, comments, character references and
  the content of `pre`, `script`, `style` and similar elements verbatim. It came from the frozen single-file editor,
  where it was accepted with a layout check (see `html-school-editor/docs/ACCEPTANCE_RESULTS.md`, RV-02 and A3-03,
  as history only; Markup Ninja must not use that folder, see [AGENTS.md](../AGENTS.md)).
* It is planned as work package P4 in [STAGE2.md](STAGE2.md): the code changes only if the page looks exactly the
  same afterwards. That layout check (both versions rendered in a hidden frame built like the projection, with the
  project's style sheets, a bounded wait for resources, keep the source if the comparison is inconclusive or a newer
  edit arrives) is the main work.
* Code written through the page side is already indented today. Observed on 2026-12-10 in the browser version
  (`markup-ninja-web`, headless Chromium with its mock LMS; it uses the same shared modules, byte-identical):
  typing a heading, a paragraph and a list on the page side gave one element per line with two spaces per level. So
  the button would mainly tidy code the pupils type by hand.

Suggested scope if it is started: version 1.1.0 (a new function), the button with the layout check, tests with the
mock core, and a Windows test build for the native check.

## Findings

Found on 2026-12-10 while building the browser version. None of them loses a saved file.

### B-1 A typed page title is not counted for logoff (low; corrected in 1.0.3)

`dirty()` (`ui/js/main.js:69`) compares only the code. A title typed in the title field and not yet confirmed with
Enter is therefore not part of the report to the core (`reportUnsaved`, `ui/js/main.js:312`), which the core uses to
answer a Windows logoff or shutdown. The close button is not affected: `requestClose` goes through `settlePage`,
which applies the typed title first and then asks about unsaved changes. Possible effect: at logoff, only the typed
title text could be lost without a question. The browser version counts the typed title as a change since
2026-12-10 (`get pending()` in its `visual.js`).

**Corrected in 1.0.3:** a typed title counts as unsaved in that report from the first letter until it is taken
into the code or put back with Escape (`titlePending` in `ui/js/visual.js`, used by `updateChrome` in
`ui/js/main.js`). The display "gespeichert" / "nicht gespeichert" is unchanged; it still follows the code.

### B-2 Leaving a list leaves a line with spaces in the code (cosmetic; corrected in 1.0.3)

Observed in the browser version (same shared modules, headless Chromium): Enter twice at the end of a list ends the
list, and the code keeps an empty line with only spaces before `</ul>`. Seen the same way in the interface of 1.0.2
with its mock core. The Windows program: NOT MEASURED.

```html
  <ul>
    <li>Erster Punkt</li>
    <li>Zweiter Punkt</li>
    
  </ul>
```

**Corrected in 1.0.3.** Cause, seen in the page's nodes: the engine takes the empty item out, so the white space in
front of it (`\n  `) and the white space behind it (`\n`) come together, and the writer wrote both. Now the white
space in front of the left item goes with it, and the list ends as it did before the item was added (`planLeaveList`
and `joinListSpace` in `ui/js/visual.js`). A blank line the pupil wrote in the list stays. Measured with the mock
core in Chromium; the Windows program: NOT MEASURED.

### B-4 Enter twice in a middle item: the closing tag is indented (cosmetic; also in 1.0.2; corrected in 1.0.3)

Enter twice at the end of a list item that is not the last one splits the list in two around a new paragraph. The
first list then ends with `  </ul>` instead of `</ul>`: the indentation of the next item stays behind. Seen with the
mock core in Chromium while correcting B-2.

**Corrected in 1.0.3:** the first part gets the white space the list ended with (`joinListSpace` in
`ui/js/visual.js`). Measured with the mock core in Chromium; the Windows program: NOT MEASURED.

### B-5 Enter twice in an inner list puts a list directly into a list (also in 1.0.2; corrected in 1.0.3)

`<ol>` … `<li>Drei<ul><li>Tief</li></ul></li>` `</ol>`, Enter twice at the end of "Tief", then typing "Neu": the engine
moves the inner `<ul>` out of its item and makes a new item in the outer list. The code becomes `<li>Drei</li>`,
`<ul>` … `</ul>`, `<li>Neu</li>`: a `<ul>` directly inside the `<ol>`, which HTML does not allow. Seen with the mock
core in Chromium while correcting B-2. A middle item of an inner list gave the same, with the inner list cut in two.

**Corrected in 1.0.3** with the owner's rule of 2026-12-10, as word processors do it: the inner list stays in its
item, and the new item follows that item in the outer list, indented as it is (`leaveInnerList` in
`ui/js/visual.js`; the editor does this step itself instead of the engine). Items behind the empty one stay inner
items, now of the new item. If the empty item was the only inner item, the inner list goes. Measured with the mock
core in Chromium; the Windows program: NOT MEASURED.

### B-3 Bold without a selection (usability, works as built)

"Fett" (and the other text formats) without a selection formats the whole word at the caret (`toggleInline`,
`ui/js/shared/commands.js:308`, with `expandToWord`, `:248`). Typing straight after that word continues inside
`<b>`, so the following text is bold too; at a space nothing is formatted. Observed in the browser version with the
key Ctrl+B and with the button: "mit", Ctrl+B, "fett", Ctrl+B, " normal" gave `mit <b>fett normal</b>`. This
differs from Word, where Ctrl+B at the caret switches bold on or off for the next typed text. Not a defect of the
code as specified; worth a decision if pupils stumble over it.

## Not affected

The defects found in the browser version on 2026-12-10 do not apply to the Windows program, by its design: the
Mebis server's refusal of `/vendor/` addresses, WebKit's missing listeners in sandboxed frames and missing
`CSSStyleSheet` constructor (WebView2 is Chromium), the SCORM status, the ZIP size limits and import checks, and a
download the browser refuses (the program saves real files). Details: `markup-ninja-web/docs/TEST_REPORT.md`,
findings 7 to 9.
