# Review request: Markup Ninja for the browser 1.0.0 (PR #73), full review with security focus

Implementer: Claude Code. Reviewer: Codex (independent review). Requested by the owner of this repository on
2026-12-10.

Binding rules: [RULES.md](../../RULES.md), [AGENTS.md](../AGENTS.md). Report only what you observed. Mark every result
MEASURED (date, environment, browser and version, SHA-256 of the ZIP you tested) or NOT MEASURED with the reason. If a
part cannot be done, record it as NOT REVIEWED / NOT MEASURED and complete the others. No merge and no release: the
owner decides.

## Round 2 (evening of 2026-12-10): check the fixes, then test the functions

The first round found findings that are fixed now; the owner then found in Mebis why the program did not start.
Review the current head of the branch (at least `efdd773`, ZIP `6fd519e1…`). Changes since the first round:

| Commit | Change | What to check |
| --- | --- | --- |
| `e6f118c` | Start check `js/boot.js` (classic script before the modules): shows on the page why the program did not start; `CSSStyleSheet` optional, `crypto.randomUUID` fallback | It must never show after a normal start, never hide a real error, read or send no pupil data, and fit the page's content policy. START01–START04 |
| `60811fc` | WebKit runs no listener of the interface in a frame sandboxed without scripts; `frameListenersWork` (`preview.js`) then reloads the frame **without** `sandbox`. Unreadable LMS status writes nothing; typed text and new pages keep the size limits; an unconfirmed page title counts as a change | **In real Playwright-WebKit:** does the fallback happen, do page-side edits reach the code, do view links work, and does **no** pupil script or handler run without the sandbox (U01/U02 fixtures, W02)? Is dropping the sandbox in WebKit acceptable, or is there a better way that keeps it? W01/W02 only SIMULATE WebKit in Chromium |
| `da14b3f` | The library is packaged as `lib/fflate/` instead of `vendor/fflate/`; `tools/moodle-rules.mjs` holds Moodle's documented deny patterns; `verify-package` and the test harness apply them | Are the patterns complete for current Moodle (nginx and Apache examples)? Does any other package path, or any path a pupil project could produce at run time, match them? |

Then the **function test** the owner could not do in Mebis for lack of time. Run it **locally** (mock LMS, Chromium,
Firefox and WebKit), not in Mebis: edit in the code and on the page side, new page, link and "Ansehen", picture, find,
undo/redo, theme, download and open the ZIP again (also the sample project `markup-ninja-beispielprojekt-1.0.0.zip`),
"Übung beenden", leaving without finishing. Part B below lists the risks. Report per browser. Give the owner a short
German list of what only Mebis can show (the completion in the course, the "new window" display, the iPad), so the
owner can check it there.

## Why a security review

The package runs on a **public learning platform (Mebis, Moodle)**. Moodle serves the files of a SCORM package from its
own origin (`/pluginfile.php/<context>/mod_scorm/content/<revision>/…`). The app's scripts therefore run **in the
origin of the learning platform**, in the browser session of a logged-in pupil. A script injection in the app, or a
way for a pupil page to run script, would act with that pupil's Mebis session. Pupils open ZIP files from classmates,
from the internet or from anywhere else: treat every imported project, page, picture and file name as **hostile
input**.

In Mebis, packages up to `bd4f06b2…` did not start at all: Mebis refuses addresses with `/vendor/` (see round 2).
With `6fd519e1…` the owner reported on 2026-12-10 that the program starts in Mebis in Edge and Firefox on Windows.
Nothing else was measured there.

## Ground rules for the security part

* **Test only locally** (the mock LMS of `tests/browser/`, a local web server, or a Moodle test instance you control).
  **No tests, scans or attack attempts against Mebis or any other real server.** U01/U02 of the work order are local
  protection checks with harmless markers; keep to that style (set a marker variable, never exfiltrate anything).
* Proofs of concept: as small ZIP fixtures or test cases under `tests/fixtures/` / `tests/browser/`, with harmless
  markers. Do not commit working exploits against third-party systems.
* Severity: **critical** (script in the platform origin, a request that carries the pupil's session to an attacker,
  data of other pupils), **high** (bypass of the sandbox or of the content policy, data loss of a pupil's project
  without warning), **medium**, **low**, **info**. Give every finding `file:line`, the steps or fixture, the observed
  result, and the browser.

## State to review

* Branch `feature/markup-ninja-scorm`, [PR #73](https://github.com/sscheidl/joomex/pull/73), base `926bfc4` (`main`).
* Build: `cd markup-ninja-web && node tools/build.mjs`. Compare your SHA-256 with `dist/SHA256SUMS` and with
  [TEST_REPORT.md](TEST_REPORT.md). Review the **built** package (`dist/package/`), not only `src/`.
* Docs: [README](../README.md), [PLAN](PLAN.md) (scope, stage-0 inventory), [ARCHITECTURE](ARCHITECTURE.md),
  [MODULE_ORIGINS](MODULE_ORIGINS.md), [TEST_REPORT](TEST_REPORT.md), [MEbis_Anleitung.de.md](MEbis_Anleitung.de.md).
* An automated Codex review of the first commit found two defects (picture size accounting, downloads over 20 MiB);
  both were fixed in `ffd5ee6`. Check the fixes as part of item B4.

```bash
git fetch origin feature/markup-ninja-scorm
git worktree add <new folder> --detach origin/feature/markup-ninja-scorm
cd <new folder>/markup-ninja-web
npm test                                   # build, verify-package, unit and browser tests (Playwright + Chromium)
node tools/verify-package.mjs --rebuild    # package checks and reproducible build
git diff --stat 926bfc4 -- ../markup-ninja ../html-school-editor   # must be empty
```

## Part A: security

Check each item; say for each one whether it holds, and how you checked it.

1. **Script execution in the app document** (`index.html`, origin of the platform, `script-src 'self'`). Find every
   place where text from a project reaches the app's DOM: file names in the project list, dialogs and status line,
   CSS shown read-only, link targets, notes, error texts of the LMS (`LMSGetErrorString`), the project name used for
   the download. Check the `innerHTML` sinks: `editor/shared/highlight.js:78,81` (syntax colouring of pupil code,
   escaped with `escapeText` from `util.js`), `editor/shared/project.js:62` (a `<textarea>` of an inert document).
   Look for any other sink (`innerHTML`, `outerHTML`, `insertAdjacentHTML`, `document.write`, `srcdoc`, `href`/`src`
   assignments with text from a project, `setAttribute` of event attributes).
2. **Pupil pages run no script.** Both frames (`edit-frame.html`, `view-frame.html`) are
   `sandbox="allow-same-origin"` without `allow-scripts`, same origin as the app (and thus as the platform), with a
   meta content policy. Try to get script to run, or to reach the parent, from a pupil page: event handlers,
   `javascript:`/`data:`/`blob:` URLs in links, pictures, `<object>`, `<embed>`, `<iframe>`, `<svg>` (inline, and in
   `<img>`), MathML, `<form>`, `<meta http-equiv>`, `<base>`, `<template>`, custom elements, `is=`, CSS (`url()`,
   `@import`, `image-set()`, escapes like `u\72l(`), `style` attributes, broken markup that the read-only fallback
   shows, and pasting rich HTML from the clipboard into the page side (`editor/clipboard.js`, `visual.js`). Is the
   admission list of `renderView` (`editor/shared/project.js`) enough when the frames share the platform's origin?
   Does `allow-same-origin` add any risk here, given that the parent must read the frames?
3. **No network.** App: `connect-src 'none'`, no `fetch`/XHR/WebSocket/beacon. Frames: pictures and styles from
   `data:` and `blob:` only. Chromium announces and then blocks style loads from `<style>` and `style=` (failure
   `csp`, TEST_REPORT note 1). Check in WebKit/Safari and Firefox if you can. Can a pupil page make **any** request
   to the platform's own origin, which would carry the session cookie (relative URLs, `<base>`, `srcset`, `poster`,
   `background`, `ping`, CSS, a link the pupil clicks)?
4. **Links.** Only `http:`/`https:` open, after a question, in a new tab with `noopener noreferrer`
   (`app.js`, `askExternal`). Check that no other scheme (`javascript:`, `data:`, `blob:`, `file:`, `vbscript:`,
   mixed case, whitespace and control characters, `%`-encoded schemes, Unicode lookalikes) can reach that anchor or
   navigate the app, the frames or the top window. The page side must never follow a link by itself.
5. **Blob URLs.** Pictures are served as `blob:` URLs of the platform's origin with a MIME type from the file ending
   (`project-store.js`, `url`). Can a pupil get a `blob:` URL of HTML or SVG content opened as a document (new tab,
   download, "open picture")? Pictures are checked by signature (`pictureType`): polyglots (a valid PNG header with
   HTML after it)? Are blob URLs revoked when a project is replaced?
6. **ZIP import as hostile input** (`project-zip.js`, fflate 0.8.3 streaming). Zip bombs (high ratio, nested,
   many entries, wrong declared sizes, data descriptors, ZIP64), overlapping or duplicate entries, local header and
   central directory that disagree, names with `..`, absolute paths, backslashes, NUL and control characters,
   **Unicode bidi overrides** and other invisible characters in names (spoofing in the project list and in
   downloads), names that differ only by Unicode normalisation or case, very long names, encrypted entries,
   unknown compression methods. Memory and time for the worst archive within the limits; the tab must stay usable
   and the previous project must stay unchanged.
7. **Denial of service of the pupil's own tab** with input inside the limits: regular expressions and the tokenizer
   on 1 MiB pages (`editor/shared/tokenizer.js`, `css-check.js`, `paths.js`, `checks.js`, `insertplace.js`), deep
   nesting, many links or pictures. Low severity unless it loses work.
8. **SCORM adapter** (`scorm12.js`). `findApi` walks parents and openers: can a hostile window make the app report
   a completion, read data, or loop? Is any LMS text inserted as HTML? Confirm that no pupil name or ID, score, time,
   suspend data or location is read or written (also in the help texts).
9. **Privacy.** No `localStorage`, `sessionStorage`, IndexedDB, cookies, service worker or file-system access API
   (`verify-package.mjs` checks the built files; check also what the browser does at run time). Nothing leaves the
   tab except the download the pupil starts.
10. **Supply chain.** `media/vendor/fflate/` against `dependencies.json` and against the npm archive of fflate 0.8.3
    (`archive_sha256`). Is 0.8.3 affected by any known vulnerability? The build (`tools/*.mjs`) must not fetch
    anything.
11. **Content policy and headers.** The policies are `<meta>` tags. A meta policy cannot set `frame-ancestors` and
    some other directives; Moodle may add headers of its own. Is anything missing that matters in this setting? Is
    `style-src 'unsafe-inline'` in the frames acceptable?
12. **Moodle specifics** you can check without Mebis: the "new window" display (opener), the package served with
    `application/x-javascript`, a deep path, and the player's own frames. Anything in the manifest that a hostile
    platform administrator is not already able to do counts only as info.

## Part B: function ("abklopfen")

1. Run `npm test` and `verify-package --rebuild`; report counts and the ZIP hash. Where you can, run the browser tests
   in WebKit (`MNW_BROWSER=webkit`) and Firefox (`MNW_BROWSER=firefox`), and report every difference to Chromium.
2. Check the claims of [TEST_REPORT.md](TEST_REPORT.md) and the cases P01–P10, Z01–Z06, U01–U04, S01–S06 against the
   code and the tests: does each test check what its title says? Is anything required by the work order untested?
3. **Data loss** is the main functional risk: the work lives only in memory. Look for any path where a pupil's change
   is lost without a warning, or a download is marked as saved although it is incomplete or cannot be opened again
   (page switch while a dialog is open, picture insertion during a project change, finishing, a second tab, the
   page side's pending edits, undo across page switches, a project replaced during an import).
4. Check the fixes of `ffd5ee6` (`project-store.js` `sizeOf`/`zipBound`, `project-zip.js` `exportProjectZip`,
   `app.js` `exportProject`): is the bound really an upper bound for every project within the limits (also many
   small files and long names)?
5. Addresses (`paths.js`): decoding once, NFC, `../`, spaces, umlauts, fragments, case, folders; agreement between
   the notes, the page view and the editor.
6. SCORM flows against the SCORM 1.2 run-time specification and Moodle's behaviour (if you have a local Moodle):
   status values, `LMSFinish` once, `cmi.core.exit`, the `pagehide` path, a second start, the "new window" mode.
7. iPad/Safari: anything in the code that is known to behave differently in WebKit (file input in a dialog, download
   via an anchor and `blob:`, `contenteditable`, `beforeunload`, `pagehide`, `PageTransitionEvent`, CSS).
8. German texts for twelve-year-olds: clear, correct, consistent with [MEbis_Anleitung.de.md](MEbis_Anleitung.de.md).
9. Repository rules: publication check (`python scripts/check_publication.py`, with the private deny-list if you
   have it), no binaries outside `media/vendor/`, no personal name outside `markup-ninja/`, `markup-ninja/` and
   `html-school-editor/` unchanged, English docs.

## Answer

Write the result as a review on [PR #73](https://github.com/sscheidl/joomex/pull/73): one summary with the verdict
(ACCEPTED, ACCEPTED WITH FINDINGS, or CHANGES REQUESTED) and one comment per finding at its `file:line`. Do not push to
the branch; Claude Code corrects the findings in the PR, and the owner decides on merge and release. A finding that
you rate **critical** or **high** and that could be abused on a real platform goes **only** to the owner first, in
your answer to the owner (not as a comment on the public PR), with the steps to reproduce it locally. The repository
is public.
