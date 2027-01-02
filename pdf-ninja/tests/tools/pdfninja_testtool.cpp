// PDF Ninja - command line tool for tests (not shipped). Uses exactly the export code of the application.
//
//   pdf-ninja-testtool info <file.pdf>
//   pdf-ninja-testtool render <file.pdf> <pageIndex> <userQuarter> <width> <out.png>
//   pdf-ninja-testtool analyze <job.json>
//   pdf-ninja-testtool export <job.json> <out.pdf>
//   pdf-ninja-testtool verify <job.json> <file.pdf>     the check after writing, applied to any file
//   pdf-ninja-testtool text <file.pdf> <pageIndex>      characters the engine extracts, and its view of existing text
//   pdf-ninja-testtool ocr-image <image> <dpi> <profile>  the recognizer alone on an image (words with boxes)
//   pdf-ninja-testtool edit-roundtrip <in.pdf> <out.pdf>  editing design, Phase 0: decompose and rebuild every page
//                                                         without edits and compare (tools/editroundtrip.cpp)
//   pdf-ninja-testtool texts <in.pdf>                   the lines of text that can be changed on every page
//   pdf-ninja-testtool objects <in.pdf> [check]         the objects the edit tool finds on every page; "check": moves
//                                                       up to 20 of them per page, one at a time, and counts the
//                                                       edits that pass the program's own check (no file is written)
//   pdf-ninja-testtool fallback-fonts <characters>      editing design, Phase 0: substitute fonts of the system and
//                                                       their embedding permission (needs the system fonts: runs
//                                                       with the platform plugin of the system, not offscreen)
//
// job.json: { "sources": ["a.pdf", ...],
//             "pages": [ { "source": 0, "page": 0, "rotate": 1, "masks": [[x0, y0, x1, y1], ...] }, ... ],
//             "acceptShared": false, "overwrite": false, "ocr": false, "minDpi": 300, "maxDpi": 600,
//             "protected": ["original.pdf", ...], "replaceable": "own-output.pdf",
//             "targetRevision": "<size>:<sha-256>",     (with overwrite: replace the target only with this content)
//             "ocrForce": [0, ...],                     (pages to recognize although they have text of their own)
//             "ocrProfile": "standard" | "science",     (recognition profile, default standard)
//             "ocrReplaceOwn": false,                   (recognize pages with a current PDF Ninja layer again)
//             "ocrPages": [0, 2],                       (recognize only these pages; default all)
//             "ocrWords": { "0": [ { "text": "word", "quad": [x0, y0, ..., x3, y3] }, ... ], ... } }
//                                                       (verify only; as printed by export)
// Mask coordinates are in the default user space of the source page. "rotate" is added to /Rotate (quarters).
// SPDX-License-Identifier: MIT
#include "editroundtrip.h"
#include "exporter.h"
#include "ocrengine.h"
#include "safefile.h"
#include "pdfengine.h"
#include "textedit.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <cstdio>
#include <set>

using namespace pdfninja;

static QTextStream& out()
{
    static QTextStream stream(stdout);
    return stream;
}

static int fail(const QString& message)
{
    QTextStream(stderr) << message << Qt::endl;
    return 2;
}

static bool load(const QString& path, SourceDocument* source, QString* error)
{
    LoadResult result = loadPdfFile(path, [](QString*) { return false; });
    if (result.status != LoadResult::Status::Ok)
    {
        *error = path + QStringLiteral(": ") + result.errorMessage;
        return false;
    }
    *source = std::move(result.source);
    return true;
}

/// Every line of text of a page that can be changed, in the order of its first object.
static QList<TextLine> pageLines(const PageContent& content, const PageEdits& edits)
{
    QList<TextLine> lines;
    std::set<int> seen;
    for (int i = 0; content.text && i < int(content.text->segments.size()); ++i)
    {
        const TextSegment& segment = content.text->segments[size_t(i)];
        if (!segment.editable || seen.count(i))
        {
            continue;
        }
        const auto edit = edits.find(segment.element);
        const TextLine line = textLineAt(content, edits, segment.element,
                                         edit == edits.end() ? segment.matrix.map(QPointF(0, 0)) : edit->second.matrix().map(segment.matrix.map(QPointF(0, 0))));
        if (!line.segments.empty() && !seen.count(line.segments.front()))
        {
            seen.insert(line.segments.begin(), line.segments.end());
            lines.append(line);
        }
    }
    return lines;
}

static bool readJob(const QString& path, ExportJob* job, ExportOptions* options, QString* error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        *error = QStringLiteral("cannot read ") + path;
        return false;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonArray sources = root.value("sources").toArray();
    for (int i = 0; i < sources.size(); ++i)
    {
        SourceDocument source;
        if (!load(sources[i].toString(), &source, error))
        {
            return false;
        }
        job->documents[i] = source.document;
        job->originals[i] = source.document;
        job->geometries[i] = source.pages;
        job->sourcePaths[i] = source.filePath;
        job->encrypted[i] = source.encrypted;
        job->signatures[i] = source.signatures;
    }
    std::vector<std::shared_ptr<const EditedPage>> edits;
    for (const QJsonValue& value : root.value("pages").toArray())
    {
        const QJsonObject p = value.toObject();
        ExportJob::Page page;
        page.uid = quint64(job->pages.size() + 1);
        page.source = p.value("source").toInt();
        page.original = page.source;
        page.sourcePage = p.value("page").toInt();
        if (!job->geometries.count(page.source) || page.sourcePage < 0 ||
            page.sourcePage >= int(job->geometries[page.source].size()))
        {
            *error = QStringLiteral("invalid page reference");
            return false;
        }
        page.quarter = normalizeQuarter(job->geometries[page.source][page.sourcePage].baseQuarter + p.value("rotate").toInt());
        for (const QJsonValue& m : p.value("masks").toArray())
        {
            const QJsonArray a = m.toArray();
            page.masks.push_back(QRectF(QPointF(a[0].toDouble(), a[1].toDouble()), QPointF(a[2].toDouble(), a[3].toDouble())).normalized());
        }
        // Edits of the page's objects: [{"element": 3, "dx": 10, "dy": 0, "layer": 0, "delete": false}, ...]
        std::shared_ptr<const EditedPage> edited;
        if (p.contains("edits") || p.contains("texts") || p.contains("add"))
        {
            PageEdits changes;
            for (const QJsonValue& e : p.value("edits").toArray())
            {
                const QJsonObject o = e.toObject();
                changes[o.value("element").toInt()] = { o.value("delete").toBool(), QPointF(o.value("dx").toDouble(), o.value("dy").toDouble()),
                                                        o.value("layer").toInt(), o.value("scale").toDouble(1.0) };
            }
            const auto content = readPageContent(*job->documents[page.source], page.sourcePage);
            // [{"line": 0, "text": "..."}]: a new text for the line that starts at this index of "lines" (command "texts").
            for (const QJsonValue& t : p.value("texts").toArray())
            {
                const TextLine line = pageLines(*content, changes).value(t.toObject().value("line").toInt());
                QString notice;
                if (line.segments.empty() || !changeLineText(*content, changes, line.segments.front(), t.toObject().value("text").toString(), error, &notice))
                {
                    *error = error->isEmpty() ? QStringLiteral("no such line") : *error;
                    return false;
                }
                QTextStream(stderr) << "notice: " << notice << Qt::endl;
            }
            if (!changes.empty() || !p.contains("add"))
            {
                edited = buildEditedPage(*job->documents[page.source], page.sourcePage, *content, changes, error);
                if (!edited)
                {
                    return false;
                }
            }
            // [{"text": "...", "x": .., "y": .., "width": .., "size": .., "family": 0..2, "bold": .., "italic": .., "colour": ..}]
            for (const QJsonValue& a : p.value("add").toArray())
            {
                const QJsonObject o = a.toObject();
                const AddedText text{ o.value("text").toString(), QTransform::fromTranslate(o.value("x").toDouble(), o.value("y").toDouble()),
                                      o.value("width").toDouble(), o.value("size").toDouble(12), AddedText::Family(o.value("family").toInt()),
                                      o.value("bold").toBool(), o.value("italic").toBool(), unsigned(o.value("colour").toInt()) };
                edited = addTextToPage(*job->documents[page.source], page.sourcePage, *content, edited, text, error);
                if (!edited)
                {
                    return false;
                }
            }
            // Edits after the new texts; their objects follow those of the page.
            if (p.contains("after"))
            {
                PageEdits later = edited->edits;
                for (const QJsonValue& e : p.value("after").toArray())
                {
                    const QJsonObject o = e.toObject();
                    later[o.value("element").toInt()] = { o.value("delete").toBool(), QPointF(o.value("dx").toDouble(), o.value("dy").toDouble()),
                                                          o.value("layer").toInt(), o.value("scale").toDouble(1.0) };
                }
                edited = changeEdits(*job->documents[page.source], page.sourcePage, *content, edited, later, error);
                if (!edited)
                {
                    return false;
                }
            }
        }
        edits.push_back(edited);
        job->pages.push_back(std::move(page));
    }
    job->applyEdits(edits);
    options->searchable = root.value("ocr").toBool(false);
    for (const QJsonValue page : root.value("ocrForce").toArray())
    {
        options->ocrForcePages.append(page.toInt());
    }
    if (root.contains("ocrProfile") && !ocrProfileFromName(root.value("ocrProfile").toString(), &options->ocr.profile))
    {
        *error = QStringLiteral("unknown OCR profile");
        return false;
    }
    options->ocr.replaceOwnLayers = root.value("ocrReplaceOwn").toBool(false);
    if (root.contains("ocrPages"))
    {
        QSet<int> pages;
        for (const QJsonValue& v : root.value("ocrPages").toArray())
        {
            pages.insert(v.toInt());
        }
        options->ocr.pages = pages;
    }
    options->acceptSharedResources = root.value("acceptShared").toBool(false);
    options->allowOverwrite = root.value("overwrite").toBool(false);
    options->confirmedTargetRevision = root.value("targetRevision").toString();
    for (const QJsonValue& value : root.value("protected").toArray())
    {
        options->protectedPaths << QFileInfo(value.toString()).absoluteFilePath();
    }
    if (root.contains("replaceable"))
    {
        options->replaceableOutput = QFileInfo(root.value("replaceable").toString()).absoluteFilePath();
    }
    options->raster.minimumDpi = root.value("minDpi").toInt(300);
    options->raster.maximumDpi = root.value("maxDpi").toInt(600);
    return true;
}

int main(int argc, char* argv[])
{
    // The offscreen platform has no system fonts; "fallback-fonts" measures exactly those.
    const bool systemFonts = argc > 1 && qstrcmp(argv[1], "fallback-fonts") == 0;
    if (!systemFonts && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QGuiApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 3)
    {
        return fail(QStringLiteral("usage: see the comment at the top of pdfninja_testtool.cpp"));
    }
    const QString command = args[1];
    QString error;

    if (command == QLatin1String("edit-roundtrip"))
    {
        return runEditRoundtrip(args);
    }
    if (command == QLatin1String("texts"))
    {
        SourceDocument source;
        if (!load(args[2], &source, &error))
        {
            QTextStream(stderr) << error << Qt::endl;
            return 2;
        }
        QJsonArray pages;
        for (int i = 0; i < int(source.pages.size()); ++i)
        {
            const auto content = readPageContent(*source.document, i);
            QJsonArray lines;
            int locked = 0;
            if (content->text)
            {
                locked = int(std::count_if(content->text->segments.begin(), content->text->segments.end(), [](const TextSegment& s) { return !s.editable; }));
                for (const TextLine& line : pageLines(*content, {}))
                {
                    const QRectF& b = line.bounds;
                    lines.append(QJsonObject{ { "text", line.text }, { "parts", int(line.segments.size()) },
                                              { "box", QJsonArray{ b.left(), b.top(), b.right(), b.bottom() } } });
                }
            }
            pages.append(QJsonObject{ { "page", i }, { "error", content->error }, { "locked", locked }, { "lines", lines } });
        }
        QTextStream(stdout) << QJsonDocument(QJsonObject{ { "pages", pages } }).toJson(QJsonDocument::Compact) << Qt::endl;
        return 0;
    }
    if (command == QLatin1String("objects"))
    {
        SourceDocument source;
        if (!load(args[2], &source, &error))
        {
            QTextStream(stderr) << error << Qt::endl;
            return 2;
        }
        static const char* kinds[] = { "text", "path", "image", "form", "shading" };
        QJsonArray pages;
        for (int i = 0; i < int(source.pages.size()); ++i)
        {
            QElapsedTimer timer;
            timer.start();
            const auto content = readPageContent(*source.document, i);
            QJsonObject page{ { "page", i }, { "error", content->error }, { "detail", content->detail }, { "readMs", timer.elapsed() },
                              { "invisibleText", int(content->invisibleText.size()) } };
            if (args.size() > 3)
            {
                int tried = 0, passed = 0;
                const int count = int(content->elements.size());
                timer.restart();
                for (int e = 0; e < count; e += std::max(1, count / 20))
                {
                    if (content->elements[size_t(e)].movable)
                    {
                        ++tried;
                        passed += buildEditedPage(*source.document, i, *content, { { e, { false, QPointF(7, 5), 0 } } }, &error) ? 1 : 0;
                    }
                }
                page.insert("elements", count);
                page.insert("tried", tried);
                page.insert("passed", passed);
                page.insert("editMs", timer.elapsed());
            }
            else
            {
                QJsonArray elements;
                for (const PageElement& element : content->elements)
                {
                    const QRectF& b = element.bounds;
                    elements.append(QJsonObject{ { "kind", kinds[int(element.kind)] }, { "movable", element.movable },
                                                 { "box", QJsonArray{ b.left(), b.top(), b.right(), b.bottom() } } });
                }
                page.insert("elements", elements);
            }
            pages.append(page);
        }
        QTextStream(stdout) << QJsonDocument(QJsonObject{ { "pages", pages } }).toJson(QJsonDocument::Compact) << Qt::endl;
        return 0;
    }
    if (command == QLatin1String("fallback-fonts"))
    {
        return runFallbackFonts(args);
    }

    if (command == QLatin1String("info"))
    {
        SourceDocument source;
        if (!load(args[2], &source, &error))
        {
            return fail(error);
        }
        QJsonArray pages;
        for (const PageGeometry& g : source.pages)
        {
            pages.append(QJsonObject{ { "visible", QJsonArray{ g.visibleBox.left(), g.visibleBox.top(), g.visibleBox.right(), g.visibleBox.bottom() } },
                                      { "userUnit", g.userUnit },
                                      { "quarter", g.baseQuarter } });
        }
        out() << QJsonDocument(QJsonObject{ { "pages", pages }, { "encrypted", source.encrypted }, { "signatures", source.signatures } }).toJson(QJsonDocument::Compact) << Qt::endl;
        return 0;
    }

    if (command == QLatin1String("text") && args.size() == 4)
    {
        SourceDocument source;
        if (!load(args[2], &source, &error))
        {
            return fail(error);
        }
        PageDrawContext context(source.document);
        const int pageIndex = args[3].toInt();
        const PageDrawContext::ExistingText existing = context.analyzeExistingText(pageIndex);
        out() << QJsonDocument(QJsonObject{ { "text", context.extractText(pageIndex) },
                                            { "ownLayerCurrent", existing.ownLayerCurrent },
                                            { "ownLayerStale", existing.ownLayerStale },
                                            { "visibleCharacters", existing.visibleCharacters },
                                            { "invisibleCharacters", existing.invisibleCharacters },
                                            { "searchable", existing.searchable },
                                            { "hasImages", existing.hasImages },
                                            { "textRectangles", int(existing.textRectangles.size()) } })
                     .toJson(QJsonDocument::Compact)
              << Qt::endl;
        return 0;
    }

    if (command == QLatin1String("ocr-image") && args.size() == 5)
    {
        OcrProfile profile = OcrProfile::Standard;
        if (!ocrProfileFromName(args[4], &profile))
        {
            return fail(QStringLiteral("unknown OCR profile"));
        }
        const QImage image(args[2]);
        OcrEngine engine(profile);
        std::vector<OcrWord> words;
        if (image.isNull() || !engine.initialize() || !engine.recognize(image, args[3].toInt(), nullptr, words))
        {
            return fail(QStringLiteral("recognition failed"));
        }
        QJsonArray list;
        for (const OcrWord& word : words)
        {
            list.append(QJsonObject{ { "text", word.text },
                                     { "box", QJsonArray{ word.bounds.left(), word.bounds.top(),
                                                          word.bounds.left() + word.bounds.width(),
                                                          word.bounds.top() + word.bounds.height() } },
                                     { "startsLine", word.startsLine } });
        }
        out() << QJsonDocument(QJsonObject{ { "words", list } }).toJson(QJsonDocument::Compact) << Qt::endl;
        return 0;
    }

    if (command == QLatin1String("render") && args.size() == 7)
    {
        SourceDocument source;
        if (!load(args[2], &source, &error))
        {
            return fail(error);
        }
        const int pageIndex = args[3].toInt();
        const PageGeometry& g = source.pages.at(size_t(pageIndex));
        const int quarter = normalizeQuarter(g.baseQuarter + args[4].toInt());
        const QSizeF display = g.displaySizePoints(quarter);
        const int width = args[5].toInt();
        const QSize size(width, int(std::lround(width * display.height() / display.width())));
        PageDrawContext context(source.document);
        QStringList errors;
        const QImage image = context.render(pageIndex, g, quarter, size, &errors);
        if (!image.save(args[6], "PNG"))
        {
            return fail(QStringLiteral("cannot write ") + args[6]);
        }
        out() << QJsonDocument(QJsonObject{ { "errors", QJsonArray::fromStringList(errors) } }).toJson(QJsonDocument::Compact) << Qt::endl;
        return 0;
    }

    ExportJob job;
    ExportOptions options;
    bool staleTarget = false;
    {
        QFile jobFile(args[2]);
        if (jobFile.open(QIODevice::ReadOnly))
        {
            staleTarget = QJsonDocument::fromJson(jobFile.readAll()).object().value("staleTarget").toBool(false);
        }
    }
    if (!readJob(args[2], &job, &options, &error))
    {
        return fail(error);
    }

    if (command == QLatin1String("analyze"))
    {
        const ExportAnalysis analysis = analyzeExport(job);
        out() << QJsonDocument(QJsonObject{ { "blocking", QJsonArray::fromStringList(analysis.blocking) },
                                            { "confirmations", QJsonArray::fromStringList(analysis.confirmations) },
                                            { "notes", QJsonArray::fromStringList(analysis.notes) } }).toJson(QJsonDocument::Compact) << Qt::endl;
        return 0;
    }

    if (command == QLatin1String("export") && args.size() == 4)
    {
        // Like the interface: the target as "confirmed" now. "staleTarget": true simulates a target that was
        // replaced after the confirmation.
        if (options.allowOverwrite)
        {
            options.confirmedTargetIdentity = staleTarget ? QStringLiteral("stale") : fileIdentity(args[3]);
        }
        const ExportResult result = exportPdf(job, args[3], options, nullptr, nullptr);
        QJsonArray dpis;
        for (int dpi : result.statistics.dpis)
        {
            dpis.append(dpi);
        }
        QJsonObject ocrWords;
        for (auto it = result.statistics.ocrWords.cbegin(); it != result.statistics.ocrWords.cend(); ++it)
        {
            QJsonArray words;
            for (const OcrWordRecord& word : it.value())
            {
                QJsonArray quad;
                for (const QPointF& point : word.quad)
                {
                    quad.append(point.x());
                    quad.append(point.y());
                }
                words.append(QJsonObject{ { "text", word.text }, { "quad", quad } });
            }
            ocrWords.insert(QString::number(it.key()), words);
        }
        QJsonArray ocrSkipped;
        for (const OcrSkippedPage& page : result.statistics.ocrSkipped)
        {
            ocrSkipped.append(QJsonObject{ { "page", page.page },
                                           { "visibleCharacters", page.visibleCharacters },
                                           { "invisibleCharacters", page.invisibleCharacters } });
        }
        out() << QJsonDocument(QJsonObject{ { "ok", result.ok },
                                            { "error", result.error },
                                            { "targetChanged", result.targetChanged },
                                            { "warnings", QJsonArray::fromStringList(result.warnings) },
                                            { "pages", result.statistics.pages },
                                            { "rasterized", result.statistics.rasterizedPages },
                                            { "dpis", dpis },
                                            { "ocrPages", result.statistics.ocrPages.size() },
                                            { "ocrMilliseconds", double(result.statistics.ocrMilliseconds) },
                                            { "ocrWords", ocrWords },
                                            { "ocrSkipped", ocrSkipped },
                                            { "ocrCurrentLayers", result.statistics.ocrCurrentLayers },
                                            { "ocrStaleLayers", result.statistics.ocrStaleLayers },
                                            { "ocrReplacedLayers", result.statistics.ocrReplacedLayers },
                                            { "fileSize", double(result.statistics.fileSize) },
                                            { "milliseconds", double(result.statistics.milliseconds) } }).toJson(QJsonDocument::Compact) << Qt::endl;
        return result.ok ? 0 : 1;
    }

    if (command == QLatin1String("verify") && args.size() == 4)
    {
        SourceDocument written;
        if (!load(args[3], &written, &error))
        {
            return fail(error);
        }
        ExportStatistics ocr;
        QFile jobFile(args[2]);
        if (jobFile.open(QIODevice::ReadOnly))
        {
            const QJsonObject pages = QJsonDocument::fromJson(jobFile.readAll()).object().value("ocrWords").toObject();
            for (auto it = pages.begin(); it != pages.end(); ++it)
            {
                std::vector<OcrWordRecord> words;
                for (const QJsonValue value : it.value().toArray())
                {
                    const QJsonObject word = value.toObject();
                    const QJsonArray quad = word.value("quad").toArray();
                    OcrWordRecord record{ word.value("text").toString(), {} };
                    for (int corner = 0; corner < 4; ++corner)
                    {
                        record.quad[size_t(corner)] = QPointF(quad.at(2 * corner).toDouble(), quad.at(2 * corner + 1).toDouble());
                    }
                    words.push_back(record);
                }
                ocr.ocrPages.append(it.key().toInt());
                ocr.ocrWords.insert(it.key().toInt(), std::move(words));
            }
        }
        const QString check = verifyWrittenDocument(job, *written.document, ocr);
        out() << QJsonDocument(QJsonObject{ { "ok", check.isEmpty() }, { "error", check } }).toJson(QJsonDocument::Compact)
              << Qt::endl;
        return check.isEmpty() ? 0 : 1;
    }

    return fail(QStringLiteral("unknown command"));
}
