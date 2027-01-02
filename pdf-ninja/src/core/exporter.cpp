// PDF Ninja - export
// SPDX-License-Identifier: MIT
#include "exporter.h"

#include "pdfengine.h"
#include "ocrlayer.h"
#include "safefile.h"

#include "pdfdocument.h"
#include "pdfdocumentbuilder.h"
#include "pdfdocumentmanipulator.h"
#include "pdfdocumentreader.h"
#include "pdfdocumentsanitizer.h"
#include "pdfdocumentwriter.h"
#include "pdfocrtextlayerwriter.h"
#include "pdfoptimizer.h"
#include "pdfpage.h"
#include "pdfparser.h"
#include "pdfsecurityhandler.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QIODevice>
#include <QPolygonF>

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
    std::vector<std::shared_ptr<const EditedPage>> edits;
    for (const PageEntry& entry : model.pages())
    {
        Page page;
        page.uid = entry.uid;
        page.source = entry.source;
        page.original = entry.source;
        page.sourcePage = entry.sourcePage;
        page.quarter = model.effectiveQuarter(entry);
        for (const Mask& mask : entry.masks)
        {
            page.masks.push_back(mask.rect);
        }
        edits.push_back(entry.edited);
        job.pages.push_back(std::move(page));

        if (!job.documents.count(entry.source))
        {
            const SourceDocument* source = model.source(entry.source);
            job.documents[entry.source] = source->document;
            job.originals[entry.source] = source->document;
            job.geometries[entry.source] = source->pages;
            job.sourcePaths[entry.source] = source->filePath;
            job.encrypted[entry.source] = source->encrypted;
            job.signatures[entry.source] = source->signatures;
        }
    }
    job.applyEdits(edits);
    return job;
}

void ExportJob::applyEdits(const std::vector<std::shared_ptr<const EditedPage>>& edits)
{
    // All edits of a source go into one copy of it, so its bookmarks, forms and shared objects stay together. Only
    // when a source page appears in two versions (a duplicated page) the further versions come from copies of their own.
    std::map<std::pair<SourceId, int>, std::shared_ptr<const EditedPage>> versions;
    std::map<SourceId, std::map<int, PageStream>> contents;
    std::map<std::shared_ptr<const EditedPage>, SourceId> copies;
    SourceId nextCopy = -2;   // real sources have positive ids
    for (size_t i = 0; i < pages.size(); ++i)
    {
        Page& page = pages[i];
        const std::shared_ptr<const EditedPage> edited = i < edits.size() ? edits[i] : nullptr;
        const auto [version, isFirst] = versions.emplace(std::make_pair(page.source, page.sourcePage), edited);
        if (isFirst)
        {
            if (edited)
            {
                contents[page.source][page.sourcePage] = edited->stream;
            }
            continue;
        }
        if (version->second == edited)
        {
            continue;
        }
        const SourceId original = page.source;
        auto copy = copies.find(edited);
        if (!edited || copy == copies.end())
        {
            const SourceId id = nextCopy--;
            documents[id] = documentWithContents(*documents.at(original),
                                                 edited ? std::map<int, PageStream>{ { page.sourcePage, edited->stream } }
                                                        : std::map<int, PageStream>(), true);
            geometries[id] = geometries.at(original);
            sourcePaths[id] = sourcePaths.at(original);
            encrypted[id] = encrypted.at(original);
            signatures[id] = signatures.at(original);
            page.source = id;
            if (edited)
            {
                copies[edited] = id;
            }
        }
        else
        {
            page.source = copy->second;
        }
    }
    for (const auto& [source, pageContents] : contents)
    {
        documents[source] = documentWithContents(*documents.at(source), pageContents);
    }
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
struct MaskedPageContent
{
    std::set<std::pair<qint64, qint64>> streamIds;      ///< object number, generation
    std::set<QByteArray> streamHashes;                  ///< SHA-256 of the raw and of the decoded data (>= 32 bytes)
    std::set<std::pair<qint64, qint64>> graphicIds;     ///< image and form XObjects
    std::set<QByteArray> graphicHashes;                 ///< image and form XObjects >= 256 bytes (raw and decoded)
    std::set<QByteArray> strings;                       ///< PDF strings of at least 4 bytes
    std::set<std::pair<qint64, qint64>> paintingContentIds; ///< page content streams that paint by themselves
    std::set<QByteArray> paintingContentHashes;          ///< their decoded data (SHA-256)
};

static constexpr qsizetype MIN_HASHED_STREAM = 32;
static constexpr qsizetype MIN_HASHED_GRAPHIC = 256;
static constexpr qsizetype MIN_STRING = 4;

static QByteArray sha256(const QByteArray& data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

/// What a content stream does: the names it draws with "Do", and whether it paints by itself (text, paths, inline
/// images, shadings). Uses the engine's lexer, skips inline image data like the renderer. Returns false when the
/// stream cannot be parsed; callers then treat it as painting and keep every resource.
struct ContentUse
{
    std::set<QByteArray> drawnNames;
    bool paints = false;
};

/// Decoded stream data. The engine throws on damaged data (seen with the synthetic render-error case); then \p ok
/// is false and the result is empty.
template <typename Source>
static QByteArray decodeStream(const Source& source, const pdf::PDFStream* stream, bool* ok = nullptr)
{
    try
    {
        QByteArray data = source.getDecodedStream(stream);
        if (ok)
        {
            *ok = true;
        }
        return data;
    }
    catch (const std::exception&)
    {
        if (ok)
        {
            *ok = false;
        }
        return QByteArray();
    }
}

static bool analyzeContent(const QByteArray& content, ContentUse& use)
{
    static const std::set<QByteArray> painting = { "Tj", "TJ", "'", "\"", "S", "s", "f", "F", "f*", "B", "B*",
                                                   "b", "b*", "sh", "BI" };
    try
    {
        pdf::PDFLexicalAnalyzer lexer(content.constBegin(), content.constEnd());
        bool previousIsName = false;
        QByteArray previousName;
        while (true)
        {
            const pdf::PDFLexicalAnalyzer::Token token = lexer.fetch();
            if (token.type == pdf::PDFLexicalAnalyzer::TokenType::EndOfFile)
            {
                break;
            }
            if (token.type == pdf::PDFLexicalAnalyzer::TokenType::Command)
            {
                const QByteArray command = token.data.toByteArray();
                if (painting.count(command))
                {
                    use.paints = true;
                }
                if (command == "Do" && previousIsName)
                {
                    use.drawnNames.insert(previousName);
                }
                else if (command == "BI")
                {
                    const pdf::PDFInteger id = lexer.findSubstring("ID", lexer.pos());
                    const pdf::PDFInteger ei = id < 0 ? -1 : lexer.findSubstring("EI", id + 2);
                    if (ei < 0)
                    {
                        return false;
                    }
                    lexer.seek(ei + 2);
                }
            }
            previousIsName = token.type == pdf::PDFLexicalAnalyzer::TokenType::Name;
            if (previousIsName)
            {
                previousName = token.data.toByteArray();
            }
        }
    }
    catch (const std::exception&)
    {
        return false;
    }
    return true;
}

/// The content streams of a page (/Contents is a stream or an array of streams).
static std::vector<pdf::PDFObjectReference> contentReferences(const pdf::PDFObjectStorage& storage, const pdf::PDFObject& contents)
{
    std::vector<pdf::PDFObjectReference> references;
    if (contents.isReference())
    {
        const pdf::PDFObject& target = storage.getObject(contents);
        if (target.isArray())
        {
            for (size_t i = 0; i < target.getArray()->getCount(); ++i)
            {
                if (target.getArray()->getItem(i).isReference())
                {
                    references.push_back(target.getArray()->getItem(i).getReference());
                }
            }
        }
        else
        {
            references.push_back(contents.getReference());
        }
    }
    else if (contents.isArray())
    {
        for (size_t i = 0; i < contents.getArray()->getCount(); ++i)
        {
            if (contents.getArray()->getItem(i).isReference())
            {
                references.push_back(contents.getArray()->getItem(i).getReference());
            }
        }
    }
    return references;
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

static MaskedPageContent collectPageContent(const pdf::PDFDocument& document, int pageIndex)
{
    MaskedPageContent content;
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

    // Page content streams that paint by themselves (text, paths, ...): sharing one with another page shares
    // everything it draws, also what the other page's boxes hide (review finding A1-C1).
    // (PDFPage::getContents() is already resolved; the references are read from the page dictionary.)
    const pdf::PDFDictionary* pageDictionary = storage.getDictionaryFromObject(storage.getObject(start));
    const pdf::PDFObject contentsEntry = pageDictionary ? pageDictionary->get("Contents") : pdf::PDFObject();
    for (const pdf::PDFObjectReference& reference : contentReferences(storage, contentsEntry))
    {
        const pdf::PDFObject& object = storage.getObject(reference);
        if (!object.isStream())
        {
            continue;
        }
        bool decodedOk = false;
        const QByteArray decoded = decodeStream(document, object.getStream(), &decodedOk);
        ContentUse use;
        if (!decodedOk || !analyzeContent(decoded, use) || use.paints)
        {
            content.paintingContentIds.insert({ reference.objectNumber, reference.generation });
            if (decodedOk)
            {
                content.paintingContentHashes.insert(sha256(decoded));
            }
        }
    }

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
                // Decoded data as well: the same data can be stored with another encoding (review finding A1-C2).
                const QByteArray decoded = decodeStream(document, stream);
                content.streamIds.insert({ reference.objectNumber, reference.generation });
                for (const QByteArray* data : { &raw, &decoded })
                {
                    if (data->size() >= MIN_HASHED_STREAM)
                    {
                        content.streamHashes.insert(sha256(*data));
                    }
                }
                const pdf::PDFObject& subtype = storage.getObject(stream->getDictionary()->get("Subtype"));
                if (subtype.isName() && (subtype.getString() == "Image" || subtype.getString() == "Form"))
                {
                    content.graphicIds.insert({ reference.objectNumber, reference.generation });
                    for (const QByteArray* data : { &raw, &decoded })
                    {
                        if (data->size() >= MIN_HASHED_GRAPHIC)
                        {
                            content.graphicHashes.insert(sha256(*data));
                        }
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

static ExportAnalysis analyzeExportUnguarded(const ExportJob& job)
{
    ExportAnalysis analysis;

    for (const auto& [sourceId, encrypted] : job.encrypted)
    {
        if (encrypted)
        {
            analysis.blocking << QObject::tr("\"%1\" is encrypted. Encrypted PDF files can be viewed but not saved in this version.")
                                     .arg(QFileInfo(job.sourcePaths.at(sourceId)).fileName());
        }
    }
    for (const auto& [sourceId, signatures] : job.signatures)
    {
        if (signatures)
        {
            analysis.notes << QObject::tr("\"%1\" contains digital signatures. Saving invalidates them; the new file is not signed.")
                                  .arg(QFileInfo(job.sourcePaths.at(sourceId)).fileName());
        }
    }

    if (!job.anonymizing())
    {
        return analysis;
    }

    // What every page holds, once per page: as it is now and, for an edited page, also as it was. An edit writes the
    // content of a page again, so it has another number and another hash than the same content elsewhere, and a
    // duplicated page has another source; the redacted text is there all the same (review of 2027-01-02, B1).
    struct Contents
    {
        MaskedPageContent now;
        MaskedPageContent before;
    };
    std::map<std::pair<SourceId, int>, Contents> contents;
    for (const ExportJob::Page& page : job.pages)
    {
        const auto key = std::make_pair(page.source, page.sourcePage);
        if (!contents.count(key) && !job.encrypted.at(page.source))
        {
            const auto& now = job.documents.at(page.source);
            const auto& before = job.originals.at(page.original);
            Contents both;
            both.now = collectPageContent(*now, page.sourcePage);
            both.before = now == before ? both.now : collectPageContent(*before, page.sourcePage);
            contents.emplace(key, std::move(both));
        }
    }
    const auto overlap = [](const auto& a, const auto& b)
    {
        return std::any_of(a.begin(), a.end(), [&b](const auto& item) { return b.count(item) > 0; });
    };

    for (int i = 0; i < int(job.pages.size()); ++i)
    {
        const ExportJob::Page& masked = job.pages[i];
        if (masked.masks.empty() || !contents.count({ masked.source, masked.sourcePage }))
        {
            continue;
        }
        const Contents& maskedContent = contents.at({ masked.source, masked.sourcePage });

        std::vector<int> duplicates;
        std::vector<int> sharing;
        std::vector<int> sharedContent;
        for (int j = 0; j < int(job.pages.size()); ++j)
        {
            const ExportJob::Page& kept = job.pages[j];
            if (!kept.masks.empty() || !contents.count({ kept.source, kept.sourcePage }))
            {
                continue;
            }
            if (kept.original == masked.original && kept.sourcePage == masked.sourcePage)
            {
                duplicates.push_back(j + 1);
                continue;
            }
            const Contents& keptContent = contents.at({ kept.source, kept.sourcePage });
            // Object numbers mean the same object in the files as they were opened only.
            const bool sameFile = kept.original == masked.original;
            bool contentShared = sameFile && overlap(maskedContent.before.paintingContentIds, keptContent.before.paintingContentIds);
            bool shared = sameFile && overlap(maskedContent.before.graphicIds, keptContent.before.graphicIds);
            for (const MaskedPageContent* a : { &maskedContent.before, &maskedContent.now })
            {
                for (const MaskedPageContent* b : { &keptContent.before, &keptContent.now })
                {
                    contentShared = contentShared || overlap(a->paintingContentHashes, b->paintingContentHashes);
                    shared = shared || overlap(a->graphicHashes, b->graphicHashes);
                }
            }
            if (contentShared)
            {
                sharedContent.push_back(j + 1);
                continue;
            }
            if (shared)
            {
                sharing.push_back(j + 1);
            }
        }

        if (!duplicates.empty())
        {
            analysis.blocking << QObject::tr("Page %1 is redacted, but the same original page appears again as page %2 without these "
                                             "redactions. Redact or delete page %2.")
                                     .arg(i + 1).arg(pageList(duplicates));
        }
        if (!sharedContent.empty())
        {
            analysis.blocking << QObject::tr("Page %2 uses the same page content as redacted page %1, including parts "
                                             "that may be hidden on page %2. Redact page %2 as well or delete it.")
                                     .arg(i + 1).arg(pageList(sharedContent));
        }
        if (!sharing.empty())
        {
            analysis.confirmations << QObject::tr("An image or graphic of redacted page %1 also appears unchanged on page %2. What is visible "
                                                  "there is kept.")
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

/// Annotations of kept pages keep only plain navigation: links to a page or a web address and named page actions.
/// Scripts, launches, form submissions and every other action go, as do the additional actions (/AA) and the
/// action chains (/Next), which may hold such actions (review A1 object matrix, M10).
static void removeAnnotationActions(pdf::PDFDocumentBuilder& builder, pdf::PDFObjectReference annotation)
{
    removeKeys(builder, annotation, { "AA" });
    const pdf::PDFObject object = builder.getObjectByReference(annotation);   // a copy: setObject replaces it
    if (!object.isDictionary() || !object.getDictionary()->hasKey("A"))
    {
        return;
    }
    const pdf::PDFObjectStorage* storage = builder.getStorage();
    const pdf::PDFObject action = storage->getObject(object.getDictionary()->get("A"));
    const pdf::PDFDictionary* actionDictionary = action.isDictionary() ? action.getDictionary() : nullptr;
    const pdf::PDFObject type = actionDictionary ? storage->getObject(actionDictionary->get("S")) : pdf::PDFObject();
    const bool navigation = type.isName() && (type.getString() == "GoTo" || type.getString() == "URI" || type.getString() == "Named");
    pdf::PDFDictionaryBuilder annotationBuilder(*object.getDictionary());
    if (!navigation)
    {
        annotationBuilder.removeEntry("A");
    }
    else if (actionDictionary->hasKey("Next"))
    {
        pdf::PDFDictionaryBuilder actionBuilder(*actionDictionary);
        actionBuilder.removeEntry("Next");
        annotationBuilder.setEntry(key("A"), pdf::PDFObject::createDictionary(std::move(actionBuilder)));
    }
    else
    {
        return;
    }
    builder.setObject(annotation, pdf::PDFObject::createDictionary(std::move(annotationBuilder)));
}

static bool isForm(const pdf::PDFObjectStorage& storage, const pdf::PDFObject& object)
{
    if (!object.isStream())
    {
        return false;
    }
    const pdf::PDFObject& subtype = storage.getObject(object.getStream()->getDictionary()->get("Subtype"));
    return subtype.isName() && subtype.getString() == "Form";
}

/// Adds to \p drawn the XObjects of \p resources that are drawn indirectly with these resources (review of 2027-01-02,
/// B3): by forms without resources of their own, by tiling patterns, groups of soft masks and glyphs of Type 3 fonts
/// without them. Patterns, masks and fonts count whether the content uses them or not. False: a content cannot be read.
static bool addIndirectlyDrawn(pdf::PDFDocumentBuilder& builder, const pdf::PDFDictionary* resources, std::set<QByteArray>& drawn)
{
    const pdf::PDFObjectStorage* storage = builder.getStorage();
    const auto dictionaryIn = [storage](const pdf::PDFObject& object) -> const pdf::PDFDictionary*
    {
        const pdf::PDFObject& resolved = storage->getObject(object);
        return resolved.isDictionary() ? resolved.getDictionary() : resolved.isStream() ? resolved.getStream()->getDictionary() : nullptr;
    };
    std::vector<QByteArray> queue(drawn.begin(), drawn.end());
    const auto read = [&](const pdf::PDFObject& object)
    {
        const pdf::PDFObject content = storage->getObject(object);
        if (!content.isStream())
        {
            return true;
        }
        ContentUse use;
        bool decodedOk = false;
        const QByteArray data = decodeStream(builder, content.getStream(), &decodedOk);
        if (!decodedOk || !analyzeContent(data, use))
        {
            return false;
        }
        for (const QByteArray& name : use.drawnNames)
        {
            if (drawn.insert(name).second)
            {
                queue.push_back(name);
            }
        }
        return true;
    };
    const auto entries = [&](const char* category, const auto& examine)
    {
        const pdf::PDFDictionary* all = dictionaryIn(resources->get(category));
        for (size_t i = 0; all && i < all->getCount(); ++i)
        {
            const pdf::PDFDictionary* entry = dictionaryIn(all->getValue(i));
            if (entry && !examine(all->getValue(i), entry))
            {
                return false;
            }
        }
        return true;
    };
    const bool readable =
        entries("Pattern", [&](const pdf::PDFObject& object, const pdf::PDFDictionary* pattern)
                { return pattern->hasKey("Resources") || read(object); }) &&
        entries("ExtGState", [&](const pdf::PDFObject&, const pdf::PDFDictionary* state)
                {
                    const pdf::PDFDictionary* mask = dictionaryIn(state->get("SMask"));
                    const pdf::PDFDictionary* group = mask ? dictionaryIn(mask->get("G")) : nullptr;
                    return !group || group->hasKey("Resources") || read(mask->get("G"));
                }) &&
        entries("Font", [&](const pdf::PDFObject&, const pdf::PDFDictionary* font)
                {
                    const pdf::PDFDictionary* glyphs = font->hasKey("Resources") ? nullptr : dictionaryIn(font->get("CharProcs"));
                    for (size_t i = 0; glyphs && i < glyphs->getCount(); ++i)
                    {
                        if (!read(glyphs->getValue(i)))
                        {
                            return false;
                        }
                    }
                    return true;
                });
    if (!readable)
    {
        return false;
    }
    const pdf::PDFDictionary* xobjects = dictionaryIn(resources->get("XObject"));
    while (xobjects && !queue.empty())
    {
        const QByteArray name = queue.back();
        queue.pop_back();
        const pdf::PDFObject form = storage->getObject(xobjects->get(name));
        if (isForm(*storage, form) && !form.getStream()->getDictionary()->hasKey("Resources") && !read(xobjects->get(name)))
        {
            return false;
        }
    }
    return true;
}

/// Keeps in \p resourcesObject only the XObjects that are drawn (\p drawn, plus what addIndirectlyDrawn() finds); forms with own resources are pruned the same way. Returns the new resources (a direct
/// dictionary) or the unchanged object. Whenever a content stream cannot be parsed, everything is kept.
static pdf::PDFObject pruneXObjects(pdf::PDFDocumentBuilder& builder, const pdf::PDFObject& resourcesObject,
                                    std::set<QByteArray> drawn, std::set<pdf::PDFObjectReference>& visitedForms, int depth)
{
    const pdf::PDFObjectStorage* storage = builder.getStorage();
    const pdf::PDFObject resolvedResources = storage->getObject(resourcesObject);   // copies keep the data alive
    if (!resolvedResources.isDictionary() || depth > 16)
    {
        return resourcesObject;
    }
    const pdf::PDFDictionary* resources = resolvedResources.getDictionary();
    const pdf::PDFObject resolvedXObjects = storage->getObject(resources->get("XObject"));
    if (!resolvedXObjects.isDictionary())
    {
        return resourcesObject;
    }
    const pdf::PDFDictionary* xobjects = resolvedXObjects.getDictionary();

    if (!addIndirectlyDrawn(builder, resources, drawn))
    {
        return resourcesObject;
    }

    // Forms with own resources: the same for their resources (every form object once).
    for (const QByteArray& name : drawn)
    {
        const pdf::PDFObject& value = xobjects->get(name);
        if (!value.isReference() || visitedForms.count(value.getReference()))
        {
            continue;
        }
        visitedForms.insert(value.getReference());
        const pdf::PDFObject form = storage->getObject(value);
        if (!isForm(*storage, form) || !form.getStream()->getDictionary()->hasKey("Resources"))
        {
            continue;
        }
        ContentUse use;
        bool decodedOk = false;
        const QByteArray formContent = decodeStream(builder, form.getStream(), &decodedOk);
        if (!decodedOk || !analyzeContent(formContent, use))
        {
            continue;
        }
        const pdf::PDFObject& formResources = form.getStream()->getDictionary()->get("Resources");
        pdf::PDFObject pruned = pruneXObjects(builder, formResources, use.drawnNames, visitedForms, depth + 1);
        if (!(pruned == formResources))
        {
            pdf::PDFDictionaryBuilder formDictionary(*form.getStream()->getDictionary());
            formDictionary.setEntry(pdf::PDFInplaceOrMemoryString("Resources"), std::move(pruned));
            QByteArray data = *form.getStream()->getContent();
            builder.setObject(value.getReference(), pdf::PDFObject::createStream(pdf::PDFStream(std::move(formDictionary), std::move(data))));
        }
    }

    pdf::PDFDictionaryBuilder kept;
    for (size_t i = 0; i < xobjects->getCount(); ++i)
    {
        if (drawn.count(xobjects->getKey(i).getString()))
        {
            kept.addEntry(pdf::PDFInplaceOrMemoryString(xobjects->getKey(i).getString()), xobjects->getValue(i));
        }
    }
    if (kept.getCount() == xobjects->getCount())
    {
        return resourcesObject;
    }
    pdf::PDFDictionaryBuilder newResources(*resources);
    newResources.setEntry(pdf::PDFInplaceOrMemoryString("XObject"), pdf::PDFObject::createDictionary(std::move(kept)));
    return pdf::PDFObject::createDictionary(std::move(newResources));
}

void dropXObjectsNoLongerDrawn(pdf::PDFDocumentBuilder& builder, pdf::PDFObjectReference pageReference,
                               const QByteArray& before, const QByteArray& after)
{
    const pdf::PDFObjectStorage* storage = builder.getStorage();
    const pdf::PDFObject pageObject = builder.getObjectByReference(pageReference);
    const pdf::PDFObject resourcesObject = pageObject.isDictionary() ? storage->getObject(pageObject.getDictionary()->get("Resources")) : pdf::PDFObject();
    const pdf::PDFObject xobjectsObject = resourcesObject.isDictionary() ? storage->getObject(resourcesObject.getDictionary()->get("XObject")) : pdf::PDFObject();
    ContentUse old, now;
    if (!xobjectsObject.isDictionary() || !analyzeContent(before, old) || !analyzeContent(after, now) ||
        !addIndirectlyDrawn(builder, resourcesObject.getDictionary(), now.drawnNames))
    {
        return;
    }
    pdf::PDFDictionaryBuilder kept(*xobjectsObject.getDictionary());
    bool changed = false;
    for (const QByteArray& name : old.drawnNames)
    {
        if (!now.drawnNames.count(name) && xobjectsObject.getDictionary()->hasKey(name))
        {
            kept.removeEntry(name);
            changed = true;
        }
    }
    if (changed)
    {
        pdf::PDFDictionaryBuilder resources(*resourcesObject.getDictionary());
        resources.setEntry(pdf::PDFInplaceOrMemoryString("XObject"), pdf::PDFObject::createDictionary(std::move(kept)));
        pdf::PDFDictionaryBuilder page(*pageObject.getDictionary());
        page.setEntry(pdf::PDFInplaceOrMemoryString("Resources"), pdf::PDFObject::createDictionary(std::move(resources)));
        builder.setObject(pageReference, pdf::PDFObject::createDictionary(std::move(page)));
    }
}

/// A retained page keeps only the XObjects it draws (review findings A1-C1, A1-C2): images or forms that are
/// inherited from the page tree or listed but never drawn could hold content of a redacted page.
static void pruneUndrawnXObjects(pdf::PDFDocumentBuilder& builder, pdf::PDFObjectReference pageReference,
                                 std::set<pdf::PDFObjectReference>& visitedForms)
{
    const pdf::PDFObjectStorage* storage = builder.getStorage();
    const pdf::PDFObject pageObject = builder.getObjectByReference(pageReference);
    if (!pageObject.isDictionary())
    {
        return;
    }
    const pdf::PDFDictionary* page = pageObject.getDictionary();
    ContentUse use;
    for (const pdf::PDFObjectReference& reference : contentReferences(*storage, page->get("Contents")))
    {
        const pdf::PDFObject content = storage->getObject(reference);
        if (!content.isStream())
        {
            continue;
        }
        bool decodedOk = false;
        const QByteArray data = decodeStream(builder, content.getStream(), &decodedOk);
        if (!decodedOk || !analyzeContent(data, use))
        {
            return;
        }
    }
    const pdf::PDFObject& resources = page->get("Resources");
    pdf::PDFObject pruned = pruneXObjects(builder, resources, use.drawnNames, visitedForms, 0);
    if (!(pruned == resources))
    {
        pdf::PDFDictionaryBuilder pageDictionary(*page);
        pageDictionary.setEntry(pdf::PDFInplaceOrMemoryString("Resources"), std::move(pruned));
        builder.setObject(pageReference, pdf::PDFObject::createDictionary(std::move(pageDictionary)));
    }
}

/// Document wide clean-up of an anonymizing export (see docs/ARCHITECTURE.md, "Clean-up"). \p rasterized tells for
/// every page of the result whether it is a new raster page.
static pdf::PDFDocument anonymizeAssembledDocument(const pdf::PDFDocument& assembled, const std::vector<bool>& rasterized)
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
    //    lose their links to form fields and to other annotations (the field tree may hold values of removed pages),
    //    their associated files and every action except plain navigation.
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
                removeAnnotationActions(builder, annotation);
            }
        }
    }

    // 3b. Retained pages keep only the XObjects they draw.
    std::set<pdf::PDFObjectReference> visitedForms;
    for (size_t index = 0; index < pages.size(); ++index)
    {
        if (index >= rasterized.size() || !rasterized[index])
        {
            pruneUndrawnXObjects(builder, pages[index], visitedForms);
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

/// Entries of the document information that the engine writes itself on every save (the sanitizer removed those of
/// the sources). /Producer is the engine's name and version, which every PDF Ninja OCR layer also stores in its layer
/// data: counted as a leftover, it made every redaction of a page made searchable before fail (owner's report of
/// 2026-12-16). Every other entry of /Info is still checked.
static bool isWrittenByEngine(const QByteArray& infoKey)
{
    return infoKey == "Producer" || infoKey == "ModDate";
}

/// All streams (raw data hashes) and strings of a document, except the values isWrittenByEngine() names.
static void collectDocumentContent(const pdf::PDFDocument& document, std::set<QByteArray>& streamHashes,
                                   std::set<QByteArray>& strings, int* orphanPages,
                                   const std::set<pdf::PDFObjectReference>& finalPages)
{
    const pdf::PDFObjectStorage& storage = document.getStorage();
    const pdf::PDFObject trailerObject = storage.getTrailerDictionary();
    const pdf::PDFDictionary* trailer = trailerObject.isDictionary() ? trailerObject.getDictionary() : nullptr;
    const pdf::PDFObject infoEntry = trailer ? trailer->get("Info") : pdf::PDFObject();
    const pdf::PDFObject info = storage.getObject(infoEntry);
    std::vector<pdf::PDFObject> stack;
    for (size_t i = 0; i < storage.getObjects().size(); ++i)
    {
        const pdf::PDFObject& object = storage.getObjects()[i].object;
        const pdf::PDFObjectReference reference(pdf::PDFInteger(i), storage.getObjects()[i].generation);
        if (infoEntry.isReference() && infoEntry.getReference().objectNumber == reference.objectNumber &&
            infoEntry.getReference().generation == reference.generation)
        {
            continue; // walked below, without the entries the engine writes
        }
        if (object.isStream())
        {
            const QByteArray decoded = decodeStream(document, object.getStream());
            for (const QByteArray* data : { object.getStream()->getContent(), &decoded })
            {
                if (data->size() >= MIN_HASHED_STREAM)
                {
                    streamHashes.insert(sha256(*data));
                }
            }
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
    if (trailer)
    {
        for (size_t i = 0; i < trailer->getCount(); ++i)
        {
            if (trailer->getKey(i).getString() != "Info")
            {
                stack.push_back(trailer->getValue(i));
            }
        }
    }
    if (info.isDictionary())
    {
        const pdf::PDFDictionary* entries = info.getDictionary();
        for (size_t i = 0; i < entries->getCount(); ++i)
        {
            if (!isWrittenByEngine(entries->getKey(i).getString()))
            {
                stack.push_back(entries->getValue(i));
            }
        }
    }
    else
    {
        stack.push_back(info);
    }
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
    // Everything of the redacted source pages ...
    std::set<QByteArray> maskedStreams, maskedStrings, keptStreams, keptStrings;
    std::set<std::pair<SourceId, int>> done;
    for (const ExportJob::Page& page : job.pages)
    {
        if (page.masks.empty() || !done.insert({ page.source, page.sourcePage }).second)
        {
            continue;
        }
        // The page as it was as well: an edit must not leave the old content behind either.
        for (const auto& document : { job.documents.at(page.source), job.originals.at(page.original) })
        {
            const MaskedPageContent content = collectPageContent(*document, page.sourcePage);
            maskedStreams.insert(content.streamHashes.begin(), content.streamHashes.end());
            maskedStrings.insert(content.strings.begin(), content.strings.end());
        }
    }
    // ... may only be in the result where a retained page of the result really holds it (review finding A1-C1: the
    // retained pages of the sources could hold more than the result keeps after pruning).
    // The new raster pages are generated and checked by PDF Ninja: data equal to them is what they show (for
    // example the same image when an already redacted file is redacted again), not a leftover.
    for (size_t i = 0; i < job.pages.size() && i < result.getCatalog()->getPageCount(); ++i)
    {
        const MaskedPageContent content = collectPageContent(result, int(i));
        keptStreams.insert(content.streamHashes.begin(), content.streamHashes.end());
        if (job.pages[i].masks.empty())
        {
            keptStrings.insert(content.strings.begin(), content.strings.end());
        }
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
        return QObject::tr("Internal check failed: the result still contains data of the redacted original pages "
                           "(%1 streams, %2 strings, %3 old page objects). Nothing was saved. "
                           "Please report this error with a synthetic sample file.")
            .arg(leakedStreams).arg(leakedStrings).arg(orphanPages);
    }
    return QString();
}

// ------------------------------------------------------------------------------------------------------------------
// Optional content after the assembly
// ------------------------------------------------------------------------------------------------------------------

static const pdf::PDFDictionary* dictionaryOf(const pdf::PDFObject& object)
{
    return object.isDictionary() ? object.getDictionary() : object.isStream() ? object.getStream()->getDictionary() : nullptr;
}

/// Finds the copies of the optional content groups of a source page in the corresponding page of the result: both
/// object trees are walked in parallel by dictionary key and array position (resources, forms, images,
/// annotations, membership dictionaries). Links to other pages, /Parent and /P are not followed.
static void mapOptionalContentGroups(const pdf::PDFObjectStorage& sourceStorage, const pdf::PDFObject& sourceObject,
                                     const pdf::PDFObjectStorage& resultStorage, const pdf::PDFObject& resultObject,
                                     std::map<pdf::PDFObjectReference, pdf::PDFObjectReference>& groups,
                                     std::set<pdf::PDFObjectReference>& visited, int depth)
{
    if (depth > 32 || (sourceObject.isReference() && !visited.insert(sourceObject.getReference()).second))
    {
        return;
    }
    const pdf::PDFObject source = sourceStorage.getObject(sourceObject);
    const pdf::PDFObject result = resultStorage.getObject(resultObject);
    const pdf::PDFDictionary* sourceDictionary = dictionaryOf(source);
    const pdf::PDFDictionary* resultDictionary = dictionaryOf(result);
    if (sourceDictionary && resultDictionary)
    {
        const pdf::PDFObject& type = sourceStorage.getObject(sourceDictionary->get("Type"));
        if (type.isName() && type.getString() == "OCG")
        {
            if (sourceObject.isReference() && resultObject.isReference())
            {
                groups.emplace(sourceObject.getReference(), resultObject.getReference());
            }
            return;
        }
        if (depth > 0 && type.isName() && type.getString() == "Page")
        {
            return;
        }
        for (size_t i = 0; i < sourceDictionary->getCount(); ++i)
        {
            const QByteArray name = sourceDictionary->getKey(i).getString();
            if (name != "Parent" && name != "P" && resultDictionary->hasKey(name))
            {
                mapOptionalContentGroups(sourceStorage, sourceDictionary->getValue(i), resultStorage, resultDictionary->get(name),
                                         groups, visited, depth + 1);
            }
        }
    }
    else if (source.isArray() && result.isArray())
    {
        const size_t count = std::min(source.getArray()->getCount(), result.getArray()->getCount());
        for (size_t i = 0; i < count; ++i)
        {
            mapOptionalContentGroups(sourceStorage, source.getArray()->getItem(i), resultStorage, result.getArray()->getItem(i),
                                     groups, visited, depth + 1);
        }
    }
}

/// The /Order array of a source configuration with the groups of the result; groups that are not in the result
/// are left out, and so are labels in anonymizing exports.
static pdf::PDFObject mapOrder(const pdf::PDFObjectStorage& storage, const pdf::PDFObject& order,
                               const std::map<pdf::PDFObjectReference, pdf::PDFObjectReference>& groups, bool keepLabels, int depth)
{
    const pdf::PDFObject resolved = storage.getObject(order);
    if (!resolved.isArray() || depth > 16)
    {
        return pdf::PDFObject();
    }
    pdf::PDFArrayBuilder builder;
    bool hasGroup = false;
    for (size_t i = 0; i < resolved.getArray()->getCount(); ++i)
    {
        const pdf::PDFObject& item = resolved.getArray()->getItem(i);
        if (item.isReference() && groups.count(item.getReference()))
        {
            builder.appendItem(pdf::PDFObject::createReference(groups.at(item.getReference())));
            hasGroup = true;
        }
        else if (item.isString() && keepLabels)
        {
            builder.appendItem(item);
        }
        else if (!item.isReference() || storage.getObject(item).isArray())
        {
            pdf::PDFObject inner = mapOrder(storage, item, groups, keepLabels, depth + 1);
            if (!inner.isNull())
            {
                builder.appendItem(std::move(inner));
                hasGroup = true;
            }
        }
    }
    return hasGroup ? pdf::PDFObject::createArray(std::move(builder)) : pdf::PDFObject();
}

/// The engine (PDF4QT 1.7.1.0) never writes /OCProperties into a document assembled from several documents - and a
/// redaction always adds the document of the new raster pages - so hidden layers of unchanged pages would become
/// visible in the saved file (review A1 object matrix, M07). This writes a default configuration for the groups
/// that the unchanged pages of the result use, with the default states of their sources (hidden wins when two
/// sources disagree about the same group). Everything else of the source configurations (names, usage, alternative
/// configurations) is left out.
static pdf::PDFDocument restoreOptionalContent(const ExportJob& job, const pdf::PDFDocument& assembled, bool anonymizing)
{
    const pdf::PDFObjectStorage& resultStorage = assembled.getStorage();
    const pdf::PDFCatalog* resultCatalog = assembled.getCatalog();
    pdf::PDFDocumentBuilder builder(&assembled);
    const pdf::PDFObject catalogObject = builder.getObjectByReference(builder.getCatalogReference());
    if (!catalogObject.isDictionary() || catalogObject.getDictionary()->hasKey("OCProperties"))
    {
        return assembled;
    }

    std::map<SourceId, std::map<pdf::PDFObjectReference, pdf::PDFObjectReference>> groupsBySource;
    for (size_t i = 0; i < job.pages.size() && i < resultCatalog->getPageCount(); ++i)
    {
        const ExportJob::Page& page = job.pages[i];
        if (!page.masks.empty())
        {
            continue;
        }
        const pdf::PDFDocument& source = *job.documents.at(page.source);
        const pdf::PDFPage* sourcePage = source.getCatalog()->getPage(page.sourcePage);
        const pdf::PDFPage* resultPage = resultCatalog->getPage(i);
        if (!sourcePage || !resultPage || source.getCatalog()->getOptionalContentProperties()->getAllOptionalContentGroups().empty())
        {
            continue;
        }
        auto& groups = groupsBySource[page.source];
        std::set<pdf::PDFObjectReference> visited;
        mapOptionalContentGroups(source.getStorage(), pdf::PDFObject::createReference(sourcePage->getPageReference()), resultStorage,
                                 pdf::PDFObject::createReference(resultPage->getPageReference()), groups, visited, 0);
        // Resources inherited from the page tree of the source are written into the page of the result.
        mapOptionalContentGroups(source.getStorage(), sourcePage->getResources(), resultStorage, resultPage->getResources(),
                                 groups, visited, 1);
    }

    std::vector<pdf::PDFObjectReference> all;
    std::set<pdf::PDFObjectReference> hidden, locked;
    pdf::PDFArrayBuilder order, radioGroups;
    bool hasOrder = false, hasRadioGroups = false;
    for (const auto& [id, groups] : groupsBySource)
    {
        if (groups.empty())
        {
            continue;
        }
        const pdf::PDFDocument& source = *job.documents.at(id);
        const pdf::PDFOptionalContentConfiguration& configuration = source.getCatalog()->getOptionalContentProperties()->getDefaultConfiguration();
        const auto contains = [](const std::vector<pdf::PDFObjectReference>& list, pdf::PDFObjectReference reference)
        { return std::find(list.begin(), list.end(), reference) != list.end(); };
        for (const auto& [sourceGroup, resultGroup] : groups)
        {
            if (std::find(all.begin(), all.end(), resultGroup) == all.end())
            {
                all.push_back(resultGroup);
            }
            const bool off = configuration.getBaseState() == pdf::PDFOptionalContentConfiguration::BaseState::OFF
                                 ? !contains(configuration.getOnArray(), sourceGroup)
                                 : contains(configuration.getOffArray(), sourceGroup);
            if (off)
            {
                hidden.insert(resultGroup);
            }
            if (contains(configuration.getLocked(), sourceGroup))
            {
                locked.insert(resultGroup);
            }
        }
        pdf::PDFObject mapped = mapOrder(source.getStorage(), configuration.getOrder(), groups, !anonymizing, 0);
        if (!mapped.isNull())
        {
            for (size_t i = 0; i < mapped.getArray()->getCount(); ++i)
            {
                order.appendItem(mapped.getArray()->getItem(i));
            }
            hasOrder = true;
        }
        for (const std::vector<pdf::PDFObjectReference>& radio : configuration.getRadioButtonGroups())
        {
            pdf::PDFArrayBuilder members;
            size_t count = 0;
            for (pdf::PDFObjectReference member : radio)
            {
                if (groups.count(member))
                {
                    members.appendItem(pdf::PDFObject::createReference(groups.at(member)));
                    ++count;
                }
            }
            if (count > 1)
            {
                radioGroups.appendItem(pdf::PDFObject::createArray(std::move(members)));
                hasRadioGroups = true;
            }
        }
    }
    if (all.empty())
    {
        return assembled;
    }

    const auto referenceArray = [](const auto& references)
    {
        pdf::PDFArrayBuilder array;
        for (pdf::PDFObjectReference reference : references)
        {
            array.appendItem(pdf::PDFObject::createReference(reference));
        }
        return pdf::PDFObject::createArray(std::move(array));
    };
    pdf::PDFDictionaryBuilder defaults;
    defaults.addEntry(key("BaseState"), pdf::PDFObject::createName(QByteArray("ON")));
    defaults.addEntry(key("OFF"), referenceArray(hidden));
    defaults.addEntry(key("Order"), hasOrder ? pdf::PDFObject::createArray(std::move(order)) : referenceArray(all));
    if (hasRadioGroups)
    {
        defaults.addEntry(key("RBGroups"), pdf::PDFObject::createArray(std::move(radioGroups)));
    }
    if (!locked.empty())
    {
        defaults.addEntry(key("Locked"), referenceArray(locked));
    }
    pdf::PDFDictionaryBuilder properties;
    properties.addEntry(key("OCGs"), referenceArray(all));
    properties.addEntry(key("D"), pdf::PDFObject::createDictionary(std::move(defaults)));
    const pdf::PDFObjectReference propertiesReference = builder.addObject(pdf::PDFObject::createDictionary(std::move(properties)));
    pdf::PDFDictionaryBuilder catalog(*catalogObject.getDictionary());
    catalog.setEntry(key("OCProperties"), pdf::PDFObject::createReference(propertiesReference));
    builder.setObject(builder.getCatalogReference(), pdf::PDFObject::createDictionary(std::move(catalog)));
    return builder.build();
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
        result.error = QObject::tr("The document has no pages.");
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
    const int totalSteps = masked + 2 + (options.searchable ? int(job.pages.size()) : 0);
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
            result.error = QObject::tr("Cancelled.");
            return result;
        }
        if (progress)
        {
            progress(step, totalSteps, QObject::tr("Redacting page %1 …").arg(i + 1));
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
        // A page that the engine could not draw completely is not saved (review finding A1-H2): content next to
        // the redacted areas could be missing in the new image.
        if (!raster.renderErrors.isEmpty())
        {
            QStringList errors = raster.renderErrors.mid(0, 5);
            result.error = QObject::tr("Page %1 could not be drawn completely, so content next to the redacted areas "
                                       "could be missing. Nothing was saved.\n\n%2")
                               .arg(i + 1).arg(errors.join(QLatin1Char('\n')));
            return result;
        }
        result.statistics.dpis << raster.image.dpi;
        rasterIndexOfJobPage[i] = int(rasterPages.size());
        rasterPages.emplace_back(geometry, std::move(raster.image));
        ++step;
    }
    contexts.clear();

    if (progress)
    {
        progress(step, totalSteps, QObject::tr("Assembling the document …"));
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
        result.error = QObject::tr("The document could not be assembled: %1").arg(assembleResult.getErrorMessage());
        return result;
    }
    pdf::PDFDocument document = manipulator.takeAssembledDocument();
    ++step;

    // 3. Anonymizing exports: clean-up and leak check.
    OcrPreparation ocrPreparation;
    if (anonymizing)
    {
        if (progress)
        {
            progress(step, totalSteps, QObject::tr("Cleaning and checking the document …"));
        }
        if (options.searchable)
        {
            ocrPreparation = prepareOcrLayers(document, cancel, options.ocr.replaceOwnLayers, options.ocr.pages);
            if (cancel && cancel->load())
            {
                result.cancelled = true;
                result.error = QObject::tr("Cancelled.");
                return result;
            }
        }
        std::vector<bool> rasterized;
        for (const ExportJob::Page& page : job.pages)
        {
            rasterized.push_back(!page.masks.empty());
        }
        document = anonymizeAssembledDocument(document, rasterized);
        document = restoreOptionalContent(job, document, true);
        const QString leak = checkForLeaks(job, document);
        if (!leak.isEmpty())
        {
            result.error = leak;
            return result;
        }
    }
    else
    {
        if (options.searchable)
        {
            ocrPreparation = prepareOcrLayers(document, cancel, options.ocr.replaceOwnLayers, options.ocr.pages);
            if (cancel && cancel->load())
            {
                result.cancelled = true;
                result.error = QObject::tr("Cancelled.");
                return result;
            }
        }
        document = restoreOptionalContent(job, document, false);
    }

    pdf::PDFObjectStorage storage = document.getStorage();
    auto exported = std::make_shared<pdf::PDFDocument>(std::move(storage), resultVersion(job), QByteArray());
    if (options.searchable)
    {
        // Check the image-only redaction invariant before any OCR. The recognizer sees only this final document.
        result.error = verifyWrittenDocument(job, *exported);
        if (!result.error.isEmpty())
        {
            return result;
        }
        QElapsedTimer ocrTimer;
        ocrTimer.start();
        const auto pageStarted = [&](int index)
        {
            if (progress)
            {
                progress(masked + 2 + index, totalSteps,
                         QObject::tr("Recognizing text on page %1 of %2 …").arg(index + 1).arg(job.pages.size()));
            }
        };
        OcrRun run;
        result.error = addOcrLayers(exported, options.ocrForcePages, options.ocr, ocrPreparation, run, pageStarted, cancel);
        result.statistics.ocrPages = run.recognizedPages;
        result.statistics.ocrWords = std::move(run.words);
        result.statistics.ocrSkipped = run.skippedPages;
        result.statistics.ocrCurrentLayers = run.currentLayerPages;
        result.statistics.ocrReplacedLayers = run.replacedLayerPages;
        result.statistics.ocrStaleLayers = run.staleLayerPages;
        result.statistics.ocrMilliseconds = ocrTimer.elapsed();
        if (!result.error.isEmpty())
        {
            result.cancelled = cancel && cancel->load();
            return result;
        }
        if (!run.unreplaceablePages.isEmpty())
        {
            auto blockedPages = run.unreplaceablePages.values();
            std::sort(blockedPages.begin(), blockedPages.end());
            QStringList pages;
            for (int index : blockedPages)
            {
                pages.append(QString::number(index + 1));
            }
            result.warnings << QObject::tr("Outdated OCR text could not be safely replaced on these pages: %1.")
                                   .arg(pages.join(QStringLiteral(", ")));
        }
    }
    *output = std::move(exported);

    result.statistics.pages = int(job.pages.size());
    result.statistics.rasterizedPages = masked;
    result.statistics.milliseconds = timer.elapsed();
    result.ok = true;
    return result;
}

// ------------------------------------------------------------------------------------------------------------------
// Verification of the written file
// ------------------------------------------------------------------------------------------------------------------

/// True if every text showing operator of \p content runs with text rendering mode 3 (invisible). q and Q save and
/// restore the mode with the graphics state; the mode starts at 0 (fill), so a text without "3 Tr" is visible.
static bool showsOnlyInvisibleText(const QByteArray& content)
{
    try
    {
        std::vector<int> saved;
        int mode = 0;
        pdf::PDFLexicalAnalyzer analyzer(content.constBegin(), content.constEnd());
        pdf::PDFLexicalAnalyzer::Token previous;
        while (true)
        {
            const pdf::PDFLexicalAnalyzer::Token token = analyzer.fetch();
            if (token.type == pdf::PDFLexicalAnalyzer::TokenType::EndOfFile)
            {
                return true;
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
                    if (previous.type != pdf::PDFLexicalAnalyzer::TokenType::Integer)
                    {
                        return false;
                    }
                    mode = previous.data.toInt();
                }
                else if ((command == "Tj" || command == "TJ" || command == "'" || command == "\"") && mode != 3)
                {
                    return false;
                }
            }
            previous = token;
        }
    }
    catch (const std::exception&)
    {
        return false;
    }
}

// Comparison of a written text layer with the words handed to the writer (review finding M1). Permitted differences,
// and nothing else:
//  * text: the characters are compared as UTF-16 code units, exactly and in order, without Unicode normalization;
//    white space the engine extracts between words is ignored (the writer may separate words by spacing);
//  * position in the content: the text origin of every character lies in the bounding box of its word's quad,
//    widened by 0.5 pt (the writer puts the origin on the bottom edge or on the baseline inside the quad);
//  * private data (/PieceInfo): the same words in the same order, each quad point within 0.01 pt.
static constexpr qreal ocrOriginTolerance = 0.5;
static constexpr qreal ocrQuadTolerance = 0.01;

/// The layer data in /PieceInfo of the written page hold exactly the expected words with their quads.
static bool layerDataMatches(const pdf::PDFDocument& written, int index, const std::vector<OcrWordRecord>& expected)
{
    const std::optional<pdf::PDFOCRPageResult> layer = pdf::PDFOCRTextLayerWriter::readLayer(&written, index);
    if (!layer)
    {
        return false;
    }
    const std::vector<const pdf::PDFOCRWord*> words = layer->getWords();
    if (words.size() != expected.size())
    {
        return false;
    }
    for (size_t i = 0; i < words.size(); ++i)
    {
        if (words[i]->text != expected[i].text)
        {
            return false;
        }
        for (size_t corner = 0; corner < 4; ++corner)
        {
            const QPointF delta = words[i]->quad.points[corner] - expected[i].quad[corner];
            if (!(std::abs(delta.x()) <= ocrQuadTolerance && std::abs(delta.y()) <= ocrQuadTolerance))
            {
                return false;
            }
        }
    }
    return true;
}

/// The characters the content of the page shows are exactly the expected words, in order, each at its word.
static bool shownTextMatches(const std::vector<PageDrawContext::ShownCharacter>& shown,
                             const std::vector<OcrWordRecord>& expected)
{
    size_t next = 0;
    for (const OcrWordRecord& word : expected)
    {
        QPolygonF polygon;
        for (const QPointF& point : word.quad)
        {
            polygon << point;
        }
        const QRectF area = polygon.boundingRect().adjusted(-ocrOriginTolerance, -ocrOriginTolerance,
                                                             ocrOriginTolerance, ocrOriginTolerance);
        for (const QChar character : word.text)
        {
            while (next < shown.size() && shown[next].character.isSpace())
            {
                ++next;
            }
            if (next == shown.size() || shown[next].character != character || !area.contains(shown[next].origin))
            {
                return false;
            }
            ++next;
        }
    }
    while (next < shown.size() && shown[next].character.isSpace())
    {
        ++next;
    }
    return next == shown.size();
}

/// A redacted page with a text layer, checked on the written file alone: the same rule as for a redacted page without
/// OCR (one image and the generated content stream), plus exactly the text layer. The layer may show text only in
/// rendering mode 3, and the page shows exactly the words handed to the writer – same characters, same order, each at
/// its place – while the layer data repeat them with their quads. The document in memory is not used: a fault in
/// the layer writer or the serializer that put more or other text on the page would also be in it.
static bool verifyRedactedOcrPage(const pdf::PDFDocument& written, PageDrawContext& writtenContext, int index,
                                  const QByteArray& rasterContent, const std::vector<OcrWordRecord>& expectedWords)
{
    const pdf::PDFObjectStorage& storage = written.getStorage();
    const pdf::PDFPage* page = written.getCatalog()->getPage(size_t(index));
    if (!page->getAnnotations().empty())
    {
        return false;
    }
    const auto layer = pdf::PDFOCRTextLayerWriter::readLayerInfo(&written, index);
    if (!layer.isPresent || !layer.isContentOwn || !layer.isFontOwn)
    {
        return false;
    }

    // Resources: the image as /XObject /Im0 and the font of the layer, nothing else.
    const pdf::PDFDictionary* resources = storage.getDictionaryFromObject(page->getResources());
    const pdf::PDFDictionary* xobjects = resources ? storage.getDictionaryFromObject(resources->get("XObject")) : nullptr;
    const pdf::PDFDictionary* fonts = resources ? storage.getDictionaryFromObject(resources->get("Font")) : nullptr;
    if (!resources || !xobjects || !fonts || resources->getCount() != 2 || xobjects->getCount() != 1 ||
        fonts->getCount() != 1 || xobjects->getKey(0).getString() != "Im0" ||
        fonts->getKey(0).getString() != layer.fontKey || !fonts->getValue(0).isReference() ||
        fonts->getValue(0).getReference() != layer.fontReference)
    {
        return false;
    }
    const pdf::PDFObject& image = storage.getObject(xobjects->getValue(0));
    if (!image.isStream() || storage.getObject(image.getStream()->getDictionary()->get("Subtype")).getString() != "Image")
    {
        return false;
    }

    // Contents: "q", the raster stream, "Q" (the writer's isolation of the original content), then the layer.
    const pdf::PDFObject& contents = storage.getObject(page->getContents());
    if (!contents.isArray() || contents.getArray()->getCount() != 4)
    {
        return false;
    }
    QByteArray streams[4];
    for (size_t i = 0; i < 4; ++i)
    {
        const pdf::PDFObject& item = contents.getArray()->getItem(i);
        const pdf::PDFObject& stream = storage.getObject(item);
        bool ok = false;
        streams[i] = stream.isStream() ? decodeStream(written, stream.getStream(), &ok) : QByteArray();
        if (!ok || (i == 3 && (!item.isReference() || item.getReference() != layer.contentReference)))
        {
            return false;
        }
    }
    if (streams[0].trimmed() != "q" || streams[1].trimmed() != rasterContent.trimmed() || streams[2].trimmed() != "Q" ||
        !pdf::PDFOCRTextLayerWriter::isInvisibleTextStream(streams[3]) || !showsOnlyInvisibleText(streams[3]))
    {
        return false;
    }

    // The engine's view: no text besides the own layer, and exactly the expected words.
    if (!writtenContext.analyzeExistingText(index).textRectangles.empty())
    {
        return false;
    }
    return shownTextMatches(writtenContext.shownCharacters(index), expectedWords) &&
           layerDataMatches(written, index, expectedWords);
}

static QString verifyWrittenDocumentWithOcr(const ExportJob& job, const pdf::PDFDocument& written,
                                             const ExportStatistics& ocr, const pdf::PDFDocument& expectedLayers)
{
    const QList<int>& ocrPages = ocr.ocrPages;
    // The engine view of the written file, for redacted pages with a text layer. The file outlives the context.
    std::unique_ptr<PageDrawContext> writtenContext;
    const pdf::PDFCatalog* catalog = written.getCatalog();
    if (catalog->getPageCount() != job.pages.size())
    {
        return QObject::tr("Check failed: the new file has %1 instead of %2 pages.")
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
            return QObject::tr("Check failed: page %1 has a wrong rotation.").arg(i + 1);
        }
        const QSizeF a = actual.displaySizePoints(actual.baseQuarter);
        const QSizeF b = source.displaySizePoints(expected.quarter);
        if (std::abs(a.width() - b.width()) > 0.01 || std::abs(a.height() - b.height()) > 0.01)
        {
            return QObject::tr("Check failed: page %1 has a wrong size.").arg(i + 1);
        }

        if (ocrPages.contains(int(i)))
        {
            if (!verifyOcrLayer(expectedLayers, written, int(i)) ||
                !layerDataMatches(written, int(i), ocr.ocrWords.value(int(i))))
            {
                return QObject::tr("Check failed: the OCR layer or original content changed on page %1.").arg(i + 1);
            }
            if (expected.masks.empty())
            {
                continue;
            }
            if (!writtenContext)
            {
                writtenContext = std::make_unique<PageDrawContext>(
                    std::shared_ptr<const pdf::PDFDocument>(&written, [](const pdf::PDFDocument*) {}));
            }
            if (!verifyRedactedOcrPage(written, *writtenContext, int(i), rasterContentStream(source.displaySize(0)),
                                       ocr.ocrWords.value(int(i))))
            {
                return QObject::tr("Check failed: redacted page %1 contains more than the new image and its recognized text.")
                    .arg(i + 1);
            }
            continue;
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
                          decodeStream(written, contentObject.getStream()).trimmed() ==
                              rasterContentStream(source.displaySize(0)).trimmed();
        }
        if (!structureOk)
        {
            return QObject::tr("Check failed: redacted page %1 contains more than the new image.")
                .arg(i + 1);
        }
    }
    return QString();
}

QString verifyWrittenDocument(const ExportJob& job, const pdf::PDFDocument& written, const ExportStatistics& ocr)
{
    return verifyWrittenDocumentWithOcr(job, written, ocr, written);
}

static ExportResult exportPdfUnguarded(const ExportJob& job, const QString& targetPath, const ExportOptions& options,
                                       const ExportProgress& progress, const std::atomic_bool* cancel);

// The engine reports some damaged input with exceptions; analysis and export turn them into messages instead of
// ending the program.
ExportAnalysis analyzeExport(const ExportJob& job)
{
    QString message;
    try
    {
        return analyzeExportUnguarded(job);
    }
    catch (const pdf::PDFException& error)
    {
        message = error.getMessage();
    }
    catch (const std::exception& error)
    {
        message = QString::fromLocal8Bit(error.what());
    }
    ExportAnalysis analysis;
    analysis.blocking << QObject::tr("The document could not be analysed (%1). It cannot be saved.").arg(message);
    return analysis;
}

ExportResult exportPdf(const ExportJob& job, const QString& targetPath, const ExportOptions& options,
                       const ExportProgress& progress, const std::atomic_bool* cancel)
{
    QString message;
    try
    {
        return exportPdfUnguarded(job, targetPath, options, progress, cancel);
    }
    catch (const pdf::PDFException& error)
    {
        message = error.getMessage();
    }
    catch (const std::exception& error)
    {
        message = QString::fromLocal8Bit(error.what());
    }
    ExportResult result;
    result.error = QObject::tr("The document could not be processed (%1). Nothing was saved.").arg(message);
    return result;
}

static ExportResult exportPdfUnguarded(const ExportJob& job, const QString& targetPath, const ExportOptions& options,
                                       const ExportProgress& progress, const std::atomic_bool* cancel)
{
    QElapsedTimer timer;
    timer.start();

    // Protected files: the originals of the session and the sources of the job (except the session's own output).
    // Checked here and again immediately before the file is moved into place (review findings A1-C3, A1-H1).
    auto targetIsProtected = [&]() -> bool
    {
        for (const QString& path : options.protectedPaths)
        {
            if (isSameFile(path, targetPath))
            {
                return true;
            }
        }
        const bool ownOutput = !options.replaceableOutput.isEmpty() && isSameFile(options.replaceableOutput, targetPath);
        for (const auto& [id, path] : job.sourcePaths)
        {
            if (!ownOutput && isSameFile(path, targetPath))
            {
                return true;
            }
        }
        return false;
    };
    const QString protectedMessage = QObject::tr("The original file is never overwritten. Please choose another name.");
    if (targetIsProtected())
    {
        ExportResult refused;
        refused.error = protectedMessage;
        return refused;
    }

    // The target still holds the bytes the user takes it to hold (review of 2027-01-01, A1-H1)? A file that another
    // program changed or replaced since the document was opened is not overwritten. Checked here, before the work
    // starts, and again immediately before the file is moved into place.
    bool targetChanged = false;
    auto targetRevisionError = [&]() -> QString
    {
        if (!options.allowOverwrite || options.confirmedTargetRevision.isEmpty())
        {
            return QString();
        }
        if (!QFileInfo::exists(targetPath))
        {
            targetChanged = true;
            return QObject::tr("The target file was removed or renamed by another program. Nothing was written; "
                               "please save again.");
        }
        const QString revision = fileRevision(targetPath);
        if (revision.isEmpty())
        {
            return QObject::tr("The target file cannot be read, so it cannot be compared with the opened document "
                               "(it may be open in another program). It was not changed.");
        }
        if (revision != options.confirmedTargetRevision)
        {
            targetChanged = true;
            return QObject::tr("The target file was changed or replaced by another program. It was not overwritten, "
                               "so that the other version is kept.");
        }
        return QString();
    };
    if (const QString changed = targetRevisionError(); !changed.isEmpty())
    {
        ExportResult refused;
        refused.targetChanged = targetChanged;
        refused.error = changed;
        return refused;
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
        result.error = QObject::tr("Cancelled.");
        return result;
    }
    if (progress)
    {
        progress(1, 1, QObject::tr("Writing and checking the file …"));
    }

    // Cancelling is possible until the file is moved into place (review finding A1-M1).
    bool cancelledWhileWriting = false;
    bool commitStarted = false;
    auto cancelled = [&]() -> bool
    {
        cancelledWhileWriting = cancelledWhileWriting || (cancel && cancel->load());
        return cancelledWhileWriting;
    };
    const SafeWriteResult written = writeFileAtomically(
        targetPath, options.allowOverwrite,
        [&](QIODevice* device) -> QString
        {
            pdf::PDFDocumentWriter writer(nullptr);
            const pdf::PDFOperationResult writeResult = writer.write(device, document.get());
            if (cancelled())
            {
                return QObject::tr("Cancelled.");
            }
            return writeResult ? QString() : writeResult.getErrorMessage();
        },
        [&](const QString& temporaryPath) -> QString
        {
            if (cancelled())
            {
                return QObject::tr("Cancelled.");
            }
            pdf::PDFDocumentReader reader(nullptr, [](bool* ok) { *ok = false; return QString(); }, false, false);
            const pdf::PDFDocument reopened = reader.readFromFile(temporaryPath);
            if (reader.getReadingResult() != pdf::PDFDocumentReader::Result::OK)
            {
                return QObject::tr("Check failed: the new file cannot be opened again (%1).")
                    .arg(reader.getErrorMessage());
            }
            const QString structure = verifyWrittenDocumentWithOcr(job, reopened, result.statistics, *document);
            if (!structure.isEmpty())
            {
                return structure;
            }
            const QString leak = job.anonymizing() ? checkForLeaks(job, reopened) : QString();
            if (!leak.isEmpty())
            {
                return leak;
            }
            return QString();
        },
        [&]() -> QString
        {
            // Last point before every attempt to move: cancelled? Has the target become a protected file meanwhile? Is
            // it still the file the user confirmed (or still absent)?
            if (!commitStarted && cancelled())
            {
                return QObject::tr("Cancelled.");
            }
            if (targetIsProtected())
            {
                return protectedMessage;
            }
            // An identity that cannot be read identifies nothing: two empty identities are not "the same file". Then
            // only the content (the revision, below) can show that the target is still the confirmed one.
            const QString identity = fileIdentity(targetPath);
            const bool identified = !identity.isEmpty() || !options.confirmedTargetRevision.isEmpty();
            const bool unchanged = options.allowOverwrite ? identified && identity == options.confirmedTargetIdentity
                                                          : identity.isEmpty();
            if (!unchanged)
            {
                targetChanged = options.allowOverwrite;
                return QObject::tr("The target file was created, changed or replaced by another program while saving. "
                                   "It was not overwritten; please save again.");
            }
            if (const QString changed = targetRevisionError(); !changed.isEmpty())
            {
                return changed;
            }
            if (!commitStarted && options.commitStarted)
            {
                options.commitStarted();
            }
            commitStarted = true;
            return QString();
        });

    if (!written.ok)
    {
        result.ok = false;
        result.cancelled = cancelledWhileWriting;
        result.targetChanged = targetChanged && !cancelledWhileWriting;
        result.error = written.error;
        return result;
    }
    result.statistics.fileSize = written.size;
    result.statistics.milliseconds = timer.elapsed();
    return result;
}

} // namespace pdfninja
