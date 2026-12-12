# Advanced OCR – handover for the owner's acceptance test (PDF Ninja 1.2.0-rc.2)

**Use 1.2.0-rc.2** (section "Artifact of record – rc.2" at the end). It corrects two security defects that also
affect 1.1.0 and rc.1 (`ADVANCED_OCR_CORRECTIVE_ACTIONS.md`); the rc.1 sections below stay for comparison.

**Internal test build, not released.** Branch `claude/great-shannon-bi2ylm` (the session's assigned development
branch; the assignment named `feature/pdf-ninja-advanced-ocr`), draft pull request #77, baseline `5afcd25`
(PDF Ninja 1.1.0). Not merged, no GitHub release.

## Get the executable

1. GitHub → pull request #77 → *Checks* → **PDF Ninja (Windows)** → the newest green run of the final commit (see
   the table at the end) → *Artifacts*:
   * `PDF-Ninja-1.2.0-rc.2-win-x64-internal` (rc.1: `…-rc.1-…`) – ZIP with `PDF-Ninja.exe`
   * `PDF-Ninja-1.2.0-rc.2-win-x64-reports` – `SHA256SUMS.txt`, `build-manifest.json`, test reports, licences
   * `PDF-Ninja-1.2.0-rc.2-corresponding-source` – has to accompany the EXE whenever it is passed on (LGPL-3.0)
2. Compare the SHA-256 of `PDF-Ninja.exe` with `SHA256SUMS.txt` and with the table at the end
   (`Get-FileHash -Algorithm SHA256 PDF-Ninja.exe`). Artifacts expire 14 days after the run; a new run of the same
   commit can be started with *Re-run jobs*.
3. Copy the EXE anywhere and start it. No installation, no Python, no GPU, no network.

## Acceptance test with the chemistry examination

1. Open the original scan **or** the searchable PDF that PDF Ninja 1.1.0 made from it.
2. *File → Save as searchable PDF …* → choose **Science & Technology**.
3. If the file is the 1.1.0 output: tick **Recognize again pages that PDF Ninja already made searchable**. Without
   it those six pages keep their 1.1.0 text layer (the status bar says how many pages kept it).
4. *Continue …*, choose a new file name, wait (about twice as long as Standard; the progress bar counts pages).
5. Open the new file in an ordinary viewer (Acrobat Reader, a browser), search and copy, for example `H₂O`,
   `SO₄²⁻`, `→`, `Ca²⁺`, `mol/L`; compare with the page images and with the 1.1.0 file.
6. Optional: the same with **Standard** to see the difference.

What to look at first: page 4 (reaction equations) and page 6 (concentrations, charges, equations), then the
mineral-water table on page 2.

Expected behaviour and limits (measured on synthetic pages, `ADVANCED_OCR_BENCHMARK.md`):

* Subscripts, superscripts and charges become Unicode (`H₂SO₄`, `Fe³⁺`, `10⁻²`); most are read correctly, but not
  all: whole formulas and especially whole equations are often off by one character. Check what you copy.
* Prose is read almost as by Standard (the science reading is used only where it contains formula characters and the
  standard reading is unsure there; occasional single Greek letters in words remain, e.g. "Erklδre").
* rc.2 is more cautious than rc.1: it no longer takes science readings of drawings and specks, and therefore also
  misses some single subscripts and charges that rc.1 got right; whole formulas are found about as often.
* Nothing is corrected chemically: a wrong formula on paper stays wrong.
* Structural formulas, fractions and other two-dimensional mathematics, handwriting and labels inside diagrams are
  not reliable; very large print with raised charges can be missed by the page layout analysis, and unusual
  (pixel) fonts can produce stray symbols in the science profile.
* Search: a viewer finds `H₂O` only when you type `H₂O`; typing `H2O` does not find it (different characters).

## Milestones

| Milestone | Status | Evidence | Remaining |
|---|---|---|---|
| M0 Baseline | PASS | `5afcd25`, CI artifact of 1.1.0 verified (Tesseract 5.5.4, Leptonica 1.87.0, Qt 6.11.3, 47,064,576 B); Linux build 4/4 ctest, 38/38 export tests; alphabets inspected (`ADVANCED_OCR_DESIGN.md`) | baseline Windows build not repeated locally (no Windows PC); CI artifact used |
| M1 Benchmark | PASS | `tools/science-ocr-playground`; 62 held-out test pages, 1474 scientific units, three extractors | real examination NOT MEASURED |
| M2 Tesseract options | HOLD | best/upscaling/PSM: no science character at all (alphabet) | no High Accuracy profile; baseline forwarding to the writer not implemented (no measured defect: 0 reading-order errors) |
| M3 Science model | PASS (gates), desired targets not met | +15.9 pp exact formulas, −36 % scientific CER, +0.19 pp prose CER, 0/52 unauthorized corrections (`ADVANCED_OCR_BENCHMARK.md`) | whole-formula accuracy 21 %, equations 4 % |
| M4 Formula OCR | SKIPPED | not needed for one-dimensional chemistry notation; no runtime added | NOT MEASURED |
| M5 Integration | PASS | profile dialog, combined engine, replacing earlier layers (O07, GUI test, smoke test) | – |
| M6 Regression/security | PASS | Linux 4/4 + 40/40; Windows CI green; generic publication check 0 findings | private deny-list not run; school hardware not tested |
| M7 Windows executable | PASS | CI run 48820539770, see below | owner's practical test |

## Artifact of record

| Item | Value |
|---|---|
| Application version | 1.2.0-rc.1 (internal test build – not released) |
| Branch / pull request | `claude/great-shannon-bi2ylm` / #77 (draft) |
| Code commit | `8d51e87` (CI builds the merge `09f0d65` = `5afcd25` + `8d51e87`); later commits change only documentation and development tools, not the EXE |
| Build | GitHub Actions run 48820539770, `windows-2022`, MSVC, Release, triplet `x64-windows-static-release` |
| Executable | artifact `PDF-Ninja-1.2.0-rc.1-win-x64-internal` → `PDF-Ninja.exe` |
| SHA-256 | `71c4a0ce32b615a9f9f352ac810852cecd43ce0701f06775f4d5f2d2802c033b` |
| Size | 52,516,864 bytes (1.1.0: 47,064,576) |
| Science model | `ocr-models/sci.traineddata`, 5,410,826 bytes, SHA-256 `9d58df108a3e838d38b4…` (full value in `ocr-models.json`) |
| Corresponding source | artifact `PDF-Ninja-1.2.0-rc.1-corresponding-source`, SHA-256 `f2b443d86957ecf9a68718ec3399345e0efbe1307bc2e6277029f906789535a9` |
| Windows tested | GitHub runner image `windows-2022` only |

Each later CI run of this branch builds its own EXE with its own hash (MSVC builds are not bit-identical); use the
values above for the acceptance test, or the `SHA256SUMS.txt` of the run you downloaded.

## Artifact of record – rc.2

| Item | Value |
|---|---|
| Application version | 1.2.0-rc.2 (internal test build – not released) |
| Branch / pull request | `claude/great-shannon-bi2ylm` / #77 (draft) |
| Code commit | `8b221ae` (CI builds the merge `8b39d63` = `5afcd25` + `8b221ae`); later commits change only documentation |
| Build | GitHub Actions run 48867768322, `windows-2022`, MSVC, Release, triplet `x64-windows-static-release` |
| Checks of that run | build, QtTest (core 27, gui, gui-hidpi), 42/42 export and anonymization tests (O01–O09), packaging checks without failure, smoke test with a standard and a science save (2 layers replaced) |
| Executable | artifact `PDF-Ninja-1.2.0-rc.2-win-x64-internal` → `PDF-Ninja.exe` |
| SHA-256 | `7651b991988fd97cf67144ebe0af9fcdc4c872e1e4647a187eb398b287944066` |
| Size | 52,529,664 bytes |
| Science model | unchanged: `ocr-models/sci.traineddata`, SHA-256 `9d58df108a3e838d38b4…` |
| Corresponding source | artifact `PDF-Ninja-1.2.0-rc.2-corresponding-source`, SHA-256 `cfcd2d8d18a397180b7a135437fd9ee65af7975e53fb0ff47c4b51c190600409` |
| rc.1 for comparison | run 48820539770, SHA-256 `71c4a0ce…c033b` (artifacts expire 14 days after their run) |
| Windows tested | GitHub runner image `windows-2022` only |

What to compare first in the acceptance test: Standard and Science on the same file; numbers in tables and
calculations (Science reads table numbers slightly less often exactly: 94.5 % instead of 96.9 % on the synthetic test
set); copied formulas; a search for `H2O` (finds Standard's text, not Science's `H₂O`).
