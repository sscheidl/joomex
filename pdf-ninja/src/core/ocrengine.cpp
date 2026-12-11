// PDF Ninja - Tesseract backend
// SPDX-License-Identifier: MIT
#include "ocrengine.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QRegularExpression>

#include <algorithm>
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

// The Latin letters a Greek letter is mistaken for (and the reverse) in print: a Greek letter in a position Greek
// letters do not take becomes the letter the standard reading has there only when it is one of these.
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

// Where a lowercase Greek letter stands in printed scientific text: alone (α, λ = 589 nm), before a hyphen or bracket
// (σ-Bindung, β-Carotin, ρ(H₂O)), μ as the unit prefix before a Latin letter (μmol, μg), or after an atom symbol as a
// partial charge with its sign (Hδ⁺, Clδ⁻). It does not stand between Latin letters (NαOH, Lδösung), directly before a
// Latin capital (ρH), before the rest of a Latin word (αus), or after a Latin letter without a sign (waτ). Uppercase
// Greek (ΔH, ΔT, kΩ) is not restricted.
static bool greekInPlace(const QString& text, qsizetype i)
{
    const QChar c = text.at(i);
    const bool latinBefore = i > 0 && isLatinLetter(text.at(i - 1));
    const bool latinAfter = i + 1 < text.size() && isLatinLetter(text.at(i + 1));
    const bool signAfter = i + 1 < text.size() && isSign(text.at(i + 1));
    if (latinBefore)
    {
        return signAfter;
    }
    if (latinAfter)
    {
        return c == QChar(0x03BC) && text.at(i + 1).isLower();   // μ before a lowercase unit letter
    }
    return true;
}

static bool isScienceCharacter(QChar c);

// One printed character read twice: the science model sometimes writes two labels for one glyph ("σg", "βB", "→+",
// "→↔", "⇄⇌"). Their boxes lie on top of each other (horizontally at least 40 % of the narrower one, vertically at
// least half of the lower one); neighbouring characters, and a subscript under a superscript (SO₄²⁻), do not. A letter
// and the subscript or superscript tucked under or over it (HNO₃, Fe³⁺), and two characters that are not science
// characters (the boxes of neighbouring letters overlap too), are never taken for one character. The science
// character stays; of two subscripts or superscripts the more confident one; of two other science characters the
// wider one (the glyph read in full).
static void removeDoubleReadings(OcrCandidate& word)
{
    for (size_t i = 0; i + 1 < word.symbols.size();)
    {
        const OcrSymbol& a = word.symbols[i];
        const OcrSymbol& b = word.symbols[i + 1];
        const int across = std::min(a.bounds.right(), b.bounds.right()) - std::max(a.bounds.left(), b.bounds.left());
        const int down = std::min(a.bounds.bottom(), b.bounds.bottom()) - std::max(a.bounds.top(), b.bounds.top());
        static const QString scripts = QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻ⁿ₀₁₂₃₄₅₆₇₈₉₊₋");
        const bool same = a.text.size() == 1 && b.text.size() == 1 &&
                          scripts.contains(a.text.at(0)) == scripts.contains(b.text.at(0)) &&
                          across * 5 >= std::min(a.bounds.width(), b.bounds.width()) * 2 &&
                          down * 2 >= std::min(a.bounds.height(), b.bounds.height());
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
        word.symbols.erase(word.symbols.begin() + qsizetype(drop));
        word.text.remove(qsizetype(drop), 1);
    }
}

bool normalizeScienceWord(OcrCandidate& word, const std::vector<const OcrCandidate*>& standardWords)
{
    QString& text = word.text;
    if (qsizetype(word.symbols.size()) == text.size())
    {
        removeDoubleReadings(word);
    }
    const bool haveSymbols = qsizetype(word.symbols.size()) == text.size();
    for (qsizetype i = 0; i < text.size(); ++i)
    {
        const QChar c = text.at(i);
        if (c.isLower() && c.script() == QChar::Script_Greek && !greekInPlace(text, i))
        {
            // Visual evidence: the character the standard reading has at the same place. It replaces the Greek
            // letter only when it is the Latin look-alike; otherwise the science word is not trusted.
            QChar evidence;
            if (haveSymbols)
            {
                const QRect box = word.symbols[size_t(i)].bounds;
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
                            evidence = symbol.text.at(0);
                        }
                    }
                }
                if (best * 5 < qint64(box.width()) * box.height() * 2)   // less than 40 % of the Greek letter
                {
                    evidence = QChar();
                }
            }
            if (evidence.isNull() || !latinLookAlikes(c).contains(evidence))
            {
                return false;
            }
            text[i] = evidence;
            if (haveSymbols)
            {
                word.symbols[size_t(i)].text = QString(evidence);
            }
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
std::vector<OcrWord> combineReadings(const std::vector<OcrCandidate>& standard, const std::vector<OcrCandidate>& scienceReading)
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
            if (!normalizeScienceWord(word, standardWords))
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
            // digits, read with or without its subscripts and superscripts (10²³ for 1023, 10⁻⁴ for 10): table borders
            // and stray marks next to numbers make the science model write symbols that are not there ("3 / δ" for
            // 37,5).
            const bool plainNumber = std::all_of(standardWords.begin(), standardWords.end(),
                                                 [](const OcrCandidate* w) { return isOrdinaryNumber(w->text); });
            const QString standardDigits = flattened(standardWords);
            const bool sameDigits = !plainNumber || flattened(scienceWords) == standardDigits ||
                                    flattened(scienceWords, false) == standardDigits;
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

std::optional<QString> arrowFromImage(const QImage& gray, const QRect& box)
{
    // A reaction arrow is a long horizontal stroke with a head at one end (→, ←) or both (↔): the ink is much higher
    // at the head than along the stroke. A dash, hyphen or minus sign is equally thin over its whole length, and ">"
    // is hardly wider than high. Measured on the page image itself (Format_Grayscale8, dark ink on light paper).
    const QRect crop = box.adjusted(-1, -1, 1, 1).intersected(gray.rect());
    if (crop.width() < 2 * crop.height() || crop.width() < 12)
    {
        return std::nullopt;
    }
    std::vector<int> extent(size_t(crop.width()), 0);
    std::vector<int> runs(size_t(crop.width()), 0);
    for (int x = 0; x < crop.width(); ++x)
    {
        int first = -1, last = -1;
        bool inside = false;
        for (int y = 0; y < crop.height(); ++y)
        {
            const bool ink = gray.constScanLine(crop.top() + y)[crop.left() + x] < 128;
            if (ink)
            {
                first = first < 0 ? y : first;
                last = y;
                runs[size_t(x)] += inside ? 0 : 1;
            }
            inside = ink;
        }
        extent[size_t(x)] = first < 0 ? 0 : last - first + 1;
    }
    const int third = crop.width() / 3;
    std::vector<int> middle(extent.begin() + third, extent.end() - third);
    std::sort(middle.begin(), middle.end());
    const int stroke = middle[middle.size() / 2];
    const int doubles = int(std::count_if(runs.begin() + third, runs.end() - third, [](int r) { return r >= 2; }));
    if (stroke <= 0 || doubles * 2 > int(middle.size()))
    {
        return std::nullopt;   // no stroke in the middle, or two strokes (=, ⇌): left as read
    }
    const int left = *std::max_element(extent.begin(), extent.begin() + third);
    const int right = *std::max_element(extent.end() - third, extent.end());
    const bool headLeft = left * 2 >= stroke * 5;    // at least 2.5 × the stroke
    const bool headRight = right * 2 >= stroke * 5;
    const bool plainLeft = left * 5 <= stroke * 8;   // at most 1.6 × the stroke
    const bool plainRight = right * 5 <= stroke * 8;
    if (headRight && plainLeft)
    {
        return QStringLiteral("→");
    }
    if (headLeft && plainRight)
    {
        return QStringLiteral("←");
    }
    if (headLeft && headRight)
    {
        return QStringLiteral("↔");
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
    words = combineReadings(standard, science);
    // Words read as dashes, ">" or a wrong arrow are checked against the page image: a long stroke with a head is a
    // reaction arrow (profile Science only; experiment of RC3, docs/ADVANCED_OCR_RC3.md).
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
