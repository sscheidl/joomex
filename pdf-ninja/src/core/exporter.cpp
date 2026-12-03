// PDF Ninja - export
// SPDX-License-Identifier: MIT
#include "exporter.h"

#include "pdfengine.h"
#include "safefile.h"

#include "pdfdocument.h"
#include "pdfdocumentbuilder.h"
#include "pdfdocumentmanipulator.h"
#include "pdfdocumentreader.h"
#include "pdfdocumentsanitizer.h"
#include "pdfdocumentwriter.h"
#include "pdfoptimizer.h"
#include "pdfpage.h"
#include "pdfsecurityhandler.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QIODevice>

#include <algorithm>
#include <cmath>
#include <set>

namespace pdfninja
{

// ------------------------------------------------------------------------------------------------------------------
// Job
// ------------------------------------------------------------------------------------------------------------------

bool ExportJob::anonymizing() const
{
    return std::any_of(pages.begin(), pages.end(), [](const Page& p) { return !p.masks.empty(); });
}

ExportJob ExportJob::fromModel(const DocumentModel& model)
{
    ExportJob job;
    for (const PageEntry& entry : model.pages())
    {
        Page page;
        page.uid = entry.uid;
        page.source = entry.source;
        page.sourcePage = entry.sourcePage;
        page.quarter = model.effectiveQuarter(entry);
        for (const Mask& mask : entry.masks)
        {
            page.masks.push_back(mask.rect);
        }
        job.pages.push_back(std::move(page));

        if (!job.documents.count(entry.source))
        {
            const SourceDocument* source = model.source(entry.source);
            job.documents[entry.source] = source->document;
            job.geometries[entry.source] = source->pages;
            job.sourcePaths[entry.source] = source->filePath;
            job.encrypted[entry.source] = source->encrypted;
            job.signatures[entry.source] = source->signatures;
        }
    }
    return job;
}

static pdf::PageRotation toPageRotation(int quarter)
{
    switch (normalizeQuarter(quarter))
    {
        case 1:
            return pdf::PageRotation::Rotate90;
        case 2:
            return pdf::PageRotation::Rotate180;
        case 3:
            return pdf::PageRotation::Rotate270;
        default:
            return pdf::PageRotation::None;
    }
}

// ------------------------------------------------------------------------------------------------------------------
// Content of pages (for the analysis of shared resources and for the leak check)
// ------------------------------------------------------------------------------------------------------------------

/// Streams and strings reachable from one page dictionary. The traversal does not follow /Parent and /P
/// (page tree, form field tree, annotation back links) and stops at every other page or page tree node,
/// so it collects what belongs to this page, not the whole document.
struct PageContent
{
    std::set<std::pair<qint64, qint64>> streamIds;      ///< object number, generation
    std::set<QByteArray> streamHashes;                  ///< SHA-256 of the raw stream data (streams >= 32 bytes)
    std::set<std::pair<qint64, qint64>> graphicIds;     ///< image and form XObjects
    std::set<QByteArray> graphicHashes;                 ///< image and form XObjects >= 256 bytes
    std::set<QByteArray> strings;                       ///< PDF strings of at least 4 bytes
};

static constexpr qsizetype MIN_HASHED_STREAM = 32;
static constexpr qsizetype MIN_HASHED_GRAPHIC = 256;
static constexpr qsizetype MIN_STRING = 4;

static QByteArray sha256(const QByteArray& data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

static bool isPageNode(const pdf::PDFObjectStorage& storage, const pdf::PDFObject& object)
{
    const pdf::PDFDictionary* dictionary = object.isDictionary() ? object.getDictionary() : nullptr;
    if (!dictionary)
    {
        return false;
    }
    const pdf::PDFObject& type = storage.getObject(dictionary->get("Type"));
    return type.isName() && (type.getString() == "Page" || type.getString() == "Pages");
}

static void collectStrings(const pdf::PDFObject& object, std::set<QByteArray>& strings)
{
    if (object.isString())
    {
        const QByteArray value = object.getString();
        if (value.size() >= MIN_STRING)
        {
            strings.insert(value);
        }
    }
}

static PageContent collectPageContent(const pdf::PDFDocument& document, int pageIndex)
{
    PageContent content;
    const pdf::PDFObjectStorage& storage = document.getStorage();
    const pdf::PDFPage* page = document.getCatalog()->getPage(size_t(pageIndex));
    const pdf::PDFObjectReference start = page->getPageReference();

    std::set<pdf::PDFObjectReference> visited;
    std::vector<pdf::PDFObject> stack;
    if (start.isValid())
    {
        visited.insert(start);
        stack.push_back(storage.getObject(start));
    }
    // Inherited resources are part of the page even when they are stored in a page tree node.
    stack.push_back(page->getResources());

    auto pushValue = [&](const pdf::PDFObject& value)
    {
        if (value.isReference())
        {
            const pdf::PDFObjectReference reference = value.getReference();
            if (visited.count(reference))
            {
                return;
            }
            visited.insert(reference);
            const pdf::PDFObject& target = storage.getObject(reference);
            if (isPageNode(storage, target))
            {
                return;
            }
            if (target.isStream())
            {
                const pdf::PDFStream* stream = target.getStream();
                const QByteArray& raw = *stream->getContent();
                content.streamIds.insert({ reference.objectNumber, reference.generation });
                if (raw.size() >= MIN_HASHED_STREAM)
                {
                    content.streamHashes.insert(sha256(raw));
                }
                const pdf::PDFObject& subtype = storage.getObject(stream->getDictionary()->get("Subtype"));
                if (subtype.isName() && (subtype.getString() == "Image" || subtype.getString() == "Form"))
                {
                    content.graphicIds.insert({ reference.objectNumber, reference.generation });
                    if (raw.size() >= MIN_HASHED_GRAPHIC)
                    {
                        content.graphicHashes.insert(sha256(raw));
                    }
                }
            }
            stack.push_back(target);
        }
        else
        {
            stack.push_back(value);
        }
    };

    while (!stack.empty())
    {
        const pdf::PDFObject object = stack.back();
        stack.pop_back();
        collectStrings(object, content.strings);

        const pdf::PDFDictionary* dictionary = nullptr;
        if (object.isDictionary())
        {
            dictionary = object.getDictionary();
        }
        else if (object.isStream())
        {
            dictionary = object.getStream()->getDictionary();
        }

        if (dictionary)
        {
            for (size_t i = 0; i < dictionary->getCount(); ++i)
            {
                const pdf::PDFInplaceOrMemoryString& key = dictionary->getKey(i);
                if (key == "Parent" || key == "P")
                {
                    continue;
                }
                pushValue(dictionary->getValue(i));
            }
        }
        else if (object.isArray())
        {
            const pdf::PDFArray* array = object.getArray();
            for (size_t i = 0; i < array->getCount(); ++i)
            {
                pushValue(array->getItem(i));
            }
        }
    }
    return content;
}

// ------------------------------------------------------------------------------------------------------------------
// Analysis
// ------------------------------------------------------------------------------------------------------------------

static QString pageList(const std::vector<int>& numbers)
{
    QStringList parts;
    for (int n : numbers)
    {
        parts << QString::number(n);
    }
    return parts.join(QStringLiteral(", "));
}

ExportAnalysis analyzeExport(const ExportJob& job)
{
    ExportAnalysis analysis;

    for (const auto& [sourceId, encrypted] : job.encrypted)
    {
        if (encrypted)
        {
            analysis.blocking << QObject::tr("„%1“ ist verschlüsselt. Verschlüsselte PDF-Dateien können in dieser "
                                             "Version angezeigt, aber nicht gespeichert werden.")
                                     .arg(QFileInfo(job.sourcePaths.at(sourceId)).fileName());
        }
    }
    for (const auto& [sourceId, signatures] : job.signatures)
    {
        if (signatures)
        {
            analysis.notes << QObject::tr("„%1“ enthält digitale Signaturen. Sie werden durch das Speichern ungültig; "
                                          "die neue Datei ist nicht signiert.")
                                  .arg(QFileInfo(job.sourcePaths.at(sourceId)).fileName());
        }
    }

    if (!job.anonymizing())
    {
        return analysis;
    }

    // Content of every page, computed once per source page.
    std::map<std::pair<SourceId, int>, PageContent> contents;
    for (const ExportJob::Page& page : job.pages)
    {
        const auto key = std::make_pair(page.source, page.sourcePage);
        if (!contents.count(key) && !job.encrypted.at(page.source))
        {
            contents.emplace(key, collectPageContent(*job.documents.at(page.source), page.sourcePage));
        }
    }

    for (int i = 0; i < int(job.pages.size()); ++i)
    {
        const ExportJob::Page& masked = job.pages[i];
        if (masked.masks.empty() || !contents.count({ masked.source, masked.sourcePage }))
        {
            continue;
        }
        const PageContent& maskedContent = contents.at({ masked.source, masked.sourcePage });

        std::vector<int> duplicates;
        std::vector<int> sharing;
        for (int j = 0; j < int(job.pages.size()); ++j)
        {
            const ExportJob::Page& kept = job.pages[j];
            if (!kept.masks.empty() || !contents.count({ kept.source, kept.sourcePage }))
            {
                continue;
            }
            if (kept.source == masked.source && kept.sourcePage == masked.sourcePage)
            {
                duplicates.push_back(j + 1);
                continue;
            }
            const PageContent& keptContent = contents.at({ kept.source, kept.sourcePage });
            bool shared = false;
            if (kept.source == masked.source)
            {
                for (const auto& id : maskedContent.graphicIds)
                {
                    if (keptContent.graphicIds.count(id))
                    {
                        shared = true;
                        break;
                    }
                }
            }
            for (const QByteArray& hash : maskedContent.graphicHashes)
            {
                if (shared || keptContent.graphicHashes.count(hash))
                {
                    shared = true;
                    break;
                }
            }
            if (shared)
            {
                sharing.push_back(j + 1);
            }
        }

        if (!duplicates.empty())
        {
            analysis.blocking << QObject::tr("Seite %1 wird anonymisiert, aber dieselbe Originalseite kommt als "
                                             "Seite %2 ohne diese Anonymisierungen noch einmal vor. Anonymisieren "
                                             "oder löschen Sie Seite %2.")
                                     .arg(i + 1).arg(pageList(duplicates));
        }
        if (!sharing.empty())
        {
            analysis.confirmations << QObject::tr("Ein Bild oder eine Grafik der anonymisierten Seite %1 kommt "
                                                  "unverändert auch auf Seite %2 vor. Was dort sichtbar ist, bleibt "
                                                  "erhalten und wird nicht automatisch entfernt.")
                                          .arg(i + 1).arg(pageList(sharing));
        }
    }
    return analysis;
}

// ------------------------------------------------------------------------------------------------------------------
// Building the document
// ------------------------------------------------------------------------------------------------------------------

static QByteArray pdfNumber(double value)
{
    QByteArray text = QByteArray::number(value, 'f', 6);
    if (text.contains('.'))
    {
        while (text.endsWith('0'))
        {
            text.chop(1);
        }
        if (text.endsWith('.'))
        {
            text.chop(1);
        }
    }
    return text;
}

static pdf::PDFInplaceOrMemoryString key(const char* name)
{
    return pdf::PDFInplaceOrMemoryString(name);
}

/// Content stream of a rasterized page: the image covers the whole visible area.
static QByteArray rasterContentStream(const QSizeF& size)
{
    return "q\n" + pdfNumber(size.width()) + " 0 0 " + pdfNumber(size.height()) + " 0 0 cm\n/Im0 Do\nQ\n";
}

/// One page per rasterized page: MediaBox = visible size in the user units of the source page, /UserUnit of the
/// source page, the image as the only resource and a content stream that only draws it.
static pdf::PDFDocument buildRasterDocument(const std::vector<std::pair<PageGeometry, RasterImage>>& pages)
{
    pdf::PDFDocumentBuilder builder;
    builder.createDocument();
    for (const auto& [geometry, image] : pages)
    {
        const QSizeF size = geometry.displaySize(0);
        const pdf::PDFObjectReference page = builder.appendPage(QRectF(QPointF(0, 0), size));

        pdf::PDFDictionaryBuilder parameters;
        parameters.setEntry(key("Predictor"), pdf::PDFObject::createInteger(15));
        parameters.setEntry(key("Colors"), pdf::PDFObject::createInteger(image.gray ? 1 : 3));
        parameters.setEntry(key("BitsPerComponent"), pdf::PDFObject::createInteger(8));
        parameters.setEntry(key("Columns"), pdf::PDFObject::createInteger(image.width));

        pdf::PDFDictionaryBuilder imageDictionary;
        imageDictionary.setEntry(key("Type"), pdf::PDFObject::createName("XObject"));
        imageDictionary.setEntry(key("Subtype"), pdf::PDFObject::createName("Image"));
        imageDictionary.setEntry(key("Width"), pdf::PDFObject::createInteger(image.width));
        imageDictionary.setEntry(key("Height"), pdf::PDFObject::createInteger(image.height));
        imageDictionary.setEntry(key("ColorSpace"), pdf::PDFObject::createName(image.gray ? "DeviceGray" : "DeviceRGB"));
        imageDictionary.setEntry(key("BitsPerComponent"), pdf::PDFObject::createInteger(8));
        imageDictionary.setEntry(key("Filter"), pdf::PDFObject::createName("FlateDecode"));
        imageDictionary.setEntry(key("DecodeParms"), pdf::PDFObject::createDictionary(std::move(parameters)));
        imageDictionary.setEntry(key("Length"), pdf::PDFObject::createInteger(image.flateData.size()));
        QByteArray imageData = image.flateData;
        const pdf::PDFObjectReference imageReference =
            builder.addObject(pdf::PDFObject::createStream(pdf::PDFStream(std::move(imageDictionary), std::move(imageData))));

        QByteArray contentData = rasterContentStream(size);
        pdf::PDFDictionaryBuilder contentDictionary;
        contentDictionary.setEntry(key("Length"), pdf::PDFObject::createInteger(contentData.size()));
        const pdf::PDFObjectReference contentReference =
            builder.addObject(pdf::PDFObject::createStream(pdf::PDFStream(std::move(contentDictionary), std::move(contentData))));

        pdf::PDFDictionaryBuilder xobjects;
        xobjects.setEntry(key("Im0"), pdf::PDFObject::createReference(imageReference));
        pdf::PDFDictionaryBuilder resources;
        resources.setEntry(key("XObject"), pdf::PDFObject::createDictionary(std::move(xobjects)));

        const pdf::PDFDictionary* pageDictionary = builder.getStorage()->getDictionaryFromObject(builder.getObjectByReference(page));
        pdf::PDFDictionaryBuilder pageBuilder(*pageDictionary);
        pageBuilder.setEntry(key("Resources"), pdf::PDFObject::createDictionary(std::move(resources)));
        pageBuilder.setEntry(key("Contents"), pdf::PDFObject::createReference(contentReference));
        builder.setObject(page, pdf::PDFObject::createDictionary(std::move(pageBuilder)));

        if (std::abs(geometry.userUnit - 1.0) > 1e-9)
        {
            builder.setPageUserUnit(page, geometry.userUnit);
        }
    }
    return builder.build();
}

/// Replaces every reference to an object of \p targets by null. Returns the object unchanged when nothing matched.
static pdf::PDFObject replaceReferencesByNull(const pdf::PDFObject& object, const std::set<pdf::PDFObjectReference>& targets,
                                              bool& changed)
{
    if (object.isReference())
    {
        if (targets.count(object.getReference()))
        {
            changed = true;
            return pdf::PDFObject::createNull();
        }
        return object;
    }

    auto processDictionary = [&](const pdf::PDFDictionary* dictionary, bool& dictionaryChanged) -> pdf::PDFDictionaryBuilder
    {
        pdf::PDFDictionaryBuilder builder(*dictionary);
        for (size_t i = 0; i < dictionary->getCount(); ++i)
        {
            bool itemChanged = false;
            pdf::PDFObject value = replaceReferencesByNull(dictionary->getValue(i), targets, itemChanged);
            if (itemChanged)
            {
                builder.setEntry(pdf::PDFInplaceOrMemoryString(dictionary->getKey(i).getString()), std::move(value));
                dictionaryChanged = true;
            }
        }
        return builder;
    };

    if (object.isDictionary())
    {
        bool dictionaryChanged = false;
        pdf::PDFDictionaryBuilder builder = processDictionary(object.getDictionary(), dictionaryChanged);
        if (dictionaryChanged)
        {
            changed = true;
            return pdf::PDFObject::createDictionary(std::move(builder));
        }
        return object;
    }
    if (object.isStream())
    {
        bool dictionaryChanged = false;
        pdf::PDFDictionaryBuilder builder = processDictionary(object.getStream()->getDictionary(), dictionaryChanged);
        if (dictionaryChanged)
        {
            changed = true;
            QByteArray data = *object.getStream()->getContent();
            return pdf::PDFObject::createStream(pdf::PDFStream(std::move(builder), std::move(data)));
        }
        return object;
    }
    if (object.isArray())
    {
        const pdf::PDFArray* array = object.getArray();
        pdf::PDFArrayBuilder builder;
        bool arrayChanged = false;
        for (size_t i = 0; i < array->getCount(); ++i)
        {
            builder.appendItem(replaceReferencesByNull(array->getItem(i), targets, arrayChanged));
        }
        if (arrayChanged)
        {
            changed = true;
            return pdf::PDFObject::createArray(std::move(builder));
        }
        return object;
    }
    return object;
}

static void removeKeys(pdf::PDFDocumentBuilder& builder, pdf::PDFObjectReference reference, const std::vector<const char*>& keys)
{
    const pdf::PDFObject& object = builder.getObjectByReference(reference);
    if (!object.isDictionary())
    {
        return;
    }
    const pdf::PDFDictionary* dictionary = object.getDictionary();
    bool any = false;
    for (const char* name : keys)
    {
        any = any || dictionary->hasKey(name);
    }
    if (!any)
    {
        return;
    }
    pdf::PDFDictionaryBuilder dictionaryBuilder(*dictionary);
    for (const char* name : keys)
    {
        dictionaryBuilder.removeEntry(name);
    }
    builder.setObject(reference, pdf::PDFObject::createDictionary(std::move(dictionaryBuilder)));
}

/// Document wide clean-up of an anonymizing export (see docs/ARCHITECTURE.md, "Clean-up").
static pdf::PDFDocument anonymizeAssembledDocument(const pdf::PDFDocument& assembled)
{
    pdf::PDFDocumentBuilder builder(&assembled);
    builder.flattenPageTree();
    const std::vector<pdf::PDFObjectReference> pages = builder.getPages();
    const std::set<pdf::PDFObjectReference> finalPages(pages.begin(), pages.end());
    const pdf::PDFObjectStorage* storage = builder.getStorage();

    // 1. Page objects that are not pages of the result any more (left behind by copied destinations, outlines,
    //    form fields, ...) must not be reachable: every reference to them becomes null.
    std::set<pdf::PDFObjectReference> orphanPages;
    const auto& objects = storage->getObjects();
    for (size_t i = 0; i < objects.size(); ++i)
    {
        const pdf::PDFObjectReference reference(pdf::PDFInteger(i), objects[i].generation);
        const pdf::PDFObject& object = objects[i].object;
        if (object.isDictionary() && !finalPages.count(reference))
        {
            const pdf::PDFObject& type = storage->getObject(object.getDictionary()->get("Type"));
            if (type.isName() && type.getString() == "Page")
            {
                orphanPages.insert(reference);
            }
        }
    }
    if (!orphanPages.empty())
    {
        for (size_t i = 0; i < storage->getObjects().size(); ++i)
        {
            const pdf::PDFObjectReference reference(pdf::PDFInteger(i), storage->getObjects()[i].generation);
            if (orphanPages.count(reference))
            {
                continue;
            }
            bool changed = false;
            pdf::PDFObject replaced = replaceReferencesByNull(storage->getObjects()[i].object, orphanPages, changed);
            if (changed)
            {
                builder.setObject(reference, std::move(replaced));
            }
        }
    }

    // 2. Catalog entries that can hold personal data or keep removed content reachable.
    removeKeys(builder, builder.getCatalogReference(),
               { "Outlines", "DPartRoot", "Names", "Dests", "AcroForm", "OpenAction", "AA", "StructTreeRoot",
                 "Metadata", "PieceInfo", "Perms", "Collection", "AF", "SpiderInfo", "Threads", "Legal",
                 "PageLabels", "URI" });

    // 3. Pages of the result: thumbnails, private data, page actions, article beads, associated files; annotations
    //    lose their links to form fields and to other annotations (the field tree may hold values of removed pages)
    //    and their associated files.
    for (const pdf::PDFObjectReference& page : pages)
    {
        removeKeys(builder, page, { "Thumb", "PieceInfo", "Metadata", "AA", "B", "DPart", "AF" });
        const pdf::PDFObject& pageObject = builder.getObjectByReference(page);
        if (!pageObject.isDictionary())
        {
            continue;
        }
        const pdf::PDFObject& annots = builder.getStorage()->getObject(pageObject.getDictionary()->get("Annots"));
        if (annots.isArray())
        {
            std::vector<pdf::PDFObjectReference> annotations;
            for (size_t i = 0; i < annots.getArray()->getCount(); ++i)
            {
                const pdf::PDFObject& item = annots.getArray()->getItem(i);
                if (item.isReference())
                {
                    annotations.push_back(item.getReference());
                }
            }
            for (const pdf::PDFObjectReference& annotation : annotations)
            {
                removeKeys(builder, annotation, { "Parent", "IRT", "AF" });
            }
        }
    }

    pdf::PDFDocument cleaned = builder.build();

    // 4. Engine sanitizer: document information, metadata streams, outline, embedded files, search index,
    //    page thumbnails and page labels.
    const auto flags = pdf::PDFDocumentSanitizer::SanitizationFlag(
        pdf::PDFDocumentSanitizer::DocumentInfo | pdf::PDFDocumentSanitizer::Metadata | pdf::PDFDocumentSanitizer::Outline |
        pdf::PDFDocumentSanitizer::FileAttachments | pdf::PDFDocumentSanitizer::EmbeddedSearchIndex |
        pdf::PDFDocumentSanitizer::PageThumbnails | pdf::PDFDocumentSanitizer::PageLabels);
    pdf::PDFDocumentSanitizer sanitizer(flags, nullptr);
    sanitizer.setDocument(&cleaned);
    sanitizer.sanitize();
    pdf::PDFDocument sanitized = sanitizer.takeSanitizedDocument();

    // 5. Only objects reachable from the trailer remain.
    pdf::PDFOptimizer optimizer(pdf::PDFOptimizer::OptimizationFlags(pdf::PDFOptimizer::RemoveNullObjects |
                                                                     pdf::PDFOptimizer::RemoveUnusedObjects |
                                                                     pdf::PDFOptimizer::ShrinkObjectStorage),
                                nullptr);
    optimizer.setDocument(&sanitized);
    optimizer.optimize();
    return optimizer.takeOptimizedDocument();
}

/// All streams (raw data hashes) and strings of a document.
static void collectDocumentContent(const pdf::PDFDocument& document, std::set<QByteArray>& streamHashes,
                                   std::set<QByteArray>& strings, int* orphanPages,
                                   const std::set<pdf::PDFObjectReference>& finalPages)
{
    const pdf::PDFObjectStorage& storage = document.getStorage();
    std::vector<pdf::PDFObject> stack;
    for (size_t i = 0; i < storage.getObjects().size(); ++i)
    {
        const pdf::PDFObject& object = storage.getObjects()[i].object;
        const pdf::PDFObjectReference reference(pdf::PDFInteger(i), storage.getObjects()[i].generation);
        if (object.isStream() && object.getStream()->getContent()->size() >= MIN_HASHED_STREAM)
        {
            streamHashes.insert(sha256(*object.getStream()->getContent()));
        }
        if (orphanPages && object.isDictionary() && !finalPages.count(reference))
        {
            const pdf::PDFObject& type = storage.getObject(object.getDictionary()->get("Type"));
            if (type.isName() && type.getString() == "Page")
            {
                ++*orphanPages;
            }
        }
        stack.push_back(object);
    }
    stack.push_back(storage.getTrailerDictionary());
    while (!stack.empty())
    {
        const pdf::PDFObject object = stack.back();
        stack.pop_back();
        collectStrings(object, strings);
        const pdf::PDFDictionary* dictionary = object.isDictionary() ? object.getDictionary()
                                             : object.isStream()     ? object.getStream()->getDictionary()
                                                                     : nullptr;
        if (dictionary)
        {
            for (size_t i = 0; i < dictionary->getCount(); ++i)
            {
                stack.push_back(dictionary->getValue(i));
            }
        }
        else if (object.isArray())
        {
            for (size_t i = 0; i < object.getArray()->getCount(); ++i)
            {
                stack.push_back(object.getArray()->getItem(i));
            }
        }
    }
}

/// Leak check of an anonymizing export: nothing that belongs only to a rasterized source page may be in the result.
static QString checkForLeaks(const ExportJob& job, const pdf::PDFDocument& result)
{
    std::set<QByteArray> maskedStreams, maskedStrings, keptStreams, keptStrings;
    std::set<std::pair<SourceId, int>> done;
    for (const ExportJob::Page& page : job.pages)
    {
        if (!done.insert({ page.source, page.sourcePage * 2 + (page.masks.empty() ? 0 : 1) }).second)
        {
            continue;
        }
        const PageContent content = collectPageContent(*job.documents.at(page.source), page.sourcePage);
        auto& streams = page.masks.empty() ? keptStreams : maskedStreams;
        auto& strings = page.masks.empty() ? keptStrings : maskedStrings;
        streams.insert(content.streamHashes.begin(), content.streamHashes.end());
        strings.insert(content.strings.begin(), content.strings.end());
    }

    std::set<QByteArray> resultStreams, resultStrings;
    int orphanPages = 0;
    const pdf::PDFCatalog* catalog = result.getCatalog();
    std::set<pdf::PDFObjectReference> finalPages;
    for (size_t i = 0; i < catalog->getPageCount(); ++i)
    {
        finalPages.insert(catalog->getPage(i)->getPageReference());
    }
    collectDocumentContent(result, resultStreams, resultStrings, &orphanPages, finalPages);

    int leakedStreams = 0;
    for (const QByteArray& hash : maskedStreams)
    {
        if (!keptStreams.count(hash) && resultStreams.count(hash))
        {
            ++leakedStreams;
        }
    }
    int leakedStrings = 0;
    for (const QByteArray& text : maskedStrings)
    {
        if (!keptStrings.count(text) && resultStrings.count(text))
        {
            ++leakedStrings;
        }
    }

    if (leakedStreams || leakedStrings || orphanPages)
    {
        return QObject::tr("Interner Prüffehler: Das Ergebnis enthält noch Daten der anonymisierten Originalseiten "
                           "(%1 Datenströme, %2 Zeichenketten, %3 alte Seitenobjekte). Es wurde nichts gespeichert. "
                           "Bitte melden Sie diesen Fehler mit einer synthetischen Beispieldatei.")
            .arg(leakedStreams).arg(leakedStrings).arg(orphanPages);
    }
    return QString();
}

static pdf::PDFVersion resultVersion(const ExportJob& job)
{
    for (const auto& [id, document] : job.documents)
    {
        if (document->getVersion().startsWith("2."))
        {
            return pdf::PDFVersion(2, 0);
        }
    }
    return pdf::PDFVersion(1, 7);
}

ExportResult buildExportDocument(const ExportJob& job, const ExportOptions& options, const ExportProgress& progress,
                                 const std::atomic_bool* cancel, std::shared_ptr<pdf::PDFDocument>* output)
{
    ExportResult result;
    QElapsedTimer timer;
    timer.start();

    if (job.pages.empty())
    {
        result.error = QObject::tr("Das Dokument hat keine Seiten.");
        return result;
    }

    const ExportAnalysis analysis = analyzeExport(job);
    if (!analysis.blocking.isEmpty())
    {
        result.error = analysis.blocking.join(QStringLiteral("\n\n"));
        return result;
    }
    if (!analysis.confirmations.isEmpty() && !options.acceptSharedResources)
    {
        result.error = analysis.confirmations.join(QStringLiteral("\n\n"));
        return result;
    }
    result.warnings << analysis.notes;

    const bool anonymizing = job.anonymizing();
    const int masked = int(std::count_if(job.pages.begin(), job.pages.end(), [](const auto& p) { return !p.masks.empty(); }));
    const int totalSteps = masked + 2;
    int step = 0;

    // 1. Rasterize the pages with masks.
    std::map<SourceId, std::unique_ptr<PageDrawContext>> contexts;
    std::vector<std::pair<PageGeometry, RasterImage>> rasterPages;
    std::map<int, int> rasterIndexOfJobPage;
    for (int i = 0; i < int(job.pages.size()); ++i)
    {
        const ExportJob::Page& page = job.pages[i];
        if (page.masks.empty())
        {
            continue;
        }
        if (cancel && cancel->load())
        {
            result.cancelled = true;
            result.error = QObject::tr("Abgebrochen.");
            return result;
        }
        if (progress)
        {
            progress(step, totalSteps, QObject::tr("Seite %1 wird gerastert und anonymisiert …").arg(i + 1));
        }
        auto& context = contexts[page.source];
        if (!context)
        {
            context = std::make_unique<PageDrawContext>(job.documents.at(page.source));
        }
        const PageGeometry& geometry = job.geometries.at(page.source).at(page.sourcePage);
        RasterResult raster = renderMaskedPage(*context, *job.documents.at(page.source), page.sourcePage, geometry,
                                               page.masks, options.raster, cancel);
        if (!raster.ok)
        {
            result.cancelled = cancel && cancel->load();
            result.error = raster.error;
            return result;
        }
        for (const QString& error : raster.renderErrors)
        {
            result.warnings << QObject::tr("Seite %1: %2").arg(i + 1).arg(error);
        }
        result.statistics.dpis << raster.image.dpi;
        rasterIndexOfJobPage[i] = int(rasterPages.size());
        rasterPages.emplace_back(geometry, std::move(raster.image));
        ++step;
    }
    contexts.clear();

    if (progress)
    {
        progress(step, totalSteps, QObject::tr("Dokument wird zusammengesetzt …"));
    }

    // 2. Assemble: unchanged pages are taken over by the engine with their objects, rasterized pages come
    //    from the raster document.
    std::map<SourceId, int> documentIndex;
    for (const auto& [id, document] : job.documents)
    {
        const int index = int(documentIndex.size());
        documentIndex[id] = index;
    }
    const int rasterDocumentIndex = int(documentIndex.size());

    pdf::PDFDocument rasterDocument;
    if (!rasterPages.empty())
    {
        rasterDocument = buildRasterDocument(rasterPages);
    }

    pdf::PDFDocumentManipulator manipulator;
    std::set<SourceId> usedSources;
    pdf::PDFDocumentManipulator::AssembledPages assembled;
    for (int i = 0; i < int(job.pages.size()); ++i)
    {
        const ExportJob::Page& page = job.pages[i];
        const PageGeometry& geometry = job.geometries.at(page.source).at(page.sourcePage);
        pdf::PDFDocumentManipulator::AssembledPage assembledPage;
        assembledPage.pageRotation = toPageRotation(page.quarter);
        if (!page.masks.empty())
        {
            assembledPage.documentIndex = rasterDocumentIndex;
            assembledPage.pageIndex = rasterIndexOfJobPage.at(i);
            assembledPage.sourcePageRotation = pdf::PageRotation::None;
        }
        else
        {
            usedSources.insert(page.source);
            assembledPage.documentIndex = documentIndex.at(page.source);
            assembledPage.pageIndex = page.sourcePage;
            assembledPage.sourcePageRotation = toPageRotation(geometry.baseQuarter);
        }
        const QSizeF sizeMM = geometry.displaySize(0) * (25.4 / 72.0);
        assembledPage.pageSize = sizeMM;
        assembledPage.sourcePageSize = sizeMM;
        assembled.push_back(assembledPage);
    }
    for (SourceId id : usedSources)
    {
        manipulator.addDocument(documentIndex.at(id), job.documents.at(id).get());
    }
    if (!rasterPages.empty())
    {
        manipulator.addDocument(rasterDocumentIndex, &rasterDocument);
    }
    manipulator.setOutlineMode(anonymizing ? pdf::PDFDocumentManipulator::OutlineMode::NoOutline
                                           : pdf::PDFDocumentManipulator::OutlineMode::Join);
    const pdf::PDFOperationResult assembleResult = manipulator.assemble(assembled);
    if (!assembleResult)
    {
        result.error = QObject::tr("Das Dokument konnte nicht zusammengesetzt werden: %1").arg(assembleResult.getErrorMessage());
        return result;
    }
    pdf::PDFDocument document = manipulator.takeAssembledDocument();
    ++step;

    // 3. Anonymizing exports: clean-up and leak check.
    if (anonymizing)
    {
        if (progress)
        {
            progress(step, totalSteps, QObject::tr("Dokument wird bereinigt und geprüft …"));
        }
        document = anonymizeAssembledDocument(document);
        const QString leak = checkForLeaks(job, document);
        if (!leak.isEmpty())
        {
            result.error = leak;
            return result;
        }
    }

    pdf::PDFObjectStorage storage = document.getStorage();
    *output = std::make_shared<pdf::PDFDocument>(std::move(storage), resultVersion(job), QByteArray());

    result.statistics.pages = int(job.pages.size());
    result.statistics.rasterizedPages = masked;
    result.statistics.milliseconds = timer.elapsed();
    result.ok = true;
    return result;
}

// ------------------------------------------------------------------------------------------------------------------
// Verification of the written file
// ------------------------------------------------------------------------------------------------------------------

QString verifyWrittenDocument(const ExportJob& job, const pdf::PDFDocument& written)
{
    const pdf::PDFCatalog* catalog = written.getCatalog();
    if (catalog->getPageCount() != job.pages.size())
    {
        return QObject::tr("Prüfung fehlgeschlagen: Die neue Datei hat %1 statt %2 Seiten.")
            .arg(catalog->getPageCount()).arg(job.pages.size());
    }
    const pdf::PDFObjectStorage& storage = written.getStorage();
    for (size_t i = 0; i < job.pages.size(); ++i)
    {
        const ExportJob::Page& expected = job.pages[i];
        const pdf::PDFPage* page = catalog->getPage(i);
        const PageGeometry actual = PageGeometry::fromPage(page);
        const PageGeometry& source = job.geometries.at(expected.source).at(expected.sourcePage);

        if (actual.baseQuarter != normalizeQuarter(expected.quarter))
        {
            return QObject::tr("Prüfung fehlgeschlagen: Seite %1 hat eine falsche Drehung.").arg(i + 1);
        }
        const QSizeF a = actual.displaySizePoints(actual.baseQuarter);
        const QSizeF b = source.displaySizePoints(expected.quarter);
        if (std::abs(a.width() - b.width()) > 0.01 || std::abs(a.height() - b.height()) > 0.01)
        {
            return QObject::tr("Prüfung fehlgeschlagen: Seite %1 hat eine falsche Größe.").arg(i + 1);
        }

        if (expected.masks.empty())
        {
            continue;
        }

        // A rasterized page: one image, the generated content stream, nothing else.
        const pdf::PDFDictionary* pageDictionary = storage.getDictionaryFromObject(storage.getObject(page->getPageReference()));
        const pdf::PDFDictionary* resources = storage.getDictionaryFromObject(page->getResources());
        const pdf::PDFDictionary* xobjects = resources ? storage.getDictionaryFromObject(resources->get("XObject")) : nullptr;
        bool structureOk = pageDictionary && !page->getAnnotations().size() && resources && xobjects &&
                           xobjects->getCount() == 1 && resources->getCount() == 1;
        if (structureOk)
        {
            const pdf::PDFObject& image = storage.getObject(xobjects->getValue(0));
            structureOk = image.isStream() &&
                          storage.getObject(image.getStream()->getDictionary()->get("Subtype")).getString() == "Image";
        }
        if (structureOk)
        {
            const pdf::PDFObject& contents = storage.getObject(page->getContents());
            const pdf::PDFObject& contentObject = contents.isArray() && contents.getArray()->getCount() == 1
                                                      ? storage.getObject(contents.getArray()->getItem(0))
                                                      : contents;
            structureOk = contentObject.isStream() &&
                          written.getDecodedStream(contentObject.getStream()).trimmed() ==
                              rasterContentStream(source.displaySize(0)).trimmed();
        }
        if (!structureOk)
        {
            return QObject::tr("Prüfung fehlgeschlagen: Die anonymisierte Seite %1 enthält nicht nur das neue Bild.")
                .arg(i + 1);
        }
    }
    return QString();
}

ExportResult exportPdf(const ExportJob& job, const QString& targetPath, const ExportOptions& options,
                       const ExportProgress& progress, const std::atomic_bool* cancel)
{
    QElapsedTimer timer;
    timer.start();

    const QString canonicalTarget = QFileInfo(targetPath).absoluteFilePath();
    for (const auto& [id, path] : job.sourcePaths)
    {
        if (QFileInfo(path).absoluteFilePath().compare(canonicalTarget, Qt::CaseInsensitive) == 0 && !options.allowReplacingSource)
        {
            ExportResult refused;
            refused.error = QObject::tr("Die Originaldatei wird nicht überschrieben. Bitte wählen Sie einen anderen Namen.");
            return refused;
        }
    }

    std::shared_ptr<pdf::PDFDocument> document;
    ExportResult result = buildExportDocument(job, options, progress, cancel, &document);
    if (!result.ok)
    {
        return result;
    }
    if (cancel && cancel->load())
    {
        result.ok = false;
        result.cancelled = true;
        result.error = QObject::tr("Abgebrochen.");
        return result;
    }
    if (progress)
    {
        progress(1, 1, QObject::tr("Datei wird geschrieben und geprüft …"));
    }

    const SafeWriteResult written = writeFileAtomically(
        targetPath, options.allowOverwrite,
        [&](QIODevice* device) -> QString
        {
            pdf::PDFDocumentWriter writer(nullptr);
            const pdf::PDFOperationResult writeResult = writer.write(device, document.get());
            return writeResult ? QString() : writeResult.getErrorMessage();
        },
        [&](const QString& temporaryPath) -> QString
        {
            pdf::PDFDocumentReader reader(nullptr, [](bool* ok) { *ok = false; return QString(); }, false, false);
            const pdf::PDFDocument reopened = reader.readFromFile(temporaryPath);
            if (reader.getReadingResult() != pdf::PDFDocumentReader::Result::OK)
            {
                return QObject::tr("Prüfung fehlgeschlagen: Die neue Datei lässt sich nicht wieder öffnen (%1).")
                    .arg(reader.getErrorMessage());
            }
            const QString structure = verifyWrittenDocument(job, reopened);
            if (!structure.isEmpty())
            {
                return structure;
            }
            return job.anonymizing() ? checkForLeaks(job, reopened) : QString();
        });

    if (!written.ok)
    {
        result.ok = false;
        result.error = written.error;
        return result;
    }
    result.statistics.fileSize = written.size;
    result.statistics.milliseconds = timer.elapsed();
    return result;
}

} // namespace pdfninja
