// PDF Ninja - Tesseract backend
// SPDX-License-Identifier: MIT
#include "ocrengine.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <set>


#include <tesseract/baseapi.h>
#include <tesseract/ocrclass.h>

static void initializeOcrResources()
{
    static const bool registered = []
    {
        Q_INIT_RESOURCE(pdf_ninja_ocr_models);
        return true;
    }();
    Q_UNUSED(registered);
}

namespace pdfninja
{

static bool readEmbeddedModel(const char* path, std::vector<char>* output, std::initializer_list<const char*> allowed)
{
    const QString name = QDir::fromNativeSeparators(QString::fromUtf8(path)).section(QLatin1Char('/'), -1);
    if (std::none_of(allowed.begin(), allowed.end(), [&name](const char* file) { return name == QLatin1String(file); }))
    {
        return false;
    }
    QFile file(QStringLiteral(":/pdf-ninja/ocr/") + name);
    if (!file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    const QByteArray data = file.readAll();
    output->assign(data.cbegin(), data.cend());
    return !data.isEmpty();
}

static bool readStandardModel(const char* path, std::vector<char>* output)
{
    return readEmbeddedModel(path, output, { "deu.traineddata", "eng.traineddata" });
}

static bool readScienceModel(const char* path, std::vector<char>* output)
{
    return readEmbeddedModel(path, output, { "sci.traineddata" });
}

QString ocrProfileName(OcrProfile profile)
{
    switch (profile)
    {
    case OcrProfile::Science:
        return QStringLiteral("science");
    case OcrProfile::Standard:
        break;
    }
    return QStringLiteral("standard");
}

bool ocrProfileFromName(const QString& name, OcrProfile* profile)
{
    for (const OcrProfile candidate : { OcrProfile::Standard, OcrProfile::Science })
    {
        if (name == ocrProfileName(candidate))
        {
            *profile = candidate;
            return true;
        }
    }
    return false;
}

// The characters the science model can write and the standard models cannot (the alphabet of sci.traineddata minus
// the alphabets of deu and eng of tessdata_fast). Only these decide between the two readings of a word.
static const QString& scienceCharacters()
{
    static const QString characters =
        QStringLiteral("±²³·¹×÷ΔΘΛΠΣΦΩαβγδεηθκλμνπρστφχψω–‰⁰⁴⁵⁶⁷⁸⁹⁺⁻ⁿ₀₁₂₃₄₅₆₇₈₉₊₋←→↔⇄⇌−√∞≈≠≤≥");
    return characters;
}

static bool isScienceCharacter(QChar c)
{
    return scienceCharacters().contains(c);
}

// A standard word at or above this confidence (0-100) that contains a letter or a digit is kept even when the science
// reading of the same place has science characters: prose stays as the standard profile reads it. A word of
// punctuation only (">" or "—" where an arrow is printed) is not protected. Tuned on the dev split only
// (docs/ADVANCED_OCR_BENCHMARK.md).
static constexpr float confidentStandardWord = 92.0f;

// Minimum confidence of every science word that replaces standard words or fills a place only the science model read
// (review GPT-06). Science words read from graphics, specks and drawings come out with a confidence near 0; correct
// formula words rarely do. Tuned on the dev split and the false-positive set only (docs/ADVANCED_OCR_CORRECTIVE_ACTIONS.md).
static constexpr float scienceMinimumConfidence = 1.0f;

static bool isLatinLetter(QChar c)
{
    return c.isLetter() && c.script() == QChar::Script_Latin;
}

static bool isArrow(QChar c)
{
    return QStringLiteral("←→↔⇄⇌").contains(c);
}

static bool isSign(QChar c)
{
    return QStringLiteral("⁺⁻+-−").contains(c);
}

// The Latin letters a Greek letter is mistaken for (and the reverse) in print: a Greek letter in an unusual position
// becomes the letter the standard reading has there only when it is one of these.
static QString latinLookAlikes(QChar greek)
{
    switch (greek.unicode())
    {
    case 0x03B1: return QStringLiteral("a");   // α
    case 0x03B2: return QStringLiteral("ßB");  // β
    case 0x03B3: return QStringLiteral("yv");  // γ
    case 0x03B5: return QStringLiteral("e");   // ε
    case 0x03B7: return QStringLiteral("n");   // η
    case 0x03B9: return QStringLiteral("i");   // ι
    case 0x03BA: return QStringLiteral("k");   // κ
    case 0x03BC: return QStringLiteral("u");   // μ
    case 0x03BD: return QStringLiteral("v");   // ν
    case 0x03BF: return QStringLiteral("o");   // ο
    case 0x03C1: return QStringLiteral("p");   // ρ
    case 0x03C3: return QStringLiteral("o");   // σ
    case 0x03C4: return QStringLiteral("tr");  // τ
    case 0x03C5: return QStringLiteral("uv");  // υ
    case 0x03C7: return QStringLiteral("x");   // χ
    case 0x03C9: return QStringLiteral("w");   // ω
    default: return QString();
    }
}

// Where a lowercase Greek letter stands in printed scientific text. Usual: alone (α, λ = 589 nm), before a hyphen or
// bracket (σ-Bindung, β-Carotin, ρ(H₂O)), μ as the unit prefix before a Latin letter (μmol, μg), or after an atom symbol
// as a partial charge with its sign (Hδ⁺, Clδ⁻). Unusual, but printed (pKα, αKG, λmax, εr, nπ*) as well as misread (ρH,
// αus): next to a Latin letter on one side; only the page image can tell (review RC3 A2-H1). Between two Latin letters
// (NαOH, Lδösung) the standard reading decides. Uppercase Greek (ΔH, ΔT, kΩ) is not restricted.
enum class GreekPlace
{
    Usual,
    Unusual,
    BetweenLatin
};

static GreekPlace greekPlace(const QString& text, qsizetype i)
{
    const bool latinBefore = i > 0 && isLatinLetter(text.at(i - 1));
    const bool latinAfter = i + 1 < text.size() && isLatinLetter(text.at(i + 1));
    const bool signAfter = i + 1 < text.size() && isSign(text.at(i + 1));
    if (latinBefore && latinAfter)
    {
        return GreekPlace::BetweenLatin;
    }
    if (latinBefore)
    {
        return signAfter ? GreekPlace::Usual : GreekPlace::Unusual;
    }
    if (latinAfter)
    {
        return text.at(i) == QChar(0x03BC) && text.at(i + 1).isLower() ? GreekPlace::Usual : GreekPlace::Unusual;
    }
    return GreekPlace::Usual;
}

// Prepares the characters of a word for checks by position in the text: characters without text are dropped (review RC3
// A3-L1). Returns the offset of every character in the text (UTF-16), or nothing when the characters do not spell the
// word; such a word is left as it was read.
static std::vector<qsizetype> alignSymbols(OcrCandidate& word)
{
    std::erase_if(word.symbols, [](const OcrSymbol& symbol) { return symbol.text.isEmpty(); });
    std::vector<qsizetype> offsets;
    QString spelled;
    for (const OcrSymbol& symbol : word.symbols)
    {
        offsets.push_back(spelled.size());
        spelled += symbol.text;
    }
    return spelled == word.text ? offsets : std::vector<qsizetype>();
}

// True if the standard reading has two different characters at the places of \p a and \p b, each covered for the most
// part by its own box: two printed characters, not one read twice (ΔE in ΔEN).
static bool standardReadsTwo(const QRect& a, const QRect& b, const std::vector<const OcrCandidate*>& standardWords)
{
    const auto covered = [&standardWords](const QRect& box) -> const OcrSymbol*
    {
        const OcrSymbol* best = nullptr;
        int widest = 0;
        for (const OcrCandidate* w : standardWords)
        {
            for (const OcrSymbol& symbol : w->symbols)
            {
                const QRect common = symbol.bounds.intersected(box);
                if (!common.isEmpty() && common.width() > widest)
                {
                    widest = common.width();
                    best = &symbol;
                }
            }
        }
        return best && widest * 5 >= best->bounds.width() * 3 ? best : nullptr;
    };
    const OcrSymbol* first = covered(a);
    const OcrSymbol* second = covered(b);
    return first && second && first != second;
}

// One printed character read twice: the science model sometimes writes two labels for one glyph ("σg", "βB", "→+",
// "→↔", "⇄⇌"). Their boxes lie on top of each other (horizontally at least 40 % of the narrower one, vertically at
// least half of the lower one); neighbouring characters, and a subscript under a superscript (SO₄²⁻), do not. Never
// taken for one character: a letter and the subscript or superscript tucked under or over it (HNO₃, Fe³⁺), two
// characters that are not science characters (the boxes of neighbouring letters overlap too), and two characters with
// evidence of two glyphs (review RC3 A2-M2): boxes of about the same size whose centres lie clearly apart (ΔT, ³⁺ set
// tightly), or two characters of the standard reading at their places. The science character stays; of two subscripts
// or superscripts the more confident one; of two other science characters the wider one (the glyph read in full).
// Returns the boxes of the Greek letters the model also read as a Latin look-alike ("aα" for one glyph).
static std::vector<QRect> removeDoubleReadings(OcrCandidate& word, const std::vector<const OcrCandidate*>& standardWords)
{
    std::vector<QRect> unsure;
    std::vector<qsizetype> offsets = alignSymbols(word);
    for (size_t i = 0; i + 1 < offsets.size();)
    {
        const OcrSymbol& a = word.symbols[i];
        const OcrSymbol& b = word.symbols[i + 1];
        const int across = std::min(a.bounds.right(), b.bounds.right()) - std::max(a.bounds.left(), b.bounds.left());
        const int down = std::min(a.bounds.bottom(), b.bounds.bottom()) - std::max(a.bounds.top(), b.bounds.top());
        static const QString scripts = QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻ⁿ₀₁₂₃₄₅₆₇₈₉₊₋");
        const int taller = std::max(a.bounds.height(), b.bounds.height());
        const int wider = std::max(a.bounds.width(), b.bounds.width());
        // About the same size: a sliver on the edge of a wide glyph ("⇌f", "=≈") is a part of it, not a neighbour.
        const bool sameSize = std::min(a.bounds.height(), b.bounds.height()) * 4 >= taller * 3 &&
                              std::abs(a.bounds.top() - b.bounds.top()) * 4 <= taller &&
                              std::min(a.bounds.width(), b.bounds.width()) * 5 >= wider * 3;
        // Distance of the centres (doubled, to stay in integers): at least 40 % of the wider box.
        const int apart = std::abs((a.bounds.left() + a.bounds.right()) - (b.bounds.left() + b.bounds.right()));
        const bool twoCentres = sameSize && apart * 5 >= wider * 4;
        const bool same = a.text.size() == 1 && b.text.size() == 1 &&
                          scripts.contains(a.text.at(0)) == scripts.contains(b.text.at(0)) &&
                          across * 5 >= std::min(a.bounds.width(), b.bounds.width()) * 2 &&
                          down * 2 >= std::min(a.bounds.height(), b.bounds.height()) && !twoCentres &&
                          !standardReadsTwo(a.bounds, b.bounds, standardWords);
        const bool scienceA = same && isScienceCharacter(a.text.at(0));
        const bool scienceB = same && isScienceCharacter(b.text.at(0));
        if (!same || !(scienceA || scienceB))
        {
            ++i;
            continue;
        }
        const bool bothScripts = scripts.contains(a.text.at(0)) && scripts.contains(b.text.at(0));
        const size_t drop = scienceA != scienceB ? (scienceA ? i + 1 : i)
                            : bothScripts       ? (a.confidence >= b.confidence ? i + 1 : i)
                                                : (a.bounds.width() >= b.bounds.width() ? i + 1 : i);
        const OcrSymbol& kept = drop == i ? b : a;
        if (latinLookAlikes(kept.text.at(0)).contains(word.symbols[drop].text))
        {
            unsure.push_back(kept.bounds);
        }
        word.text.remove(offsets[drop], word.symbols[drop].text.size());
        word.symbols.erase(word.symbols.begin() + qsizetype(drop));
        offsets = alignSymbols(word);
    }
    return unsure;
}

bool normalizeScienceWord(OcrCandidate& word, const std::vector<const OcrCandidate*>& standardWords, const PageEvidence* page)
{
    QString& text = word.text;
    const std::vector<QRect> unsure = removeDoubleReadings(word, standardWords);
    const std::vector<qsizetype> offsets = alignSymbols(word);
    for (qsizetype i = 0; i < text.size(); ++i)
    {
        const QChar c = text.at(i);
        const GreekPlace place = c.isLower() && c.script() == QChar::Script_Greek ? greekPlace(text, i) : GreekPlace::Usual;
        if (place != GreekPlace::Usual)
        {
            // The character the standard reading has at the same place (it covers at least 40 % of the Greek letter).
            QChar other;
            QRect box;
            const auto at = std::find(offsets.begin(), offsets.end(), i);
            if (at != offsets.end())
            {
                box = word.symbols[size_t(at - offsets.begin())].bounds;
                qint64 best = 0;
                for (const OcrCandidate* w : standardWords)
                {
                    for (const OcrSymbol& symbol : w->symbols)
                    {
                        const QRect common = symbol.bounds.intersected(box);
                        const qint64 area = common.isEmpty() ? 0 : qint64(common.width()) * common.height();
                        if (area > best && symbol.text.size() == 1)
                        {
                            best = area;
                            other = symbol.text.at(0);
                        }
                    }
                }
                if (best * 5 < qint64(box.width()) * box.height() * 2)
                {
                    other = QChar();
                }
            }
            const QString lookAlikes = latinLookAlikes(c);
            const bool lookAlike = !other.isNull() && lookAlikes.contains(other);
            const bool shown = !other.isNull() && page && page->showsLetter(box, other);
            // Both models read the Latin letter there, the science model next to the Greek one.
            const bool bothRead = lookAlike && std::find(unsure.begin(), unsure.end(), box) != unsure.end();
            if (lookAlike && (shown || bothRead || place == GreekPlace::BetweenLatin))
            {
                text[i] = other;
                word.symbols[size_t(at - offsets.begin())].text = QString(other);
            }
            else if (place == GreekPlace::BetweenLatin || shown || (!other.isNull() && !lookAlike && !lookAlikes.isEmpty()))
            {
                // Between Latin letters without a look-alike to fall back to; or the page shows another letter there; or
                // the standard reading has a letter this Greek one is not mistaken for, so the readings contradict.
                return false;
            }
            // Otherwise only the position speaks against the Greek letter: it stays.
        }
        else if (c == QChar(0x221A))   // √: an operand follows in the word, or the word ends (see the caller)
        {
            if (i + 1 < text.size() && !(text.at(i + 1).isLetterOrNumber() || text.at(i + 1) == u'('))
            {
                return false;
            }
        }
        else if (isArrow(c) || c == QChar(0x2212))   // arrows, minus sign: not next to +, -, = or another arrow
        {
            for (const qsizetype n : { i - 1, i + 1 })
            {
                if (n >= 0 && n < text.size() &&
                    (text.at(n) == u'+' || text.at(n) == u'-' || text.at(n) == u'=' || isArrow(text.at(n))))
                {
                    return false;
                }
            }
        }
    }
    return true;
}

// ---- evidence from the page image ----

namespace
{
constexpr int glyphGrid = 24;
constexpr int inkLevel = 155;   // gray values below are ink

/// The ink of one character, scaled to a fixed grid, without its mean and with unit length: the sum of the products of
/// two of them is their correlation (1: same shape).
struct Glyph
{
    QSize size;
    std::vector<float> cells;

    bool isValid() const { return !cells.empty(); }
};

/// Box of the ink inside \p box; null when there is none.
QRect inkBounds(const QImage& gray, const QRect& box)
{
    const QRect area = box.intersected(gray.rect());
    QRect ink;
    for (int y = area.top(); y <= area.bottom(); ++y)
    {
        const uchar* line = gray.constScanLine(y);
        for (int x = area.left(); x <= area.right(); ++x)
        {
            if (line[x] < inkLevel)
            {
                ink = ink.united(QRect(x, y, 1, 1));
            }
        }
    }
    return ink;
}

/// The source pixels of every grid cell along one axis, with their shares (area average).
std::vector<std::vector<std::pair<int, float>>> gridWeights(int length)
{
    std::vector<std::vector<std::pair<int, float>>> weights(static_cast<size_t>(glyphGrid));
    for (int i = 0; i < glyphGrid; ++i)
    {
        const double from = double(i) * length / glyphGrid;
        const double to = double(i + 1) * length / glyphGrid;
        for (int j = int(from); j < length && j < to; ++j)
        {
            const double share = std::min(to, j + 1.0) - std::max(from, double(j));
            if (share > 0)
            {
                weights[size_t(i)].emplace_back(j, float(share / (to - from)));
            }
        }
    }
    return weights;
}

Glyph readGlyph(const QImage& gray, const QRect& box)
{
    const QRect ink = inkBounds(gray, box);
    if (ink.width() < 4 || ink.height() < 4)
    {
        return {};
    }
    const auto across = gridWeights(ink.width());
    const auto down = gridWeights(ink.height());
    Glyph glyph{ ink.size(), {} };
    glyph.cells.reserve(size_t(glyphGrid) * glyphGrid);
    double sum = 0.0;
    for (const auto& rows : down)
    {
        for (const auto& columns : across)
        {
            float value = 0.0f;
            for (const auto& [y, wy] : rows)
            {
                const uchar* line = gray.constScanLine(ink.top() + y);
                for (const auto& [x, wx] : columns)
                {
                    value += wy * wx * float(255 - line[ink.left() + x]);
                }
            }
            glyph.cells.push_back(value);
            sum += value;
        }
    }
    const double mean = sum / double(glyph.cells.size());
    double squares = 0.0;
    for (float& cell : glyph.cells)
    {
        cell = float(cell - mean);
        squares += double(cell) * cell;
    }
    if (squares < 1.0)
    {
        return {};   // a filled box: no shape
    }
    for (float& cell : glyph.cells)
    {
        cell = float(cell / std::sqrt(squares));
    }
    return glyph;
}

/// Correlation of two glyphs of about the same size; 0 for different sizes (another font size, an index).
double similarity(const Glyph& a, const Glyph& b)
{
    if (std::abs(a.size.height() - b.size.height()) > std::max(2.0, 0.12 * a.size.height()) ||
        std::abs(a.size.width() - b.size.width()) > std::max(2.0, 0.15 * a.size.width()))
    {
        return 0.0;
    }
    double sum = 0.0;
    for (size_t i = 0; i < a.cells.size(); ++i)
    {
        sum += double(a.cells[i]) * b.cells[i];
    }
    return sum;
}
} // namespace

struct PageEvidence::Private
{
    struct Sample
    {
        QRect box;
        Glyph glyph;
    };

    const QImage& gray;
    const std::vector<OcrCandidate>& standard;
    const std::vector<OcrCandidate>& science;
    std::map<QChar, std::vector<Sample>> samples;   // per letter, read on demand

    // Glyphs of this page that certainly are \p letter. The standard model reads a printed Greek letter as its Latin
    // look-alike with full confidence, so its word alone is not enough: either both models read the letter, or it
    // stands between lowercase letters inside a confident prose word (no Greek letter does).
    const std::vector<Sample>& samplesOf(QChar letter)
    {
        const auto known = samples.find(letter);
        if (known != samples.end())
        {
            return known->second;
        }
        std::vector<Sample>& found = samples[letter];
        std::vector<QRect> confirmed;
        for (const OcrCandidate& word : science)
        {
            for (const OcrSymbol& symbol : word.symbols)
            {
                if (symbol.text == letter && symbol.confidence >= 90.0f)
                {
                    confirmed.push_back(symbol.bounds);
                }
            }
        }
        const auto lowercase = [](const OcrSymbol& symbol)
        {
            return symbol.text.size() == 1 && isLatinLetter(symbol.text.at(0)) && symbol.text.at(0).isLower();
        };
        for (const OcrCandidate& word : standard)
        {
            for (size_t i = 0; i < word.symbols.size() && found.size() < 60; ++i)
            {
                const OcrSymbol& symbol = word.symbols[i];
                if (symbol.text != letter || symbol.confidence < 95.0f)
                {
                    continue;
                }
                const bool inside = word.confidence >= confidentStandardWord && i > 0 && i + 1 < word.symbols.size() &&
                                    lowercase(word.symbols[i - 1]) && lowercase(symbol) && lowercase(word.symbols[i + 1]);
                const bool both = !inside && std::any_of(confirmed.begin(), confirmed.end(), [&symbol](const QRect& box)
                {
                    const QRect common = box.intersected(symbol.bounds);
                    return !common.isEmpty() && qint64(common.width()) * common.height() * 5 >=
                                                    qint64(symbol.bounds.width()) * symbol.bounds.height() * 4;
                });
                if (inside || both)
                {
                    Glyph glyph = readGlyph(gray, symbol.bounds);
                    if (glyph.isValid())
                    {
                        found.push_back({ symbol.bounds, std::move(glyph) });
                    }
                }
            }
        }
        return found;
    }
};

PageEvidence::PageEvidence(const QImage& gray, const std::vector<OcrCandidate>& standard,
                           const std::vector<OcrCandidate>& science)
    : d(new Private{ gray, standard, science, {} })
{
}

PageEvidence::~PageEvidence() = default;

bool PageEvidence::showsLetter(const QRect& box, QChar letter) const
{
    // Fonts differ in how close α and a, ρ and p are, and scans in how much two prints of one letter differ. The limit
    // is therefore the page's own: the glyph must match a sample about as well as that sample matches another one.
    constexpr double lowest = 0.85;
    constexpr double margin = 0.03;
    const Glyph glyph = readGlyph(d->gray, box);
    if (!glyph.isValid())
    {
        return false;
    }
    const std::vector<Private::Sample>& samples = d->samplesOf(letter);
    double best = 0.0;
    double limit = 1.0;
    for (size_t i = 0; i < samples.size(); ++i)
    {
        if (samples[i].box.intersects(box))
        {
            continue;   // the glyph in question itself
        }
        const double match = similarity(glyph, samples[i].glyph);
        if (match <= best)
        {
            continue;
        }
        double own = 0.0;
        for (size_t k = 0; k < samples.size(); ++k)
        {
            if (k != i && !samples[k].box.intersects(box))
            {
                own = std::max(own, similarity(samples[i].glyph, samples[k].glyph));
            }
        }
        if (own >= lowest)
        {
            best = match;
            limit = std::max(lowest, own - margin);
        }
    }
    return best >= limit;
}

bool PageEvidence::standsOnBaseline(const OcrCandidate& word, size_t symbol) const
{
    for (size_t i = std::min(symbol, word.symbols.size()); i-- > 0;)
    {
        const QString& text = word.symbols[i].text;
        if (text.size() != 1 || text.at(0) < u'0' || text.at(0) > u'9')
        {
            continue;
        }
        const QRect digit = inkBounds(d->gray, word.symbols[i].bounds);
        const QRect ink = symbol < word.symbols.size() ? inkBounds(d->gray, word.symbols[symbol].bounds) : QRect();
        const int tolerance = std::max(1, digit.height() * 15 / 100);
        return !digit.isEmpty() && !ink.isEmpty() && std::abs(ink.top() - digit.top()) <= tolerance &&
               std::abs(ink.bottom() - digit.bottom()) <= tolerance;
    }
    return false;
}

static bool isOrdinaryNumber(const QString& text)
{
    static const QRegularExpression number(QStringLiteral("^[0-9]+([.,][0-9]+)*$"));
    return number.match(text).hasMatch();
}

// The words joined without spaces, subscript and superscript digits and signs as ordinary characters (10²³ → 1023),
// or left out (\p keepScripts false: 10⁻⁴ → 10).
static QString flattened(const std::vector<const OcrCandidate*>& words, bool keepScripts = true)
{
    static const QString scripts = QStringLiteral("₀₁₂₃₄₅₆₇₈₉⁰¹²³⁴⁵⁶⁷⁸⁹₊₋⁺⁻");
    static const QString plain = QStringLiteral("01234567890123456789+-+-");
    QString out;
    for (const OcrCandidate* w : words)
    {
        for (const QChar c : w->text)
        {
            const qsizetype k = scripts.indexOf(c);
            if (k < 0)
            {
                out += c;
            }
            else if (keepScripts)
            {
                out += plain.at(k);
            }
        }
    }
    return out;
}

// An ordinary number (digits, decimal comma or point) in a group taken from the science reading is written as the
// standard reading has it at the same place, when that is an ordinary number too: the standard models read plain
// numbers more reliably (benchmark, table numbers). Subscripts, superscripts and operators are not numbers here.
static std::optional<QString> standardNumber(const OcrCandidate& scienceWord,
                                             const std::vector<const OcrCandidate*>& standardWords)
{
    QString digits;
    const QRect box = scienceWord.bounds.adjusted(-2, -2, 2, 2);
    std::vector<const OcrSymbol*> inside;
    for (const OcrCandidate* w : standardWords)
    {
        for (const OcrSymbol& symbol : w->symbols)
        {
            if (box.contains(symbol.bounds.center()))
            {
                inside.push_back(&symbol);
            }
        }
    }
    std::sort(inside.begin(), inside.end(), [](const OcrSymbol* a, const OcrSymbol* b)
              { return a->bounds.left() < b->bounds.left(); });
    for (const OcrSymbol* symbol : inside)
    {
        digits += symbol->text;
    }
    if (digits.isEmpty() || !isOrdinaryNumber(digits))
    {
        return std::nullopt;
    }
    return digits;
}

// The science reading of a plain number may also differ from the standard one in its subscripts and superscripts: the
// standard model reads the raised 2 of 10² as any digit (103). The ordinary digits must be the same, one by one, the
// scripts must end the number (0,²5 is a misread 0,75), and the page must not show a differing character as an ordinary
// digit on the baseline (review RC3 A2-M1).
static bool differsInScriptsOnly(const std::vector<const OcrCandidate*>& scienceWords, const QString& standardDigits,
                                 const PageEvidence* page)
{
    qsizetype n = 0;
    bool ordinary = false;
    bool scripts = false;
    for (const OcrCandidate* w : scienceWords)
    {
        const QString digits = flattened({ w });
        if (qsizetype(w->symbols.size()) != w->text.size() || n + digits.size() > standardDigits.size())
        {
            return false;   // the characters do not line up with the digits
        }
        for (qsizetype i = 0; i < digits.size(); ++i, ++n)
        {
            const bool script = digits.at(i) != w->text.at(i);
            const bool equal = digits.at(i) == standardDigits.at(n);
            ordinary = ordinary || (!script && equal);
            if (scripts && !script)
            {
                return false;
            }
            scripts = script;
            if (!equal && (!script || (page && page->standsOnBaseline(*w, size_t(i)))))
            {
                return false;
            }
        }
    }
    return ordinary && n == standardDigits.size();
}

struct OcrEngine::Private
{
    OcrProfile profile = OcrProfile::Standard;
    tesseract::TessBaseAPI api;                          // German and English (both profiles)
    std::unique_ptr<tesseract::TessBaseAPI> science;     // science model (profile Science only)
};

OcrEngine::OcrEngine(OcrProfile profile) : d(std::make_unique<Private>())
{
    d->profile = profile;
}

OcrEngine::~OcrEngine() = default;

OcrProfile OcrEngine::profile() const
{
    return d->profile;
}

bool OcrEngine::initialize()
{
    initializeOcrResources();
    // Only the bundled models are read, from the embedded resources; nothing is loaded from the disk or the network.
    // Tesseract takes a plain function pointer: one reader per model set, each allowing only its own files.
    // Standard: the German and English models of PDF Ninja 1.1. Science: in addition, the first-party model
    // sci.traineddata, fine-tuned from the German tessdata_best model with an extended alphabet (subscripts,
    // superscripts, charges, arrows, Greek letters, operators) on German and English text (docs/ADVANCED_OCR_DESIGN.md).
    if (d->api.Init(nullptr, 0, "deu+eng", tesseract::OEM_LSTM_ONLY, nullptr, 0, nullptr, nullptr, false,
                    &readStandardModel) != 0)
    {
        return false;
    }
    d->api.SetPageSegMode(tesseract::PSM_AUTO);
    if (d->profile == OcrProfile::Science)
    {
        d->science = std::make_unique<tesseract::TessBaseAPI>();
        if (d->science->Init(nullptr, 0, "sci", tesseract::OEM_LSTM_ONLY, nullptr, 0, nullptr, nullptr, false,
                             &readScienceModel) != 0)
        {
            return false;
        }
        d->science->SetPageSegMode(tesseract::PSM_AUTO);
    }
    return true;
}

static bool recognizeWith(tesseract::TessBaseAPI& api, const QImage& gray, int dpi, const std::atomic_bool* cancel,
                          std::vector<OcrCandidate>& words)
{
    api.SetImage(gray.constBits(), gray.width(), gray.height(), 1, int(gray.bytesPerLine()));
    api.SetSourceResolution(dpi);

    tesseract::ETEXT_DESC monitor;
    monitor.cancel_this = const_cast<std::atomic_bool*>(cancel);
    monitor.cancel = [](void* data, int)
    {
        return data && static_cast<const std::atomic_bool*>(data)->load();
    };
    const bool success = api.Recognize(&monitor) == 0 && !(cancel && cancel->load());
    if (success)
    {
        std::unique_ptr<tesseract::ResultIterator> iterator(api.GetIterator());
        if (iterator && !iterator->Empty(tesseract::RIL_SYMBOL))
        {
            // Walk the characters; a word starts at the first character of each word. The characters (with box and
            // confidence) are kept for the checks of the profile Science.
            bool startsLine = true;
            bool inWord = false;
            do
            {
                if (iterator->IsAtBeginningOf(tesseract::RIL_WORD))
                {
                    startsLine = startsLine || iterator->IsAtBeginningOf(tesseract::RIL_TEXTLINE);
                    inWord = false;
                    constexpr auto level = tesseract::RIL_WORD;
                    std::unique_ptr<char[]> utf8(iterator->GetUTF8Text(level));
                    const QString text = QString::fromUtf8(utf8.get()).trimmed();
                    int left = 0, top = 0, right = 0, bottom = 0;
                    if (!text.isEmpty() && iterator->BoundingBox(level, &left, &top, &right, &bottom) &&
                        right > left && bottom > top)
                    {
                        words.push_back({ text, QRect(left, top, right - left, bottom - top), startsLine,
                                          iterator->Confidence(level), int(words.size()), {} });
                        startsLine = false;
                        inWord = true;
                    }
                }
                if (inWord)
                {
                    std::unique_ptr<char[]> utf8(iterator->GetUTF8Text(tesseract::RIL_SYMBOL));
                    int left = 0, top = 0, right = 0, bottom = 0;
                    if (utf8 && iterator->BoundingBox(tesseract::RIL_SYMBOL, &left, &top, &right, &bottom))
                    {
                        words.back().symbols.push_back({ QString::fromUtf8(utf8.get()),
                                                         QRect(left, top, std::max(1, right - left), std::max(1, bottom - top)),
                                                         iterator->Confidence(tesseract::RIL_SYMBOL) });
                    }
                }
            } while (iterator->Next(tesseract::RIL_SYMBOL));
        }
    }
    api.Clear();
    return success;
}

static bool overlaps(const QRect& a, const QRect& b)
{
    const QRect common = a.intersected(b);
    if (common.isEmpty())
    {
        return false;
    }
    const qint64 smaller = std::min(qint64(a.width()) * a.height(), qint64(b.width()) * b.height());
    return qint64(common.width()) * common.height() * 5 >= smaller; // at least 20 % of the smaller box
}

namespace
{
// The standard reading arranged in lines (Tesseract's own line structure: a word that starts a line opens the next).
struct StandardLines
{
    std::vector<int> lineOf;                 // per standard word
    std::vector<std::vector<int>> words;     // per line: standard word indices in reading order
    std::vector<QRect> boxes;                // per line: union of the word boxes

    explicit StandardLines(const std::vector<OcrCandidate>& standard)
    {
        for (int i = 0; i < int(standard.size()); ++i)
        {
            if (words.empty() || standard[size_t(i)].startsLine)
            {
                words.emplace_back();
                boxes.emplace_back();
            }
            lineOf.push_back(int(words.size()) - 1);
            words.back().push_back(i);
            boxes.back() = boxes.back().united(standard[size_t(i)].bounds);
        }
    }
};

int verticalOverlap(const QRect& a, const QRect& b)
{
    return std::min(a.bottom(), b.bottom()) - std::max(a.top(), b.top());
}

int horizontalGap(const QRect& a, const QRect& b)
{
    return std::max(0, std::max(a.left(), b.left()) - std::min(a.right(), b.right()));
}

// A science word placed in a standard line gets the height of the standard word next to it: small characters (≈, ±,
// ·) have boxes only a few pixels high, and viewers that build lines from the positions and sizes of the words (text
// selection, copy, pdftotext) would otherwise put them on a line of their own.
QRect withLineHeight(const QRect& word, const QRect& neighbour)
{
    return QRect(word.left(), neighbour.top(), word.width(), neighbour.height());
}

// The standard word of \p words that overlaps \p box most horizontally, or else the nearest one.
const OcrCandidate* nearestWord(const QRect& box, const std::vector<const OcrCandidate*>& words)
{
    const OcrCandidate* best = nullptr;
    int bestScore = std::numeric_limits<int>::min();
    for (const OcrCandidate* w : words)
    {
        const int score = std::min(box.right(), w->bounds.right()) - std::max(box.left(), w->bounds.left());
        if (score > bestScore)
        {
            bestScore = score;
            best = w;
        }
    }
    return best;
}
} // namespace

// Profile Science: the two readings of the page are grouped by overlapping word boxes (union-find). A group takes the
// words of the science model when one of them contains a science character and the standard model is not confident
// about all of its own words there (confident: confidence of at least 92 and a letter or digit in the word); a group
// whose standard words span more than one line keeps them, and science words below scienceMinimumConfidence are never
// taken. A place only the science model read (no standard word in the group) is taken only when its words contain a
// letter, a digit or a science character and reach that confidence too (review GPT-06). Science words that
// normalizeScienceWord finds implausible count as below that confidence. The decision looks only at characters,
// confidence and geometry, never at what a formula means.
//
// Order (review GPT-04): the standard reading order. A science-only group goes into the standard line it shares the
// height with (nearest such line horizontally, for columns): after the last word left of it, or before the first word.
// A group on no standard line is a missing line: it goes after the last word of the nearest line above it in the same
// column (or before the first word of the nearest line below), and starts a line. Groups at the same place keep the
// order of the science reading.
std::vector<OcrWord> combineReadings(const std::vector<OcrCandidate>& standard, const std::vector<OcrCandidate>& scienceReading,
                                     const PageEvidence* page)
{
    // Implausible science words (normalizeScienceWord, below) count as unsure: their group keeps the standard words, a
    // science-only group is dropped.
    std::vector<OcrCandidate> science = scienceReading;
    // A root sign at the end of a word needs its radicand right behind it: the next word of the science reading on the
    // same line, starting with a letter, digit or bracket within one word height. Otherwise the sign is a printed
    // check mark (✓), which no model here can write.
    for (size_t k = 0; k < science.size(); ++k)
    {
        OcrCandidate& w = science[k];
        if (!w.text.endsWith(QChar(0x221A)))
        {
            continue;
        }
        const OcrCandidate* next = k + 1 < science.size() ? &science[k + 1] : nullptr;
        const bool radicand = next && !next->startsLine && !next->text.isEmpty() &&
                              (next->text.at(0).isLetterOrNumber() || next->text.at(0) == u'(') &&
                              next->bounds.left() - w.bounds.right() <= w.bounds.height() &&
                              verticalOverlap(next->bounds, w.bounds) * 2 >= std::min(next->bounds.height(), w.bounds.height());
        if (!radicand)
        {
            w.confidence = -1.0f;
        }
    }
    const size_t total = standard.size() + science.size();
    std::vector<size_t> parent(total);
    for (size_t i = 0; i < total; ++i)
    {
        parent[i] = i;
    }
    const auto find = [&parent](size_t n)
    {
        while (parent[n] != n)
        {
            parent[n] = parent[parent[n]];
            n = parent[n];
        }
        return n;
    };
    for (size_t i = 0; i < standard.size(); ++i)
    {
        for (size_t j = 0; j < science.size(); ++j)
        {
            if (overlaps(standard[i].bounds, science[j].bounds))
            {
                parent[find(i)] = find(standard.size() + j);
            }
        }
    }
    std::map<size_t, std::pair<std::vector<const OcrCandidate*>, std::vector<const OcrCandidate*>>> groups;
    for (size_t n = 0; n < total; ++n)
    {
        auto& group = groups[find(n)];
        if (n < standard.size())
        {
            group.first.push_back(&standard[n]);
        }
        else
        {
            group.second.push_back(&science[n - standard.size()]);
        }
    }

    const StandardLines lines(standard);
    const auto hasScienceCharacter = [](const OcrCandidate* w)
    {
        return std::any_of(w->text.cbegin(), w->text.cend(), [](QChar c) { return scienceCharacters().contains(c); });
    };
    const auto hasSubstance = [&hasScienceCharacter](const OcrCandidate* w)
    {
        return hasScienceCharacter(w) ||
               std::any_of(w->text.cbegin(), w->text.cend(), [](QChar c) { return c.isLetterOrNumber(); });
    };

    struct Placed
    {
        OcrWord word;
        double anchor = 0.0;
        int order = 0;          // science sequence for groups at the same anchor, else the position in the group
        bool newLine = false;   // a science-only group that forms a missing line
    };
    std::vector<Placed> placed;
    std::set<int> demoted;      // standard words that no longer start their line (a science word was put before them)
    for (auto& [root, group] : groups)
    {
        auto& [standardWords, scienceWords] = group;
        const auto bySequence = [](const OcrCandidate* a, const OcrCandidate* b) { return a->sequence < b->sequence; };
        std::sort(standardWords.begin(), standardWords.end(), bySequence);
        std::sort(scienceWords.begin(), scienceWords.end(), bySequence);

        for (const OcrCandidate* w : scienceWords)
        {
            OcrCandidate& word = science[size_t(w - science.data())];
            if (!normalizeScienceWord(word, standardWords, page))
            {
                word.confidence = -1.0f;
            }
        }
        if (!standardWords.empty())
        {
            const bool special = std::any_of(scienceWords.begin(), scienceWords.end(), hasScienceCharacter);
            const bool confident = std::all_of(standardWords.begin(), standardWords.end(), [](const OcrCandidate* w)
            {
                return w->confidence >= confidentStandardWord &&
                       std::any_of(w->text.cbegin(), w->text.cend(), [](QChar c) { return c.isLetterOrNumber(); });
            });
            const int firstLine = lines.lineOf[size_t(standardWords.front() - standard.data())];
            const bool oneLine = std::all_of(standardWords.begin(), standardWords.end(), [&](const OcrCandidate* w)
            {
                return lines.lineOf[size_t(w - standard.data())] == firstLine;
            });
            const bool sure = std::all_of(scienceWords.begin(), scienceWords.end(),
                                          [](const OcrCandidate* w) { return w->confidence >= scienceMinimumConfidence; });
            // Where the standard reading is a plain number, the science reading is taken only when it has the same
            // digits, read with or without its subscripts and superscripts (10²³ for 1023, 10⁻⁴ for 10), or differs in
            // those only (10² for 103): table borders and stray marks next to numbers make the science model write
            // symbols that are not there ("3 / δ" for 37,5).
            const bool plainNumber = std::all_of(standardWords.begin(), standardWords.end(),
                                                 [](const OcrCandidate* w) { return isOrdinaryNumber(w->text); });
            const QString standardDigits = flattened(standardWords);
            const bool sameDigits = !plainNumber || flattened(scienceWords) == standardDigits ||
                                    flattened(scienceWords, false) == standardDigits ||
                                    differsInScriptsOnly(scienceWords, standardDigits, page);
            const bool takeScience = special && !confident && oneLine && sure && sameDigits;
            const std::vector<const OcrCandidate*>& chosen = takeScience ? scienceWords : standardWords;
            for (size_t k = 0; k < chosen.size(); ++k)
            {
                const bool startsLine = takeScience ? (k == 0 && standardWords.front()->startsLine) : chosen[k]->startsLine;
                // Standard words keep their own place; science words take the place of the first standard word.
                const double anchor = takeScience ? double(standardWords.front()->sequence) : double(chosen[k]->sequence);
                QString text = chosen[k]->text;
                QRect bounds = chosen[k]->bounds;
                if (takeScience)
                {
                    if (isOrdinaryNumber(text))
                    {
                        text = standardNumber(*chosen[k], standardWords).value_or(text);
                    }
                    bounds = withLineHeight(bounds, nearestWord(bounds, standardWords)->bounds);
                }
                placed.push_back({ { text, bounds, startsLine }, anchor, int(k), false });
            }
            continue;
        }

        // Science-only group (review GPT-06): kept only with substance and enough confidence.
        if (!std::any_of(scienceWords.begin(), scienceWords.end(), hasSubstance) ||
            std::any_of(scienceWords.begin(), scienceWords.end(),
                        [](const OcrCandidate* w) { return w->confidence < scienceMinimumConfidence; }))
        {
            continue;
        }
        QRect box;
        for (const OcrCandidate* w : scienceWords)
        {
            box = box.united(w->bounds);
        }
        double anchor = 0.0;
        bool startsLine = false;
        bool newLine = false;
        int sameLine = -1;
        for (int l = 0; l < int(lines.boxes.size()); ++l)
        {
            const int overlap = verticalOverlap(lines.boxes[size_t(l)], box);
            if (overlap * 2 >= std::min(lines.boxes[size_t(l)].height(), box.height()) &&
                (sameLine < 0 || horizontalGap(lines.boxes[size_t(l)], box) < horizontalGap(lines.boxes[size_t(sameLine)], box)))
            {
                sameLine = l;
            }
        }
        std::optional<QRect> neighbour;   // the standard word next to a science-only group in its line (if any)
        if (standard.empty())
        {
            anchor = scienceWords.front()->sequence;
            startsLine = scienceWords.front()->startsLine;
        }
        else if (sameLine >= 0)
        {
            const std::vector<int>& line = lines.words[size_t(sameLine)];
            int before = -1;
            for (const int i : line)
            {
                if (standard[size_t(i)].bounds.center().x() < box.center().x())
                {
                    before = i;
                }
            }
            if (before >= 0)
            {
                anchor = standard[size_t(before)].sequence + 0.5;
            }
            else
            {
                anchor = standard[size_t(line.front())].sequence - 0.5;
                startsLine = standard[size_t(line.front())].startsLine;
                demoted.insert(line.front());
            }
            neighbour = standard[size_t(before >= 0 ? before : line.front())].bounds;
        }
        else
        {
            // A missing line: the nearest standard line above in the same column, else the nearest below.
            int above = -1;
            int below = -1;
            for (int pass = 0; pass < 2 && above < 0 && below < 0; ++pass)
            {
                for (int l = 0; l < int(lines.boxes.size()); ++l)
                {
                    const QRect& b = lines.boxes[size_t(l)];
                    if (pass == 0 && horizontalGap(b, box) > 0)
                    {
                        continue;   // first only lines of the same column
                    }
                    if (b.center().y() < box.center().y())
                    {
                        if (above < 0 || b.bottom() > lines.boxes[size_t(above)].bottom())
                        {
                            above = l;
                        }
                    }
                    else if (below < 0 || b.top() < lines.boxes[size_t(below)].top())
                    {
                        below = l;
                    }
                }
            }
            anchor = above >= 0 ? standard[size_t(lines.words[size_t(above)].back())].sequence + 0.5
                                : standard[size_t(lines.words[size_t(below)].front())].sequence - 0.5;
            newLine = true;
            startsLine = true;
        }
        for (size_t k = 0; k < scienceWords.size(); ++k)
        {
            const bool start = k == 0 ? startsLine : (newLine && scienceWords[k]->startsLine);
            const QRect bounds = neighbour ? withLineHeight(scienceWords[k]->bounds, *neighbour) : scienceWords[k]->bounds;
            placed.push_back({ { scienceWords[k]->text, bounds, start }, anchor, scienceWords[k]->sequence, newLine });
        }
    }
    std::stable_sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b)
    {
        return a.anchor != b.anchor ? a.anchor < b.anchor : a.order < b.order;
    });
    // Several groups of one missing line share the anchor: only the first starts the line, unless the science reading
    // itself starts a new line there.
    for (size_t i = 1; i < placed.size(); ++i)
    {
        if (placed[i].newLine && placed[i - 1].newLine && placed[i].anchor == placed[i - 1].anchor)
        {
            const OcrCandidate* first = nullptr;
            for (const OcrCandidate& w : science)
            {
                if (w.text == placed[i].word.text && w.bounds == placed[i].word.bounds)
                {
                    first = &w;
                    break;
                }
            }
            placed[i].word.startsLine = first && first->startsLine;
        }
    }
    std::vector<OcrWord> words;
    words.reserve(placed.size());
    for (Placed& p : placed)
    {
        words.push_back(std::move(p.word));
    }
    // Standard words before which a science word was put no longer start their line.
    for (const int i : demoted)
    {
        for (OcrWord& w : words)
        {
            if (w.bounds == standard[size_t(i)].bounds && w.text == standard[size_t(i)].text)
            {
                w.startsLine = false;
            }
        }
    }
    return words;
}

namespace
{
/// Ink at one end of a horizontal stroke, column by column from the tip inwards: how far it reaches above and below the
/// stroke.
struct StrokeEnd
{
    std::vector<int> above;
    std::vector<int> below;
};

// One side (above or below the stroke) of an arrowhead: the ink moves away from the stroke step by step from the tip to
// the barb and ends there. The straight crossing of a table rule reaches its full height at once; a round end goes back
// to the stroke as slowly as it came.
bool isSlantedSide(const std::vector<int>& reach, int stroke)
{
    if (reach.empty())
    {
        return false;
    }
    const auto barb = std::max_element(reach.begin(), reach.end());
    const int height = *barb;
    if (height < 2 || height * 4 < stroke * 3)   // both sides together: the head is at least 2.5 × the stroke
    {
        return false;
    }
    if (height == 2)   // an arrow in small print: one step between the tip and the barb
    {
        return std::count(reach.begin(), barb, 1) >= 1 && std::count(barb, reach.end(), 2) <= 2;
    }
    const auto between = [height](int r) { return r * 5 >= height && r * 5 <= height * 4; };
    const auto outwards = std::count_if(reach.begin(), barb, between);
    const auto inwards = std::count_if(barb, reach.end(), between);
    return outwards >= 2 && outwards * 10 >= height * 3 && inwards * 2 <= outwards;
}
} // namespace

std::optional<QString> arrowFromImage(const QImage& gray, const QRect& box)
{
    // A reaction arrow is a long horizontal stroke with a head at one end (→, ←) or both (↔): slanted strokes (or a
    // filled triangle) above and below it that meet at the tip. A dash, hyphen or minus sign has no head, ">" is hardly
    // wider than high, and where table rules meet, the crossing line is straight (review RC3 A2-H2). Measured on the
    // page image itself (Format_Grayscale8, dark ink on light paper).
    const QRect crop = box.adjusted(-1, -1, 1, 1).intersected(gray.rect());
    if (crop.width() < 2 * crop.height() || crop.width() < 12)
    {
        return std::nullopt;
    }
    std::vector<int> first(size_t(crop.width()), -1);
    std::vector<int> last(size_t(crop.width()), -1);
    std::vector<int> runs(size_t(crop.width()), 0);
    for (int x = 0; x < crop.width(); ++x)
    {
        bool inside = false;
        for (int y = 0; y < crop.height(); ++y)
        {
            const bool ink = gray.constScanLine(crop.top() + y)[crop.left() + x] < inkLevel;
            if (ink)
            {
                first[size_t(x)] = first[size_t(x)] < 0 ? y : first[size_t(x)];
                last[size_t(x)] = y;
                runs[size_t(x)] += inside ? 0 : 1;
            }
            inside = ink;
        }
    }
    const qsizetype third = crop.width() / 3;
    const auto median = [third](const std::vector<int>& values)
    {
        std::vector<int> middle(values.begin() + third, values.end() - third);
        std::sort(middle.begin(), middle.end());
        return middle[middle.size() / 2];
    };
    const int top = median(first);
    const int bottom = median(last);
    const qsizetype doubles = std::count_if(runs.begin() + third, runs.end() - third, [](int r) { return r >= 2; });
    if (top < 0 || bottom < top || doubles * 2 > crop.width() - 2 * third)
    {
        return std::nullopt;   // no stroke in the middle, or two strokes (=, ⇌): left as read
    }
    const int stroke = bottom - top + 1;
    // The outer third of the columns, from the first column with ink inwards.
    const auto strokeEnd = [&](bool right)
    {
        StrokeEnd end;
        for (qsizetype i = 0; i < third; ++i)
        {
            const size_t x = size_t(right ? crop.width() - 1 - i : i);
            if (first[x] >= 0)
            {
                end.above.push_back(std::max(0, top - first[x]));
                end.below.push_back(std::max(0, last[x] - bottom));
            }
        }
        return end;
    };
    const auto isHead = [stroke](const StrokeEnd& end)
    {
        return isSlantedSide(end.above, stroke) && isSlantedSide(end.below, stroke);
    };
    const auto isPlain = [stroke](const StrokeEnd& end)   // at most 1.6 × the stroke
    {
        for (size_t i = 0; i < end.above.size(); ++i)
        {
            if ((end.above[i] + end.below[i]) * 5 > stroke * 3)
            {
                return false;
            }
        }
        return true;
    };
    const StrokeEnd left = strokeEnd(false);
    const StrokeEnd right = strokeEnd(true);
    if (isHead(right))
    {
        return isHead(left) ? std::optional(QStringLiteral("↔")) : isPlain(left) ? std::optional(QStringLiteral("→")) : std::nullopt;
    }
    if (isHead(left) && isPlain(right))
    {
        return QStringLiteral("←");
    }
    return std::nullopt;
}

bool OcrEngine::recognize(const QImage& image, int dpi, const std::atomic_bool* cancel, std::vector<OcrWord>& words)
{
    words.clear();
    if (image.isNull() || (cancel && cancel->load()))
    {
        return false;
    }
    const QImage gray = image.convertToFormat(QImage::Format_Grayscale8);
    if (gray.isNull())
    {
        return false;
    }
    std::vector<OcrCandidate> standard;
    if (!recognizeWith(d->api, gray, dpi, cancel, standard))
    {
        return false;
    }
    if (!d->science)
    {
        for (OcrCandidate& w : standard)
        {
            words.push_back({ std::move(w.text), w.bounds, w.startsLine });
        }
        return true;
    }
    std::vector<OcrCandidate> science;
    if (!recognizeWith(*d->science, gray, dpi, cancel, science))
    {
        return false;
    }
    const PageEvidence evidence(gray, standard, science);
    words = combineReadings(standard, science, &evidence);
    // Words read as dashes, ">" or a wrong arrow are checked against the page image: a long stroke with a head of
    // slanted strokes is a reaction arrow (profile Science only; docs/ADVANCED_OCR_RC3.md, docs/ADVANCED_OCR_RC4.md).
    for (OcrWord& w : words)
    {
        static const QString dashes = QStringLiteral("-–—−~>→←↔+");
        const bool dashLike = !w.text.isEmpty() && w.text.size() <= 4 &&
                              std::all_of(w.text.cbegin(), w.text.cend(), [](QChar c) { return dashes.contains(c); });
        if (dashLike)
        {
            if (const auto arrow = arrowFromImage(gray, w.bounds))
            {
                w.text = *arrow;
            }
        }
    }
    return true;
}

} // namespace pdfninja
