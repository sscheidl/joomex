// PDF Ninja - adapter to the PDF4QT engine
// SPDX-License-Identifier: MIT
#include "pdfengine.h"

#include "safefile.h"

#include "pdfannotation.h"
#include "pdfcms.h"
#include "pdfdocument.h"
#include "pdfdocumentreader.h"
#include "pdffont.h"
#include "pdfocrmodel.h"
#include "pdfocrpagepreparer.h"
#include "pdfocrtextlayerwriter.h"
#include "pdfoptionalcontent.h"
#include "pdfpagecontentprocessor.h"
#include "pdfpainter.h"
#include "pdfrenderer.h"
#include "pdfsecurityhandler.h"
#include "pdftextlayout.h"
#include "pdfcolorspaces.h"
#include "pdfconstants.h"

#include <QFileInfo>
#include <QPainter>

#include <deque>

static void pdfNinjaInitEngineResources()
{
    // Resources of the statically linked Pdf4QtLibCore (cmaps.qrc, fonts.qrc). In a shared upstream build they
    // are registered automatically when the library is loaded; in a static library this must be done explicitly.
    Q_INIT_RESOURCE(cmaps);
    Q_INIT_RESOURCE(fonts);
}

namespace pdfninja
{

void initializeEngineResources()
{
    static std::once_flag once;
    std::call_once(once, [] { pdfNinjaInitEngineResources(); });
}

static bool documentHasSignatures(const pdf::PDFDocument& document)
{
    // A signature value dictionary has a /ByteRange (ISO 32000-2, 12.8.1). Looking for it in all objects also finds
    // signatures that are not referenced from the current AcroForm.
    for (const pdf::PDFObjectStorage::Entry& entry : document.getStorage().getObjects())
    {
        const pdf::PDFObject& object = entry.object;
        if (object.isDictionary() && object.getDictionary()->hasKey("ByteRange"))
        {
            return true;
        }
    }
    return false;
}

LoadResult loadPdfFile(const QString& filePath, const PasswordCallback& passwordCallback)
{
    initializeEngineResources();

    LoadResult result;
    bool cancelled = false;
    auto getPassword = [&](bool* ok) -> QString
    {
        QString password;
        *ok = passwordCallback && passwordCallback(&password);
        if (!*ok)
        {
            cancelled = true;
        }
        return password;
    };

    pdf::PDFDocumentReader reader(nullptr, getPassword, true, false);
    pdf::PDFDocument document = reader.readFromFile(filePath);
    result.warnings = reader.getWarnings();

    switch (reader.getReadingResult())
    {
        case pdf::PDFDocumentReader::Result::OK:
            break;
        case pdf::PDFDocumentReader::Result::Cancelled:
            result.status = LoadResult::Status::Cancelled;
            return result;
        default:
            result.status = cancelled ? LoadResult::Status::Cancelled : LoadResult::Status::Failed;
            result.errorMessage = reader.getErrorMessage();
            return result;
    }

    const pdf::PDFCatalog* catalog = document.getCatalog();
    if (catalog->getPageCount() == 0)
    {
        result.errorMessage = QObject::tr("The document contains no pages.");
        return result;
    }

    SourceDocument source;
    source.filePath = QFileInfo(filePath).absoluteFilePath();
    source.displayName = QFileInfo(filePath).fileName();
    // The reader keeps the bytes it read from the file; the revision describes exactly what was parsed.
    source.revision = contentRevision(reader.getSource());
    source.encrypted = document.getStorage().getSecurityHandler()->getMode() != pdf::EncryptionMode::None;
    source.signatures = documentHasSignatures(document);
    for (size_t i = 0; i < catalog->getPageCount(); ++i)
    {
        source.pages.push_back(PageGeometry::fromPage(catalog->getPage(i)));
    }
    source.document = std::make_shared<const pdf::PDFDocument>(std::move(document));

    result.source = std::move(source);
    result.status = LoadResult::Status::Ok;
    return result;
}

struct PageDrawContext::Private
{
    explicit Private(std::shared_ptr<const pdf::PDFDocument> doc) :
        document(std::move(doc)),
        // The engine needs a non-const pointer for the change notification structure; the document is not changed.
        mutableDocument(const_cast<pdf::PDFDocument*>(document.get())),
        fontCache(pdf::DEFAULT_FONT_CACHE_LIMIT, pdf::DEFAULT_REALIZED_FONT_CACHE_LIMIT),
        optionalContent(document.get(), pdf::OCUsage::View, nullptr),
        cmsManager(nullptr),
        annotations(&fontCache, &iccProfileCache, &cmsManager, &optionalContent, pdf::PDFMeshQualitySettings(), features(),
                    pdf::PDFAnnotationManager::Target::View, nullptr)
    {
        pdf::PDFModifiedDocument modified(mutableDocument, &optionalContent);
        fontCache.setDocument(modified);
        iccProfileCache.setDocument(modified);
        cmsManager.setDocument(mutableDocument);
        annotations.setDocument(modified);
    }

    static pdf::PDFRenderer::Features features()
    {
        return pdf::PDFRenderer::Features(pdf::PDFRenderer::Antialiasing | pdf::PDFRenderer::TextAntialiasing |
                                          pdf::PDFRenderer::SmoothImages | pdf::PDFRenderer::ClipToCropBox |
                                          pdf::PDFRenderer::DisplayAnnotations);
    }

    const pdf::PDFPrecompiledPage* compiled(int pageIndex)
    {
        for (const auto& entry : cache)
        {
            if (entry.first == pageIndex)
            {
                return entry.second.get();
            }
        }
        auto page = std::make_unique<pdf::PDFPrecompiledPage>();
        pdf::PDFCMSPointer cms = cmsManager.getCurrentCMS();
        pdf::PDFRenderer renderer(document.get(), &fontCache, &iccProfileCache, cms.data(), &optionalContent, features(),
                                  pdf::PDFMeshQualitySettings());
        renderer.compile(page.get(), size_t(pageIndex));
        cache.emplace_front(pageIndex, std::move(page));
        while (cache.size() > 4)
        {
            cache.pop_back();
        }
        return cache.front().second.get();
    }

    std::shared_ptr<const pdf::PDFDocument> document;
    pdf::PDFDocument* mutableDocument;
    pdf::PDFFontCache fontCache;
    pdf::PDFICCProfileCache iccProfileCache;
    pdf::PDFOptionalContentActivity optionalContent;
    pdf::PDFCMSManager cmsManager;
    pdf::PDFAnnotationManager annotations;
    std::deque<std::pair<int, std::unique_ptr<pdf::PDFPrecompiledPage>>> cache;
};

PageDrawContext::PageDrawContext(std::shared_ptr<const pdf::PDFDocument> document) :
    d(std::make_unique<Private>(std::move(document)))
{
}

PageDrawContext::~PageDrawContext() = default;

static QString describeError(const pdf::PDFRenderError& error)
{
    switch (error.type)
    {
        case pdf::RenderErrorType::Error:
            return QObject::tr("Error: %1").arg(error.message);
        case pdf::RenderErrorType::NotImplemented:
        case pdf::RenderErrorType::NotSupported:
            return QObject::tr("Not supported: %1").arg(error.message);
        default:
            return QString();
    }
}

void PageDrawContext::draw(QPainter* painter, int pageIndex, const QTransform& userToDevice, const QRectF& deviceClip,
                           QStringList* errors)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const pdf::PDFCatalog* catalog = d->document->getCatalog();
    if (pageIndex < 0 || size_t(pageIndex) >= catalog->getPageCount())
    {
        if (errors)
        {
            errors->append(QObject::tr("Page %1 does not exist.").arg(pageIndex + 1));
        }
        return;
    }

    const pdf::PDFPage* page = catalog->getPage(size_t(pageIndex));
    const pdf::PDFPrecompiledPage* compiled = d->compiled(pageIndex);

    painter->save();
    painter->setClipRect(deviceClip, Qt::IntersectClip);
    compiled->draw(painter, page->getCropBox(), userToDevice, Private::features(), 1.0, nullptr);

    QList<pdf::PDFRenderError> annotationErrors;
    pdf::PDFCMSPointer cms = d->cmsManager.getCurrentCMS();
    pdf::PDFColorConvertor convertor = cms->getColorConvertor();
    pdf::PDFRenderer::applyFeaturesToAnnotationColorConvertor(Private::features(), convertor);
    pdf::PDFTextLayoutGetter layoutGetter(nullptr, pageIndex);
    d->annotations.drawPage(painter, pageIndex, compiled, layoutGetter, userToDevice, convertor, annotationErrors);
    painter->restore();

    if (errors)
    {
        for (const pdf::PDFRenderError& error : compiled->getErrors() + annotationErrors)
        {
            const QString text = describeError(error);
            if (!text.isEmpty() && !errors->contains(text))
            {
                errors->append(text);
            }
        }
    }
}

PageDrawContext::ExistingText PageDrawContext::analyzeExistingText(int pageIndex)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto cms = d->cmsManager.getCurrentCMS();
    const pdf::PDFOCRPagePreparer preparer(d->document.get(), &d->fontCache, &d->iccProfileCache, cms.data(),
                                           &d->optionalContent, pdf::PDFMeshQualitySettings(),
                                           pdf::RendererEngine::QPainter);
    const pdf::PDFOCRPageAnalysis analysis = preparer.analyze(pageIndex, nullptr);

    // Same threshold as the PDF4QT classification: a page number, a stamp or a single white character on a scan
    // does not make the scan searchable.
    constexpr int usableTextThreshold = 40;
    ExistingText existing;
    if (analysis.hasOwnOCRLayer)
    {
        // The analysis reports layer metadata even when the page was edited later (review finding M5): only a
        // layer whose objects are verified and whose page fingerprint still matches counts as current.
        const auto layer = pdf::PDFOCRTextLayerWriter::readLayerInfo(d->document.get(), pageIndex);
        existing.ownLayerCurrent = layer.isPresent && layer.isContentOwn && layer.isFontOwn && layer.isDataOwn &&
                                   layer.fingerprintMatches;
        existing.ownLayerStale = !existing.ownLayerCurrent;
    }
    existing.searchable = analysis.hasVisibleText || analysis.invisibleCharacterCount >= usableTextThreshold;
    existing.hasImages = analysis.hasImages;
    existing.visibleCharacters = analysis.visibleCharacterCount;
    existing.invisibleCharacters = analysis.invisibleCharacterCount;
    existing.textRectangles = analysis.textRectangles;
    return existing;
}

namespace
{
/// Every character the content processor outputs, in content order: visible, invisible (rendering mode 3, as in an
/// OCR layer), transparent or outside the crop box. The text layout of the engine is not used: it leaves out the
/// characters of a glyphless font such as the one of an OCR layer.
class CharacterCollector : public pdf::PDFPageContentProcessor
{
public:
    using pdf::PDFPageContentProcessor::PDFPageContentProcessor;

    std::vector<PageDrawContext::ShownCharacter> characters;

protected:
    void performOutputCharacter(const pdf::PDFTextCharacterInfo& info) override
    {
        PageDrawContext::ShownCharacter shown;
        // A code without a Unicode mapping is kept as U+FFFD, so it can never match a recognized character.
        shown.character = info.character.isNull() ? QChar(QChar::ReplacementCharacter) : info.character;
        shown.origin = info.matrix.map(QPointF(0.0, 0.0));
        QRectF box = info.outline ? info.outline->getBoundingRect() : QRectF();
        if (box.isEmpty())
        {
            box = QRectF(0.0, 0.0, info.advance, info.fontSize);
        }
        shown.rect = info.matrix.mapRect(box);
        const pdf::TextRenderingMode mode = getGraphicState()->getTextRenderingMode();
        shown.invisible = mode == pdf::TextRenderingMode::Invisible || mode == pdf::TextRenderingMode::Clip;
        characters.push_back(shown);
    }

    bool isContentKindSuppressed(ContentKind kind) const override
    {
        Q_UNUSED(kind);
        return false;
    }
};
} // namespace

std::vector<PageDrawContext::ShownCharacter> PageDrawContext::shownCharacters(int pageIndex)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto* page = d->document->getCatalog()->getPage(size_t(pageIndex));
    const auto cms = d->cmsManager.getCurrentCMS();
    CharacterCollector collector(page, d->document.get(), &d->fontCache, &d->iccProfileCache, cms.data(),
                                 &d->optionalContent, QTransform(), pdf::PDFMeshQualitySettings());
    collector.processContents();
    return std::move(collector.characters);
}

QString PageDrawContext::extractText(int pageIndex)
{
    QString text;
    for (const ShownCharacter& shown : shownCharacters(pageIndex))
    {
        text.append(shown.character);
    }
    return text;
}

QImage PageDrawContext::render(int pageIndex, const PageGeometry& geometry, int quarter, const QSize& pixelSize,
                               QStringList* errors)
{
    QImage image(pixelSize, QImage::Format_RGB32);
    if (image.isNull())
    {
        return image;
    }
    image.fill(Qt::white);
    QPainter painter(&image);
    const QRectF target(QPointF(0, 0), QSizeF(pixelSize));
    draw(&painter, pageIndex, geometry.userToDevice(target, quarter), target, errors);
    painter.end();
    return image;
}

} // namespace pdfninja
