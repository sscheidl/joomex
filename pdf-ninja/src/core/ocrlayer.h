// PDF Ninja - searchable text layer for exported PDF pages
// SPDX-License-Identifier: MIT
#pragma once

#include <QHash>
#include <QList>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>

namespace pdf
{
class PDFDocument;
}

namespace pdfninja
{

/// Recognize the final page images, skip pages with existing text, and keep the original page graphics.
/// \p recognizedText receives the characters of the words written on each page, for the check after writing.
QString addOcrLayers(std::shared_ptr<pdf::PDFDocument>& document, QList<int>& recognizedPages,
                     QHash<int, QString>& recognizedText, const std::function<void(int)>& pageStarted,
                     const std::atomic_bool* cancel);

/// Verify the content and resources of pages with a new OCR layer after writing and reopening.
bool verifyOcrLayer(const pdf::PDFDocument& expected, const pdf::PDFDocument& written, int index);

} // namespace pdfninja
