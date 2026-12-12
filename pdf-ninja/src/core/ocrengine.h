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

/// What the page image itself shows at a place where the two readings disagree (profile Science, RC4). Compares glyphs
/// only with other glyphs of the same page; knows nothing about words or formulas. Keeps references to its arguments.
class PageEvidence
{
public:
    /// \p gray: the page (Format_Grayscale8, dark ink on light paper) both readings were made from.
    PageEvidence(const QImage& gray, const std::vector<OcrCandidate>& standard, const std::vector<OcrCandidate>& science);
    ~PageEvidence();

    /// True if the glyph in \p box looks like the letter \p letter as this page prints it elsewhere: it matches one of
    /// those glyphs as closely as they match each other. False also when the page has too few of them to tell.
    bool showsLetter(const QRect& box, QChar letter) const;
    /// True if the character \p symbol of \p word stands on the baseline in full height, like the ordinary digit before
    /// it. False for a raised or lowered character, and when the image does not tell.
    bool standsOnBaseline(const OcrCandidate& word, size_t symbol) const;

private:
    struct Private;
    std::unique_ptr<Private> d;
};

/// The combination of the standard and the science reading of the profile Science (ocrengine.cpp). Deterministic and
/// independent of Tesseract; exposed for unit tests. Without \p page, places only the image can decide stay as the
/// science model read them.
std::vector<OcrWord> combineReadings(const std::vector<OcrCandidate>& standard, const std::vector<OcrCandidate>& science,
                                     const PageEvidence* page = nullptr);

/// Plausibility check of one word of the science reading against the standard words at the same place (ocrengine.cpp,
/// rules RC3 and RC4): returns false for character sequences that printed scientific text does not contain. An unusual
/// position alone does not change a Greek letter (pKα, αKG, λmax stay); it becomes the Latin look-alike the standard
/// reading has there only when \p page shows that letter, or between two Latin letters. Exposed for unit tests.
bool normalizeScienceWord(OcrCandidate& word, const std::vector<const OcrCandidate*>& standardWords,
                          const PageEvidence* page = nullptr);

/// The arrow (→, ← or ↔) that the ink in \p box of the grayscale page image shows, if it is a long stroke with a head
/// of slanted strokes above and below it; nothing for dashes, minus signs, "=", "⇌", short marks and the straight
/// crossings of table rules. Exposed for unit tests.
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
