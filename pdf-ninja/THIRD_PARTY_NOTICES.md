# Third-party notices

PDF Ninja 0.1.0-alpha.1 is a single executable. The components below are linked into it statically. Their full
license texts are embedded in the executable (Help → About PDF Ninja and licenses) and are part of the license
package of every build (`licenses/`). Versions are those of the pinned build inputs (`docs/UPSTREAM.md`,
`vcpkg.json` baseline `84297877a7c1a155661ea562462f1b72fab080d1`); the build manifest of each CI run lists what was
actually linked.

| Component | Version | License | Source |
|---|---|---|---|
| PDF4QT (Pdf4QtLibCore, PDF engine) | 1.7.1.0, commit `ad154731d1a9` | MIT | github.com/JakubMelka/PDF4QT |
| Qt (qtbase: Core, Gui, Widgets, Network, Concurrent, Xml; qtsvg) | 6.11.3 | LGPL-3.0-only (alternatively GPL-2.0/3.0) | qt.io, via vcpkg |
| OpenSSL | 3.6.5 | Apache-2.0 | openssl.org |
| FreeType | 2.15.0 | FreeType License (FTL), chosen instead of GPL-2.0 | freetype.org |
| HarfBuzz | 15.0.0 | MIT ("Old MIT") | harfbuzz.github.io |
| Little CMS | 2.19.1 | MIT | littlecms.com |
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
| Microsoft C/C++ runtime (statically linked) | Visual Studio 2022 | Visual Studio license (redistributable code) | Microsoft |

Required acknowledgements:

* Portions of this software are copyright © The FreeType Project (www.freetype.org). All rights reserved.
* This software is based in part on the work of the Independent JPEG Group.

## Qt and the LGPL (open point before distribution)

Qt is used under the GNU Lesser General Public License v3. Linking Qt statically is permitted by the LGPL only when
the recipient can relink the application with a modified version of Qt. For PDF Ninja this is intended to be met by:

1. the complete source code of PDF Ninja (this folder, MIT) and of PDF4QT (MIT) at the commits listed in the build
   manifest,
2. the build scripts and pinned inputs (`CMakePresets.json`, `vcpkg.json`, `vcpkg-triplets/`,
   `scripts/build-windows.ps1`, `.github/workflows/pdf-ninja-windows.yml`) that rebuild the executable with any Qt,
3. the Qt source code of the version used (obtainable from qt.io or the vcpkg port of the pinned baseline), offered
   together with every distributed executable,
4. this notice, the LGPL text and the Qt license texts.

**Status: not cleared.** Whether this is sufficient for the intended distribution (school network, colleagues,
public download) must be decided by the project owner before the executable is passed on. Until then the build is an
internal test build. See `docs/LICENSES.md`.
