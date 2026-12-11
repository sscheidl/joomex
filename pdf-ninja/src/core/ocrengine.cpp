// PDF Ninja - Tesseract backend
// SPDX-License-Identifier: MIT
#include "ocrengine.h"

#include <QDir>
#include <QFile>
#include <QImage>

#include <algorithm>
#include <initializer_list>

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

struct OcrEngine::Private
{
    OcrProfile profile = OcrProfile::Standard;
    tesseract::TessBaseAPI api;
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
    // Standard: the German and English models of PDF Ninja 1.1. Science: one first-party model, fine-tuned from the
    // German tessdata_best model with an extended alphabet (subscripts, superscripts, charges, arrows, Greek letters,
    // operators) on German and English text (docs/ADVANCED_OCR_DESIGN.md).
    const bool science = d->profile == OcrProfile::Science;
    const char* languages = science ? "sci" : "deu+eng";
    // Tesseract takes a plain function pointer: one reader per profile, each allowing only its own model files.
    const tesseract::FileReader readModel = science ? &readScienceModel : &readStandardModel;

    auto& api = d->api;
    if (api.Init(nullptr, 0, languages, tesseract::OEM_LSTM_ONLY, nullptr, 0, nullptr, nullptr, false, readModel) != 0)
    {
        return false;
    }
    api.SetPageSegMode(tesseract::PSM_AUTO);
    return true;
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

    auto& api = d->api;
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
                    words.push_back({ text, QRect(left, top, right - left, bottom - top), startsLine });
                    startsLine = false;
                }
            } while (iterator->Next(tesseract::RIL_WORD));
        }
    }

    api.Clear();
    return success;
}

} // namespace pdfninja
