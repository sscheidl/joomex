# Codex review of PDF Ninja OCR since 1.0.0-rc.2

**Date** 2026-12-04. **Reviewed commit** `267f7aa7e21fc18f3f1828f14f4056e45a0a5257`.
**Range** `e340be5..267f7aa`. **Windows CI** run `47400938891`, job `145278869705`.

## Release decision

**Keep 1.0.0 as the published release.** This review found five Medium findings and two Low findings. No Critical or
High finding was confirmed. The independently tested GUI export removed the covered synthetic marker from the
rendered page and the extracted text. The main release blockers are the scope of post-write OCR verification, silent
omission of scan content at the page-selection threshold, and the notice and rebuild documentation gaps at this commit.
The follow-up `3a3c560` passed Windows CI and addresses the notice inventory in the packaged reports. The other
findings were not resolved by that notice change.

## Findings

### M1 — The redacted OCR check does not bind the persisted layer to the recognized words — Medium

- **Where** `pdf-ninja/src/core/exporter.cpp:1653`, `:1687`, `:1739`, `:1775` and
  `pdf-ninja/src/core/ocrlayer.cpp:178`. The pinned PDF4QT writer reads the layer data at
  `Pdf4QtLibCore/sources/pdfocrtextlayerwriter.cpp:1178`.
- **Evidence (MEASURED, source inspection and ordinary synthetic export)** The normal redacted export stores the
  recognized words twice, in page content and in a `/PieceInfo` JSON stream. On reopen, `verifyOcrLayer` compares the
  page contents and resources and their referenced objects with the writer's in-memory result. This comparison does
  not cover the page's `/PieceInfo`. The ownership check validates the layer's data against its stored hash and
  schema. The independent character check sorts normalized non-space characters and tests their inclusion. It does
  not validate word order, completeness or word geometry against the recognizer, or compare the private data's words
  against the recognizer. These are source-level verification gaps. No marker recovery was observed through normal export.
- **Impact** A discrepancy introduced by the layer writer can pass checks intended to detect independent mistakes in
  the written layer. The character check proves a weaker invariant than the report's release objective requires.
- **Fix proposal** Derive an expected sequence of words and normalized quads directly from the recognition result.
  Compare the reopened content text in order and compare the reopened private payload to that expected sequence.
  Define the permitted normalization and spacing explicitly. Keep the existing raster and resource checks.

### M2 — A searchable PDF can silently omit the body of a scan — Medium

- **Where** `pdf-ninja/src/core/pdfengine.cpp:243`, `:251`, `pdf-ninja/src/core/ocrlayer.cpp:84`,
  `pdf-ninja/src/app/mainwindow.cpp:703`.
- **Reproduction (MEASURED)** Generate `ocr-mixed-input.pdf` with the fixture script below. Use File → Save as
  searchable PDF and compare pages 3–5 with `pdfimages -list` and `pdftotext -layout`. Each page contains the same
  image body. Its born-digital header has 39, 40 or 41 characters, respectively. All three render the body, while
  only page 3 acquires the searchable body text. The save status is an aggregate count and does not identify skipped
  scans or the reason for the skip. The observed cutoff agrees with the documented threshold.
- **Impact** A scan with a longer digital header can be returned as part of a successful searchable export while its
  visible body remains unsearchable. The user must inspect the document page by page to identify the omission.
- **Fix proposal** Report skipped image-bearing pages and the reason. Allow a user-initiated retry of mixed pages
  with existing text, using the existing collision filtering.

### M3 — OCR dependency notices omit four installed components — Medium (L1 at `267f7aa`)

- **Where** `pdf-ninja/THIRD_PARTY_NOTICES.md:9`, `:30` and `pdf-ninja/scripts/ci-package.ps1:133`.
- **Reproduction (MEASURED)** Compare the shipped manifest and notice table. The manifest lists giflib 6.1.3,
  libwebp 1.6.0, LibTIFF 4.7.2 and liblzma 5.8.4. The reports artifact contains individual copyright/license files
  for all four. The consolidated notice table omits them. Independent PE import inspection lists dynamic imports;
  it does not enumerate static libraries. An independent final link map was unavailable.
- **Impact** The published component inventory is incomplete under the repository's attribution rule. This is a
  release documentation finding. The individual license texts are present in the inspected package.
- **Fix proposal** Add versions, sources and licenses to the notice table and check the table against the manifest.
  The source diff for `3a3c560` adds the four rows and an installed-port guard with exclusions for build tools,
  header registries, system OpenGL and libspng. The guard checks text presence against the installed-port inventory.
  Windows CI run `47403254445` passed, its manifest names `3a3c560af0cb0bd13506899031c97746ab5be372` with no failed
  checks, and its packaged notice table contains all four entries. Link-map verification of the exclusions was not performed.

### M4 — The corresponding-source archive advertises a self-contained rebuild — Medium

- **Where** `pdf-ninja/scripts/make-source-archive.ps1:88`, `pdf-ninja/licenses/SOURCE.txt:8`,
  `pdf-ninja/cmake/OcrModels.cmake:4`, `:10` and `:21`.
- **Reproduction (MEASURED)** List the verified CI source ZIP. It contains the narrowed PDF4QT tree, both Qt source
  tarballs and the Qt ports/patches. It has no `.traineddata`, Tesseract or Leptonica source, or their vcpkg port
  files. The archive's top-level `SOURCE.txt` says it contains everything needed to rebuild. The exact model inputs
  come from external pinned URLs unless the build is preseeded.
- **Impact** A recipient cannot rebuild using only the archive. Network access or an independently prepared package
  and model cache is an operational prerequisite. The completeness claim in the archive overstates the deliverable.
- **Fix proposal** Correct both source notices, document how to obtain and verify each missing input, and verify
  relinking from the documented procedure. `3a3c560` clarifies the notice distributed with the executable.
  The top-level archive notice is generated by the unchanged source-archive script.

### M5 — Stale own-layer metadata suppresses subsequent recognition — Medium

- **Where** `pdf-ninja/src/core/pdfengine.cpp:250`, `pdf-ninja/src/core/ocrlayer.cpp:84` and
  pinned PDF4QT `Pdf4QtLibCore/sources/pdfocrpagepreparer.cpp:505–522`.
- **Evidence (MEASURED, source and local test tool)** The application treats `hasOwnOCRLayer` as sufficient to skip the page.
  The upstream analyzer sets that flag whenever layer metadata is present, including when it reports a page
  fingerprint mismatch or changed layer content. Export the one-page fixture with OCR, then use Pillow to draw
  `MEADOW FLOWERS` on a white 500-point square PDF and use pypdf `merge_page` to place it over the original page.
  Re-export the edited copy with OCR. The analyzer returned `ownOcrLayer=true`, `searchable=false`, and the export
  added zero layers. Poppler still extracted `ORCHARD HARVEST` and could not extract the new visible words.
- **Impact** An ordinary edit can change the visible page while leaving an old layer entry. A subsequent searchable
  export may skip that page and retain stale or incomplete search text.
- **Fix proposal** Skip only a validated own layer that still matches the page. Route mismatched layers through an
  explicit stale-layer policy and test a document whose visible content changed after OCR.

### L2 — The packaged-EXE smoke test stops before searchable export — Low

- **Where** `pdf-ninja/src/app/main.cpp:64–133`, `pdf-ninja/scripts/ci-package.ps1:56–90`,
  `pdf-ninja/tests/gui/tst_gui.cpp:252–301`.
- **Evidence (MEASURED)** The smoke command opens and renders a PDF. The GUI suite exercises document editing and
  redaction, while the OCR export cases run via the test tool. The independent GUI export with the packaged build
  exercised the missing route successfully on the tested fixture.
- **Fix proposal** Drive one synthetic searchable export from the real GUI in the isolated packaged-binary check.
  Verify a recognized unmasked phrase and its absence before the export.

### L3 — Recognition discards Tesseract's paragraph and block boundaries — Low

- **Where** `pdf-ninja/src/core/ocrengine.cpp:91–108`, `pdf-ninja/src/core/ocrlayer.cpp:38–58`.
- **Evidence (MEASURED, source inspection and one simple export)** Tesseract contributes word boxes and line starts.
  PDF Ninja creates one block per page. The decoded `/PieceInfo` stream on the redacted test page contains one
  block and two lines. Complex two-column reading order and screen-reader behavior were not measured.
- **Fix proposal** Preserve Tesseract block boundaries and add a column-and-caption copy/order regression test.

## Evidence

### Scope and environment

- **MEASURED** `git log --oneline e340be5..<commit>` found six commits covering the 1.0.0 promotion, publication
  checker work and two OCR commits. `git diff --stat e340be5 <commit>` found 36 changed files. No product code
  changes are included on the review branch.
- **MEASURED** Windows NT 10.0.26300, 12 logical processors. Independent checks used Python 3.12.10, pypdf 6.9.2,
  Pillow 12.3.0, pefile 2024.8.26 and Poppler 26.09.0. CI manifest reports MSVC 19.44.35230, CMake 3.31.6,
  Qt 6.11.3, Tesseract 5.5.4, Leptonica 1.87.0 and PDF4QT `ad154731d1a92c4c0c626ec813b7fa8d69d09e7c`.
  Commands below use scratch paths, and all PDFs are synthetic.
- **MEASURED** GitHub Actions reported success of the Windows build, QtTest, export/anonymization checks and
  packaging checks. The reports artifact includes the results for O01–O03. These are CI observations.
  Timings and transactional checks labelled local test tool below used the existing local build from around the
  reviewed commit, whose exact executable provenance was not independently reconstructed.

### A1 — Redaction, written output and original file

- **MEASURED (source)** In `exporter.cpp:1414–1578`, the masked page is rasterized before assembling and sanitizing
  the document. The assembled redacted page is checked and cleaned before `addOcrLayers` receives it. It is rendered
  again from the export document. The raster branch removes source page annotations and resources. Ordinary
  unredacted pages are rendered from the assembled document with permitted appearances. The writer adds OCR and
  updates the conformance declaration. The temporary file is reopened for structural and leak checks before the
  destination is replaced (`exporter.cpp:1945–1994`).
- **MEASURED (CI EXE GUI)** Launch the identified CI EXE alone from a folder with spaces and a non-ASCII character.
  Open the mixed fixture and draw a redaction with margins around `MASKBOUNDARY` on page 1. Export through
  File → Save as searchable PDF. `pdftotext -f 1 -l 1 -layout <redacted-export> -` and pypdf extracted the two
  unmasked lines and omitted the covered marker. The selected raster region went from black-and-white extrema
  `(0, 255)` to `(254, 255)` using `pdftoppm -f 1 -l 1 -scale-to 500 -gray`. The source SHA-256 stayed the same.
- **MEASURED (independent parser)** pypdf inspected the written page. It has image `/Im0`, one glyphless font, no
  annotations, and the streams `q`, raster draw, `Q` and invisible OCR. The layer used `3 Tr` and `TJ`. The attached
  JSON recorded the recognized words and quads and reported `hasReviewData: false`. All 34 decoded streams in that
  tested output were inspected for the covered marker in ordinary text and UTF-16. The normal output had no match.
- **MEASURED (local test tool)** Searchable export to another path spelling of the source was refused, with the
  original SHA-256 unchanged. A synthetic existing target held open with a file handle was refused after recognition.
  Its bytes stayed identical and the final scratch-directory listing showed no additional file.
- **MEASURED (CI EXE GUI)** Esc while the progress dialog showed recognition on the 60-page scan returned the
  cancellation status at the next observation, 138 ms after issuing the input. No output or scratch file remained in
  the destination directory. The source SHA-256 stayed the same.

### A2 — Selection, geometry and recognition

- **MEASURED (CI EXE GUI)** `python pdf-ninja/tests/review/codex_ocr_fixtures.py <Arial TTF> <scratch>`;
  `pdfimages -list <input>` confirmed images on pages 2–12. `pdftotext -layout <output> -` and pypdf confirmed OCR
  on the plain scan, the 39-character header scan, the scan with short foreign invisible text, and pages 7–12.
  The 40/41-character scans, long native page and empty-looking vector outline acquired no layer. The short foreign
  text `INDEX` appeared once. The recognizer returned `Grüne Äpfel und süße Birnen` on the scan variants.
- **MEASURED (geometry)** On pages 2 and 7–12, `pdftotext -bbox -cropbox` located `ORCHARD` on the same display
  area within 0.3 pt of the plain scan in each coordinate. The padded boxes overlapped the actual dark letters.
  `pdftoppm -cropbox -scale-to 500 -gray` rendered identical pixels before and after OCR on those seven pages.
  Cases included `/Rotate` 0/90/180/270, CropBox origin `(37,37)`, `/UserUnit` 2 and a combined case.
- **MEASURED (graphical readers)** Edge 158.0.4370.61 and Acrobat Reader 26.3.22110.0 each reported nine hits for
  `süße Birnen` and highlighted the printed words on page 2. Selecting the line in Acrobat and copying it into its
  local Find box yielded the full `Grüne Äpfel und süße Birnen` string.
- **MEASURED (local test tool)** An OCR export of a previously exported scan added zero layers and preserved
  extracted text. The first implementation in `93836d4` used a nonempty `PDFTextLayoutGenerator` block as its
  predicate. This is a different predicate from the OCR analyzer in `267f7aa`. The older binary was not run.

### A3 — Resources and UI

**MEASURED (local test tool)** `pdf-ninja-testtool export <job.json> <output.pdf>` in separate processes, using 1, 10
and 60 pages of the synthetic 500-point square scan. Export time is the tool's reported duration. Working set was
sampled at 25 ms intervals using `GetProcessMemoryInfo`.

| Pages | OCR | Export time | OCR time | Peak working set |
| --- | --- | ---: | ---: | ---: |
| 1 | On | 0.346 s | 0.276 s | 83.0 MiB |
| 10 | On | 2.169 s | 2.057 s | 94.8 MiB |
| 60 | On | 12.842 s | 12.309 s | 95.4 MiB |
| 60 | Off | 0.034 s | 0 s | 17.5 MiB |

**MEASURED (CI EXE GUI)** For the same 60-page scan, from save confirmation to the first observed success status,
the standard export took 0.383 s and the searchable export took 12.351 s. The app reported 11.4 s for OCR on all
60 pages. The process lifetime peak working set sampled via the launcher was 111.2 MiB after the standard export
and 181.1 MiB after the OCR export. These GUI figures include the window, thumbnails and allocations from the first
export. The test process had `TESSDATA_PREFIX` pointed at the placeholder directory. Poppler's extracted text
matched the output of the 60-page local test-tool run with the variable unset.

**MEASURED (source)** The per-page render scale is bounded by the 300 dpi target, 10 MP target and 4,500 px edge
limit in `ocrlayer.cpp:105–109`. The per-page `QImage` is temporary while recognized word data survives until the
writer call. The Tesseract cancel callback polls the export's atomic flag (`ocrengine.cpp:76–85`).

### A4 — Build, offline inputs and release packaging

- **MEASURED** `Get-FileHash -Algorithm SHA256` matched the EXE hash
  `c159c22fe83c7d06fca8f3cbb00af83ca5077d2f9ed4a062439bb1c31306b6f6` and the source archive hash
  `dc5230f8fe7cb426b3a071a5a4850751f651d01b5b19024a562dcb1d24a05a65`. The manifest names the full reviewed
  commit and static vcpkg triplet with baseline `84297877a7c1a155661ea562462f1b72fab080d1`.
- **MEASURED (source and local test tool)** `OcrModels.cmake` pins the model revision and each SHA-256, verifies TLS
  for missing inputs and rehashes preseeded files. The OCR path passes Tesseract a reader that only opens the
  registered Qt resources. Local test tool exports with the variable unset, with `TESSDATA_PREFIX` pointed at an empty
  directory and with a synthetic placeholder named `deu.traineddata` produced identical Poppler text.
  Runtime packet capture and a first start with network disconnected were not measured.
- **MEASURED** `python pdf-ninja/scripts/make-release-assets.py --version 1.1.0-dev --exe <ci-exe> --source
  <ci-source> --reports <ci-reports> --out <scratch>` produced the candidate assets. The generic publication checks
  found zero findings in each ZIP. `python -m unittest discover -s scripts -p test_check_publication.py` passed 16/16.
  The owner approved publication of this report and its synthetic generator with the generic check because the
  private deny-list file was unavailable.

## Not measured

- Independent adversarial mutation testing of the redaction verifier and original `93836d4` executable behavior.
  The reviewed CI job ran its checked-in negative regression cases. Source inspection established the residual
  limits of the post-write check. No redaction-safety certification follows from the tested fixture.
- Cancellation during the actual writing or verification stages, full disk, and the full source alias matrix.
- Rotated existing-text collision cases, OCR beneath the image, transparent or white overlays in independent GUI
  fixtures, user rotation, duplicated/imported pages, two-column ordering, 8-point print and low contrast. Part of
  the geometry matrix was tested through the CI EXE, Poppler and pypdf. The graphical viewer checks used page 2.
- First start with the network physically disconnected or a fresh Windows profile, a full rebuild from the corresponding
  source, a final static link map and four-core profiling.
