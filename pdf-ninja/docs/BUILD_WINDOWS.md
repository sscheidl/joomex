# Building PDF Ninja

## Result

`PDF-Ninja.exe`, Windows x64, one file. Qt (qtbase, qtsvg), the PDF engine, all libraries and the C/C++ runtime
(`/MT`) are linked statically; the platform plugin (`qwindows`), the style plugin and the SVG plugins are imported
statically by `qt_add_executable`. Resources (fonts, CMaps of the engine, license texts) are embedded. The CI checks
that the EXE imports only Windows system DLLs and that a started process loads only modules from the Windows folder.

## A. In the browser: GitHub Actions (recommended for the project owner)

Workflow: `.github/workflows/pdf-ninja-windows.yml`, name **PDF Ninja (Windows)**, runner `windows-2022`.
It runs on every push to a branch `feature/pdf-ninja-*` that changes `pdf-ninja/**`, on pull requests that change
`pdf-ninja/**`, and by hand (**Run workflow**; a manual start is possible only after the workflow exists on the
default branch – until then a push to the feature branch starts it).

1. Open the repository on GitHub → **Actions** → **PDF Ninja (Windows)**.
2. Open the newest run of the branch (or **Run workflow** → choose the branch).
3. When it is green, scroll to **Artifacts**:
   * `PDF-Ninja-<version>-win-x64-internal` – a ZIP that contains only `PDF-Ninja.exe`;
   * `PDF-Ninja-<version>-win-x64-reports` – `build-manifest.json`, `SHA256SUMS.txt`, test reports, smoke-test
     screenshot, PE import list, license texts;
   * `PDF-Ninja-<version>-corresponding-source` – PDF Ninja source, the built part of PDF4QT (`Pdf4QtLibCore` and
     the files it needs), the Qt source archives and the vcpkg patches applied to Qt. It has to accompany the EXE whenever the EXE is passed on (`docs/LICENSES.md`).
4. Download both. Compare the SHA-256 of the EXE with `SHA256SUMS.txt` and the commit in `build-manifest.json` with
   the commit of the run. Only then start the EXE on an approved Windows computer.
5. If school policies block the EXE: no workaround – ask the IT department or use an approved test computer.

Duration: the first run builds Qt and all libraries with vcpkg (about one to two hours on a hosted runner). The
results are stored in the GitHub Actions cache (key: vcpkg commit, PDF4QT commit, `vcpkg.json`, triplet); later runs
take about 10–20 minutes. Artifacts are kept 14 days. The workflow has `contents: read`, uses no secrets, publishes
no release, signs nothing and merges nothing. Actions are pinned by commit SHA.

## B. On a development PC (Codex, local reproduction)

Requirements: Windows 10/11 x64, Visual Studio 2022 with "Desktop development with C++", CMake ≥ 3.24 and Ninja
(both come with Visual Studio), Git, Python 3, Poppler (`pdftotext`, `pdfimages`, `pdftoppm`, `pdfinfo`) and qpdf on
`PATH` (for the tests), PowerShell 7 (`pwsh`). About 25 GB of free disk space for the first vcpkg build. None of this
is needed on school computers. Also checked with Visual Studio Build Tools 2026 (MSVC 14.51); the first run took
about 35 minutes on a 12-thread PC.

```powershell
git clone https://github.com/sscheidl/joomex
cd joomex\pdf-ninja
git checkout <commit to check>
pwsh scripts\build-windows.ps1            # optional: -WorkDir D:\pdf-ninja-deps  -SkipTests
```

The script opens the Visual Studio x64 environment, then fetches PDF4QT and vcpkg at the pinned commits (shallow) and
points `VCPKG_ROOT` at that vcpkg checkout – the environment of Visual Studio sets `VCPKG_ROOT` to its own bundled
vcpkg, which builds inside the project's build folder, and a path with spaces there breaks the meson ports. The
script then
configures with the preset `windows-release` (vcpkg manifest mode, triplet `x64-windows-static-release` for target and
host, overlay ports of PDF4QT), builds, runs `ctest` and `tests/run_export_tests.py`, and finally
`scripts/ci-package.ps1` (imports, isolated start, UNC start, manifest, hashes, licenses). Output: `out\`.

qtbase is built without its default features; the feature `freetype` must stay in `vcpkg.json`. Without it the static
Qt contains no offscreen platform plugin, and the tests and the test tool (which run headless) cannot start; configure
now stops with an error in that case. Tests run with `QT_FORCE_STDERR_LOGGING=1`, so Qt messages reach the CI log
instead of a message box.

Manual steps (equivalent):

```powershell
$env:PDF4QT_SOURCE_DIR = 'D:\deps\pdf4qt'   # checkout of ad154731d1a92c4c0c626ec813b7fa8d69d09e7c
$env:VCPKG_ROOT = 'D:\deps\vcpkg'           # checkout of 84297877a7c1a155661ea562462f1b72fab080d1, bootstrapped
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release
```

Build inputs that are pinned: PDF4QT commit (`CMakeLists.txt`, checked at configure time), vcpkg commit = baseline
(`vcpkg.json`), triplet (`vcpkg-triplets/`), GitHub Actions (commit SHAs). Not pinned: the Visual Studio/MSVC version
and the Windows SDK of the runner image (recorded in `build-manifest.json`), the vcpkg tool binary downloaded by
`bootstrap-vcpkg.bat` (determined by the pinned vcpkg commit), Poppler/qpdf from conda-forge (test tools only).

## C. Linux (development and tests only – not a deliverable)

Used in the cloud development environment for the core, the export tests and offscreen interface tests.
Requirements: GCC ≥ 13 or Clang, CMake ≥ 3.24, Ninja, Qt ≥ 6.9 (Core, Gui, Widgets, Svg, Xml, Network, Concurrent,
Test), OpenSSL 3, FreeType, fontconfig, OpenJPEG, libjpeg, libpng, zlib, Little CMS 2, TBB, blend2d/asmjit (commits of
the PDF4QT overlay ports), Clipper2 2.0.1 and Tesseract 5 development headers and library. For the export tests,
install Python 3, Poppler utilities and qpdf.

```sh
export PDF4QT_SOURCE_DIR=/path/to/pdf4qt   # pinned commit
cmake --preset linux-dev -DCMAKE_PREFIX_PATH="/path/to/qt;/path/to/blend2d-clipper2-prefix"
cmake --build --preset linux-dev
ctest --preset linux-dev
python3 tests/run_export_tests.py build/linux-dev/tests/pdf-ninja-testtool --report report.json
```

A Linux build proves nothing about the Windows executable; Windows results come only from the Windows CI or a
Windows PC.

The OCR build embeds the pinned German and English models. CMake downloads and verifies them at configure time.
For an offline configure, place `deu.traineddata`, `eng.traineddata` and `LICENSE` from the revision listed in
`cmake/OcrModels.cmake` into the build directory's `ocr-models` folder, or set `PDF_NINJA_OCR_MODELS_DIR` to a
directory containing those files. The executable runs OCR with its embedded models.
