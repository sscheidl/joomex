// PDF Ninja - local text recognition
// SPDX-License-Identifier: MIT
#pragma once

#include <QRect>
#include <QString>

#include <atomic>
#include <memory>
#include <optional>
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

/// One character of a recognized word with its box (device pixels) and Tesseract's confidence (0-100).
struct OcrSymbol
{
    QString text;
    QRect bounds;
    float confidence = 0.0f;
};

/// One word of one reading of a page, as the profile Science combines them (exposed for unit tests).
struct OcrCandidate
{
    QString text;
    QRect bounds;
    bool startsLine = false;
    float confidence = 0.0f;  ///< Tesseract word confidence, 0-100
    int sequence = 0;         ///< position in the reading order of its own reading
    std::vector<OcrSymbol> symbols; ///< the characters of the word (may be empty in tests)
};

/// The combination of the standard and the science reading of the profile Science (ocrengine.cpp). Deterministic and
/// independent of Tesseract; exposed for unit tests.
std::vector<OcrWord> combineReadings(const std::vector<OcrCandidate>& standard, const std::vector<OcrCandidate>& science);

/// Plausibility check of one word of the science reading against the standard words at the same place (ocrengine.cpp,
/// rules RC3): returns false for character sequences that printed scientific text does not contain; a Greek letter in a
/// position Greek letters do not take becomes the Latin letter the standard reading has there, when that is its
/// look-alike. Exposed for unit tests.
bool normalizeScienceWord(OcrCandidate& word, const std::vector<const OcrCandidate*>& standardWords);

/// The arrow (→, ← or ↔) that the ink in \p box of the grayscale page image shows, if it is a long stroke with a
/// head; nothing for dashes, minus signs, "=", "⇌" and short marks. Exposed for unit tests.
std::optional<QString> arrowFromImage(const QImage& gray, const QRect& box);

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
