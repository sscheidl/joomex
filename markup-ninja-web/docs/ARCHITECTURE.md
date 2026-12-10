# Architecture

Markup Ninja for the browser is a static web app made of ES modules. It has no server part and no build step that
transforms code: `tools/build.mjs` copies `src/`, adds generated data modules, and zips the result.

## Pieces

```
index.html ── js/boot.js (classic script: start check; shows on the page why the program did not start)
           ── js/app.js  (the interface; derived from markup-ninja/ui/js/main.js)
               ├─ js/editor/editor.js, palette.js, zoom.js, checks.js, breaks.js, insertplace.js, clipboard.js
               │  js/editor/shared/*.js        (copied from Markup Ninja, see MODULE_ORIGINS.md)
               ├─ js/editor/visual.js          (the page side; Markup Ninja's, with browser services instead of fixed hosts)
               ├─ js/project-store.js          (the project in memory: files, changes, blob addresses, export entries)
               ├─ js/project-zip.js            (ZIP import with limits while decompressing; ZIP export) ── vendor/fflate
               ├─ js/paths.js, css-check.js    (addresses relative to a page; CSS rules that load files)
               ├─ js/preview.js                (services for the page frames; read-only view; notes about addresses)
               ├─ js/browser-host.js           (file input, download)
               ├─ js/scorm12.js                (SCORM 1.2 adapter)
               └─ js/help.js, version.js, notices.js, sample-project.js (generated: version, licences, practice project)
edit-frame.html   the page side (editable projection)        sandbox="allow-same-origin", script-src 'none'
view-frame.html   the read-only view ("Ansehen", broken HTML) sandbox="allow-same-origin", script-src 'none'
```

## The project in memory

`createProjectStore` holds every file as bytes. Pages and the style sheet are decoded as UTF-8 (a BOM is remembered;
UTF-16 and invalid UTF-8 are refused with a reason). The open page is edited in the code pane; its text goes into the
store when the pupil opens another page, downloads, or finishes. A page whose text equals its original text exports
its **original bytes** (BOM and line ends included); a changed page keeps its line ends through
`editor/breaks.js` and its BOM.

Nothing is written to `localStorage`, `sessionStorage`, IndexedDB or cookies. The only way to keep work is the ZIP
download; the app says so in the task, in the help, in the state next to the file name ("nicht heruntergeladen"), and
asks before the project is replaced or the page is closed.

`revision` counts changes; **Projekt herunterladen** marks the revision that went into the ZIP as exported only after
the download was handed to the browser.

## Pictures and style sheet in the page frames

The Windows version serves project files from `https://projekt.example/…`. In the browser, `visual.js` receives
**services** (`app.js` → `createServices` in `preview.js`):

- `services.assetUrl(address, pagePath, kind)` resolves the address from the page (`paths.js`) and returns a `blob:`
  address of the project file, or a marker for a missing file.
- `services.projectOrigin` is `https://projekt.invalid`, a reserved name used only so that the browser can compute
  relative addresses (`<base>` in the frames). Nothing is requested from it: the frames' content policy allows pictures
  and styles from `data:` and `blob:` only.

The serializer of Markup Ninja writes `src` and `href` from the holder attributes (`data-se-file`, `data-se-href`),
never from the shown `blob:` address, so blob addresses never reach the code or the ZIP (test P09).

## Addresses

`resolveAddress(address, pagePath)` (`paths.js`) decodes each `%`-sequence once, normalises to NFC, resolves `./` and
`../` from the page's folder, and classifies: a project file, a place on the page (`#…`), the internet, e-mail, or a
problem (root-absolute `/…`, a disk path, a backslash, leaving the project). File names are compared exactly; a
difference only in case is named ("Im Projekt heißt die Datei …") and never corrected.

## ZIP import and export

`readProjectZip` (`project-zip.js`) uses fflate's streaming `Unzip`, so the limits hold while decompressing, also when
an archive declares wrong sizes: 50 files, ZIP ≤ 20 MiB, all files ≤ 30 MiB, a page or style sheet ≤ 1 MiB, a picture
≤ 5 MiB. It ignores `__MACOSX/`, `.DS_Store`, `Thumbs.db`, `desktop.ini` and `._*`; refuses any other file that is not
HTML, CSS, PNG, JPEG, GIF or WebP by name; checks picture signatures against their endings; refuses CSS that loads
files (by CSS syntax, `css-check.js`); refuses names that leave the project, absolute names, names that differ only in
case, and archives without an end record (a cut-off download). One folder around the whole project is accepted. Only
when every check passed does the app replace the project; otherwise the project before stays as it was.

`writeProjectZip` writes the files with relative `/` paths and no folder around them; pictures stored, text deflated.

## Pupil pages are inert

Both page frames are `sandbox="allow-same-origin"` without `allow-scripts` and carry the content policy
`default-src 'none'; script-src 'none'; style-src 'unsafe-inline' blob:; img-src data: blob:; …; form-action 'none'`.
WebKit (Safari) runs no event listener of the interface on a document in a frame sandboxed without scripts, so the
page side could not report typing and the view could not follow links. `frameListenersWork` (preview.js) checks this
with a test event when a frame has loaded; where no listener runs, the frame loses its `sandbox` attribute and loads
again. Pupil pages stay inert there through the two other layers: the frame's own `script-src 'none'` and the
admitted elements and attributes of `renderView` (tests W01, W02 simulate WebKit's behaviour in Chromium).
Markup Ninja's `renderView` admits only known elements and attributes: scripts, event handlers, frames, forms,
`<meta http-equiv>` and media are not rendered. Links never navigate: the app follows them itself. A link inside the
project opens that page in the editor; a picture opens in its own view; a link to the internet opens a question with
a copyable address and a button that opens a new tab (`noopener noreferrer`).

The app page itself has `script-src 'self'; connect-src 'none'`: it loads only its own files from the package and
makes no network requests.

## SCORM 1.2

`scorm12.js`:

1. `findApi` looks for `window.API` in the window and up to 12 parents, then in the opener and the top window's opener
   and their parents. Every window is visited once; a window of another origin is skipped (the error is caught).
2. `start()` calls `LMSInitialize("")` once. It reads `cmi.core.lesson_status`; only if that is empty or
   `not attempted` it sets `incomplete` and commits. A completed or passed attempt is never reset.
3. **Übung beenden** (visible only with an LMS): if changes are not downloaded, the app offers the download first; then
   it asks for confirmation, takes the open input, and calls `LMSSetValue("cmi.core.lesson_status", "completed")`,
   `LMSSetValue("cmi.core.exit", "")`, `LMSCommit("")` and, only if those succeeded, `LMSFinish("")` once. Editing is
   locked afterwards; downloading still works.
4. Leaving the page without finishing (`pagehide` that does not keep the page) is best effort: `cmi.core.exit =
   "suspend"`, commit, finish; never `completed`. Going to the background (`visibilitychange`, a page kept in the
   back-forward cache) ends nothing.
5. Results are compared as strings: only `"true"` is success. Errors are read with `LMSGetLastError`,
   `LMSGetErrorString` and `LMSGetDiagnostic` and shown to the pupil with the code.

No score, no time, no suspend data, no `lesson_location`, no pupil name or ID is read or written. Without an API the
app works and says "Ohne Verbindung zur Lernplattform".

## The package

`imsmanifest.xml` (SCORM 1.2, `imscp_rootv1p1p2` and `adlcp_rootv1p2` without schema locations, so no XSD files are
needed) has one organisation, one item and one SCO resource with `href="index.html"` and every file of the package.
All addresses in the package are relative; it runs under any deep path such as Moodle's
`/pluginfile.php/<context>/mod_scorm/content/<revision>/`. Moodle serves `.js` files with a JavaScript content type,
which ES modules need.

The build is reproducible: entries sorted, a fixed date for every entry. `verify-package.mjs --rebuild` builds twice
and compares the bytes.
