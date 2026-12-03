# Independent review order for Codex – PDF Ninja 0.1.0-alpha.1

**Object:** the exact commit of branch `feature/pdf-ninja-alpha1` named in the pull request (and in
`build-manifest.json` of the Windows run). Review only that commit. Do not use Claude's test results as evidence;
reproduce or test yourself. Do not merge, do not push to the branch, do not change anything outside `pdf-ninja/` and
the workflow file; write findings into the pull request (or a review file on a separate branch).

Repository rules apply (`RULES.md`): only synthetic data, `MEASURED` / `NOT MEASURED` with date and environment,
`file:line` for every finding.

## 1. Build, dependencies, licenses

* Reproduce the Windows x64 build: either the workflow **PDF Ninja (Windows)** (Actions → Run workflow / re-run) or
  `pwsh scripts/build-windows.ps1` on a Windows development PC (`docs/BUILD_WINDOWS.md`).
* Check that the configure step fails for another PDF4QT commit (`CMakeLists.txt`), that vcpkg baseline, triplet and
  Actions are pinned, and that the workflow has only `contents: read`.
* Check the single executable: `dumpbin /dependents` and `/imports` (also delay-load), static CRT (no `vcruntime*`,
  `msvcp*`, `ucrtbase` imports), statically imported Qt plugins (`qwindows`, style, image formats, SVG). Start it from a
  folder containing only the EXE, from a read-only folder, from a UNC path and with another working directory;
  list the loaded modules (e.g. Process Explorer, or `--smoke-test` → `smoke.json` → `modules`). Report any module
  outside `%WINDIR%`.
* Compare `THIRD_PARTY_NOTICES.md`, `docs/LICENSES.md` and the `licenses/` folder of the run with what is really
  linked (`vcpkg list` in the manifest). Is anything missing (e.g. Qt's bundled third-party code, md4c, brotli)?
  Is the LGPL analysis correct and complete for static linking?

## 2. Anonymization and export (blocking area)

Read `src/core/exporter.cpp`, `src/core/rasterpage.cpp`, `src/core/pagegeometry.cpp`, `src/core/safefile.cpp`.

* **Coordinates:** masks in user space; CropBox ∩ MediaBox; `/Rotate` + user rotation; `/UserUnit`; negative origins;
  outward pixel rounding; band rendering (a mask across a band boundary); the view mapping (`src/app/pageview.cpp`)
  and the export mapping must be identical.
* **Rendering:** is anything drawn after the masks? Can annotations, transparency groups, soft masks, blend modes,
  optional content or rendering errors cause content to appear outside the engine's clip or to be missing? Is the
  white really opaque in the encoded image (alpha, gray detection, predictor)?
* **Objects:** create your own synthetic PDFs (do not reuse `tests/fixtures`) with: link and GoTo actions to the
  masked page; named destinations; outline items; form fields whose widgets are on several pages (also with the
  field value on the masked page); `/IRT` and `/Popup` chains across pages; structure tree with `/Pg` references;
  `/PieceInfo`, `/Thumb`, `/B` beads, article threads; optional content (`/OCProperties`) referencing XObjects of the
  masked page; inherited resources from the page tree; shared form XObjects and images; the same image data in two
  objects; incremental updates and object streams; XMP on pages and images; `/AF` associated files on pages and
  annotations. After export, check with an independent parser (qpdf, MuPDF, pikepdf, pdf.js) that no object, stream or
  string that belongs only to a masked page is left, and that unchanged pages are byte-identical in their content
  streams and images.
* **Leak check:** can it be fooled (e.g. content that differs only in the raw encoding, strings < 4 bytes, streams
  < 32 bytes, metadata in dictionaries rather than streams)? Is the analysis of shared resources sufficient?
* **Writing:** temporary file, flush, re-open, `MoveFileExW` flags, behaviour on a network share when the connection
  drops, a locked target, a full disk, a target equal to a loaded source (also with different spelling, 8.3 names,
  junctions, UNC vs. mapped drive letter). Is the original ever at risk?

Any way to get original pixels, text, or objects of a masked area into the output is **Critical**.

## 3. Interface, model, threading

* `src/core/documentmodel.cpp`: move/rotate/delete/duplicate/insert with undo/redo; stable identities; masks follow
  pages; the last page cannot be deleted.
* `src/app/thumbnails.cpp`: drag-and-drop (drop position, several pages, auto scroll), selection kept by identity,
  Delete asks; `src/app/pageview.cpp`: create/move/resize/delete masks, tiny clicks ignored, Esc order, High-DPI.
* `src/app/renderservice.cpp`: lifetime of contexts and jobs when a document is closed while rendering; cache limit;
  races between `setSources`, `clear` and finished jobs.
* Damaged, encrypted, password-protected and very large PDFs; cancel during export; closing the window during export.
* Test the interface on Windows if possible (real mouse); state clearly what was simulated (offscreen QtTest).

## 4. Report

For each finding: severity **Critical / High / Medium / Low**, reproduction (synthetic file or steps), `file:line`,
impact, minimal fix proposal. Anonymization errors are blocking. Mark what you could not test (e.g. "no Windows host:
Windows/school tests NOT RUN"). Do not merge.

## 5. If only a browser/cloud Codex is available

Do the source review and the Linux tests (`docs/BUILD_WINDOWS.md`, section C); use the Windows CI as the native build
path; mark all Windows and school-computer checks as NOT RUN.
