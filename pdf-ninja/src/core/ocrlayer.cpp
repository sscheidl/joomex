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
#include <cmath>

namespace pdfninja
{

static pdf::PDFOCRTextLayerWriter::PageRequest makePageRequest(int index, const PageGeometry& geometry,
                                                              const QSize& size, const std::vector<OcrWord>& words)
{
    using namespace pdf;

    PDFOCRPageResult page;
    page.pageIndex = index;
    page.state = PDFOCRPageState::Done;
    PDFOCRBlock& block = page.blocks.emplace_back();
    const QTransform toPage = geometry.userToDevice(QRectF(QPointF(), QSizeF(size)), geometry.baseQuarter).inverted();

    for (const OcrWord& word : words)
    {
        if (block.lines.empty() || word.startsLine)
        {
            block.lines.emplace_back();
        }
        const QRectF box(word.bounds);
        const PDFOCRQuad quad{ { box.bottomLeft(), box.bottomRight(), box.topRight(), box.topLeft() } };
        PDFOCRWord& recognized = block.lines.back().words.emplace_back();
        recognized.text = word.text;
        recognized.quad = quad.transformed(toPage);
    }
    for (PDFOCRLine& line : block.lines)
    {
        line.updateGeometryFromWords();
    }
    block.updateGeometryFromLines();
    page.assignIdentifiers();
    return { index, std::move(page), {} };
}

QString addOcrLayers(std::shared_ptr<pdf::PDFDocument>& document, QList<int>& recognizedPages,
                     const std::function<void(int)>& pageStarted, const std::atomic_bool* cancel)
{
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
        if (context.hasSearchableText(index))
        {
            continue;
        }
        if (!ocr)
        {
            ocr = std::make_unique<OcrEngine>();
            if (!ocr->initialize())
            {
                return QObject::tr("The bundled German and English OCR models could not be loaded.");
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
        if (!words.empty())
        {
            requests.push_back(makePageRequest(index, geometry, size, words));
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
        if (report.writtenPages.size() != requests.size())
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
            recognizedPages.append(int(index));
        }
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
