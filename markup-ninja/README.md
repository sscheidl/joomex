# Markup Ninja: HTML School Editor for Windows

A small Windows program in which pupils of about 12–13 years learn HTML: the code in the middle and the page on the right, exactly as Microsoft Edge shows it, and they write in either. Pictures and links are found relative to the page, as in a browser, because the page is loaded from its real place in the pupil's project folder.

**State:** 1.0.0-beta.8 candidate (2026-12-04): pictures, links, tables and line breaks inserted without a chosen place go to the end of the `<body>`, never in front of `<html>`. It builds on 1.0.0-beta.7, with visual editing of misplaced pictures and links and clipboard support in the page view. [1.0.0-beta.5](https://github.com/sscheidl/joomex/releases/tag/markup-ninja-v1.0.0-beta.5) is the latest Markup Ninja pre-release. The program file is `MarkupNinja.exe`. The editor opens with dark toolbars. The HTML file menu shows the file in Explorer or, after confirmation, moves it into the Windows Recycle Bin (where a drive has none, the file stays and the editor says why). The print command prints the current source text with the file name and page numbers. The school computer and network drive checks are still open. See [docs/STATUS.md](docs/STATUS.md) and [docs/BUILD.md](docs/BUILD.md).

| Document | Content |
| --- | --- |
| [docs/SPECIFICATION.md](docs/SPECIFICATION.md) | Purpose, decisions, scope of stage 1, open questions |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | C++ core, two WebView2 views, how relative addresses work |
| [docs/ACCEPTANCE.md](docs/ACCEPTANCE.md) | Acceptance criteria of stage 1 |
| [docs/STAGE2.md](docs/STAGE2.md) | Plan for stage 2: editing on the page side, "Code aufräumen"; E1 decided (two views stay), E2 to E5 open |
| [docs/BUILD.md](docs/BUILD.md) | Building on Windows |
| [docs/REVIEW_REQUEST.md](docs/REVIEW_REQUEST.md) | Review request for Codex: stage 1 code and the plan for stage 2 |

It replaces the frozen single-file editor for Windows. Markup Ninja owns and serves its copies of the shared modules. See [module origins](docs/MODULE_ORIGINS.md) and [AGENTS.md](AGENTS.md).

Licence: MIT, see [LICENSE](LICENSE).
