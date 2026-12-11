// PDF Ninja - local text recognition
// SPDX-License-Identifier: MIT
#pragma once

#include <QRect>
#include <QString>

#include <atomic>
#include <memory>
#include <vector>

class QImage;

namespace pdfninja
{

/// Recognition profile of a searchable export. Every profile runs locally with bundled models.
enum class OcrProfile
{
    Standard,  ///< German and English (tessdata_fast), the recognizer of PDF Ninja 1.1
    Science    ///< first-party science model: German and English text with formulas, charges, arrows, Greek letters
};

/// Stable name of the profile ("standard", "science"), used by the test tool and in reports.
QString ocrProfileName(OcrProfile profile);
/// Profile for a name of ocrProfileName(); false when the name is unknown.
bool ocrProfileFromName(const QString& name, OcrProfile* profile);

struct OcrWord
{
    QString text;
    QRect bounds;  ///< Device pixels (top-left origin), in reading order.
    bool startsLine = false;
};

class OcrEngine
{
public:
    explicit OcrEngine(OcrProfile profile = OcrProfile::Standard);
    ~OcrEngine();

    OcrProfile profile() const;
    bool initialize();
    bool recognize(const QImage& image, int dpi, const std::atomic_bool* cancel, std::vector<OcrWord>& words);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace pdfninja
