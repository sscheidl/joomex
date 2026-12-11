// PDF Ninja - Tesseract backend
// SPDX-License-Identifier: MIT
#include "ocrengine.h"

#include <QDir>
#include <QFile>
#include <QImage>

#include <algorithm>
#include <cstdlib>
#include <initializer_list>
#include <map>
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

// A standard word at or above this confidence (0-100) that contains a letter or a digit is kept even when the science
// reading of the same place has science characters: prose stays as the standard profile reads it. A word of
// punctuation only (">" or "—" where an arrow is printed) is not protected. Tuned on the dev split only
// (docs/ADVANCED_OCR_BENCHMARK.md).
static constexpr float confidentStandardWord = 92.0f;

// Minimum confidence of every science word that replaces standard words or fills a place only the science model read
// (review GPT-06). Science words read from graphics, specks and drawings come out with a confidence near 0; correct
// formula words rarely do. Tuned on the dev split and the false-positive set only (docs/ADVANCED_OCR_CORRECTIVE_ACTIONS.md).
static constexpr float scienceMinimumConfidence = 1.0f;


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
        if (iterator)
        {
            bool startsLine = true;
            do
            {
                startsLine = startsLine || iterator->IsAtBeginningOf(tesseract::RIL_TEXTLINE);
                constexpr auto level = tesseract::RIL_WORD;
                std::unique_ptr<char[]> utf8(iterator->GetUTF8Text(level));
                const QString text = QString::fromUtf8(utf8.get()).trimmed();
                int left = 0, top = 0, right = 0, bottom = 0;
                if (!text.isEmpty() && iterator->BoundingBox(level, &left, &top, &right, &bottom) &&
                    right > left && bottom > top)
                {
                    words.push_back({ text, QRect(left, top, right - left, bottom - top), startsLine,
                                      iterator->Confidence(level), int(words.size()) });
                    startsLine = false;
                }
            } while (iterator->Next(tesseract::RIL_WORD));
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
} // namespace

// Profile Science: the two readings of the page are grouped by overlapping word boxes (union-find). A group takes the
// words of the science model when one of them contains a science character and the standard model is not confident
// about all of its own words there (confident: confidence of at least 92 and a letter or digit in the word); a group
// whose standard words span more than one line keeps them, and science words below scienceMinimumConfidence are never
// taken. A place only the science model read (no standard word in the group) is taken only when its words contain a
// letter, a digit or a science character and reach that confidence too (review GPT-06). The decision looks only at characters, confidence and geometry, never
// at what a formula means.
//
// Order (review GPT-04): the standard reading order. A science-only group goes into the standard line it shares the
// height with (nearest such line horizontally, for columns): after the last word left of it, or before the first word.
// A group on no standard line is a missing line: it goes after the last word of the nearest line above it in the same
// column (or before the first word of the nearest line below), and starts a line. Groups at the same place keep the
// order of the science reading.
std::vector<OcrWord> combineReadings(const std::vector<OcrCandidate>& standard, const std::vector<OcrCandidate>& science)
{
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
            const bool takeScience = special && !confident && oneLine && sure;
            const std::vector<const OcrCandidate*>& chosen = takeScience ? scienceWords : standardWords;
            for (size_t k = 0; k < chosen.size(); ++k)
            {
                const bool startsLine = takeScience ? (k == 0 && standardWords.front()->startsLine) : chosen[k]->startsLine;
                // Standard words keep their own place; science words take the place of the first standard word.
                const double anchor = takeScience ? double(standardWords.front()->sequence) : double(chosen[k]->sequence);
                placed.push_back({ { chosen[k]->text, chosen[k]->bounds, startsLine }, anchor, int(k), false });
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
            placed.push_back({ { scienceWords[k]->text, scienceWords[k]->bounds, start }, anchor,
                               scienceWords[k]->sequence, newLine });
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
    return true;
}

} // namespace pdfninja
