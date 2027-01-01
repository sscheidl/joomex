# Third-party notices

PDF Ninja is a single executable. The components below are linked into it statically or bundled as resources. Their full
license texts are embedded in the executable (Help → About PDF Ninja → Licenses …) and are part of the license
package of every build (`licenses/`). Versions are those of the pinned build inputs (`docs/UPSTREAM.md`,
`vcpkg.json` baseline `84297877a7c1a155661ea562462f1b72fab080d1`); the build manifest of each CI run lists what was
actually linked.

| Component | Version | License | Source |
|---|---|---|---|
| PDF4QT (Pdf4QtLibCore, PDF engine) | 1.7.1.0, commit `ad154731d1a9`, with the patches in `patches/pdf4qt` (`docs/UPSTREAM.md`) | MIT | github.com/JakubMelka/PDF4QT |
| Qt (qtbase: Core, Gui, Widgets, Network, Concurrent, Xml; qtsvg), © The Qt Company Ltd. and other contributors | 6.11.3 | LGPL-3.0-only (alternatively GPL-2.0/3.0) | qt.io, via vcpkg; third-party code inside Qt: `licenses/Qt-third-party-attributions.md` |
| OpenSSL | 3.6.5 | Apache-2.0 | openssl.org |
| FreeType | 2.15.0 | FreeType License (FTL), chosen instead of GPL-2.0 | freetype.org |
| HarfBuzz | 15.0.0 | MIT ("Old MIT") | harfbuzz.github.io |
| Little CMS (lcms2) | 2.19.1 | MIT | littlecms.com |
| OpenJPEG | 2.5.4 | BSD-2-Clause | openjpeg.org |
| libjpeg-turbo | 3.2.1 | IJG, BSD-3-Clause, Zlib | libjpeg-turbo.org |
| libpng | 1.6.59 | libpng License 2.0 | libpng.org |
| zlib | 1.3.2 | Zlib | zlib.net |
| Blend2D | commit `6dbc2cefbc99` (2025-11-29) | Zlib | blend2d.com |
| AsmJit | commit `c87860217e43` (2025-12-13) | Zlib | asmjit.com |
| Clipper2 | 2.0.1 | BSL-1.0 | github.com/AngusJohnson/Clipper2 |
| PCRE2 | 10.49 | BSD-3-Clause with PCRE2 exception | pcre2project.github.io |
| double-conversion | 3.4.0 | BSD-3-Clause | github.com/google/double-conversion |
| md4c | 0.6.0 | MIT | github.com/mity/md4c |
| Brotli, bzip2 (used by FreeType) | 1.2.1, 1.0.8 | MIT, bzip2-1.0.6 | via vcpkg |
| Liberation fonts (resources of PDF4QT) | as in PDF4QT 1.7.1.0 | SIL Open Font License 1.1 | github.com/liberationfonts |
| Adobe CMap resources (resources of PDF4QT) | as in PDF4QT 1.7.1.0 | BSD-3-Clause | github.com/adobe-type-tools/cmap-resources |
| Tesseract | 5.5.4 | Apache-2.0 | github.com/tesseract-ocr/tesseract, via vcpkg |
| Leptonica (image processing for Tesseract) | 1.87.0 | BSD-2-Clause | github.com/DanBloomberg/leptonica, via vcpkg |
| giflib (used by Leptonica) | 6.1.3 | MIT | giflib.sourceforge.net, via vcpkg |
| libwebp with libsharpyuv and libwebpmux (used by Leptonica) | 1.6.0 | BSD-3-Clause, with Google's additional patent grant (`PATENTS` in the license text) | chromium.googlesource.com/webm/libwebp, via vcpkg |
| LibTIFF (port `tiff`, used by Leptonica) | 4.7.2 | LibTIFF license (BSD-style) | libtiff.gitlab.io/libtiff, via vcpkg |
| liblzma (XZ Utils, used by LibTIFF) | 5.8.4 | 0BSD | tukaani.org/xz, via vcpkg |
| Tesseract German and English fast language models | commit `87416418657359cb625c412a48b6e1d6d41c29bd` | Apache-2.0 | github.com/tesseract-ocr/tessdata_fast, SHA-256 pins in `cmake/OcrModels.cmake` |
| PDF Ninja science model `sci.traineddata` (profile "Science & Technology"): modified version of the tessdata_best German model (extended alphabet, fine-tuned, converted to integer; `licenses/science-ocr-model-NOTICE.txt`) | base model commit `e12c65a915945e4c28e237a9b52bc4a8f39a0cec` | Apache-2.0 | github.com/tesseract-ocr/tessdata_best (base); training tools in `tools/science-ocr-playground`; SHA-256 pin in `cmake/OcrModels.cmake` |
| Microsoft C/C++ runtime (statically linked) | Visual Studio 2022 | Visual Studio license (redistributable code) | Microsoft |

Every vcpkg port that is linked is named in this table; `scripts/ci-package.ps1` fails the build otherwise. Installed
but not part of the executable: build helpers (`vcpkg-cmake`, `vcpkg-cmake-config`, `vcpkg-cmake-get-vars`,
`vcpkg-tool-meson`), the header-only registries `egl-registry` and `opengl-registry`, the `opengl` port (the system
library) and `libspng` (a dependency of the libjpeg-turbo port; PDF Ninja links only `jpeg.lib`).

Required acknowledgements:

* Portions of this software are copyright © The FreeType Project (www.freetype.org). All rights reserved.
* This software is based in part on the work of the Independent JPEG Group.

## Qt and the LGPL-3.0

Qt is Copyright (C) The Qt Company Ltd. and other contributors and is used under the GNU Lesser General Public
License version 3 (`licenses/LGPL-3.0.txt`, which refers to `licenses/GPL-3.0.txt`). It is linked statically. You may
modify Qt and rebuild PDF Ninja with it: the corresponding-source archive that accompanies every distributed
executable contains the source of PDF Ninja (MIT) and PDF4QT (MIT), the unmodified Qt sources, the vcpkg patches
applied to Qt and the build scripts (`licenses/SOURCE.txt`). The third-party code inside Qt is listed with its
copyright lines in `licenses/Qt-third-party-attributions.md`.

PDF Ninja's own code is under the MIT license. Review and the rules for passing the executable on:
`docs/LICENSES.md`.
