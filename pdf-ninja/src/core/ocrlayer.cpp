// PDF Ninja - searchable text layer for exported PDF pages
// SPDX-License-Identifier: MIT
#include "ocrlayer.h"

#include "ocrengine.h"
#include "pdfengine.h"

#include "pdfdocumentbuilder.h"
#include "pdfobjectutils.h"
#include "pdfocrtextlayerwriter.h"
#include "pdfparser.h"
#include "pdfpage.h"

#include <algorithm>
#include <map>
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

// Review GPT-08: PDF4QT recognizes its own layer by metadata (SHA-256 of the stream, a font key) and by the form of
// the stream: only text operators, and every "Tr" sets mode 3. Text shown before any "Tr", or after a "Q" that
// restores the visible mode, passes that test although it is VISIBLE - a crafted file can thereby make the layer writer
// remove visible text. A hash binds the metadata to the stream; it proves nothing about who wrote it. Before PDF Ninja
// removes or replaces a layer, the stream must therefore show every text in mode 3, following the mode through q/Q
// from the visible default (mode 0).
static bool showsOnlyInvisibleTextStrictly(const QByteArray& content)
{
    try
    {
        pdf::PDFLexicalAnalyzer analyzer(content.constBegin(), content.constEnd());
        std::vector<int> saved;
        int mode = 0;
        pdf::PDFLexicalAnalyzer::Token previous;
        bool hasText = false;
        while (true)
        {
            const pdf::PDFLexicalAnalyzer::Token token = analyzer.fetch();
            if (token.type == pdf::PDFLexicalAnalyzer::TokenType::EndOfFile)
            {
                break;
            }
            if (token.type == pdf::PDFLexicalAnalyzer::TokenType::Command)
            {
                const QByteArray command = token.data.toByteArray();
                if (command == "q")
                {
                    saved.push_back(mode);
                }
                else if (command == "Q")
                {
                    if (saved.empty())
                    {
                        return false;
                    }
                    mode = saved.back();
                    saved.pop_back();
                }
                else if (command == "Tr")
                {
                    mode = previous.type == pdf::PDFLexicalAnalyzer::TokenType::Integer ? previous.data.toInt() : -1;
                }
                else if (command == "Tj" || command == "TJ" || command == "'" || command == "\"")
                {
                    if (mode != 3)
                    {
                        return false;
                    }
                    hasText = true;
                }
            }
            previous = token;
        }
        return hasText && saved.empty();
    }
    catch (const pdf::PDFException&)
    {
        return false;
    }
}

// A PDF Ninja layer that may be removed or replaced: PDF4QT's own checks, and the stricter invisibility check above.
static bool isRemovableOwnLayer(const pdf::PDFDocument& document, const pdf::PDFOCRTextLayerWriter::LayerInfo& layer)
{
    if (!layer.isContentOwn)
    {
        return false;
    }
    const pdf::PDFObject& object = document.getObjectByReference(layer.contentReference);
    return object.isStream() && showsOnlyInvisibleTextStrictly(document.getDecodedStream(object.getStream()));
}

// The objects of a verified own layer: its text content stream, its data stream and its isolation streams.
static void collectOwnLayerObjects(const pdf::PDFDocument& document, int index, std::set<pdf::PDFObjectReference>& objects)
{
    const auto layer = pdf::PDFOCRTextLayerWriter::readLayerInfo(&document, index);
    if (!isRemovableOwnLayer(document, layer))
    {
        return;
    }
    objects.insert(layer.contentReference);
    if (layer.isDataOwn)
    {
        objects.insert(layer.dataReference);
    }
    if (layer.isIsolationOwn)
    {
        objects.insert(layer.isolationBeginReference);
        objects.insert(layer.isolationEndReference);
    }
}

// Review GPT-07: PDF4QT keeps a layer stream when another page of the ORIGINAL document still uses it. When every page
// that shared it is recognized again in the same run, the stream ends up referenced by no page and the writer would
// still serialize it, with the old words. Only the objects of the replaced own layers are considered, and only those
// no longer reachable from the trailer are removed; nothing else of the document is touched.
static void removeUnreachableLayerObjects(std::shared_ptr<pdf::PDFDocument>& document,
                                          const std::set<pdf::PDFObjectReference>& layerObjects)
{
    if (layerObjects.empty())
    {
        return;
    }
    const pdf::PDFObjectStorage& storage = document->getStorage();
    const std::set<pdf::PDFObjectReference> reachable =
        pdf::PDFObjectUtils::getReferences({ storage.getTrailerDictionary() }, storage);
    std::vector<pdf::PDFObjectReference> orphans;
    for (const pdf::PDFObjectReference& reference : layerObjects)
    {
        if (!reachable.count(reference) && !storage.getObject(reference).isNull())
        {
            orphans.push_back(reference);
        }
    }
    if (orphans.empty())
    {
        return;
    }
    pdf::PDFDocumentBuilder builder(document.get());
    for (const pdf::PDFObjectReference& reference : orphans)
    {
        builder.setObject(reference, pdf::PDFObject());
    }
    document = std::make_shared<pdf::PDFDocument>(builder.build());
}

// Review GPT-07, follow-up: when PDF4QT replaces or removes a layer, it deletes the layer's data stream without asking
// whether another page uses it, and it keeps a content stream that another page of the original document uses. A
// duplicated page shares the layer of its original, so rewriting one of them would damage the layer metadata of the
// other. Pages whose layers share an object are therefore rewritten together: starting from \p pages, the result adds
// every page whose layer metadata names one of the same content or data objects (also through further pages).
static std::set<int> withPagesSharingLayers(const pdf::PDFDocument& document, std::set<int> pages)
{
    std::map<pdf::PDFObjectReference, std::set<int>> users;
    for (int index = 0; index < int(document.getCatalog()->getPageCount()); ++index)
    {
        const auto layer = pdf::PDFOCRTextLayerWriter::readLayerInfo(&document, index);
        if (!layer.isPresent)
        {
            continue;
        }
        for (const pdf::PDFObjectReference& reference : { layer.contentReference, layer.dataReference })
        {
            if (reference.isValid())
            {
                users[reference].insert(index);
            }
        }
    }
    for (bool changed = true; changed;)
    {
        changed = false;
        for (const auto& [reference, sharing] : users)
        {
            if (sharing.size() > 1 && std::any_of(sharing.begin(), sharing.end(), [&pages](int i) { return pages.count(i); }))
            {
                for (const int i : sharing)
                {
                    changed = pages.insert(i).second || changed;
                }
            }
        }
    }
    return pages;
}

// Pages whose PDF Ninja layer will be rewritten (removed or replaced) when nothing is shared: stale layers, and with
// \p replaceOwnLayers also current ones (only those of \p scope, when set).
static std::set<int> pagesToRewrite(const pdf::PDFDocument& document, bool replaceOwnLayers,
                                    const std::optional<QSet<int>>& scope)
{
    std::set<int> pages;
    for (int index = 0; index < int(document.getCatalog()->getPageCount()); ++index)
    {
        const auto layer = pdf::PDFOCRTextLayerWriter::readLayerInfo(&document, index);
        const bool current = layer.isContentOwn && layer.isFontOwn && layer.isDataOwn && layer.fingerprintMatches;
        if (layer.isPresent && (!current || (replaceOwnLayers && (!scope || scope->contains(index)))))
        {
            pages.insert(index);
        }
    }
    return pages;
}

OcrPreparation prepareOcrLayers(pdf::PDFDocument& document, const std::atomic_bool* cancel, bool replaceOwnLayers,
                                const std::optional<QSet<int>>& pages)
{
    using Writer = pdf::PDFOCRTextLayerWriter;
    OcrPreparation preparation;
    std::unique_ptr<pdf::PDFDocumentBuilder> builder;
    const auto* catalog = document.getCatalog();
    const std::set<int> rewrite = withPagesSharingLayers(document, pagesToRewrite(document, replaceOwnLayers, pages));
    std::set<pdf::PDFObjectReference> layerObjects;
    for (const int index : rewrite)
    {
        collectOwnLayerObjects(document, index, layerObjects);
    }
    for (int index = 0; index < int(catalog->getPageCount()); ++index)
    {
        if (cancel && cancel->load())
        {
            return {};
        }
        const auto layer = Writer::readLayerInfo(&document, index);
        const bool current = layer.isContentOwn && layer.isFontOwn && layer.isDataOwn && layer.fingerprintMatches;
        if (!layer.isPresent || !rewrite.count(index))
        {
            continue;
        }
        if (isRemovableOwnLayer(document, layer))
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
        auto built = std::make_shared<pdf::PDFDocument>(builder->build());
        removeUnreachableLayerObjects(built, layerObjects);
        document = *built;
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
    // Current layers that share objects with a layer rewritten in this run are recognized again too (GPT-07).
    const std::set<int> rewrite =
        withPagesSharingLayers(*document, pagesToRewrite(*document, settings.replaceOwnLayers, settings.pages));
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
        // Pages outside the chosen pages keep what they have; a layer removed above (stale, or shared with a rewritten
        // one) is recognized again in any case, so no page loses its text.
        const bool chosen = settings.pages && settings.pages->contains(index);
        if (settings.pages && !chosen && !refreshing && !rewrite.count(index))
        {
            continue;
        }
        // Skipped: pages with a current PDF Ninja layer, pages with enough text of their own (reported when they hold
        // images; recognized when the user asked for them), and pages without images whose only content is a little
        // text. A scan with a digital page number, header or stamp is recognized; the words over that text are
        // dropped below. A PDF Ninja layer that no longer matches its page is recognized again and replaced by the
        // writer (review finding M5).
        PageDrawContext::ExistingText existing = context.analyzeExistingText(index);
        if (existing.ownLayerCurrent && !settings.replaceOwnLayers && !rewrite.count(index))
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
            if (!isRemovableOwnLayer(*document, pdf::PDFOCRTextLayerWriter::readLayerInfo(document.get(), index)))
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
            if (!forcePages.contains(index) && !chosen)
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
        std::set<pdf::PDFObjectReference> layerObjects;
        for (const int index : stalePages)
        {
            collectOwnLayerObjects(*document, index, layerObjects);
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
        removeUnreachableLayerObjects(document, layerObjects);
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
