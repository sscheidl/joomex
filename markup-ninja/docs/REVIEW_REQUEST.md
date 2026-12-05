# Review request: Markup Ninja 1.0.0-beta.8 (issue #52), review after the merge

**Answered:** ACCEPTED (Codex, relayed by the owner on 2026-12-05; see [STATUS.md](STATUS.md), 1.0.0-beta.8, and issue #52).

Implementer: Claude Code. Reviewer: Codex (independent review and native regression validation, as issue #52 assigns).
Requested by the owner of this repository on 2026-12-04. The previous request (alpha.10 to alpha.12) is in the history:
`git show b142838:markup-ninja/docs/REVIEW_REQUEST.md`.

Binding rules: [RULES.md](../../RULES.md), [AGENTS.md](../AGENTS.md). Report only what you observed; mark every result
MEASURED (date, Windows build, WebView2 runtime version, exe hash) or NOT MEASURED with the reason. If a part cannot be
done, record it as NOT REVIEWED / NOT MEASURED and complete the others. No further release: the owner decides.

## State

* beta.8 is on `main`: [PR #54](https://github.com/sscheidl/joomex/pull/54), merge commit `a751ae0`. The owner decided
  on 2026-12-04 to merge it **without an independent review**; this review follows the merge. The PR holds `7cf3290`
  (the change), `7d7216b` and `7cbc68e` (docs only: STATUS, README, the Windows measurements).
* beta.8 is also **released**: pre-release [markup-ninja-v1.0.0-beta.8](https://github.com/sscheidl/joomex/releases/tag/markup-ninja-v1.0.0-beta.8)
  (2026-12-04, built from `a751ae0`, by the owner's decision before this review). `MarkupNinja.exe` 1,344,512 bytes,
  SHA-256 `45c3d14712eab5ad08741d68938dd507fb143b03e2e37849d0468b6ec4b201b8`; the release lists all assets in
  `SHA256SUMS.txt`. This review therefore covers a published version: check the native cases with that exe (verify
  its hash first) in addition to your own build, and say which one each result belongs to.
* Findings therefore go into a follow-up (a new branch and pull request, or an issue), not into PR #54. A correction
  of the released code needs a new version number (1.0.0-beta.9, RULES.md).

```bash
git fetch origin main
git worktree add <new folder> --detach a751ae0
git diff eee0fa7..a751ae0 -- markup-ninja
git log --format='%ae %ce' eee0fa7..a751ae0 | sort -u   # noreply addresses only
```

What changed and why: [STATUS.md](STATUS.md#corrections), "Corrections", section 1.0.0-beta.8. New module
`ui/js/insertplace.js`; changes in `ui/js/main.js` (`insertPicture`, `askPicture`) and `ui/js/visual.js`
(`bodyEnd`, `pastePlace`, `insertAtBodyEnd`, `doCommand`, `command`); tests in `tests/ui/insert-place.test.mjs`.

## Part 1: reading review

Check against the binding owner decision in issue #52 (pupils may write malformed HTML; assisted insertions must not
create misplaced body objects; no repair of unrelated source). In this order:

1. **Root cause.** Claude's claim: `lastPane` starts as `'code'`, and the code field's caret of a page that was never
   clicked is offset 0, so "Bild einfügen" inserted in front of the doctype. Confirm or refute against `eee0fa7`. Is
   there any other path that could put editor-generated markup before `<html>` or outside the body?
2. **Body detection** (`bodyBounds`): explicit = exactly one `<body>` and one `</body>` in order (tokens in comments,
   scripts and styles ignored); implied = neither tag, located with `locateBody(parseHtml(src, false, tokens))`;
   everything else ambiguous → hint, no change. Is accepting implied bodies right? `quirks` is always `false` there:
   can that misplace the implied body start? Check `<body>` inside `<template>`/SVG, bogus or cut-off tags.
3. **Valid place** (`validPlace`/`goodAt`): rejects positions inside tags, comments, doctype, raw text
   (script/style/textarea/title, including empty ones), character references. Look for gaps (e.g. inside `<select>`,
   between `<tr>` and `<td>` where the browser fosters content out of the table, `<template>`). Acceptable as "inside
   body", or must they fall back?
4. **Insertion before `</body>`** (`bodyEndInsert`): indentation (least indented tag line of the content, else one
   step deeper than `</body>`), the inline case, implied body (before `</html>` / end of text), CRLF via
   `ui/js/breaks.js`. Unrelated source must stay byte for byte.
5. **Code pane:** a non-collapsed code selection whose two ends are valid is still replaced (as before), even if it
   spans tags. Acceptable for an assisted command?
6. **Page view:** a valid place (`placeValid`) works as before. Without one, the end of the body is fixed when the
   command starts; after a dialog it is inserted only into the same page and revision (`sourcePlace`), otherwise
   nothing changes and the message reads "…inzwischen geändert…". `visual.command()` no longer refuses before the
   file dialog. A caret the browser sets at the start of the body on focus counts as valid. Check stale-operation and
   cancellation guards and one undo step per insertion.
7. **Clipboard paste** (`pastePlace`): pasting over a chosen *misplaced* picture/link no longer replaces it; the
   object stays and the paste goes before `</body>`. A selection across several nodes, which used to do nothing, now
   also falls back. Is that predictable for pupils, or should it refuse with a hint?
8. **Unchanged on purpose:** manual typing/pasting in the code, beta.7 recovery (choose, change, cut, delete misplaced
   objects), changing an existing link, plain-text paste, head/title commands. Confirm nothing regressed.
9. **German texts** (`NO_BODY`, `AT_BODY_END`, `CHANGED` and the picture status line): clear to a 12-year-old?
10. **Side observation (not investigated):** while writing tests, "Zeilenumbruch" at a caret that an undo step had
    placed between two blocks inserted nothing. That path was not changed. Check whether it is pre-existing on `eee0fa7`.

## Part 2: portable tests (any OS)

```bash
cd markup-ninja
node --test --test-concurrency=1 "tests/ui/*.test.mjs"
```

Claude measured 124 tests: in a Linux container 123 pass (W9 in `wishes.test.mjs` fails there, identically on
`eee0fa7`: that Chromium does not show a picture the mock does not serve); on Windows all 124 pass. Negative control: with `ui/js/main.js` and `ui/js/visual.js` from `eee0fa7`, the 6
browser tests of `insert-place.test.mjs` must fail. Repeat in a checkout with `html-school-editor/` removed. Add your
own probes for anything you find in Part 1.

## Part 3: native Windows

Build release and test build (`-DHSE_TEST_HOOKS=ON`) as in [BUILD.md](BUILD.md); disposable folders only, never pupils'
files. Record exe hashes and the WebView2 runtime version (Claude's hashes are in STATUS.md; the builds are not
reproducible, so compare behaviour, not hashes).

Claude already measured on Windows (STATUS.md, 1.0.0-beta.8, "MEASURED 2026-12-04 on Windows"): the classroom scenario,
an empty body, a page without body tags, two `<body>`, a code caret in `<title>` and in a paragraph, table and line
break without a place, a delayed picture with typing in the code, and the beta.7 regressions. That is the
implementer's own measurement. Please:

1. **Repeat independently** the classroom scenario: a page opened and never clicked, "Bild einfügen" from the header →
   exactly one `<img>` inside body, nothing before doctype/`<html>` or after `</body>`; undo/redo; then edit in the
   page view and save (CRLF).
2. **Measure what is still open natively:**
   * "Link einfügen" from the page toolbar without a chosen place (a new link, also with "E-Mail" and "neues
     Fenster"); a valid caret and a range in the page as before.
   * Header "Bild einfügen" after writing in the page and clicking away (the page-view fallback, `visual.command`).
   * A delayed picture answer (`HSE_TEST_PICK_DELAY_MS`) for the **page-view** fallback while the code is edited, and
     while another page is opened: nothing inserted, „…inzwischen geändert…“ or no reaction for the other page.
   * Cancelling the file dialog, the size step, the link and the table dialog: no change.
   * Pasting a picture or link from the editor's clipboard with no place in the page, and over a chosen misplaced
     picture in front of `<html>`: the misplaced picture stays, the paste goes before `</body>`.
   * `</body>` missing: hint, no change, no file dialog.
   * A picture from a page in a subfolder (relative path), toolbar focus transfer, switching and reopening the page.
   * 100 % and 125 % scaling in the real window.
3. **Not part of this request** unless you can: the exact executable of the classroom observation, school computers
   and network drives, pasting from other programs.

Also run the publication check with the private deny-list from the repository root.

## Verdict

ACCEPTED / FOLLOW-UP NEEDED / NOT READY FOR CLASSROOM USE, with findings numbered, each with severity, `file:line`,
a reproduction and whether it was measured. Record the result in [STATUS.md](STATUS.md) under 1.0.0-beta.8 or return it
to the owner.
