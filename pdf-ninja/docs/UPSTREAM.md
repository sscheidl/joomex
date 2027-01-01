# Upstream: PDF4QT

## Pinned version

| | |
|---|---|
| Project | PDF4QT, github.com/JakubMelka/PDF4QT |
| Release | `v1.7.1.0` ("Release of version 1.7.1.0", 2026-11-17) – latest release tag on 2026-12-03 |
| Commit | `ad154731d1a92c4c0c626ec813b7fa8d69d09e7c` |
| License | MIT, "Copyright (c) 2018-2026 Jakub Melka and Contributors" (`LICENSE` at that commit) |
| Used part | `Pdf4QtLibCore` only (198 source entries; the two resource files `aatl.qrc` and `ocr.qrc` are left out) |
| Not used | Pdf4QtLibWidgets, Pdf4QtLibGui, Editor, Viewer, PageMaster, Diff, LaunchPad, PdfTool, plugins, the upstream OCR adapter (`Pdf4QtOcrTesseract`; PDF Ninja drives Tesseract itself), installer, text-to-speech |
| Fetched by | `CMakeLists.txt` (FetchContent, `GIT_TAG` = commit) or an existing checkout given in `PDF_NINJA_PDF4QT_SOURCE_DIR`; configuration fails if the checkout is at another commit |

Tag and commit are set together in `CMakeLists.txt`, `.github/workflows/pdf-ninja-windows.yml` and
`scripts/build-windows.ps1`. A new upstream release means: change all three, rebuild, rerun all tests.

The vcpkg baseline (`84297877a7c1a155661ea562462f1b72fab080d1`, 2026-11-06) is the one of upstream's own
`vcpkg.json` at the pinned commit (Qt 6.11.3 there). blend2d, asmjit and Clipper2 come from the overlay ports of the
pinned commit (`vcpkg/overlays/general`), as in the upstream build.

## How the engine is built here

Upstream declares `add_library(Pdf4QtLibCore SHARED ...)`. PDF Ninja must be one executable, so
`cmake/Pdf4QtCore.cmake` reads the source list from the upstream `Pdf4QtLibCore/CMakeLists.txt` of the pinned
commit and compiles the same files into a STATIC library `pdf4qt_core`. Nothing in the upstream tree is modified;
corrections of PDF Ninja are patches applied to copies in the build directory (section "Patches of PDF Ninja").
Two generated headers replace upstream's generated ones: `pdf4qtlibcore_export.h` (empty export macro) and
`config.h` (relative directories of plugins/translations/OCR data; PDF Ninja loads none of them). The resources of
the static library (`cmaps.qrc`, `fonts.qrc`) are registered explicitly with `Q_INIT_RESOURCE`
(`src/core/pdfengine.cpp`). On Linux the static library additionally needs fontconfig (used by `pdffont.cpp`; the
shared upstream build gets it through Qt), on Windows GDI is used instead.

OCR (1.1.0): the upstream option `PDF4QT_ENABLE_OCR` belongs to the upstream top-level project, which is not used,
and the upstream adapter (`Pdf4QtOcrTesseract`) is not built. PDF Ninja calls Tesseract itself (`src/core/ocrengine.cpp`,
vcpkg port `tesseract` with Leptonica) and embeds the pinned `tessdata_fast` models and, since 1.2.0-rc.1, the first-party science model
`ocr-models/sci.traineddata` (`cmake/OcrModels.cmake`). Of the
engine-independent OCR classes of the core library it uses `PDFOCRTextLayerWriter` (the invisible text layer) and
`PDFOCRPagePreparer::analyze` (existing text and images of a page). `PDFOCRModelManager` contains download code
(Qt Network); it is unreachable from the application, and the upstream model catalog `ocr.qrc` is not compiled in. Qt Network is linked only because the core library requires it; it is built
without TLS support (`openssl` feature of qtbase off).

## Patches of PDF Ninja

The engine is built from the pinned commit with the patches in `patches/pdf4qt/*.diff`, in the order of their names.
`cmake/Pdf4QtCore.cmake` copies every file a patch names to `<build>/pdf4qt_patched/`, applies the patches to the
copies with `git apply` and compiles the copies in place of the originals; the checkout stays as it is. A patch that
does not apply, or that leaves a file unchanged, stops the configuration. Only `.cpp` files of
`Pdf4QtLibCore/sources` can be patched this way. The configuration prints the patches it applied. An added, removed or changed patch file starts a new
configuration at the next build.

| Patch | Files | What it corrects | Fixed by |
|---|---|---|---|
| `0001-text-graphics-state.diff` | `pdfpagecontenteditorprocessor.cpp`, `pdfpagecontenteditorcontentstreambuilder.cpp` | Page content editor: parameters of the graphics state changed **inside a text object** were recorded but not written back. Text that is filled and stroked (`BT … 2 Tr 0.3 w … ET`, the bold of word processors for fonts without a bold cut) was stroked with the default width of 1 and got heavier; transparent text became opaque. `createItemsAsText` now serializes line width, cap, join, miter limit, dash pattern, stroking and filling alpha, blend mode, overprint and stroke adjustment (`<lw>`, `<lc>`, `<lj>`, `<ml>`, `<ld>`, `<as>`, `<af>`, `<bm>`, `<op>`, `<sj>`), and `writeTextCommand` writes them through `writeStateDifference` (risk E12, `docs/EDITING_PHASE0.md`, sections 10.6 and 10.7). Not covered: soft mask, rendering intent, flatness, smoothness, transfer functions, halftones – the test tool refuses such pages (proposed rule R11). | export test E01, pages 12, 13 and 15 of `edit-roundtrip.pdf` |
| `0002-coordinate-precision.diff` | `pdfpagecontenteditorcontentstreambuilder.cpp` | Page content editor: matrices (`cm`, `Tm`) and path coordinates were written with six decimals, so everything below 0.0000005 became zero. That removed the small shear of the matrices Word writes for drawings (`-0.000000188`); a viewer with stroke adjustment (Poppler) then treats the strokes as exactly horizontal or vertical and draws them differently. It also moved clip edges written in the unit space of an image. Numbers below 1 now get nine significant digits (at most 15 decimals, below 1e-10 zero); numbers from 1 on are written as before (risk E13, `docs/EDITING_PHASE0.md`, section 10.7). | export test E01, page 14 of `edit-roundtrip.pdf` |

The classes of these patches are not used by the application up to 1.3.0 (the export does not take pages apart);
the patches matter for the editing of 1.4.0. Not reported upstream yet.

## Analysed classes and functions (at the pinned commit)

| Purpose | Upstream symbol (file) | Use in PDF Ninja |
|---|---|---|
| Reading | `pdf::PDFDocumentReader::readFromFile`, password callback, `getReadingResult`, `getWarnings` (`pdfdocumentreader.h`) | `loadPdfFile` (`src/core/pdfengine.cpp`) |
| Page boxes, rotation | `pdf::PDFPage::getMediaBox/getCropBox/getPageRotation/getUserUnit` (`pdfpage.h`) | `PageGeometry::fromPage`; note: upstream does not intersect CropBox with MediaBox and its millimetre helpers ignore `/UserUnit` – PDF Ninja does both itself |
| Drawing | `pdf::PDFRenderer::compile`, `pdf::PDFPrecompiledPage::draw(painter, cropBox, matrix, features, opacity)` (`pdfrenderer.h`, `pdfpainter.h`) | `PageDrawContext::draw` with PDF Ninja's own user-space→device matrix |
| Annotations | `pdf::PDFAnnotationManager::drawPage` (`pdfannotation.h`) | drawn after the page content, target `View` |
| Rasterizer | `pdf::PDFRasterizer::render` (`pdfrenderer.cpp:265`) | not used: maps the MediaBox (not the visible CropBox) to the image and draws annotations only through its own manager |
| Assembling | `pdf::PDFDocumentManipulator::assemble`, `AssembledPage` (`pdfdocumentmanipulator.h`) | used for every export: document pages are copied with their objects; rotation via `setPageRotation`; duplicates cloned |
| Image pages | `PDFDocumentManipulator` image pages (`addImage`, `createImagePage`) | **not used**: they are drawn through `PDFPageContentStreamBuilder`, which uses Qt's `QPdfWriter` (`pdfdocumentbuilder.cpp:2657`); `QPdfWriter` stores colour images lossy (DCT) unless `QPainter::LosslessImageRendering` is set, which the manipulator does not do. PDF Ninja builds its own image pages (Flate, PNG predictor) in a separate small document and passes them as document pages |
| Low-level building | `pdf::PDFDocumentBuilder` (`createDocument`, `appendPage`, `addObject`, `setObject`, `setPageUserUnit`, `flattenPageTree`, `getPages`, `getCatalogReference`) | raster document, clean-up |
| Clean-up | `pdf::PDFDocumentSanitizer` flags DocumentInfo, Metadata, Outline, FileAttachments, EmbeddedSearchIndex, PageThumbnails, PageLabels (`pdfdocumentsanitizer.h`) | anonymizing exports; `InvisibleText` and `MarkupAnnotations` are deliberately not used (they would change unchanged pages) |
| Unused objects | `pdf::PDFOptimizer` RemoveUnusedObjects, RemoveNullObjects, ShrinkObjectStorage (`pdfoptimizer.h`) | anonymizing exports; the manipulator already runs RemoveUnusedObjects/MergeIdenticalObjects/DereferenceSimpleObjects |
| Writing | `pdf::PDFDocumentWriter::write(QIODevice*, document)` (`pdfdocumentwriter.h`) | always a complete new file. `write(fileName, document, safeWrite)` is not used: with `safeWrite` it enables `QSaveFile::setDirectWriteFallback(true)` (unsafe overwrite fallback) and it cannot verify the file before it is committed |
| Version | `PDFOptimizer::takeOptimizedDocument` / `PDFDocumentSanitizer::takeSanitizedDocument` always create a 2.0 document | PDF Ninja writes 1.7 unless a source is 2.x |

## Native redaction of PDF4QT (reference only, not used)

`pdf::PDFRedact::perform` (`pdfredact.cpp:51`) was read at the pinned commit:

* It **rebuilds every page** of the document: each page is compiled and drawn again into a new content stream
  through `PDFPageContentStreamBuilder` (QPdfWriter), also pages without a redaction. Unchanged pages therefore lose
  their original structure (text objects, fonts, form XObjects, annotations). This contradicts priority 4 of the
  order (unchanged pages must not be rewritten or rasterized).
* The redacted region is applied to the precompiled page (`PDFPrecompiledPage::redact`) – vector based. Whether image
  pixels under the region are removed from the image data or only clipped was not verified here and must not be
  assumed; upstream issue #409 reports deviations of the native redaction export.
* Document information, metadata and outline are copied only on request (`CopyTitle`, `CopyMetadata`, `CopyOutline`).

Consequence: PDF Ninja uses the selective raster export defined in the order. The native redaction may later be
evaluated as a separate lossless mode with its own tests.

## Upstream state that matters for updates

* Upstream requires Qt ≥ 6.9 (its `CLAUDE.md`); code paths for Qt ≥ 6.8 exist in `pdfblpainter.cpp` and
  `pdfpagecontenteditorcontentstreambuilder.cpp`.
* Upstream's Linux build needs TBB (parallel algorithms with GCC); MSVC needs none.
* Security updates of the engine: update the pinned commit, rebuild, rerun `tests/run_export_tests.py` and the unit
  tests, compare the build manifest. A patch that no longer applies stops the configuration; drop it when upstream
  has the correction, otherwise renew it. The adapter (`src/core/pdfengine.cpp`, `src/core/exporter.cpp`) uses only
  public classes listed above.
