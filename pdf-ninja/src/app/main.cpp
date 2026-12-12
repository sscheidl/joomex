// PDF Ninja - entry point
// SPDX-License-Identifier: MIT
#include "language.h"
#include "mainwindow.h"
#include "pageview.h"
#include "pdfengine.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStyleFactory>
#include <QTimer>

#include <algorithm>
#include <memory>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

using namespace pdfninja;

/// Paths of all modules (DLLs) loaded into the process, to prove that only system DLLs are used.
static QJsonArray loadedModules()
{
    QJsonArray modules;
#ifdef Q_OS_WIN
    HMODULE handles[1024];
    DWORD needed = 0;
    if (K32EnumProcessModules(GetCurrentProcess(), handles, sizeof(handles), &needed))
    {
        for (DWORD i = 0; i < std::min<DWORD>(needed / sizeof(HMODULE), 1024); ++i)
        {
            wchar_t path[MAX_PATH * 2];
            if (K32GetModuleFileNameExW(GetCurrentProcess(), handles[i], path, MAX_PATH * 2))
            {
                modules.append(QString::fromWCharArray(path));
            }
        }
    }
#endif
    return modules;
}

static double peakMemoryMB()
{
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
    {
        return counters.PeakWorkingSetSize / (1024.0 * 1024.0);
    }
#endif
    return -1.0;
}

/// The searchable export through the main window (review finding L2): opens \p pdf, redacts \p mask on page 1, saves
/// with OCR as smoke-searchable.pdf in \p outputFolder, answers yes to the question about scan pages left out
/// because of their own text, and reads the written file back with the engine (the build machine has no PDF tools).
static QJsonObject smokeSearchableSave(const QString& pdf, const QString& mask, const QString& outputFolder)
{
    QJsonObject report;
    MainWindow window;
    window.show();
    const bool opened = window.openFile(pdf);
    report.insert("opened", opened);
    const QStringList c = mask.split(QLatin1Char(','));
    bool maskAdded = false;
    if (opened && c.size() == 4)
    {
        const QRectF rect = QRectF(QPointF(c[0].toDouble(), c[1].toDouble()), QPointF(c[2].toDouble(), c[3].toDouble()))
                                .normalized();
        maskAdded = window.document()->addMask(window.document()->pages().front().uid, rect) != 0;
    }
    report.insert("maskAdded", maskAdded);
    QDir().mkpath(outputFolder);
    const QString target = QDir(outputFolder).filePath(QStringLiteral("smoke-searchable.pdf"));
    QFile::remove(target);
    window.setTestHooks({ target, true });
    QElapsedTimer timer;
    timer.start();
    const bool saved = maskAdded && window.saveDocument(true, true);
    report.insert("saved", saved);
    report.insert("milliseconds", double(timer.elapsed()));
    QJsonArray exports;
    for (const ExportResult& result : window.lastExportResults())
    {
        QJsonArray pages;
        for (int page : result.statistics.ocrPages)
        {
            pages.append(page);
        }
        exports.append(QJsonObject{ { "ok", result.ok },
                                    { "error", result.error },
                                    { "rasterized", result.statistics.rasterizedPages },
                                    { "ocrPages", pages },
                                    { "ocrSkipped", int(result.statistics.ocrSkipped.size()) } });
    }
    report.insert("exports", exports);
    QJsonArray offered;
    for (const OcrSkippedPage& page : window.lastOfferedOcrPages())
    {
        offered.append(QJsonObject{ { "page", page.page }, { "visibleCharacters", page.visibleCharacters },
                                    { "invisibleCharacters", page.invisibleCharacters } });
    }
    report.insert("offeredPages", offered);
    window.document()->markSaved();

    QJsonArray text;
    if (saved)
    {
        LoadResult written = loadPdfFile(target, [](QString*) { return false; });
        if (written.status == LoadResult::Status::Ok)
        {
            PageDrawContext context(written.source.document);
            for (int i = 0; i < int(written.source.pages.size()); ++i)
            {
                text.append(context.extractText(i));
            }
        }
    }
    report.insert("text", text);

    // The same window saves the file again with the profile "Science & Technology", replacing the layers just
    // written: the science model loads from the executable and the own layers are replaced, not duplicated.
    if (saved)
    {
        QJsonObject science;
        const QString scienceTarget = QDir(outputFolder).filePath(QStringLiteral("smoke-science.pdf"));
        QFile::remove(scienceTarget);
        window.setTestHooks({ scienceTarget, false, OcrSettings{ OcrProfile::Science, true } });
        QElapsedTimer scienceTimer;
        scienceTimer.start();
        const bool scienceSaved = window.saveDocument(true, true);
        science.insert("saved", scienceSaved);
        science.insert("milliseconds", double(scienceTimer.elapsed()));
        if (!window.lastExportResults().isEmpty())
        {
            const ExportResult& result = window.lastExportResults().constLast();
            science.insert("ok", result.ok);
            science.insert("error", result.error);
            science.insert("ocrPages", int(result.statistics.ocrPages.size()));
            science.insert("replacedLayers", result.statistics.ocrReplacedLayers);
            science.insert("currentLayers", result.statistics.ocrCurrentLayers);
        }
        window.document()->markSaved();
        QJsonArray scienceText;
        LoadResult written = loadPdfFile(scienceTarget, [](QString*) { return false; });
        if (scienceSaved && written.status == LoadResult::Status::Ok)
        {
            PageDrawContext context(written.source.document);
            for (int i = 0; i < int(written.source.pages.size()); ++i)
            {
                scienceText.append(context.extractText(i));
            }
        }
        science.insert("text", scienceText);
        report.insert("science", science);
    }
    return report;
}

/// --smoke-test <file.pdf> <output folder> [<scan.pdf> <x0,y0,x1,y1>]: starts the application, opens the file, waits
/// until the first page is drawn, saves a screenshot of the window and a JSON report, and exits. With a scan and a
/// rectangle (default user space of its page 1), also a searchable export with that rectangle redacted. Used by the
/// Windows CI (B02/B03).
static int smokeTest(QApplication& app, const QString& pdf, const QString& outputFolder, QElapsedTimer& sinceStart,
                     const QString& ocrPdf, const QString& ocrMask)
{
    MainWindow window;
    window.show();
    const qint64 windowShown = sinceStart.elapsed();
    QJsonObject report;
    report.insert("platform", QGuiApplication::platformName());
    report.insert("qt", QString::fromLatin1(qVersion()));
    report.insert("windowShownMs", double(windowShown));
    const bool opened = window.openFile(pdf);
    report.insert("opened", opened);
    report.insert("pages", window.document()->pageCount());
    const qint64 openedAt = sinceStart.elapsed();

    // Wait for the first rendered page (thumbnails and view render asynchronously).
    QElapsedTimer wait;
    wait.start();
    QImage shot;
    bool rendered = false;
    while (opened && wait.elapsed() < 30000)
    {
        app.processEvents(QEventLoop::AllEvents, 50);
        shot = window.grab().toImage();
        // The page area is white once the page is drawn; a non-white pixel in the page means content arrived.
        const QPoint center = window.pageView()->mapTo(&window, window.pageView()->rect().center());
        int dark = 0;
        for (int y = center.y() - 200; y < center.y() + 200; y += 4)
        {
            for (int x = center.x() - 150; x < center.x() + 150; x += 4)
            {
                if (shot.rect().contains(x, y) && qGray(shot.pixel(x, y)) < 128)
                {
                    ++dark;
                }
            }
        }
        if (dark > 20)
        {
            rendered = true;
            break;
        }
    }
    report.insert("rendered", rendered);
    report.insert("firstPageMs", double(sinceStart.elapsed() - openedAt));
    report.insert("totalMs", double(sinceStart.elapsed()));
    report.insert("peakWorkingSetMB", peakMemoryMB());
    report.insert("modules", loadedModules());
    report.insert("applicationPath", QCoreApplication::applicationFilePath());
    report.insert("workingDirectory", QDir::currentPath());
    QDir().mkpath(outputFolder);
    shot.save(QDir(outputFolder).filePath(QStringLiteral("smoke-window.png")));
    {
        // The About dialog as a picture (version, license note, branding).
        std::unique_ptr<QDialog> about(window.createAboutDialog());
        about->show();
        app.processEvents(QEventLoop::AllEvents, 200);
        about->grab().save(QDir(outputFolder).filePath(QStringLiteral("smoke-about.png")));
    }
    report.insert("windowIcon", !QApplication::windowIcon().isNull());
    bool ocrOk = true;
    if (!ocrPdf.isEmpty())
    {
        const QJsonObject ocr = smokeSearchableSave(ocrPdf, ocrMask, outputFolder);
        report.insert("searchableSave", ocr);
        ocrOk = ocr.value("saved").toBool();
    }
    QFile file(QDir(outputFolder).filePath(QStringLiteral("smoke.json")));
    const QByteArray json = QJsonDocument(report).toJson();
    const bool reportWritten = file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.flush();
    window.document()->markSaved();
    if (!reportWritten)
    {
        return 3;
    }
    return (opened && rendered && ocrOk) ? 0 : 1;
}

int main(int argc, char* argv[])
{
    QElapsedTimer sinceStart;
    sinceStart.start();

    QApplication::setApplicationName(QStringLiteral("PDF Ninja"));
    QApplication::setApplicationVersion(QStringLiteral(PDF_NINJA_VERSION));
    // No organization name: nothing is stored in the registry or in settings files.
    QApplication app(argc, argv);
    initializeEngineResources();
#ifdef PDF_NINJA_HAS_BRANDING
    QIcon icon;
    for (int size : { 16, 24, 32, 48, 64, 128, 256 })
    {
        icon.addFile(QStringLiteral(":/pdf-ninja/branding/pdf-ninja-icon-%1.png").arg(size), QSize(size, size));
    }
    QApplication::setWindowIcon(icon);
#endif

    const QStringList args = app.arguments();
    if ((args.size() == 4 || args.size() == 6) && args[1] == QLatin1String("--smoke-test"))
    {
        return smokeTest(app, args[2], args[3], sinceStart, args.value(4), args.value(5));
    }

    // Language of the interface: --lang=de or --lang=en, otherwise that of the system. Not stored anywhere.
    UiLanguage language = systemUiLanguage();
    for (const QString& arg : args)
    {
        if (arg.startsWith(QLatin1String("--lang=")))
        {
            uiLanguageFromCode(arg.mid(7), &language);
        }
    }
    setUiLanguage(language);

    MainWindow window;
    window.show();
    for (int i = 1; i < args.size(); ++i)
    {
        if (!args[i].startsWith(QLatin1String("--")) && QFileInfo(args[i]).isFile())
        {
            window.openFile(args[i]);
            break;
        }
    }
    return app.exec();
}
