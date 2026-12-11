// PDF Ninja - icons drawn by the program (sharp at every scale, in the text color of the current palette)
// SPDX-License-Identifier: MIT
#pragma once

#include <QIcon>

namespace pdfninja
{

/// A page with a curved arrow around it, turning clockwise (\p clockwise) or counter-clockwise.
QIcon rotateIcon(bool clockwise);
/// Scan corners around lines of text: text recognition (OCR).
QIcon ocrIcon();

} // namespace pdfninja
