# Markup Ninja for the browser (SCORM 1.2)

A narrow browser version of [Markup Ninja](../markup-ninja/) for pupils in year 7, delivered as **one SCORM 1.2
package** for Moodle-based learning platforms such as Mebis. Pupils start it from a course, without installing anything
and without a login of its own, on Windows, a Mac or an iPad. They edit a small website (HTML in the code or on the page,
pictures, one read-only CSS file) and keep their work by downloading the project as a ZIP file and opening that ZIP
file again next time.

Version **1.0.0**. Status: built and tested in Chromium against a strict mock LMS; not yet measured in a real Moodle,
in Mebis, in Safari or on an iPad. See [docs/TEST_REPORT.md](docs/TEST_REPORT.md).

The Windows application in [`../markup-ninja/`](../markup-ninja/) and the frozen single-file editor in
[`../html-school-editor/`](../html-school-editor/) are not changed by this folder, and nothing is loaded from the frozen
editor at build or run time.

## What the build produces

| File | What it is |
| --- | --- |
| `dist/markup-ninja-scorm-1.0.0.zip` | The SCORM 1.2 package: one SCO, `imsmanifest.xml` at the root of the ZIP, no folder around it, only relative addresses. It contains the practice project "Weltraum". Upload it unchanged as a SCORM package. |
| `dist/markup-ninja-beispielprojekt-1.0.0.zip` | A second, separate pupil project ("Schulgarten", with spaces and umlauts in its paths) to open with **Projekt öffnen …**. |
| `dist/SHA256SUMS` | SHA-256 of both ZIP files. |
| `dist/package/` | The unpacked SCORM package (what the tests and `verify-package` read). |

## Build and test

Requirements: Node.js 22 or later. No `npm install`: there are no npm dependencies. The ZIP library (fflate 0.8.3) is
committed under [`media/vendor/fflate/`](media/vendor/fflate/) and pinned with SHA-256 in
[`dependencies.json`](dependencies.json); the build refuses files that do not match. The pictures of both sample
projects are drawn by [`tools/make-images.mjs`](tools/make-images.mjs) during the build; the repository holds no
binary picture.

```bash
cd markup-ninja-web
node tools/build.mjs                       # writes dist/
node tools/verify-package.mjs --rebuild    # checks the packages, then builds again and compares the bytes
npm test                                   # build, verify, unit tests and browser tests
```

The browser tests need Playwright with Chromium (`require('playwright')`), as on the test machine of this repository.
`MNW_BROWSER=webkit` or `firefox` runs them in another Playwright browser where one is installed. They unpack the
**built** SCORM ZIP into a fresh temporary folder and serve it under a deep, Moodle-like address
(`https://lms.test/pluginfile.php/4711/mod_scorm/content/12/`) inside a player page with a strict **mock** SCORM 1.2
API ([`tests/browser/mock-lms.js`](tests/browser/mock-lms.js)). Every request that the harness does not answer is
refused and recorded.

## Folder layout

| Path | Content |
| --- | --- |
| `src/` | The app: `index.html`, the two page frames, `web.css`, and `js/` (its own modules plus `js/editor/`, the modules taken over from Markup Ninja) |
| `samples/weltraum/`, `samples/schulgarten/` | The text files of the two sample projects |
| `media/vendor/fflate/` | The pinned ZIP library |
| `tools/` | `build.mjs`, `make-images.mjs`, `verify-package.mjs` |
| `tests/unit/`, `tests/browser/`, `tests/fixtures/` | Tests; the fixtures (pages with scripts, internet addresses) are never shipped |
| `docs/` | [Plan and stage-0 inventory](docs/PLAN.md), [architecture](docs/ARCHITECTURE.md), [module origins](docs/MODULE_ORIGINS.md), [test report](docs/TEST_REPORT.md), [review request](docs/REVIEW_REQUEST.md), [Anleitung für Mebis (Deutsch)](docs/MEbis_Anleitung.de.md) |

## Licence

MIT. Most of the editor comes from Markup Ninja; its licence and copyright notice
([`../markup-ninja/LICENSE`](../markup-ninja/LICENSE)) apply to those files and to this folder, see
[LICENSE.md](LICENSE.md). The build copies that notice into the package as `LICENSE.txt` and shows it in the app's
help. Third-party code: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
