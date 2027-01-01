// PDF Ninja - what a page can reach that decides whether it may be edited (docs/EDITING_DESIGN.md, section 5)
// SPDX-License-Identifier: MIT
#pragma once

#include <QStringList>

namespace pdf
{
class PDFDocument;
class PDFPage;
}

namespace pdfninja
{

/// What a page holds that the editor of the engine does not write back (design, section 5). The rules look at what
/// the page can reach, not at what its content uses: a mask or a colour space that is defined and never set refuses
/// the page as well.
struct PageFindings
{
    bool optionalContent = false;  ///< rule R3 (risk E1): optional content
    bool softMask = false;         ///< rule R9 (risk E10): an /ExtGState with an /SMask other than /None
    bool spotColour = false;       ///< rule R12 (risk E15): a /Separation or /DeviceN colour space
    bool shadingPattern = false;   ///< proposed rule R10 (risk E8): a pattern of /PatternType 2
    /// What the scan could not examine (an unresolved reference, an object of the wrong kind, nesting too deep, too
    /// many objects, a stream that cannot be decoded). A page with an entry here is refused: an incomplete scan
    /// must not count as a clean one (review of 2027-01-01, A3-H3).
    QStringList incomplete;
};

/// Looks at everything the content of the page can reach.
PageFindings scanPage(const pdf::PDFDocument* document, const pdf::PDFPage* page);

} // namespace pdfninja
