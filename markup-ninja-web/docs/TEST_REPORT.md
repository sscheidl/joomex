# Test report – Markup Ninja for the browser 1.0.0

Date of the measurements: 2026-12-10.

## The tested artefacts

| File | Size | SHA-256 |
| --- | --- | --- |
| `markup-ninja-scorm-1.0.0.zip` | 196 362 bytes | `789d6efcc543fbc7b125c9fee1644e4fa720f3ef452ecb83eb0a1a6b06639dda` |
| `markup-ninja-beispielprojekt-1.0.0.zip` | 6 531 bytes | `affee6123cc5ae5a62079746be22403411e9adce4c08b1c65184dd40d239267e` |

Both were built with `node tools/build.mjs`; two builds gave the same bytes (`verify-package.mjs --rebuild`), and a
build from a fresh clone of the commit gave the same SHA-256 values. The
browser tests unpack exactly this SCORM ZIP into a new temporary folder and run against the unpacked files, not against
`src/`.

## Environment

| What | Version |
| --- | --- |
| Operating system | Linux 6.18 (cloud container) |
| Node.js | 22.23.5 |
| Playwright | 1.63.0 |
| Browser | Chromium 158.0.8127.88, headless (Playwright's build) |
| LMS | **Mock LMS** (`tests/browser/mock-lms.js`): a strict SCORM 1.2 API object in a player page under `https://lms.test/mod/scorm/player.php`, package files under `https://lms.test/pluginfile.php/4711/mod_scorm/content/12/`, `.js` served as `application/x-javascript` with `nosniff`. It is **not** Moodle and **not** Mebis. |
| Network | None: the harness answers the requests of `lms.test` itself and refuses and records every other request. |

Command: `npm test` (= build, `verify-package`, unit tests, browser tests). Result: **55 of 55 tests passed** (17 unit, 38 browser),
`verify-package`: **619 of 619 checks passed** (621 with `--rebuild`). Run time about 40 s.

## Results by environment

Legend: **PASS** measured and passed, **FAIL** measured and failed, **NOT MEASURED** not run in that environment.
"Chromium + Mock LMS" is the only environment that was measured.

| ID | Case | Chromium + Mock LMS | Playwright-WebKit | macOS Safari | real iPad | real Moodle | real Mebis |
| --- | --- | --- | --- | --- | --- | --- | --- |
| P01 | Practice project opens: 4 pages, pictures, CSS; nothing from outside | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| P02 | Change, other page, back: change kept, nothing rewritten; undo/redo, line numbers, colours | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| P03 | New page and link back: navigation inside the project | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| P04 | Same picture from start page and from a page in a folder | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| P05 | Spaces, umlauts, `%20`: decoded once, right target | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| P06 | Link to a place on another page; link to a picture | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| P07 | Missing target, target in wrong case: named, not corrected | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| P08 | Two pictures of the same name: no silent replacement | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| P09 | Text next to a picture changed on the page side: original `src`, no `blob:` in code or ZIP | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| P10 | Broken HTML: code editable, read-only page, nothing lost | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| Z01 | Export, close, new start, import: whole project with latest changes | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| Z02 | Unchanged page with BOM/CRLF: original bytes; changed page keeps BOM and CRLF | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| Z03 | CSS and pictures byte for byte; CSS read-only | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| Z04 | Broken / unsupported / too large ZIP: reason given, project before unchanged | PASS (+ unit tests, including wrong declared sizes) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| Z05 | Change of project cancelled with unexported changes: input kept | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| Z06 | Two sessions in one browser: no shared changes, no browser storage | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| Z07 | A download the browser refuses or cancels: the project is not replaced without asking whether the ZIP was saved | PASS (`acceptDownloads: false`) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| U01 | Page scripts and event handlers (harmless markers): nothing runs | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| U02 | External picture, meta refresh, form: no request reaches the network, no navigation | PASS (see note 1) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| U03 | Links resolve from the pupil's page under a deep Moodle-like address | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| U04 | External link: question, copyable address, new tab only on a deliberate click; editor stays | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| S01 | New attempt: `LMSInitialize("")` once, `incomplete`, no `completed` | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| S02 | "Übung beenden": open input taken, download offered, `completed`, commit, one `LMSFinish`; locked afterwards | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| S03 | Already `completed` / `passed`: not reset | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| S04 | No API, or `"false"` from `LMSInitialize` / `LMSSetValue`: no crash, no false success, export works | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| S05 | Commit fails: no completion reported, no `LMSFinish`, another try possible | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| S06 | Background (visibility, blur, back-forward cache), finishing twice, leaving without finishing | PASS | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| S06 | API two frames up, behind a frame of another origin, in the opener; top window of another origin | PASS (+ unit test) | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED | NOT MEASURED |
| D01 | iPad: tapping, touch selection, on-screen keyboard | partial: Chromium with Playwright's iPad (gen 7) **emulation** (size, touch, user agent): layout without sideways scrolling, every header button ≥ 40 px and on screen, Code/Seite switch, project list, typing, links by tap – PASS | NOT MEASURED | NOT MEASURED | **NOT MEASURED** | — | — |
| D02 | iPad: download the ZIP, import it again through Files | partial: download and re-import in the same emulation – PASS; Safari's download and the Files app are not emulated | NOT MEASURED | NOT MEASURED | **NOT MEASURED** | — | — |
| L01 | Final ZIP started in real Moodle or Mebis | — | — | — | — | NOT MEASURED | **partial PASS, reported by the owner** on 2026-12-10 with package `6fd519e1…`: in Mebis (Edge 158 on Windows, display "new window"; also Firefox on Windows) the program starts, the practice project with pictures and CSS opens, the task dialog shows and the state reads "Lernplattform verbunden" (screenshot of the owner). Before, packages up to `bd4f06b2…` did not start (finding 7). Editing, download, "Übung beenden" and the iPad: not yet reported |
| L02 | Completion as pupil, status in the LMS report | — | — | — | — | **NOT MEASURED** | **NOT MEASURED** |

Firefox: **NOT MEASURED** (not installed on the test machine). `MNW_BROWSER=webkit npm test` or
`MNW_BROWSER=firefox npm test` runs the same tests where Playwright has that browser.

### Package checks (`tools/verify-package.mjs`) – PASS

`imsmanifest.xml` at the root of the ZIP and well-formed; SCORM 1.2 schema, version and namespaces; exactly one SCO
starting at `index.html`; the manifest's file list equal to the ZIP entries; no folder entries and no folder around the
package; only HTML, CSS, JS, SVG, XML and TXT files (and the fflate licence); every text file UTF-8 without BOM; every
module import relative and present in the package; no absolute or root-absolute address loaded by a page; a closed
content security policy in all three pages; both frames sandboxed without scripts; no `app.example`/`projekt.example`,
browser storage, file-system access, service worker, network call, WebView2 bridge or `eval`; the fflate files equal to
`dependencies.json`; licence texts present; the practice project and the sample project pass the app's own import
check, have at least 4 pages, a page in a folder, at least 2 pictures in `bilder/`, one CSS file, no broken internal
address and no script, handler, frame, form or refresh; `SHA256SUMS` matches; two builds give the same bytes.

A negative test (a changed ZIP with an `.exe`, a broken manifest, an internet picture, a frame with scripts,
`localStorage` and `fetch`) gave 8 findings and exit code 1, as expected.

### Publication check

- `python scripts/check_publication.py` (generic checks; the private deny-list is not available in this environment):
  596 files, **0 findings**, after one finding was fixed (an example path in a unit test).
- `--zip` on the two ZIP files: the check maps an archive to the `package_files()` of a project's `scripts/build.py`
  whose entries must be byte-identical to committed files. The SCORM package contains generated files (manifest,
  version, licence texts, the practice project), so this mode does not apply to it. Instead, the generic patterns of
  the check were run over every text entry of both ZIP files: 0 findings. The run with the deny-list is open for the
  owner.

### Unchanged folders

`git diff --stat 926bfc438bf9abbfd430ae249cdf2f269da65c50 -- markup-ninja html-school-editor` is empty.

## Findings during testing (fixed, then the affected tests repeated)

1. After opening a ZIP, the message "Projekt geöffnet: …" was immediately replaced by "Geöffnet: index.html"
   (`app.js`, `loadProject` → `requestOpen`). Fixed: the message is shown once the page is open (P05, Z01).
2. On a touch screen the theme button (30 × 30 px) and the colour menu arrow (16 px wide) were too small to tap
   (`web.css`). Fixed: at least 40 × 40 px with `pointer: coarse` (iPad emulation).
3. Below 1400 px width the hint "Ohne Verbindung zur Lernplattform" was hidden (`web.css`). Fixed: only a working
   connection is left unsaid on narrow screens (S04).
4. A ZIP file cut off at the end could be accepted if its local entries were complete (`project-zip.js`). Fixed: the
   end record of the archive must be there and name the same number of entries (unit test Z04, browser test Z04).

Found by the automated review of pull request #73 and confirmed in the code:

5. A picture added by the pupil counted as 4 bytes towards the 30 MiB project limit (`project-store.js`, `totalBytes`
   used the text branch for every changed file). Fixed: only pages are counted as text.
6. Pictures that were each allowed could make the downloaded ZIP larger than 20 MiB (pictures are stored, not
   deflated), and that download could not be opened again, although the project was shown as "heruntergeladen".
   Fixed twice: **Bild einfügen** refuses a picture that would push an upper bound of the ZIP size over 20 MiB, and
   **Projekt herunterladen** checks the created ZIP with the import rules; a ZIP that could not be opened again is
   still downloaded, but the project stays "nicht heruntergeladen" and the pupil is told why (new unit test
   "P08/Z04: added pictures count with their real size …").

## Notes

1. U02: Chromium announces the style loads of a pupil page (`@import` and `url()` in a `<style>` element or a `style`
   attribute) as requests and then blocks them by the frame's content security policy (failure reason `csp`). None
   reached the network: the harness's network handler saw no request to `extern.test`. CSS **files** with such rules
   are refused already at import. Whether Safari behaves the same is NOT MEASURED.
2. The browser's question before closing a page with changes that are not downloaded (`beforeunload`) is not
   guaranteed by browsers, especially on iPad Safari; it is not relied on. The app's own state "nicht heruntergeladen"
   and the question before replacing the project are tested (Z05).
3. Leaving the package without finishing sends `cmi.core.exit = "suspend"`, a commit and `LMSFinish` (best effort on
   `pagehide`); the status stays `incomplete` (S06). How Moodle or Mebis show such an attempt is NOT MEASURED.

7. **Start in Mebis (L01): failed until `bd4f06b2…`; cause found and fixed; starts with `6fd519e1…` (Edge, Firefox).** The owner's screenshot (Safari on an iPad, current iPadOS
   by its look, package `bcb8e0c1…`) shows only the static page: the module script `js/app.js` did not run or
   stopped before its start section. In the mock LMS (Chromium, `.js` as `application/x-javascript` with `nosniff`)
   the same package starts. Suspected: the way Mebis delivers the `.js` files (content type, a redirect to another
   host, a header policy); not measured. Since then: a start check `js/boot.js` (a classic script, START01–START04)
   shows on the page what the browser reported when the program does not start, so the cause can be read on a
   tablet without a developer console. Also made robust: constructable style sheets (Safari 16.4+) are optional,
   `crypto.randomUUID` (Safari 15.4+) has a fallback; both simulated in Chromium (START04), not measured in Safari.
   **Cause, found with the start check** (owner, Firefox 161 on Windows, package `bd4f06b2…`): of all program files
   only `vendor/fflate/browser.js` did not load (and `js/project-zip.js`, which imports it). Moodle's documented web
   server rules refuse every address containing `/vendor/` (also `/fixtures/`, `readme`, `.lock` …), also inside
   `pluginfile.php`; Mebis evidently follows them. The library is now packaged as `lib/fflate/`. `verify-package`
   refuses any package path that matches those rules (`tools/moodle-rules.mjs`), and the test harness answers such
   addresses with 404, as Mebis does. With the fixed package `6fd519e1…` the program starts in Mebis (owner, Edge 158 and Firefox on Windows, 2026-12-10, see L01);
   Safari on the iPad is not yet reported.
8. **Findings of the Codex review (2026-12-10), fixed:**
   - WebKit runs no listener of the interface in a frame sandboxed without scripts: page-side edits did not reach
     the code (input could be lost unnoticed), view links did nothing. Found by Codex in Playwright-WebKit. Fixed by
     `frameListenersWork` (see ARCHITECTURE.md, "Pupil pages are inert"). Tests W01/W02 SIMULATE the behaviour in
     Chromium; in WebKit and Safari the fix is NOT MEASURED.
   - A status that could not be read from the LMS was treated as a new attempt and set to `incomplete`, which could
     reset a completed attempt. Now nothing is written then (unit test S03).
   - Typed text and new pages could grow the project beyond the size limits, so its download could not be opened
     again. `setPage` and `addPage` now keep both limits, as pictures do (unit test Z04).
   - A page title typed but not confirmed did not count as a change for the question before leaving (P11).

9. **Findings of the Codex review, round 2 (2026-12-10, at `3907848`, ZIP `6fd519e1…`), fixed.** Codex measured
   52/52 in Chromium and 37/37 browser tests in **Playwright-WebKit 26.5** (with HTTP(S)-only routing): in WebKit
   both page frames reloaded without the sandbox, page-side typing reached the code, view links worked, and the
   U01/U02 fixtures stayed inert. Firefox could not run in Codex's sandbox (NOT MEASURED there). Fixed:
   - SCORM: when `LMSGetValue` threw and `LMSGetLastError` threw or answered `0`, `start()` still wrote
     `incomplete`. A status now counts as read only without an exception, with error code `0` and a SCORM 1.2 value;
     anything else writes nothing (unit test S03, also a value such as `false`).
   - Project paths and new picture names refuse or replace bidirectional formatting controls (U+202A–202E,
     U+2066–2069, U+200E/200F, U+061C); letters of right-to-left scripts stay allowed (unit tests).
   - `tools/moodle-rules.mjs` also has Moodle's dotfile rule and the Apache rules `/install.xml`, `/moodle_readme`,
     `UPGRADING-CURRENT.md` (unit test; no package path matches).
   - The test harness intercepts only HTTP(S), so the app's `blob:` pictures and style sheets load in WebKit too.
   - Guide: only "In neuem Fenster" on Windows is checked in Mebis; the current window and the iPad are not.
   Codex's suggestion to keep a sandbox in WebKit (a small editor bridge in an opaque-origin frame with a narrow
   message protocol) is a larger change and is left for the owner to decide; see the PR.

## Gaps, concretely

- **Real Moodle / Mebis (L01, L02): NOT MEASURED** by the implementer. The owner reported that the package uploads to
  Mebis, but the program did not start on an iPad in Safari (2026-12-10, finding 7); L01 and L02 are open. No test instance was available; no server was set up for this
  step, as the work order says. The teacher's acceptance test is in [MEbis_Anleitung.de.md](MEbis_Anleitung.de.md),
  part 3. Open questions there: Mebis's display settings (height of the player), the exact name of the completion
  condition, and the report after "Übung beenden".
- **Safari (macOS, iPadOS) and a real iPad (D01, D02): NOT MEASURED.** Chromium's iPad emulation does not show Safari's
  download prompt, the Files app, the on-screen keyboard or WebKit's handling of `contenteditable` and of ES modules
  served as `application/x-javascript`. Playwright-WebKit was not installed.
- **Firefox: NOT MEASURED.**
