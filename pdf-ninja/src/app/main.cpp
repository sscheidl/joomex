// PDF Ninja - entry point
// SPDX-License-Identifier: MIT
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

/// --smoke-test <file.pdf> <output folder>: starts the application, opens the file, waits until the first page is
/// drawn, saves a screenshot of the window and a JSON report, and exits. Used by the Windows CI (B02/B03).
static int smokeTest(QApplication& app, const QString& pdf, const QString& outputFolder, QElapsedTimer& sinceStart)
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
    QFile file(QDir(outputFolder).filePath(QStringLiteral("smoke.json")));
    const QByteArray json = QJsonDocument(report).toJson();
    const bool reportWritten = file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.flush();
    window.document()->markSaved();
    if (!reportWritten)
    {
        return 3;
    }
    return (opened && rendered) ? 0 : 1;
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
    if (args.size() == 4 && args[1] == QLatin1String("--smoke-test"))
    {
        return smokeTest(app, args[2], args[3], sinceStart);
    }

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
