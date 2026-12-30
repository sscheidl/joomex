// PDF Ninja - measurements for the editing design (docs/EDITING_DESIGN.md, Phase 0). Test tool only, not shipped.
// SPDX-License-Identifier: MIT
#pragma once

#include <QStringList>

namespace pdfninja
{

/// edit-roundtrip <in.pdf> <out.pdf>: every page is decomposed into elements by the page content editor of the
/// engine and written back without any edit; the result is compared with the original. Prints one JSON object.
/// Returns 0 when the measurement ran (also when pages differ), 2 when the file could not be read or written.
int runEditRoundtrip(const QStringList& arguments);

/// fallback-fonts <characters>: the substitute fonts the engine's fallback font manager would ask the system for,
/// whether they have the characters and their embedding permission (OS/2 fsType). Prints one JSON object.
int runFallbackFonts(const QStringList& arguments);

} // namespace pdfninja
