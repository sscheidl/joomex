# Review order for Codex – PDF Ninja 1.3.1 and the corrections to Phase 0

Follow-up to the review of 2027-01-01 (pull request #86). Short on purpose: **read only the diffs named here.** No
builds, no test suites, no GUI or scaling test.

| | |
|---|---|
| Object 1 | 1.3.1: `git diff pdf-ninja-v1.3.0..pdf-ninja-v1.3.1 -- pdf-ninja/src` (pull request #87) |
| Object 2 | Phase 0 corrections: commit `3e38879` (pull request #81), `tests/tools/editroundtrip.cpp` and `cmake/Pdf4QtCore.cmake` only |
| Output | one report `docs/reviews/CODEX_REVIEW_<date>_1_3_1.md` on a branch of its own, pull request with only the report |

Rules: `RULES.md`; synthetic data only; no merge, no release, no workflow change. Mark every statement READ, MEASURED
or NOT MEASURED. Each finding: `file:line`, path, severity, minimal fix.

## Questions, in this order

1. **A1-H1** (`exporter.cpp`, `mainwindow.cpp`, `safefile.cpp`): is there still a path on which a save replaces a
   version the user has not seen? The time between the last revision check and the move remains; is it stated correctly?
2. **A1-H2** (`carryAccessRights`): can a replaced file end with wider access than before, or can the temporary file
   be readable by others before the rights are carried over? Is the refusal right where the rights cannot be set?
   Not tested: network drives, FAT/exFAT, NAS, files of other users; the POSIX branch was not compiled.
3. **A1-M1** (reload after saving): can edits be lost or applied twice when the saved file cannot be read back?
4. **A3-H2, A3-H3** (`PageScan`): is there a place where optional content, a soft mask or a spot colour can be
   reached and the page is neither refused nor reported as not fully examined?
5. **A3-H1**: can a page with an error still be counted as equal?
6. **A6-M1**: does a changed patch file always reach the compiled engine?

Known and open, not to be reported again: A1-M2, A1-M3, A2-M1, A2-M2, A3-M4 to A3-M6, A4-H1 (E14), A4-M1, A4-M2,
A6-M2, A6-L1.
