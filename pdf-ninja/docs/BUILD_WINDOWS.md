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

### Publishing a release: workflow **PDF Ninja release**

`.github/workflows/pdf-ninja-release.yml` (owner's approval of 2026-12-16) turns one green run of **PDF Ninja
(Windows)** into a GitHub release. It builds nothing and starts only by hand:

1. Merge the version's pull request (version number and a `## <version> …` section in `CHANGELOG.md`).
2. **Actions** → **PDF Ninja release** → **Run workflow**, *Use workflow from* `main`, and enter the number of a green
   run of **PDF Ninja (Windows)** (from its URL; the run of the pull request is enough when `main` has the same
   content), the version, and *Pre-release* for a test version (`…-rc.N`; required then).
3. The workflow refuses when the run is not green or not of **PDF Ninja (Windows)**, when it built other content
   than the commit the release points at (the Git trees are compared), when the version in `CMakeLists.txt` or the
   build manifest differs, or when the tag `pdf-ninja-v<version>` exists already.
4. It assembles the files with `scripts/make-release-assets.py`, runs the publication check on both archives and
   creates the release `pdf-ninja-v<version>` with the changelog section as text: the EXE, the corresponding source,
   the licence texts, `build-manifest.json` and `SHA256SUMS.txt`. A test version is a pre-release and not marked as
   latest.

Permissions: `contents: write` (tag and release) and `actions: read` (artifacts); no other secret than the optional
repository secret `JOOMEX_DENYLIST` (the private deny-list, one term per line). Without it, only the generic
publication checks run and the run shows a warning; the deny-list check then stays the owner's local step
(`RULES.md`). The artifacts expire after 14 days: release within that time or run the build again.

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

## D. Source archive, inputs fetched by the build, rebuilding with a modified Qt

Every CI build makes `PDF-Ninja-<version>-corresponding-source.zip` (`scripts/make-source-archive.ps1`). It holds
the PDF Ninja source, the part of PDF4QT that is built (`Pdf4QtLibCore`, `config.h.cmake`, `LICENSE`, the overlay
ports for blend2d, asmjit and Clipper2), the unmodified Qt source archives (qtbase, qtsvg; SHA-512 checked against the
vcpkg ports), the vcpkg port files and patches applied to Qt, and `SOURCE.txt`. **The archive is not
self-contained** (review finding M4 of the OCR review). The build also fetches, at pinned versions:

| Input | Pinned by | Checked by |
|---|---|---|
| vcpkg (repository and tool binary) | commit `84297877…` = `builtin-baseline` in `vcpkg.json` | git commit; the tool binary is fixed by the commit |
| other libraries: OpenSSL, FreeType, HarfBuzz, libjpeg-turbo, libpng, zlib, Little CMS, OpenJPEG, Tesseract 5.5.4, Leptonica 1.87.0, giflib, libwebp, LibTIFF, liblzma and the rest of their dependencies | the vcpkg ports at the baseline commit; full list with versions in `build-manifest.json` (`dependencies`) | vcpkg compares each download with the SHA-512 in the port file (`ports/<name>/portfile.cmake` at that commit) and stops on a mismatch |
| OCR models `deu.traineddata`, `eng.traineddata` and their `LICENSE` | tessdata_fast revision and SHA-256 in `cmake/OcrModels.cmake` | CMake checks the SHA-256 on every configure and stops on a mismatch |

`SOURCE.txt` in the archive lists these inputs with the exact commit, versions, URLs and checksums of that build. To
check a model by hand: `Get-FileHash -Algorithm SHA256 deu.traineddata` and compare with `cmake/OcrModels.cmake`. To
check a library source: look up its SHA-512 in `git -C <vcpkg> show 84297877a7c1a155661ea562462f1b72fab080d1:ports/<name>/portfile.cmake`
(or the port's other `.cmake` files) and compare with `Get-FileHash -Algorithm SHA512` of the file in `<vcpkg>\downloads`.

Offline: copy the library source archives into `<vcpkg>\downloads` (vcpkg uses a file there when its SHA-512
matches), put the three model files into a folder and configure with `-DPDF_NINJA_OCR_MODELS_DIR=<folder>`.

Rebuilding with a modified Qt (LGPL-3.0, section 4 d 0):

1. Unpack the source archive into a short path without spaces, for example `D:\pdfn`: the build creates paths of more
   than 200 characters below `pdf-ninja\build\windows-release`, and the linker cannot open files whose full path is
   longer than 260 characters (a rebuild from an archive unpacked 90 characters deep failed with `LNK1181`). Clone
   vcpkg, check out the commit from `vcpkg/BASELINE.txt` and run `bootstrap-vcpkg.bat`.
2. Copy `vcpkg/ports/qtbase` (and `qtsvg`, if you change it) from the archive into a folder of your own, for example
   `D:\my-ports`. Save your change to the Qt source as a patch file in that port folder and add the file name to the
   patch list at the top of its `portfile.cmake` (`set(${PORT}_PATCHES …)`). vcpkg downloads the unmodified Qt archive
   from the URL in `port.data.cmake`; to avoid the download, copy the archive from `qt/` into `<vcpkg>\downloads`.
3. In the Visual Studio x64 developer environment, in the archive's `pdf-ninja` folder:

   ```powershell
   $env:PDF4QT_SOURCE_DIR = '<archive>\pdf4qt'
   $env:VCPKG_ROOT = '<vcpkg checkout>'
   cmake --preset windows-release -DVCPKG_OVERLAY_PORTS="D:/my-ports;<archive>/pdf4qt/vcpkg/overlays/general"
   cmake --build --preset windows-release
   ```

   Your ports come first, so they replace the ports of the baseline. vcpkg builds the changed Qt ports and the ports
   that depend on them; `build\windows-release\src\app\PDF-Ninja.exe` is then linked statically with the modified
   Qt. `PDF-Ninja.exe --smoke-test <file.pdf> <folder>` writes the Qt version it runs with to `<folder>\smoke.json`.
