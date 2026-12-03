# PDF Ninja 0.1.0-alpha.2 review

**MEASURED** on 2026-12-03, Windows 26H2 x64, build 26300.10075, Professional. All MEASURED entries below use this date and Windows host. Environment commands were `Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'`, `[Environment]::OSVersion.Version` and `python -c "import sys, fitz; print(sys.version); print(fitz.VersionBind)"`. The independent PDF inspection used Python 3.12.10, PyMuPDF 1.26.7 and MuPDF 1.26.12. GUI commands below refer to actions against the verified Windows executable.

## 1. PR #44 publication gate

**MEASURED** — PASS. `git fetch origin`, followed by `git checkout -b feature/pdf-ninja-branding-assets 1c3fb67` in an isolated local clone and `git rev-parse HEAD`, selected `1c3fb67f8736a93a844261afd56cb7370204aef5`. With the locally available repository-wide private list outside the checkout, `python scripts/check_publication.py --denylist <private-list>` exited 0 and printed `checked 504 files; deny-list terms: 41; findings: 0`. The file path and individual terms are omitted.

## 2. PR #45 findings at `764bc9c`

**MEASURED** — `git show -s --format=%s 764bc9c`, `git show 764bc9c:<path>` and `git diff 764bc9c 1c3fb67 -- pdf-ninja` identify the PR #45 merge and the subsequent alpha.2 branding commit. Source line numbers in this section refer to `764bc9c`. Windows runtime observations refer to `1c3fb67` from CI run `47112969500`. Compared against `pdf-ninja/docs/reviews/RESPONSE_2026-12-03.md`.

| Finding | Result |
| --- | --- |
| **A1-C1 — Shared content, inherited XObjects and retained-page leak exclusions** | **MEASURED** — Fixed for the original fixtures. `pdf-ninja/src/core/exporter.cpp:254–294,456–515` identifies shared self-painting page content by object ID or decoded hash and blocks it before opening the save dialog. `exporter.cpp:725–851,934–944` prunes unused XObject names on retained pages and recurses into invoked forms. `exporter.cpp:1028–1089,1485–1494` builds the exclusions from result pages and runs the check on the reopened file. The result still has the coverage gaps below. GUI shared-content refusal and inherited-image export independently verified in section 3b. |
| **A1-C2 — Differently encoded image copies** | **MEASURED** — Fixed for the original uncompressed/Flate fixture. `exporter.cpp:102–104,311–335,491–501,970–989` hashes both raw and decoded streams for sharing and verification, with size thresholds. The unused copy is pruned and the independent inspection passed. **NOT MEASURED** — Equality across semantically equivalent images with different decoded representations. The code compares bytes and continues to omit streams under 32 bytes and strings under four bytes from the general fingerprint check. |
| **A1-C3 — Original after Save As** | **MEASURED** — Fixed for the requested sequence. `pdf-ninja/src/app/mainwindow.cpp:367–439,509–529,537–546,596–606` records opened/inserted originals independently of the reloaded document. `exporter.cpp:1406–1432,1495–1500` checks protected paths first and limits the exception to the application's output. GUI test confirmed refusal on the second Save As with the same original SHA-256. **NOT MEASURED** — Renamed originals, alternate aliases, SMB, and a second save targeting a removed inserted source. The registry stores paths and resolves file identity at check time. |
| **A1-H1 — Overwrite and target identity** | **MEASURED** — Partially closed. `mainwindow.cpp:495–511` checks the final suffixed filename. `exporter.cpp:1495–1500` rechecks protected paths, and `pdf-ninja/src/core/safefile.cpp:115–139` uses no-replace semantics when overwrite permission is false. In Windows GUI, a name entered without `.pdf` caused the native dialog to ask before replacing the suffixed file. `mainwindow.cpp:539–542` still derives overwrite permission from a later existence test. The confirmed target's identity is not captured or rechecked, and the final protected-path test occurs once before a Windows move that can retry. **NOT MEASURED** — Concurrent appearance or replacement of a target, path retargeting or alias races. |
| **A1-H2 — Rendering errors** | **MEASURED** — Fixed for the supplied case. `pdf-ninja/src/core/pdfengine.cpp:177–188,208–229` propagates error, unsupported and unimplemented diagnostics. `exporter.cpp:1164–1180` rejects a masked page with a render error. The CI EXE refused the generated `render-error.pdf` on Flate decompression and left no output. |
| **A1-M1 — Late cancellation** | **MEASURED** — The fix adds checks after writing, before reopening and before the move (`exporter.cpp:1441–1507`). GUI cancellation during a scan export passed. The cancel control remains visible during the move stage, and `safefile.cpp:125–139,246–271` performs move retries with no further cancellation checks. **NOT MEASURED** — Cancellation at the verification boundary or during a final move retry. |
| **A3-M1 — Dependency inventory** | **MEASURED** — Closed for this run. `pdf-ninja/scripts/ci-package.ps1:117–143,144–172` builds the install-root argument, checks the native exit status, parses JSON and validates expected packages and license paths. `Get-Content -Raw build-manifest.json \| ConvertFrom-Json` and `Get-ChildItem -Recurse -Filter 'vcpkg-*.txt'` confirmed 26 dependency records for `x64-windows-static-release`, 26 matching license files, and `checks.failures=[]`. **NOT MEASURED** — Static relinking with modified Qt. |

### Residual anonymization coverage

- **MEASURED (source)** — An invoked XObject is kept based on its name in a `Do` operation. The pruning logic does not model the CropBox, clipping or visibility. Shared images and forms generate confirmations, and both reviewed GUI revisions set `acceptSharedResources = true`. The result-page exclusion uses resources reachable from that page, so a retained resource can be excluded even if invisible. See `pdf-ninja/src/core/exporter.cpp:144–193,254–269,479–521,742–815,1043–1082` and `pdf-ninja/src/app/mainwindow.cpp:534–541`. **NOT MEASURED** — Whether a particular clipped or hidden shared graphical object survives export.
- **MEASURED (source)** — Recursive pruning covers the XObject dictionaries of the retained page and invoked forms. It leaves dictionaries unchanged when the relevant parsing fails or the depth exceeds 16. The same visibility-independent exclusions apply to data still reachable from a result page. Inline images are skipped by searching for `ID` and `EI` substrings, and page content arrays are inspected stream by stream. The parser does not validate resource use by interpreting the complete concatenated page content. See `exporter.cpp:167–185,196–228,725–851,1047–1054`. **NOT MEASURED** — Render fidelity and leak coverage for inline-image delimiter edge cases, cross-stream operands, deep form trees, and independently scoped resources such as patterns and annotation appearances.
- **MEASURED (source)** — The hard block compares complete painting-stream hashes or identical references. It does not compare the drawing operations that produce the same content in distinct streams. The final check also compares complete stream hashes and PDF string objects. See `exporter.cpp:242–249,271–293,456–476,970–1023,1065–1082`. **NOT MEASURED** — Equivalent but byte-different painting content and the wider PDF object matrix listed in the prior review.

## 3a. CI executable, portable start and branding

**MEASURED** — GitHub Actions artifact listing for run `47112969500` and `Get-FileHash -Algorithm SHA256` verified both archive hashes. `Expand-Archive`, `Get-ChildItem -Force` and `Get-FileHash` found a 37,038,592-byte executable with SHA-256 `fe78e91f4d2c4f00b5a3b6b1f04909b217ce78aeee8a9a92c5eaa0b12f4a1131`. The reports manifest identifies commit `1c3fb67f8736a93a844261afd56cb7370204aef5` and version `0.1.0-alpha.2`.

| Artifact | Verified SHA-256 |
| --- | --- |
| `15726676204`, `PDF-Ninja-0.1.0-alpha.2-win-x64-internal` | `ad1bda97e10004a12ddb40877c2049c1d382017ef5d3f7cc0ce37ef4d9304a08` |
| `15726466172`, `PDF-Ninja-0.1.0-alpha.2-win-x64-reports` | `8052d8cf94cc58f6e66dc00e658c9c21cf81d1da9ef2194e2c0dfe30ddcd475b` |

**MEASURED** — `Start-Process -FilePath <exe-only>/PDF-Ninja.exe -WorkingDirectory <exe-only>` launched the app with only the EXE in the folder. Explorer showed the branded file icon. The main window showed its branded icon and `PDF Ninja` title. The toolbar showed the icon and the two-color wordmark. Help → About PDF Ninja showed `0.1.0-alpha.2` and the hero image. Clicking **Licenses …** opened the embedded material.

**MEASURED** — Version mismatch in the license notices. The dialog's “Third-party notices” still identifies PDF Ninja as `0.1.0-alpha.1`, matching `pdf-ninja/THIRD_PARTY_NOTICES.md:3` at `1c3fb67`.

**NOT MEASURED** — Icon on the Windows taskbar. The Explorer and main-window captures verify their own icon surfaces.

## 3b. Synthetic exports and independent inspection

**MEASURED** — Generated inputs with `python pdf-ninja/tests/review/pdf_ninja_review_synthetic.py --output review-work` and `python pdf-ninja/tests/fixtures/make_fixtures.py fixtures-work`, with both output paths resolved to a local temporary test directory. Opened each review input in the CI EXE, drew masks with the mouse, and used **Save as**. Then ran `python pdf-ninja/tests/review/pdf_ninja_review_synthetic.py --output review-work --inspect-existing`.

| Input | Result |
| --- | --- |
| `shared-content.pdf` | **MEASURED** — **Cannot save** before the file dialog. The warning identified the retained page with shared potentially hidden content. `Test-Path` confirmed no output. The inspector reports an absent file as unmeasured by design. |
| `inherited-image.pdf` | **MEASURED** — Export passed the original-pixel and retained-page render checks. |
| `different-encoding.pdf` | **MEASURED** — Export passed the original-pixel and retained-page render checks. |
| `geometry.pdf` | **MEASURED** — Four masked pages exported. The inspector confirmed rotations 0/90/180/270, white mask pixels, retained nonwhite content and the expected raster structure. |
| `render-error.pdf` | **MEASURED** — Additional supplied fixture. **Saving failed** reported a Flate decompression error and incomplete rendering. `Test-Path` confirmed no output. |

**MEASURED** — `--inspect-existing` exited 0 with `Checked existing outputs: 3 failures: []`. The first in-progress inherited-image GUI session disappeared before its save dialog could be observed. `Get-WinEvent` found no matching recent Application events 1000/1001. The freshly started verified EXE completed the retry. **NOT MEASURED** — Cause of the session disappearance.

## 3c. Windows save workflows

| Workflow | Result |
| --- | --- |
| Second **Save as** to original | **MEASURED** — After saving `inherited-image-out.pdf`, used **Save as** again and selected `inherited-image`. After the native overwrite confirmation, PDF Ninja showed **Original is kept**. `Get-FileHash -Algorithm SHA256` before and after returned `ae0b97c23f8e475374ed3d4a632db3025cb6f942e9b98f62cde3b3b083b6d05f` for the synthetic original. |
| Filename without `.pdf` | **MEASURED** — Entered `inherited-image` with no extension and clicked **Save**. The Windows dialog asked whether to replace the existing `inherited-image.pdf`. This exercised the native extension handling. **NOT MEASURED** — The application fallback dialog for an extensionless path returned by the native chooser. |
| Cancel while exporting `scan-60.pdf` | **MEASURED** — Drew masks on three pages, used **Save as**, and clicked **Cancel** while the progress dialog was active. Status reported that saving was cancelled. Edits remained in memory, and `Test-Path` returned false for `scan-60_redacted.pdf`. |
| Close main window while exporting | **MEASURED** — Started a second export of the same 60-page scan and clicked the main-window **X** with progress visible. The window stayed open and reported a successful save of `scan-60-close-out.pdf`. PyMuPDF reopened the 441,109-byte result and rendered page 3. Page count was 60. |
| Another process holds target open | **MEASURED** — A second PowerShell process used `[IO.File]::Open` with `FileAccess.Read` and `FileShare.Read` on a disposable synthetic target. After the overwrite confirmation the app reported that the target was locked or read-only. The target SHA-256 before and after was `364eb68401f67a6f1efd5bdd6622a7073597c2f31260cb691baf476dd54b92d3`. `Get-ChildItem -Force` showed only the target in its directory after failure. |

## 3d. Mouse and Windows scaling

- **MEASURED** — Mouse drag in the page view created a mask. Dragging its interior moved it and dragging a corner changed its size. Toolbar **Undo** and **Redo** removed and restored a mask. The edited different-encoding case still passed the output inspection.
- **MEASURED** — Thumbnail context menu: **Rotate pages right** rotated the selected page, **Delete pages …** reduced the document from four pages to three, and **Insert pages from PDF …** inserted two pages. A thumbnail drag followed by a click at the drop point moved the two inserted pages to positions 1 and 2. One earlier drag remained in preview until Escape. The page-operation changes were exercised in memory on synthetic files.
- **NOT MEASURED** — Display at 100%, 150% and 200% Windows scaling. The user excluded scaling checks and stopped Windows Computer Use. No scaling level was changed during this review.

## Local delivery

**MEASURED** — The follow-up is a separate Markdown report beside the existing alpha.1 review. The requested filename in the message was cut off after `CODEX_REVIE`. The identifying suffix `_ALPHA2` preserves the earlier report. A second `python scripts/check_publication.py --denylist <private-list>` included this report and returned `checked 505 files; deny-list terms: 41; findings: 0`. `git status --short --branch --untracked-files=all` listed the report as the only local change. The generated inputs, exports and downloaded artifacts were kept in temporary test directories. No commit, push or merge was performed.

