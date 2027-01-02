# School computer acceptance test (manual, Windows 11, without administrator rights)

Required before PDF Ninja is used with real personal data. Use **only the synthetic test files** (generate them with
`python tests/fixtures/make_fixtures.py <folder>` on a development PC, or take `fixtures` from the reports artifact
if present) – never real pupil documents for this test. Record each step as PASS / FAIL / NOT RUN with date,
computer (model, Windows build), account type and a note.

## Preparation

* EXE from the CI artifact `PDF-Ninja-0.1.0-alpha.1-win-x64-internal`; SHA-256 checked against `SHA256SUMS.txt`.
* Account: standard pupil or teacher account, **no** administrator rights, no installation rights.
* Network cable may stay connected; for step 9 disconnect it or disable Wi-Fi if allowed.

## Steps

| # | Step | Expected |
|---|---|---|
| 1 | Copy `PDF-Ninja.exe` into a folder on the network drive (e.g. the class folder), path with a space and an umlaut, e.g. `…\PDF Ninja Prüfung\` | copying works; only one file |
| 2 | Double-click the EXE on the network drive | window "PDF Ninja" opens within a few seconds; no message about missing DLLs, no UAC prompt |
| 3 | Start it again through the UNC path (Explorer address bar `\\server\share\…\PDF-Ninja.exe`) | starts as in step 2 |
| 4 | Copy it to a USB stick and start it there | starts |
| 5 | Make the EXE folder read-only (if the share allows: remove write permission) and start | starts; no file appears next to the EXE |
| 6 | Open `scan.pdf` from another folder of the network drive (File → Open) | three pages, numbered thumbnails, first page large |
| 7 | Drag page 3 above page 1; rotate page 2 right; Ctrl+Z, Ctrl+Y | order and rotation change and return correctly |
| 8 | Insert `scan-ocr.pdf` (File → Insert pages from PDF), delete one inserted page (Del, Enter) | pages inserted after the selection; delete asks with *Yes* preselected; the last page cannot be deleted |
| 9 | "Redact": drag a rectangle over `TEST_NAME_9A_XYZ` on page 1, a second over `TEST_GRADE_123`; move and resize one; Esc | white rectangles with frame; thumbnail shows them; status bar "2 redactions …" |
| 10 | Save as (Ctrl+Shift+S) → name `scan_redacted.pdf` in a folder on the network drive → Save | no information dialog; progress, then "Saved" in the status bar; the title shows the new file; `scan.pdf` is unchanged (date, size) |
| 11 | Open the result in the PDF viewer used at school | marked areas white; other pages look as before; text search finds nothing on page 1 |
| 12 | Rotate a page, Ctrl+S; then Save as → choose `scan-ocr.pdf` (inserted in step 8) | Ctrl+S writes over `scan_redacted.pdf` without a dialog; `scan-ocr.pdf` is refused: "Original is kept" |
| 13 | Save to a folder without write permission (or a full/removed USB stick) | error message; nothing written; work and rectangles still there |
| 14 | Open `broken.pdf`, `not-a-pdf.pdf`, a password-protected PDF (Cancel at the password prompt) | messages, no crash |
| 15 | Windows display scaling 100 %, 150 %, 200 % (if allowed for the account) | readable, thumbnails and rectangles at the right place |
| 16 | File → Close with unsaved changes; then change a page and close the window | Close: no question, empty window, nothing written; closing the window asks Save / Discard / Cancel |
| 17 | Check that nothing was written to the user profile: `%APPDATA%`, `%LOCALAPPDATA%` contain no "PDF Ninja" folder | nothing (Windows' own file-dialog history excepted) |
| 18 | Measure: start time (double-click to window), opening and saving `scan-60.pdf` with 5 masked pages | write down the times and the computer |

## Editing (1.4.0; the owner's own test at any Windows computer, steps E1 to E3 and E7 again at school)

Synthetic files: `edit-text.pdf`, `edit-objects.pdf`, `edit-layers.pdf`, `scan-ocr.pdf`; then own worksheets made with Word.

| # | Step | Expected |
|---|---|---|
| E1 | `edit-objects.pdf`, tool *Objects*: click the picture, drag it, drag one of its corners, arrow keys; Ctrl+Z several times | it follows the mouse, keeps its proportions, every step can be undone |
| E2 | `edit-text.pdf`, tool *Objects*: double-click "Name: fett und weiter", change a word, Return | the line shows the new word in the same font; the word "COLUMN" on the same height stays |
| E3 | Edit → Insert text (Ctrl+T): draw a rectangle on a free place, type two sentences, choose colour and size, *Insert* | the text is broken at the width of the rectangle; it can be dragged, changed by double-click and deleted |
| E4 | `edit-layers.pdf`: move the blue rectangle | no red or green rectangle appears |
| E5 | `scan-ocr.pdf`: insert a text on page 1, save, search for a word of the scan | the word is still found |
| E6 | Redact a part that was edited or inserted before, save | the result is white there; the text search finds nothing of it |
| E7 | Save, open the file in the viewer used at school and print the page | looks like in PDF Ninja, on paper too |
| E8 | A worksheet made with Word and exported as PDF: E1 to E3 and E7 | as above; note every place where the page looks different than before |

## Result

The school-computer test is passed when steps 1–17 are PASS (or justified NOT RUN, e.g. no USB port allowed).
If AppLocker, WDAC or SmartScreen block the EXE, do not try to bypass them – record the message and ask the IT
department for an approval or an approved test computer.

## Recorded results

| Date | Build | Reported by | Result |
|---|---|---|---|
| 2026-12-03 | 0.1.0-alpha.1 (CI run 47097568647) | owner, on a school computer | **PASS** as reported: start, opening files, working on PDF files, deleting pages, clearing documents and saving worked; display scaling 100 % and 120 %. Reported as a summary, not step by step; the steps not named there (e.g. UNC, USB, read-only folder, AppData check, timings) are not recorded individually. |

The owner approved the promotion of 1.0.0-rc.2 to 1.0.0 on 2026-12-04. A step-by-step retest of rc.2 or 1.0.0 on a school
computer is **NOT RECORDED** in this project (NOT MEASURED here).

The interface of later builds differs (English texts, branding, review fixes); a short repeat of steps 2, 6, 9–12
with the release build is recommended.
