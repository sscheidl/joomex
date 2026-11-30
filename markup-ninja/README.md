# Markup Ninja: HTML School Editor for Windows

A small Windows program in which pupils of about 12–13 years learn HTML: the code in the middle and the page on the right, exactly as Microsoft Edge shows it, and they write in either. Pictures and links are found relative to the page, as in a browser, because the page is loaded from its real place in the pupil's project folder.

**State:** 1.0.0-beta.6 candidate on branch `refactor/markup-ninja-standalone` (2026-11-30, issue #40). Markup Ninja builds, tests and runs without the frozen single-file editor; it owns all its interface modules (see [docs/PROVENANCE.md](docs/PROVENANCE.md)). No change of behaviour from 1.0.0-beta.5. 1.0.0-beta.5 (2026-11-30): links stay in their line, existing links can be changed ("Link bearbeiten"), and "Ziel suchen …" in the link dialog chooses a file of the project as a relative link target. 1.0.0-beta.4 (2026-11-28) is the last release; the program file is `MarkupNinja.exe`. The editor opens with dark toolbars. The HTML file menu shows the file in Explorer or, after confirmation, moves it into the Windows Recycle Bin (where a drive has none, the file stays and the editor says why). The print command prints the current source text with the file name and page numbers. The school computer and network drive checks are still open. See [docs/STATUS.md](docs/STATUS.md) and [docs/BUILD.md](docs/BUILD.md).

| Document | Content |
| --- | --- |
| [docs/SPECIFICATION.md](docs/SPECIFICATION.md) | Purpose, decisions, scope of stage 1, open questions |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | C++ core, two WebView2 views, how relative addresses work |
| [docs/ACCEPTANCE.md](docs/ACCEPTANCE.md) | Acceptance criteria of stage 1 |
| [docs/STAGE2.md](docs/STAGE2.md) | Plan for stage 2: editing on the page side, "Code aufräumen"; E1 decided (two views stay), E2 to E5 open |
| [docs/BUILD.md](docs/BUILD.md) | Building on Windows |
| [docs/PROVENANCE.md](docs/PROVENANCE.md) | Origin, hashes and licence of the interface modules taken over from the frozen single-file editor |
| [docs/REVIEW_REQUEST.md](docs/REVIEW_REQUEST.md) | Review request for Codex: stage 1 code and the plan for stage 2 |

It replaces the single-file editor in the folder `html-school-editor/` of this repository. That editor is discontinued and frozen (owner, 2026-11-30). From 1.0.0-beta.6 Markup Ninja depends on nothing of it, see [AGENTS.md](AGENTS.md).

Licence: MIT, see [LICENSE](LICENSE).
