# License review – PDF Ninja 1.1.0 (OCR build)

Assessment of 2026-12-03 for the owner's decision (unchanged for 1.0.0: same components), extended on 2026-12-04 for
the OCR build of 1.1.0 (Tesseract, Leptonica and the libraries they bring, the language models). It is a careful
reading of the license texts, **not legal advice**.

## Result

**PDF Ninja stays under the MIT license.** Linking Qt statically does not force a different license on PDF Ninja's
own code. The distributed `PDF-Ninja.exe` is a *combined work*: the Qt part of it remains under the LGPL-3.0, and
whoever passes the EXE on has to meet the LGPL conditions listed below. Because PDF Ninja is open source with
complete build scripts, these conditions can be met without giving up MIT. No linked component is GPL-only.

## Components in the executable

| Component | License | Effect on PDF Ninja's license | Duty when passing the EXE on |
|---|---|---|---|
| PDF Ninja | MIT | – | keep the copyright and license notice |
| PDF4QT 1.7.1.0 | MIT | none | notice |
| Qt 6.11.3 (qtbase, qtsvg) | LGPL-3.0-only (or GPL-2.0/3.0) | none (LGPL, not GPL) | §4 of the LGPL, see below |
| Third-party code inside Qt (hashes, easing curves, Unicode data, rasterizer, Wintab, D3D12 allocator, …) | MIT, BSD, CC0, Apache-2.0, Unicode-3.0, FTL, X11/HPND and others | none | notices: `licenses/Qt-third-party-attributions.md` |
| OpenSSL 3 | Apache-2.0 | none (compatible with LGPL-3.0) | license text |
| FreeType | FTL (chosen instead of GPL-2.0) | none | license text and acknowledgement in the documentation |
| libjpeg-turbo | IJG, BSD-3-Clause, Zlib | none | license text, IJG acknowledgement |
| HarfBuzz, Little CMS, md4c, Brotli | MIT | none | notice |
| libpng, zlib, Blend2D, AsmJit | libpng, Zlib | none | (notice; zlib/Zlib need none in binaries) |
| OpenJPEG, PCRE2, double-conversion, bzip2 | BSD-2/3-Clause variants, bzip2 | none | notice |
| Clipper2 | BSL-1.0 | none | none for binaries |
| Liberation fonts (inside PDF4QT) | SIL OFL 1.1 | none (bundling fonts in software is allowed) | license text; fonts not sold on their own |
| Adobe CMap resources | BSD-3-Clause | none | notice |
| Tesseract 5.5.4 | Apache-2.0 | none (compatible with LGPL-3.0) | license text |
| Tesseract `tessdata_fast` models deu, eng (embedded data) | Apache-2.0 | none | license text (`tessdata-fast-LICENSE.txt`) |
| Science model `sci.traineddata` (1.2.0-rc.1; modified `tessdata_best` deu, embedded data) | Apache-2.0 | none | license text (`tessdata-best-LICENSE.txt`) and the notice of the changes (`science-ocr-model-NOTICE.txt`, Apache-2.0 section 4 b) |
| Leptonica 1.87.0 | BSD-2-Clause | none | notice |
| giflib, liblzma (XZ Utils) | MIT, 0BSD | none | notice (0BSD needs none) |
| libwebp (with libsharpyuv, libwebpmux) | BSD-3-Clause plus Google's patent grant | none | notice; the patent grant ends for whoever sues over a patent in libwebp |
| LibTIFF | LibTIFF license (BSD-style) | none | copyright and permission notice in the documentation |
| Microsoft C/C++ runtime (static) | Visual Studio license, distributable code | none | only as part of the application |

The acknowledgements required by FreeType and the IJG are in `THIRD_PARTY_NOTICES.md`.

## LGPL-3.0 §4 – what the person who passes the EXE on must do

| § | Requirement | How it is met | Status |
|---|---|---|---|
| 4 a | prominent notice that Qt is used and is under the LGPL | About dialog (first paragraph), `THIRD_PARTY_NOTICES.md`, `licenses/SOURCE.txt` | done |
| 4 b | copies of the GPL-3.0 and LGPL-3.0 with the EXE | `licenses/LGPL-3.0.txt`, `licenses/GPL-3.0.txt`, embedded in the EXE and in the `licenses/` folder of every build | done |
| 4 c | Qt copyright notice among the notices shown, and a reference to the license texts | About dialog | done |
| 4 d 0 | *Minimal Corresponding Source* (Qt source incl. the applied changes) and the *Corresponding Application Code* in a form that allows relinking with a modified Qt | `PDF-Ninja-<version>-corresponding-source.zip` from every CI build: PDF Ninja source, the part of PDF4QT that is built (`Pdf4QtLibCore`, `config.h.cmake`, `LICENSE`, overlay ports; the other upstream files are not part of the EXE and stay at the commit named in `SOURCE.txt`), the original Qt archives (SHA-512 checked), the vcpkg port files and patches applied to Qt, build scripts and instructions; PDF Ninja's MIT license allows the recipient to rebuild. The archive is not self-contained: the other libraries and the OCR models are fetched at pinned versions and checked against fixed checksums; its `SOURCE.txt` lists them and describes the rebuild with a modified Qt (`BUILD_WINDOWS.md`, section D) | done (CI) |
| 4 e | installation information | only needed for "User Products" (devices); not applicable to a program on a PC | not applicable |
| §6 GPL (via 4 d) | the source must be available in the way the EXE is | pass the source archive on **together with** the EXE (same release, same folder) | rule for each distribution, see below |
| – | no terms that forbid modification or reverse engineering for debugging such modifications | MIT and no additional terms | done |

## Rules for passing the EXE on

1. Always pass on these three things together: `PDF-Ninja.exe`, the `licenses/` folder (or rely on the About dialog,
   which contains the same texts) and `PDF-Ninja-<version>-corresponding-source.zip` of **the same build**
   (check with `SHA256SUMS.txt`).
2. GitHub release: attach EXE, source archive, `SHA256SUMS.txt` and the licence texts (`PDF-Ninja-<version>-licenses.zip`, made by `scripts/make-release-assets.py`) as release assets; `scripts/check_publication.py --zip` has to pass on both archives.
3. School network share or USB stick: put the source archive next to the EXE. If that is not possible, a
   `SOURCE.txt` with a link to the release page is acceptable only as long as the release with the source archive
   stays available (GPL-3.0 §6 d: the distributor remains responsible for availability, at least as long as the EXE
   is passed on).
4. Do not add terms of use that forbid changing or examining the program.
5. A rebuild with another Qt version, an added library or a changed vcpkg baseline needs a look at this table again
   (`build-manifest.json` lists the linked packages).

## What is not covered

* Trademark questions (the names Qt, PDF4QT are only used to name the components).
* Data protection: the license review says nothing about GDPR compliance; PDF Ninja makes no such claim.
* Patents: no assessment.
