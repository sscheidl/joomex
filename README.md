# joomex

Independently written Joomla extensions: modules, plugins, templates.

**[Markup Ninja 1.0.3 — Windows release and downloads](https://github.com/sscheidl/joomex/releases/tag/markup-ninja-v1.0.3)**

| Folder | Content | Status |
| --- | --- | --- |
| [`pdf-book/`](pdf-book/) | `mod_pdfbook`: PDF flipbook module for Joomla 6, built on PDF.js 6.5.438 | **1.1.1**, stable ([release](https://github.com/sscheidl/joomex/releases/tag/pdf-book-v1.1.1)); running on a live Joomla 6 site |
| [`research/legacy-flipbook/`](research/legacy-flipbook/) | Sanitized behaviour analysis of a legacy commercial flipbook module that `mod_pdfbook` replaces | Findings, no original material |
| [`html-school-editor/`](html-school-editor/) | Offline single-file HTML learning editor for classroom use (stand-alone, not a Joomla extension), with its task brief and acceptance contract | Beta 1.0.0-beta.3 for an accompanied classroom trial ([release](https://github.com/sscheidl/joomex/releases/tag/html-school-editor-v1.0.0-beta.3)); not a final release |
| [`markup-ninja/`](markup-ninja/) | **Markup Ninja**, the successor of the single-file editor for Windows: native C++ program with the WebView2 engine; pages and pictures load from their real place in the pupil's project folder | **1.0.3**, stable ([release](https://github.com/sscheidl/joomex/releases/tag/markup-ninja-v1.0.3)); pupils edit the code or the page directly; built and measured on Windows; school computers and network drives not yet measured |
| [`markup-ninja-web/`](markup-ninja-web/) | **Markup Ninja for the browser**: a narrow version of Markup Ninja for year 7 as one SCORM 1.2 package for Moodle/Mebis (Windows, Mac, iPad); projects are opened and saved as ZIP files | 1.0.0 in review; tested in Chromium against a mock LMS; real Moodle, Mebis, Safari and iPad not yet measured |
| [`pdf-ninja/`](pdf-ninja/) | **PDF Ninja**, a portable Windows tool to arrange and redact scanned PDFs and make them searchable with offline OCR | [**PDF Ninja 1.3.0 — GitHub release**](https://github.com/sscheidl/joomex/releases/tag/pdf-ninja-v1.3.0) |

Binding rules for this repository, including the publication check: [RULES.md](RULES.md).

## Licences

Each extension folder carries its own licence file, and that licence applies to the extension. `pdf-book/` is GPL-3.0-or-later (bundled PDF.js: Apache-2.0). `html-school-editor/` is MIT and has no bundled third-party code. `markup-ninja/` is MIT; `markup-ninja-web/` is under the same MIT licence and notice (bundled fflate: MIT). `pdf-ninja/` is MIT; its Windows executable links Qt statically under the LGPL-3.0 (see `pdf-ninja/docs/LICENSES.md`). The repository-wide [LICENSE](LICENSE) applies to files not covered by a folder licence.

## Releases

Installable packages are published as [GitHub releases](https://github.com/sscheidl/joomex/releases) with their SHA-256. Alpha and beta packages are pre-releases and must only be installed on test installations. The PDF Ninja release carries its EXE together with the corresponding source, the licence texts and the SHA-256 values.
