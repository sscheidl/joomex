# License gate (decision needed before distribution)

## Facts

* PDF Ninja's own code (`pdf-ninja/`) is under the MIT license of this repository. No change of the project license
  was made.
* PDF4QT is MIT. MIT for PDF4QT does **not** mean MIT for its dependencies.
* Linked into `PDF-Ninja.exe` (all statically): Qt 6.11.3 (qtbase modules Core, Gui, Widgets, Network, Concurrent,
  Xml; platform, style and image plugins of qtbase; qtsvg incl. its icon engine and image plugin) under
  **LGPL-3.0-only** (alternatives: GPL-2.0 or GPL-3.0; a commercial license is not assumed), plus permissive
  libraries (Apache-2.0, MIT, BSD, Zlib, FTL, libpng, IJG, BSL-1.0, bzip2) and fonts under the SIL OFL 1.1 – see
  `THIRD_PARTY_NOTICES.md` for the list with versions and sources.
* The exact list of linked packages of a build is in its `build-manifest.json` (`dependencies` = `vcpkg list`), the
  license texts are in its `licenses/` folder and embedded in the EXE (Help → About PDF Ninja and licenses).

## What the LGPL-3.0 requires for a statically linked executable (summary, not legal advice)

1. Notice that Qt is used and under which license; LGPL and GPL texts with the executable (§4 a, b).
2. The **Corresponding Source** of Qt (the Qt version used, incl. changes – vcpkg applies patches to the Qt ports of
   the pinned baseline) must be provided or offered (§4 d, via GPL-3.0 §6).
3. **Minimal Corresponding Source / relinking** (§4 d 0): the recipient must be able to rebuild the executable with a
   modified Qt. For a static executable this means either the object files of the application or its complete
   source code with build scripts, under terms that allow this.
4. No restrictions that prevent modification and reverse engineering for debugging such modifications.

## How PDF Ninja is meant to satisfy this

| Requirement | Planned material | Status |
|---|---|---|
| Notices, license texts | `THIRD_PARTY_NOTICES.md`, `licenses/` in every build, embedded in the EXE | done (texts collected from vcpkg) |
| Application source for relinking | complete MIT source of PDF Ninja and PDF4QT at the commits of the manifest, build scripts, presets, pinned versions | done (public repository) |
| Qt source | the Qt 6.11.3 source archives and the vcpkg port patches of baseline `84297877…`, offered with every distributed EXE (e.g. a separate archive or a written offer) | **open** – not yet packaged |
| Decision about the distribution channel (school network, colleagues, public download) | | **open – project owner** |

Until the open points are decided, every executable is an **internal test build** (artifact name ends with
`-internal`, the About dialog says "nicht freigegeben"). The open license status blocks distribution, not internal
development tests.

## Alternatives if the LGPL route is not wanted

* Distribute PDF Ninja (and therefore the combined work) under the GPL-3.0 – would change the license of the
  combined distribution; needs the owner's consent.
* Dynamic Qt (EXE + Qt DLLs) – contradicts priority 1 (single EXE).
* A commercial Qt license – not assumed by the order.
