// PDF Ninja - searchable text layer for exported PDF pages
// SPDX-License-Identifier: MIT
#include "ocrlayer.h"

#include "ocrengine.h"
#include "pdfengine.h"

#include "pdfdocumentbuilder.h"
#include "pdfobjectutils.h"
#include "pdfocrtextlayerwriter.h"
#include "pdfpage.h"

#include <algorithm>
#include <set>
#include <cmath>

namespace pdfninja
{

// A recognized word over existing text (a digital page number, a stamp, a foreign invisible text) is dropped: the
// text is searchable already, and a second copy would be found twice.
static bool overlapsExistingText(const QRectF& word, const std::vector<QRectF>& existingText)
{
    const qreal area = word.width() * word.height();
    for (const QRectF& rect : existingText)
    {
        const QRectF common = rect.normalized().intersected(word);
        if (!common.isEmpty() && (area <= 0 || common.width() * common.height() >= 0.3 * area))
        {
            return true;
        }
    }
    return false;
}

// Builds the writer request and records exactly the words that go into it. Words the writer would leave out (no
// text, a degenerate box) are not passed, so the recorded sequence is the expected content of the layer.
static pdf::PDFOCRTextLayerWriter::PageRequest makePageRequest(int index, const QTransform& toPage,
                                                              const std::vector<OcrWord>& words,
                                                              std::vector<OcrWordRecord>& recorded)
{
    using namespace pdf;

    PDFOCRPageResult page;
    page.pageIndex = index;
    page.state = PDFOCRPageState::Done;
    PDFOCRBlock& block = page.blocks.emplace_back();

    bool lineBreakPending = false;
    for (const OcrWord& word : words)
    {
        const QRectF box(word.bounds);
        const PDFOCRQuad quad =
            PDFOCRQuad{ { box.bottomLeft(), box.bottomRight(), box.topRight(), box.topLeft() } }.transformed(toPage);
        PDFOCRWord candidate;
        candidate.text = word.text;
        candidate.quad = quad;
        if (!candidate.isUsable() || !(quad.width() > 0.0) || !(quad.height() > 0.0))
        {
            lineBreakPending = lineBreakPending || word.startsLine;
            continue;
        }
        if (block.lines.empty() || word.startsLine || lineBreakPending)
        {
            block.lines.emplace_back();
        }
        lineBreakPending = false;
        block.lines.back().words.push_back(std::move(candidate));
        recorded.push_back({ word.text, quad.points });
    }
    for (PDFOCRLine& line : block.lines)
    {
        line.updateGeometryFromWords();
    }
    block.updateGeometryFromLines();
    page.assignIdentifiers();
    return { index, std::move(page), {} };
}

OcrPreparation prepareOcrForAnonymization(pdf::PDFDocument& document, const std::atomic_bool* cancel,
                                          bool replaceOwnLayers)
{
    using Writer = pdf::PDFOCRTextLayerWriter;
    OcrPreparation preparation;
    std::unique_ptr<pdf::PDFDocumentBuilder> builder;
    const auto* catalog = document.getCatalog();
    for (int index = 0; index < int(catalog->getPageCount()); ++index)
    {
        if (cancel && cancel->load())
        {
            return {};
        }
        const auto layer = Writer::readLayerInfo(&document, index);
        const bool current = layer.isContentOwn && layer.isFontOwn && layer.isDataOwn && layer.fingerprintMatches;
        if (!layer.isPresent || (current && !replaceOwnLayers))
        {
            continue;
        }
        if (layer.isContentOwn)
        {
            if (!builder)
            {
                builder = std::make_unique<pdf::PDFDocumentBuilder>(&document);
            }
            if (Writer::removeLayer(builder.get(), &document, index))
            {
                (current ? preparation.replacedPages : preparation.refreshPages).insert(index);
                continue;
            }
        }
        preparation.blockedPages.insert(index);
    }
    if (builder && !(preparation.refreshPages.isEmpty() && preparation.replacedPages.isEmpty()))
    {
        document = builder->build();
    }
    return preparation;
}

QString addOcrLayers(std::shared_ptr<pdf::PDFDocument>& document, const QList<int>& forcePages,
                     const OcrSettings& settings, const OcrPreparation& preparation, OcrRun& run,
                     const std::function<void(int)>& pageStarted, const std::atomic_bool* cancel)
{
    run.staleLayerPages = int(preparation.refreshPages.size() + preparation.blockedPages.size());
    run.replacedLayerPages = int(preparation.replacedPages.size());
    run.unreplaceablePages = preparation.blockedPages;
    std::set<int> stalePages;
    std::set<int> replacedPages; // current own layers recognized again on request
    PageDrawContext context(document);
    const pdf::PDFCatalog* catalog = document->getCatalog();
    std::vector<pdf::PDFOCRTextLayerWriter::PageRequest> requests;
    std::unique_ptr<OcrEngine> ocr;
    for (int index = 0; index < int(catalog->getPageCount()); ++index)
    {
        if (cancel && cancel->load())
        {
            return QObject::tr("Cancelled.");
        }
        pageStarted(index);
        if (preparation.blockedPages.contains(index))
        {
            continue;
        }
        const bool refreshing = preparation.refreshPages.contains(index) || preparation.replacedPages.contains(index);
        // Skipped: pages with a current PDF Ninja layer, pages with enough text of their own (reported when they hold
        // images; recognized when the user asked for them), and pages without images whose only content is a little
        // text. A scan with a digital page number, header or stamp is recognized; the words over that text are
        // dropped below. A PDF Ninja layer that no longer matches its page is recognized again and replaced by the
        // writer (review finding M5).
        PageDrawContext::ExistingText existing = context.analyzeExistingText(index);
        if (existing.ownLayerCurrent && !settings.replaceOwnLayers)
        {
            ++run.currentLayerPages;
            continue;
        }
        if (existing.ownLayerCurrent)
        {
            // Recognized again on request (another profile): the writer replaces the verified own layer, and removes
            // it when nothing is recognized, so the old words never stay next to the new ones. The own layer is not
            // part of existing.textRectangles, so the new words are not dropped as duplicates of the old ones.
            ++run.replacedLayerPages;
            stalePages.insert(index);
            replacedPages.insert(index);
        }
        else if (existing.ownLayerStale)
        {
            ++run.staleLayerPages;
            // An editor can merge the old layer into page content. Warn instead of adding a second text layer there.
            if (!pdf::PDFOCRTextLayerWriter::readLayerInfo(document.get(), index).isContentOwn)
            {
                run.unreplaceablePages.insert(index);
                continue;
            }
            stalePages.insert(index);
        }
        else if (!refreshing && existing.searchable)
        {
            if (!existing.hasImages)
            {
                continue;
            }
            if (!forcePages.contains(index))
            {
                run.skippedPages.append({ index, existing.visibleCharacters, existing.invisibleCharacters });
                continue;
            }
        }
        else if (!refreshing && !existing.hasImages && !existing.textRectangles.empty())
        {
            continue;
        }
        if (!ocr)
        {
            ocr = std::make_unique<OcrEngine>(settings.profile);
            if (!ocr->initialize())
            {
                return settings.profile == OcrProfile::Science
                           ? QObject::tr("The bundled science OCR model could not be loaded.")
                           : QObject::tr("The bundled German and English OCR models could not be loaded.");
            }
        }

        const pdf::PDFPage* page = catalog->getPage(size_t(index));
        const auto geometry = PageGeometry::fromPage(page);
        const QSizeF points = geometry.displaySizePoints(geometry.baseQuarter);
        if (points.isEmpty() || !std::isfinite(points.width()) || !std::isfinite(points.height()))
        {
            return QObject::tr("Page %1 has an invalid size for OCR.").arg(index + 1);
        }

        // Target 300 dpi for small print, with bounded memory and work on large or unusually shaped pages.
        const qreal scale = std::min({ 300.0 / 72.0, std::sqrt(10'000'000.0 / points.width() / points.height()),
                                       4500.0 / std::max(points.width(), points.height()) });
        const QSize size(std::max(1, qRound(points.width() * scale)), std::max(1, qRound(points.height() * scale)));
        QStringList errors;
        const QImage image = context.render(index, geometry, geometry.baseQuarter, size, &errors);
        if (!errors.isEmpty())
        {
            return QObject::tr("Page %1 could not be rendered for OCR.\n\n%2").arg(index + 1).arg(errors.value(0));
        }

        std::vector<OcrWord> words;
        if (!ocr->recognize(image, std::max(1, qRound(scale * 72)), cancel, words))
        {
            return cancel && cancel->load() ? QObject::tr("Cancelled.")
                                            : QObject::tr("Text recognition failed on page %1.").arg(index + 1);
        }
        const QTransform toPage = geometry.userToDevice(QRectF(QPointF(), QSizeF(size)), geometry.baseQuarter).inverted();
        std::vector<OcrWord> kept;
        bool lineBreakPending = false;
        for (OcrWord& word : words)
        {
            if (overlapsExistingText(toPage.mapRect(QRectF(word.bounds)), existing.textRectangles))
            {
                lineBreakPending = lineBreakPending || word.startsLine;
                continue;
            }
            word.startsLine = word.startsLine || lineBreakPending;
            lineBreakPending = false;
            kept.push_back(std::move(word));
        }
        std::vector<OcrWordRecord> recorded;
        auto request = makePageRequest(index, toPage, kept, recorded);
        // A stale layer gets a request also without words: the writer then removes it instead of leaving old text.
        if (!recorded.empty() || stalePages.count(index))
        {
            if (!recorded.empty())
            {
                run.words.insert(index, std::move(recorded));
            }
            requests.push_back(std::move(request));
        }
    }

    if (!requests.empty())
    {
        if (cancel && cancel->load())
        {
            return QObject::tr("Cancelled.");
        }
        pdf::PDFDocumentBuilder builder(document.get());
        const auto report = pdf::PDFOCRTextLayerWriter::apply(&builder, document.get(), requests, {});
        if (report.error)
        {
            return report.error.message;
        }
        // Every request with words is written. A removable stale layer without new words is removed instead.
        std::set<int> done;
        for (const auto index : report.writtenPages)
        {
            done.insert(int(index));
        }
        for (const auto index : report.removedPages)
        {
            if (stalePages.count(int(index)) && !run.words.contains(int(index)))
            {
                done.insert(int(index));
            }
        }
        // A layer recognized again on request may come out exactly as before; the writer then keeps it (PDF4QT
        // idempotency). Accepted only for those pages: the layer on the page is the new result.
        std::vector<pdf::PDFInteger> unchanged;
        for (const auto index : report.unchangedPages)
        {
            if (!replacedPages.count(int(index)) || !run.words.contains(int(index)))
            {
                return QObject::tr("Some recognized pages could not be made searchable.");
            }
            done.insert(int(index));
            unchanged.push_back(index);
        }
        if (done.size() != requests.size() || size_t(run.words.size()) != report.writtenPages.size() + unchanged.size())
        {
            return QObject::tr("Some recognized pages could not be made searchable.");
        }
        if (!pdf::PDFOCRTextLayerWriter::removeConformanceDeclaration(&builder, document.get()))
        {
            return QObject::tr("The PDF conformance declaration could not be updated for the searchable export.");
        }
        document = std::make_shared<pdf::PDFDocument>(builder.build());
        for (const auto index : report.writtenPages)
        {
            run.recognizedPages.append(int(index));
        }
        for (const auto index : unchanged)
        {
            run.recognizedPages.append(int(index));
        }
        std::sort(run.recognizedPages.begin(), run.recognizedPages.end());
    }
    return {};
}

bool verifyOcrLayer(const pdf::PDFDocument& expected, const pdf::PDFDocument& written, int index)
{
    const auto pageObjects = [index](const pdf::PDFDocument& document)
    {
        const auto* page = document.getCatalog()->getPage(size_t(index));
        return std::vector<pdf::PDFObject>{ page->getContents(), page->getResources() };
    };
    const auto layer = pdf::PDFOCRTextLayerWriter::readLayerInfo(&written, index);
    if (!layer.isContentOwn || !layer.isFontOwn || !layer.isDataOwn)
    {
        return false;
    }
    const auto expectedObjects = pageObjects(expected);
    if (expectedObjects != pageObjects(written))
    {
        return false;
    }
    const auto& expectedStorage = expected.getStorage();
    const auto& writtenStorage = written.getStorage();
    for (const auto& reference : pdf::PDFObjectUtils::getReferences(expectedObjects, expectedStorage))
    {
        if (!(expectedStorage.getObject(reference) == writtenStorage.getObject(reference)))
        {
            return false;
        }
    }
    return true;
}

} // namespace pdfninja
