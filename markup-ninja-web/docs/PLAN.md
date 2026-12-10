# Plan and stage-0 inventory

Markup Ninja for the browser, version 1.0.0. This document records the scope, the inventory of the Windows
application's host calls taken at the start (stage 0), and what became of each Windows feature.

## Base

- Base commit: `926bfc438bf9abbfd430ae249cdf2f269da65c50` (`main`, merge of pull request #72).
- Source of every copied file: `markup-ninja/ui/` at that commit (last change of that folder:
  `5745e046c1a0376c174e9ff83be5fc339fbd79c7`). See [MODULE_ORIGINS.md](MODULE_ORIGINS.md).
- `markup-ninja/` and `html-school-editor/` are unchanged against the base; the pull request shows
  `git diff --stat 926bfc4 -- markup-ninja html-school-editor` as empty.

## Scope (version 1.0.0)

In: one SCORM 1.2 package with one SCO for year 7; the familiar Markup Ninja screen (project list, HTML code with line
numbers, syntax colours and undo, the page that can be edited, the divider); on narrow screens code and page one at a
time; projects with at least 4 linked pages, folders, PNG/JPEG/GIF/WebP pictures and one read-only CSS file; addresses
resolved from each page; the practice project "Weltraum" without a file dialog; ZIP import and export; pictures into
`bilder/` without silent replacement; notes about addresses that lead nowhere, without correction; read-only view for
broken HTML; minimal SCORM 1.2 (start, and the completion the pupil confirms).

Out (by decision of the work order): directory picker, service worker, local server, extension, cloud, PWA; browser
storage of pupil work; reading pupil names or IDs; correction or solution help; renaming, moving or deleting files;
encodings other than UTF-8; SVG and other picture types; CSS that loads files (`@import`, `url()`, fonts); scripts in
pupil pages; anything loaded from the internet into pupil pages; score, time and suspend data; a native Apple app.

## Stage 0: host calls of the Windows application

The Windows interface (`markup-ninja/ui/js/main.js`) talks to the C++ core through `window.chrome.webview`
(`main.js:26-27`, messages at `main.js:1142`). The page frame reaches project files through the fixed hosts
`https://app.example` and `https://projekt.example` (`visual.js:13-14`, `clipboard.js:6`).

| Windows host call or host | Direction | Browser version | How |
| --- | --- | --- | --- |
| `ready`, `init`, `status`, `error` | both | **replaced** | No host; the app starts itself and writes its own status line. |
| `openProject` → `project` | UI → core | **replaced** | ZIP import (**Projekt öffnen …**) and the bundled practice project. |
| `projectChanged`, `projectClosed` (folder watcher) | core → UI | **omitted** | The project lives in memory only; nothing changes behind the pupil's back. |
| `openFile`, `openDialog`, `newPage` requests | UI → core | **replaced** | The in-memory project store (`project-store.js`); **Neue Seite** adds a page in a chosen folder. |
| `save`, `saveAs`, `saved`, `saveFailed`, `saveCancelled`, `conflict` | both | **replaced** | A page is taken into the project on page switch, download and finish; the whole project is saved by **Projekt herunterladen** (ZIP). No per-page file dialogs. |
| `deletePage`, `deletedPage`, `revealPage` | both | **omitted** | No file management in version 1. |
| `viewInBrowser` | UI → core | **replaced** | **Ansehen**: a read-only view of the page in which links inside the project work. |
| `preview` | UI → core | **replaced** | Pictures and the style sheet come as `blob:` addresses from the project store. |
| `pickPicture`, `copyPicture`, `pictureOutside` | both | **replaced** | The browser's file input; the picture is copied into `bilder/` of the project, never replacing a different picture. |
| `pickLinkTarget`, `linkTarget`, `linkTargetOutside`, `link` | both | **replaced** | The link dialog lists the files of the project and writes the relative address. |
| `missing`, `whenSettled`, `dialogDone` | core → UI | **replaced** | Notes about addresses are computed in the browser (`preview.js`). |
| `editViewFailed` | core → UI | **replaced** | A page the projection cannot show is shown read-only; the code stays editable. |
| `rescue`, `rescued`, `rescueFailed` | both | **omitted** | Rescue files need storage, which is not allowed for pupil work. Instead: the state "nicht heruntergeladen", the question before leaving the project, and the browser's question before closing. |
| `unsaved`, `closeRequest`, `closeOk` | both | **replaced** | `beforeunload` question while changes are not downloaded (no guarantee; browsers may skip it). |
| `printCode` | UI → core | **kept** | `window.print()` with the print style sheet of the code. |
| `zoom`, `shortcut` | both | **kept** | Handled in the page (Ctrl/Cmd with + − 0, Ctrl+S = download, Ctrl+F, F1, F3). |
| `https://app.example` (frame address) | — | **replaced** | `edit-frame.html` and `view-frame.html` inside the package, loaded relatively. |
| `https://projekt.example` (project origin) | — | **replaced** | Browser services passed to `visual.js` (`services.assetUrl`, `services.projectOrigin`). The conceptual origin `https://projekt.invalid` (RFC 2606) is used only for computing addresses; nothing is requested from it. |
| "Code aufräumen" | — | **not present** | The current Markup Ninja interface has no such command (`markup-ninja/ui/index.html`); nothing to disable. |

## Stages

| Stage | Content | State |
| --- | --- | --- |
| 0 | Inventory (above), scope | done |
| 1–2 | Browser app: project store, browser host, page frames, editor modules | done |
| 3 | ZIP import/export with fflate, limits while decompressing | done |
| 4 | SCORM 1.2 adapter, manifest, mock LMS | done |
| 5 | Unit and browser tests against the built package | done in Chromium |
| 6 | Build, package check, guide | done; real Moodle, Mebis, Safari and iPad **NOT MEASURED** |
| 7 | Documentation, publication check, pull request | see the pull request |

## Later, not in this version

A native Apple shell (WKWebView) could take over `src/` with another `browser-host.js`; the modules do not depend on
SCORM or on the browser host. Not started, as the work order says.
