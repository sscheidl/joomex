# Markup Ninja: HTML School Editor for Windows

A small Windows program in which pupils of about 12–13 years learn HTML: the code in the middle and the page on the right, exactly as Microsoft Edge shows it, and they write in either. Pictures and links are found relative to the page, as in a browser, because the page is loaded from its real place in the pupil's project folder.

**[Markup Ninja 1.0.3 — Windows release and downloads](https://github.com/sscheidl/joomex/releases/tag/markup-ninja-v1.0.3)**

Released 2026-12-10. The release page contains the portable Windows x64 program `MarkupNinja.exe` and its checksums. 1.0.1 corrects Enter in the page view: no `&nbsp;` at the end of new paragraphs, written `&nbsp;` kept, and no blocks moved into a new paragraph. 1.0.2 keeps new links, pictures and line breaks of the page view where they are valid HTML (not directly in a list or table row, no link around a button), and inserts nothing where the page would not show it. 1.0.3 leaves a list with Enter twice without stray spaces or an indented closing tag, never puts a list directly into a list, and counts a typed title as unsaved at a Windows logoff.

Since Beta 8, the picture command in the code checks whether a placement fits, including table rows, character references and selections across tag boundaries. The page view supports editing misplaced pictures and links and moving complete objects through the clipboard. The editor opens with dark toolbars. The HTML file menu shows the file in Explorer or, after confirmation, moves it into the Windows Recycle Bin (where a drive has none, the file stays and the editor says why). The print command prints the current source text with the file name and page numbers. See [docs/STATUS.md](docs/STATUS.md) for the release checks and open findings and [docs/BUILD.md](docs/BUILD.md) for build instructions.

| Document | Content |
| --- | --- |
| [docs/SPECIFICATION.md](docs/SPECIFICATION.md) | Purpose, decisions, scope of stage 1, open questions |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | C++ core, two WebView2 views, how relative addresses work |
| [docs/ACCEPTANCE.md](docs/ACCEPTANCE.md) | Acceptance criteria of stage 1 |
| [docs/STAGE2.md](docs/STAGE2.md) | Plan for stage 2: editing on the page side, "Code aufräumen"; E1 decided (two views stay), E2 to E5 open |
| [docs/BACKLOG.md](docs/BACKLOG.md) | Ideas and findings after 1.0.2: "Code aufräumen" (not started), the findings of 2026-12-10 (B-1, B-2, B-4 and B-5 corrected in 1.0.3) |
| [docs/BUILD.md](docs/BUILD.md) | Building on Windows |
| [docs/REVIEW_REQUEST.md](docs/REVIEW_REQUEST.md) | Review request for Codex: stage 1 code and the plan for stage 2 |

It replaces the frozen single-file editor for Windows. Markup Ninja owns and serves its copies of the shared modules. See [module origins](docs/MODULE_ORIGINS.md) and [AGENTS.md](AGENTS.md).

Licence: MIT, see [LICENSE](LICENSE).
