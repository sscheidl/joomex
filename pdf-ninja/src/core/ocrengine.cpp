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

namespace
{
struct Candidate
{
    QString text;
    QRect bounds;
    bool startsLine = false;
    float confidence = 0.0f;
    int sequence = 0;
};
} // namespace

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
                          std::vector<Candidate>& words)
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

// Profile Science: the two readings of the page are grouped by overlapping word boxes. A group takes the words of the
// science model when one of them contains a science character and the standard model is not confident about all of
// its own words there (confident: confidence of at least 92 and a letter or digit in the word); otherwise the
// standard words stay. A place only the science model read is taken from it. The
// decision looks only at characters and the recognizer's confidence, never at what a formula means. Order: the
// standard reading order; science-only places after the nearest standard word.
static std::vector<OcrWord> combine(const std::vector<Candidate>& standard, const std::vector<Candidate>& science)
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
    std::map<size_t, std::pair<std::vector<const Candidate*>, std::vector<const Candidate*>>> groups;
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

    struct Placed
    {
        OcrWord word;
        double anchor = 0.0;
        int index = 0;
    };
    std::vector<Placed> placed;
    for (auto& [root, group] : groups)
    {
        auto& [standardWords, scienceWords] = group;
        const auto bySequence = [](const Candidate* a, const Candidate* b) { return a->sequence < b->sequence; };
        std::sort(standardWords.begin(), standardWords.end(), bySequence);
        std::sort(scienceWords.begin(), scienceWords.end(), bySequence);
        const bool special = std::any_of(scienceWords.begin(), scienceWords.end(), [](const Candidate* w)
        {
            return std::any_of(w->text.cbegin(), w->text.cend(), [](QChar c) { return scienceCharacters().contains(c); });
        });
        const bool confident = !standardWords.empty() && std::all_of(standardWords.begin(), standardWords.end(), [](const Candidate* w)
        {
            return w->confidence >= confidentStandardWord &&
                   std::any_of(w->text.cbegin(), w->text.cend(), [](QChar c) { return c.isLetterOrNumber(); });
        });
        const bool takeScience = standardWords.empty() || (special && !confident);
        const std::vector<const Candidate*>& chosen = takeScience ? scienceWords : standardWords;
        double anchor = 0.0;
        bool startsLine = false;
        if (!standardWords.empty())
        {
            anchor = standardWords.front()->sequence;
            startsLine = standardWords.front()->startsLine;
        }
        else
        {
            const QPoint center = scienceWords.front()->bounds.center();
            const Candidate* nearest = nullptr;
            qint64 best = 0;
            for (const Candidate& w : standard)
            {
                const QPoint c = w.bounds.center();
                const qint64 distance = 4 * qint64(std::abs(c.y() - center.y())) + std::abs(c.x() - center.x());
                if (!nearest || distance < best)
                {
                    nearest = &w;
                    best = distance;
                }
            }
            anchor = nearest ? nearest->sequence + 0.5 : double(standard.size()) + scienceWords.front()->sequence;
        }
        for (size_t k = 0; k < chosen.size(); ++k)
        {
            const bool first = k == 0;
            placed.push_back({ { chosen[k]->text, chosen[k]->bounds,
                                 takeScience ? (first && startsLine) : chosen[k]->startsLine },
                               anchor, int(k) });
        }
    }
    std::stable_sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b)
    {
        return a.anchor != b.anchor ? a.anchor < b.anchor : a.index < b.index;
    });
    std::vector<OcrWord> words;
    words.reserve(placed.size());
    for (Placed& p : placed)
    {
        words.push_back(std::move(p.word));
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
    std::vector<Candidate> standard;
    if (!recognizeWith(d->api, gray, dpi, cancel, standard))
    {
        return false;
    }
    if (!d->science)
    {
        for (Candidate& w : standard)
        {
            words.push_back({ std::move(w.text), w.bounds, w.startsLine });
        }
        return true;
    }
    std::vector<Candidate> science;
    if (!recognizeWith(*d->science, gray, dpi, cancel, science))
    {
        return false;
    }
    words = combine(standard, science);
    return true;
}

} // namespace pdfninja
