// PDF Ninja - unit tests of the core (geometry, document model, safe writing)
// SPDX-License-Identifier: MIT
#include "documentmodel.h"
#include "ocrengine.h"
#include "pagegeometry.h"
#include "rasterpage.h"
#include "safefile.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QIODevice>
#include <QTemporaryDir>
#include <QPainter>
#include <QProcess>
#include <QtTest>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#undef small    // a macro of the Windows headers; a name in the tests below
#endif

using namespace pdfninja;

class CoreTest : public QObject
{
    Q_OBJECT

private:
    static PageGeometry geometry(QRectF box, int quarter = 0, double userUnit = 1.0)
    {
        PageGeometry g;
        g.visibleBox = box;
        g.baseQuarter = quarter;
        g.userUnit = userUnit;
        return g;
    }

    static SourceDocument fakeSource(int pages)
    {
        SourceDocument s;
        s.filePath = QStringLiteral("fake.pdf");
        for (int i = 0; i < pages; ++i)
        {
            s.pages.push_back(geometry(QRectF(0, 0, 600, 800)));
        }
        return s;
    }

#ifdef Q_OS_WIN
    /// The access control list of a file as text (SDDL): protection flags and every entry, inherited ones marked.
    static QString accessRights(const QString& path)
    {
        const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
        DWORD needed = 0;
        GetFileSecurityW(native.c_str(), DACL_SECURITY_INFORMATION, nullptr, 0, &needed);
        QByteArray descriptor(qsizetype(needed), '\0');
        LPWSTR text = nullptr;
        if (needed == 0 || !GetFileSecurityW(native.c_str(), DACL_SECURITY_INFORMATION, descriptor.data(), needed, &needed) ||
            !ConvertSecurityDescriptorToStringSecurityDescriptorW(descriptor.data(), SDDL_REVISION_1,
                                                                 DACL_SECURITY_INFORMATION, &text, nullptr))
        {
            return QString();
        }
        const QString result = QString::fromWCharArray(text);
        LocalFree(text);
        return result;
    }

    static bool icacls(const QStringList& arguments)
    {
        QProcess process;
        process.start(QStringLiteral("icacls"), arguments);
        return process.waitForFinished(30000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    }
#endif

    static std::vector<int> order(const DocumentModel& m)
    {
        std::vector<int> result;
        for (const PageEntry& p : m.pages())
        {
            result.push_back(p.sourcePage);
        }
        return result;
    }

private slots:
    void quarterNormalization()
    {
        QCOMPARE(normalizeQuarter(0), 0);
        QCOMPARE(normalizeQuarter(5), 1);
        QCOMPARE(normalizeQuarter(-1), 3);
        QCOMPARE(normalizeQuarter(-6), 2);
    }

    void userToDeviceCorners_data()
    {
        QTest::addColumn<int>("quarter");
        QTest::addColumn<QPointF>("topLeftOfUser");      // device position of user point (L, T)
        QTest::addColumn<QPointF>("bottomRightOfUser");  // device position of user point (R, B)
        // Visible box: x 100..300 (w 200), y 50..450 (h 400). Target: (10, 20) size depends on quarter.
        QTest::newRow("0") << 0 << QPointF(10, 20) << QPointF(210, 420);
        QTest::newRow("90") << 1 << QPointF(410, 20) << QPointF(10, 220);
        QTest::newRow("180") << 2 << QPointF(210, 420) << QPointF(10, 20);
        QTest::newRow("270") << 3 << QPointF(10, 220) << QPointF(410, 20);
    }

    void userToDeviceCorners()
    {
        QFETCH(int, quarter);
        QFETCH(QPointF, topLeftOfUser);
        QFETCH(QPointF, bottomRightOfUser);
        const PageGeometry g = geometry(QRectF(100, 50, 200, 400));
        const QSizeF size = g.displaySize(quarter);
        const QTransform t = g.userToDevice(QRectF(QPointF(10, 20), size), quarter);
        const QPointF a = t.map(QPointF(100, 450));
        const QPointF b = t.map(QPointF(300, 50));
        QVERIFY2(qAbs(a.x() - topLeftOfUser.x()) < 1e-9 && qAbs(a.y() - topLeftOfUser.y()) < 1e-9,
                 qPrintable(QStringLiteral("(%1,%2)").arg(a.x()).arg(a.y())));
        QVERIFY2(qAbs(b.x() - bottomRightOfUser.x()) < 1e-9 && qAbs(b.y() - bottomRightOfUser.y()) < 1e-9,
                 qPrintable(QStringLiteral("(%1,%2)").arg(b.x()).arg(b.y())));
        // The whole visible box maps exactly onto the target and back.
        const QRectF mapped = t.mapRect(g.visibleBox);
        QCOMPARE(mapped, QRectF(QPointF(10, 20), size));
        const QPointF roundTrip = t.inverted().map(t.map(QPointF(123.5, 321.25)));
        QVERIFY(qAbs(roundTrip.x() - 123.5) < 1e-9 && qAbs(roundTrip.y() - 321.25) < 1e-9);
    }

    void displaySizeWithUserUnit()
    {
        const PageGeometry g = geometry(QRectF(0, 0, 100, 50), 0, 2.5);
        QCOMPARE(g.displaySizePoints(0), QSizeF(250, 125));
        QCOMPARE(g.displaySizePoints(1), QSizeF(125, 250));
    }

    void clipToVisible()
    {
        const PageGeometry g = geometry(QRectF(100, 100, 200, 200));
        QCOMPARE(g.clipToVisible(QRectF(50, 50, 100, 100)), QRectF(100, 100, 50, 50));
        QVERIFY(g.clipToVisible(QRectF(0, 0, 50, 50)).isEmpty());
        QCOMPARE(g.clipToVisible(QRectF(QPointF(250, 250), QPointF(150, 150))), QRectF(150, 150, 100, 100));
    }

    void outwardRounding()
    {
        const QRect bounds(0, 0, 100, 100);
        QCOMPARE(outwardPixelRect(QRectF(10.2, 20.7, 5.1, 5.1), bounds), QRect(QPoint(10, 20), QPoint(15, 25))); // 20.7 + 5.1 = 25.8 -> last row 25
        QCOMPARE(outwardPixelRect(QRectF(10, 20, 5, 5), bounds), QRect(10, 20, 5, 5));
        QCOMPARE(outwardPixelRect(QRectF(-5, 95.5, 10, 10), bounds), QRect(QPoint(0, 95), QPoint(4, 99)));
    }

    void maskPixelsCoverRequestedArea()
    {
        // 1 user unit = 3 pixels; a mask at fractional positions must cover every pixel it touches.
        const PageGeometry g = geometry(QRectF(0, 0, 100, 100));
        const auto rects = maskPixelRects(g, { QRectF(10.1, 10.1, 5.0, 5.0) }, 300, 300);
        QCOMPARE(int(rects.size()), 1);
        // user x 10.1..15.1 -> px 30.3..45.3 -> 30..45; user y 10.1..15.1 (from bottom) -> px 254.7..269.7 -> 254..269
        QCOMPARE(rects.front(), QRect(QPoint(30, 254), QPoint(45, 269)));
    }

    void modelMoveKeepsRelativeOrder()
    {
        DocumentModel m;
        const SourceId s = m.addSource(fakeSource(6));
        m.resetToSource(s);
        const auto& pages = m.pages();
        std::set<PageUid> uids{ pages[1].uid, pages[4].uid };
        QVERIFY(m.movePages(uids, 0));
        QCOMPARE(order(m), (std::vector<int>{ 1, 4, 0, 2, 3, 5 }));
        uids = { m.pages()[0].uid, m.pages()[1].uid };
        QVERIFY(m.movePages(uids, 6));
        QCOMPARE(order(m), (std::vector<int>{ 0, 2, 3, 5, 1, 4 }));
        QVERIFY(!m.movePages(uids, 6)); // already there
        QVERIFY(m.undo());
        QCOMPARE(order(m), (std::vector<int>{ 1, 4, 0, 2, 3, 5 }));
        QVERIFY(m.undo());
        QCOMPARE(order(m), (std::vector<int>{ 0, 1, 2, 3, 4, 5 }));
        QVERIFY(!m.isModified());
        QVERIFY(m.redo());
        QVERIFY(m.isModified());
    }

    void modelMasksFollowPages()
    {
        DocumentModel m;
        const SourceId s = m.addSource(fakeSource(3));
        m.resetToSource(s);
        const PageUid uid = m.pages()[2].uid;
        const MaskUid mask = m.addMask(uid, QRectF(10, 10, 50, 20));
        QVERIFY(mask != 0);
        QVERIFY(m.movePages({ uid }, 0));
        QCOMPARE(m.pages()[0].uid, uid);
        QCOMPARE(int(m.pages()[0].masks.size()), 1);
        QVERIFY(m.rotatePages({ uid }, 1));
        QCOMPARE(m.pages()[0].masks.front().rect, QRectF(10, 10, 50, 20)); // stored in user space, unchanged
        const std::vector<PageUid> copies = m.duplicatePages({ uid });
        QCOMPARE(int(copies.size()), 1);
        const PageEntry* copy = m.page(copies.front());
        QVERIFY(copy && copy->masks.size() == 1);
        QVERIFY(copy->masks.front().id != mask);
        QCOMPARE(m.indexOf(copies.front()), 1);
        QVERIFY(m.removeMask(copies.front(), copy->masks.front().id));
        QCOMPARE(int(m.page(uid)->masks.size()), 1); // the original keeps its mask
        QCOMPARE(m.maskCount(), 1);
    }

    void modelIgnoresEmptyAndClipsMasks()
    {
        DocumentModel m;
        const SourceId s = m.addSource(fakeSource(1));
        m.resetToSource(s);
        const PageUid uid = m.pages()[0].uid;
        QCOMPARE(m.addMask(uid, QRectF(700, 900, 10, 10)), MaskUid(0));
        QCOMPARE(m.addMask(uid, QRectF(5, 5, 0, 10)), MaskUid(0));
        const MaskUid id = m.addMask(uid, QRectF(590, 790, 100, 100));
        QVERIFY(id);
        QCOMPARE(m.page(uid)->masks.front().rect, QRectF(590, 790, 10, 10));
        QVERIFY(!m.canRedo());
        QVERIFY(m.undo());
        QCOMPARE(m.maskCount(), 0);
    }

    void modelNeverDeletesAllPages()
    {
        DocumentModel m;
        const SourceId s = m.addSource(fakeSource(2));
        m.resetToSource(s);
        std::set<PageUid> all{ m.pages()[0].uid, m.pages()[1].uid };
        QVERIFY(!m.deletePages(all));
        QCOMPARE(m.pageCount(), 2);
        QVERIFY(m.deletePages({ m.pages()[0].uid }));
        QCOMPARE(m.pageCount(), 1);
        QVERIFY(!m.deletePages({ m.pages()[0].uid }));
    }

    void modelInsertSource()
    {
        DocumentModel m;
        const SourceId a = m.addSource(fakeSource(2));
        m.resetToSource(a);
        const SourceId b = m.addSource(fakeSource(3));
        const auto created = m.insertSourcePages(b, 1);
        QCOMPARE(int(created.size()), 3);
        QCOMPARE(m.pageCount(), 5);
        QCOMPARE(m.pages()[1].source, b);
        QCOMPARE(m.pages()[4].source, a);
        QVERIFY(m.undo());
        QCOMPARE(m.pageCount(), 2);
        QVERIFY(m.source(b)); // kept for redo
        QVERIFY(m.redo());
        QCOMPARE(m.pageCount(), 5);
    }

    void safeWriteNeverOverwritesWithoutPermission()
    {
        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("Zieldatei mit Ümlaut.pdf"));
        auto writer = [](const QByteArray& data) { return [data](QIODevice* d) { return d->write(data) == data.size() ? QString() : QStringLiteral("write"); }; };

        SafeWriteResult r = writeFileAtomically(target, false, writer("first"), nullptr);
        QVERIFY2(r.ok, qPrintable(r.error));
        r = writeFileAtomically(target, false, writer("second"), nullptr);
        QVERIFY(!r.ok);
        QFile f(target);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("first"));
        f.close();

        // A failing verification keeps the existing target and leaves no temporary file.
        r = writeFileAtomically(target, true, writer("third"), [](const QString&) { return QStringLiteral("rejected"); });
        QVERIFY(!r.ok);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("first"));
        f.close();
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 1);

        r = writeFileAtomically(target, true, writer("fourth"), [](const QString& p) { return QFile::exists(p) ? QString() : QStringLiteral("missing"); });
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("fourth"));
        f.close();
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 1);
    }

    void fileIdentityDistinguishesFiles()
    {
        QTemporaryDir dir;
        const QString a = dir.filePath(QStringLiteral("a.pdf"));
        const QString b = dir.filePath(QStringLiteral("b.pdf"));
        for (const QString& path : { a, b })
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("x");
        }
        QVERIFY(!fileIdentity(a).isEmpty());
        QCOMPARE(fileIdentity(a), fileIdentity(QDir(dir.path()).filePath(QStringLiteral("./a.pdf"))));
        QVERIFY(fileIdentity(a) != fileIdentity(b));
        QVERIFY(fileIdentity(dir.filePath(QStringLiteral("missing.pdf"))).isEmpty());
    }

    /// Review of 2027-01-01, A1-H1: the revision follows the bytes alone.
    void contentRevisionFollowsTheBytes()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("a.pdf"));
        const auto put = [&path](const QByteArray& bytes)
        {
            QFile file(path);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size();
        };
        QVERIFY(fileRevision(path).isEmpty());
        const QByteArray first(3 * 1024 * 1024 + 17, 'a');   // more than one block of the reader
        QVERIFY(put(first));
        QCOMPARE(fileRevision(path), contentRevision(first));
        QByteArray second = first;
        second[second.size() - 1] = 'b';                      // same size, same file, one byte changed
        const QString identity = fileIdentity(path);
        QVERIFY(put(second));
        QCOMPARE(fileIdentity(path), identity);
        QCOMPARE(fileRevision(path), contentRevision(second));
        QVERIFY(contentRevision(first) != contentRevision(second));
        QVERIFY(contentRevision(QByteArray()) != contentRevision(QByteArray(1, '\0')));
        QVERIFY(contentRevision(first).startsWith(QStringLiteral("3145745:")));
    }

    /// Review of 2027-01-01, A1-H2: a replaced file keeps its own access rights. Three kinds of files whose rights
    /// differ from those a new file gets in the folder: an entry of its own, a list protected from inheritance, and
    /// entries inherited from another folder (a file moved here).
    void safeWriteKeepsAccessRightsOfTheReplacedFile()
    {
#ifndef Q_OS_WIN
        QSKIP("access control lists: Windows only");
#else
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        // A folder that hands rights down to its files, as the folders of documents do (the temporary folder of Qt
        // does not).
        QVERIFY(QDir(temporary.path()).mkdir(QStringLiteral("work")));
        const QDir dir(temporary.filePath(QStringLiteral("work")));
        QVERIFY(icacls({ QDir::toNativeSeparators(dir.path()), QStringLiteral("/grant"),
                         QStringLiteral("*S-1-3-4:(OI)(CI)(F)"), QStringLiteral("*S-1-5-18:(OI)(CI)(F)") }));
        const auto create = [](const QString& path, const char* text)
        {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(text) > 0;
        };
        const QString fresh = dir.filePath(QStringLiteral("fresh.pdf"));
        QVERIFY(create(fresh, "fresh"));
        const QString usual = accessRights(fresh);
        QVERIFY(!usual.isEmpty());
        QVERIFY2(usual.contains(QStringLiteral("ID;")), qPrintable(usual));   // inherited entries

        const QString own = dir.filePath(QStringLiteral("own entry.pdf"));
        QVERIFY(create(own, "old"));
        QVERIFY(icacls({ QDir::toNativeSeparators(own), QStringLiteral("/grant"), QStringLiteral("*S-1-5-32-546:(R)") }));

        const QString closed = dir.filePath(QStringLiteral("protected.pdf"));
        QVERIFY(create(closed, "old"));
        QVERIFY(icacls({ QDir::toNativeSeparators(closed), QStringLiteral("/inheritance:d") }));

        QVERIFY(dir.mkdir(QStringLiteral("other")));
        QVERIFY(icacls({ QDir::toNativeSeparators(dir.filePath(QStringLiteral("other"))), QStringLiteral("/grant"),
                         QStringLiteral("*S-1-5-32-546:(OI)(CI)(R)") }));
        const QString moved = dir.filePath(QStringLiteral("moved.pdf"));
        QVERIFY(create(dir.filePath(QStringLiteral("other/moved.pdf")), "old"));
        QVERIFY(QFile::rename(dir.filePath(QStringLiteral("other/moved.pdf")), moved));

        for (const QString& path : { own, closed, moved })
        {
            const QString before = accessRights(path);
            QVERIFY2(!before.isEmpty() && before != usual, qPrintable(path + QStringLiteral(": ") + before));
            const SafeWriteResult r = writeFileAtomically(path, true,
                                                          [](QIODevice* device) { device->write("new"); return QString(); },
                                                          nullptr);
            QVERIFY2(r.ok, qPrintable(path + QStringLiteral(": ") + r.error));
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray("new"));
            QCOMPARE(accessRights(path), before);
        }
        // A file with the rights of its folder still gets them, and a new file is not touched by any of this.
        QVERIFY(writeFileAtomically(fresh, true, [](QIODevice* device) { device->write("new"); return QString(); }, nullptr).ok);
        QCOMPARE(accessRights(fresh), usual);
        const QString created = dir.filePath(QStringLiteral("created.pdf"));
        QVERIFY(writeFileAtomically(created, false, [](QIODevice* device) { device->write("new"); return QString(); }, nullptr).ok);
        QCOMPARE(accessRights(created), usual);
        QCOMPARE(dir.entryList(QDir::Files | QDir::Hidden).size(), 5);
#endif
    }

    /// Review of 2027-01-02, A1 and A3: the file is private from its first byte, and everything is looked at again
    /// before every attempt to replace the target.
    void safeWriteLooksAgainBeforeEveryAttempt()
    {
#ifndef Q_OS_WIN
        QSKIP("sharing and access control lists: Windows only");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("target.pdf"));
        const auto put = [&path](const QByteArray& bytes)
        {
            QFile file(path);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size();
        };
        const auto get = [&path]
        {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        // Another program has the target open and allows writing, but not replacing it.
        const auto hold = [&path]
        {
            return CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        };
        QVERIFY(put("old"));
        QVERIFY(icacls({ QDir::toNativeSeparators(path), QStringLiteral("/inheritance:d") }));
        QVERIFY(icacls({ QDir::toNativeSeparators(path), QStringLiteral("/grant"), QStringLiteral("*S-1-5-32-546:(R)") }));
        const QString before = accessRights(path);
        QString whileWriting;
        const auto write = [&whileWriting](QIODevice* device)
        {
            whileWriting = accessRights(qobject_cast<QFile*>(device)->fileName());
            device->write("new");
            return QString();
        };

        HANDLE handle = hold();
        QVERIFY(handle != INVALID_HANDLE_VALUE);
        int asked = 0;
        SafeWriteResult r = writeFileAtomically(path, true, write, nullptr, [&]
        {
            if (++asked == 1)
            {
                return QString();
            }
            put("newer");
            CloseHandle(handle);
            return QStringLiteral("changed");
        });
        QVERIFY(!r.ok);
        QCOMPARE(r.error, QStringLiteral("changed"));
        QCOMPARE(asked, 2);
        QCOMPARE(get(), QByteArray("newer"));
        QCOMPARE(whileWriting, before);
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 1);

        // The rights of the target become narrower while the move waits: the new file has the narrower ones.
        handle = hold();
        QVERIFY(handle != INVALID_HANDLE_VALUE);
        asked = 0;
        QString narrower;
        r = writeFileAtomically(path, true, write, nullptr, [&]
        {
            if (++asked == 2)
            {
                icacls({ QDir::toNativeSeparators(path), QStringLiteral("/remove"), QStringLiteral("*S-1-5-32-546") });
                narrower = accessRights(path);
                CloseHandle(handle);
            }
            return QString();
        });
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(asked, 2);
        QCOMPARE(get(), QByteArray("new"));
        QVERIFY(!narrower.isEmpty() && narrower != before);
        QCOMPARE(accessRights(path), narrower);
#endif
    }

    void sameFileThroughDifferentPaths()
    {
        QTemporaryDir dir;
        const QString original = dir.filePath(QStringLiteral("Original Datei.pdf"));
        QFile f(original);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
        f.close();
        QVERIFY(isSameFile(original, dir.filePath(QStringLiteral("sub/../Original Datei.pdf"))));
        QVERIFY(!isSameFile(original, dir.filePath(QStringLiteral("Andere.pdf"))));
#ifndef Q_OS_WIN
        const QString link = dir.filePath(QStringLiteral("link.pdf"));
        QVERIFY(QFile::link(original, link));
        QVERIFY(isSameFile(original, link));
#else
        QVERIFY(isSameFile(original, original.toUpper()));
#endif
    }

    void safeWriteFailsCleanlyInMissingFolder()
    {
        QTemporaryDir dir;
        const SafeWriteResult r = writeFileAtomically(dir.filePath(QStringLiteral("nicht/da.pdf")), false,
                                                      [](QIODevice*) { return QString(); }, nullptr);
        QVERIFY(!r.ok);
        QVERIFY(!r.error.isEmpty());
    }

    // ---- profile Science: combination of the standard and the science reading (review GPT-04, GPT-06) ----

    static OcrCandidate word(const char* text, int x, int y, int width, int sequence, bool startsLine = false,
                             float confidence = 96.0f, int height = 30)
    {
        return { QString::fromUtf8(text), QRect(x, y, width, height), startsLine, confidence, sequence };
    }

    static QString joined(const std::vector<OcrWord>& words)
    {
        QStringList parts;
        for (const OcrWord& w : words)
        {
            parts << (w.startsLine && !parts.isEmpty() ? QStringLiteral("| ") : QString()) + w.text;
        }
        return parts.join(QLatin1Char(' '));
    }

    void combineMissingFirstMiddleLastWord()
    {
        // "H₂O reagiert mit Na⁺ heftig" on one line; the standard reading lost the three formulas.
        const std::vector<OcrCandidate> standard{ word("reagiert", 200, 100, 150, 0, true), word("mit", 380, 100, 60, 1),
                                                  word("heftig", 600, 100, 110, 2) };
        const std::vector<OcrCandidate> science{ word("H₂O", 100, 100, 80, 0, true, 60), word("reagiert", 200, 100, 150, 1),
                                                 word("mit", 380, 100, 60, 2), word("Na⁺", 470, 100, 90, 3, false, 55),
                                                 word("heftig", 600, 100, 110, 4), word("CO₂", 740, 100, 80, 5, false, 58) };
        const auto words = combineReadings(standard, science);
        QCOMPARE(joined(words), QStringLiteral("H₂O reagiert mit Na⁺ heftig CO₂"));
        QVERIFY(words.front().startsLine);
        QCOMPARE(std::count_if(words.begin(), words.end(), [](const OcrWord& w) { return w.startsLine; }), 1);
    }

    void combineEntireMissingLineAndEmptyStandard()
    {
        const std::vector<OcrCandidate> standard{ word("Erste", 100, 100, 100, 0, true), word("Zeile", 220, 100, 100, 1),
                                                  word("Dritte", 100, 300, 120, 2, true), word("Zeile", 240, 300, 100, 3) };
        const std::vector<OcrCandidate> science{ word("2", 100, 200, 20, 0, true, 70), word("H₂", 130, 200, 40, 1, false, 70),
                                                 word("→", 180, 200, 30, 2, false, 70), word("H₂O", 220, 200, 60, 3, false, 70) };
        QCOMPARE(joined(combineReadings(standard, science)), QStringLiteral("Erste Zeile | 2 H₂ → H₂O | Dritte Zeile"));
        QCOMPARE(joined(combineReadings({}, science)), QStringLiteral("2 H₂ → H₂O"));
    }

    void combineTwoColumnsAndTable()
    {
        // Two columns: the left column is read first. A formula missing in the right column's first line must stay there.
        const std::vector<OcrCandidate> standard{ word("links", 100, 100, 100, 0, true), word("eins", 220, 100, 80, 1),
                                                  word("links", 100, 150, 100, 2, true), word("zwei", 220, 150, 80, 3),
                                                  word("rechts", 700, 100, 120, 4, true), word("eins", 840, 100, 80, 5),
                                                  word("rechts", 700, 150, 120, 6, true) };
        const std::vector<OcrCandidate> science{ word("SO₄²⁻", 840, 150, 100, 0, false, 65) };
        QCOMPARE(joined(combineReadings(standard, science)),
                 QStringLiteral("links eins | links zwei | rechts eins | rechts SO₄²⁻"));
        // Table row read cell by cell: a missing ion cell goes between its neighbours of the same row.
        const std::vector<OcrCandidate> row{ word("Calcium", 100, 100, 140, 0, true), word("120,5", 600, 100, 90, 1) };
        const std::vector<OcrCandidate> ion{ word("Ca²⁺", 350, 100, 80, 0, false, 62) };
        QCOMPARE(joined(combineReadings(row, ion)), QStringLiteral("Calcium Ca²⁺ 120,5"));
    }

    void combineKeepsLineBoundariesAndProse()
    {
        // A tall science box spanning two standard lines must not merge them.
        const std::vector<OcrCandidate> standard{ word("Satz", 100, 100, 100, 0, true, 80), word("eins", 220, 100, 80, 1, false, 80),
                                                  word("Satz", 100, 140, 100, 2, true, 80), word("zwei", 220, 140, 80, 3, false, 80) };
        const std::vector<OcrCandidate> tall{ word("Σ", 210, 100, 100, 0, true, 50, 70) };
        QCOMPARE(joined(combineReadings(standard, tall)), QStringLiteral("Satz eins | Satz zwei"));
        // Confident prose is never replaced by a science reading of the same place.
        const std::vector<OcrCandidate> prose{ word("Lösung", 100, 100, 150, 0, true, 95) };
        const std::vector<OcrCandidate> greek{ word("Lösuηg", 100, 100, 150, 0, true, 70) };
        QCOMPARE(joined(combineReadings(prose, greek)), QStringLiteral("Lösung"));
        // An unsure standard reading of a formula is replaced.
        const std::vector<OcrCandidate> garbled{ word("CaCO,", 100, 100, 120, 0, true, 60) };
        const std::vector<OcrCandidate> formula{ word("CaCO₃", 100, 100, 120, 0, true, 75) };
        QCOMPARE(joined(combineReadings(garbled, formula)), QStringLiteral("CaCO₃"));
    }

    void combineDropsScienceOnlyNoise()
    {
        // Punctuation-only marks that only the science model saw (table rules, specks) are not text.
        const std::vector<OcrCandidate> standard{ word("Text", 100, 100, 100, 0, true) };
        const std::vector<OcrCandidate> science{ word("Text", 100, 100, 100, 0, true), word("—", 100, 400, 300, 1, true, 90),
                                                 word("|", 500, 400, 5, 2, false, 90) };
        QCOMPARE(joined(combineReadings(standard, science)), QStringLiteral("Text"));
    }

    void ocrEngineHonoursCancel()
    {
        // Cancelled before the first reading: no words, no second reading (both profiles).
        QImage image(800, 200, QImage::Format_Grayscale8);
        image.fill(255);
        for (const OcrProfile profile : { OcrProfile::Standard, OcrProfile::Science })
        {
            OcrEngine engine(profile);
            QVERIFY(engine.initialize());
            std::atomic_bool cancel{ true };
            std::vector<OcrWord> words;
            QVERIFY(!engine.recognize(image, 300, &cancel, words));
            QVERIFY(words.empty());
        }
    }

    /// RC3: Greek letters only where printed science puts them; a double reading of one glyph is removed; a lone
    /// root sign without a radicand (a check mark) is not taken; a plain number stays as the standard model reads it.
    void scienceWordChecks()
    {
        const auto sym = [](const char* t, int x, int w, float c = 90.0f) { return OcrSymbol{ QString::fromUtf8(t), QRect(x, 100, w, 30), c }; };
        OcrCandidate delta{ QStringLiteral("Lδsung"), QRect(100, 100, 90, 30), true, 80.0f, 0, {} };
        QVERIFY(!normalizeScienceWord(delta, {}));
        for (const char* ok : { "σ-Bindung", "β-Carotin", "μmol", "ΔH", "Hδ⁺", "Clδ⁻", "λ", "ρ(H₂O)" })
        {
            OcrCandidate w{ QString::fromUtf8(ok), QRect(100, 100, 90, 30), true, 80.0f, 0, {} };
            QVERIFY2(normalizeScienceWord(w, {}) && w.text == QString::fromUtf8(ok), ok);
        }
        OcrCandidate twice{ QStringLiteral("σg-"), QRect(100, 100, 50, 30), true, 80.0f, 0,
                            { sym("σ", 100, 15), sym("g", 108, 8), sym("-", 125, 10) } };
        QVERIFY(normalizeScienceWord(twice, {}));
        QCOMPARE(twice.text, QStringLiteral("σ-"));
        OcrCandidate nitrate{ QStringLiteral("NO₃"), QRect(100, 100, 50, 30), true, 80.0f, 0,
                              { sym("N", 100, 20), sym("O", 120, 20), sym("₃", 134, 10) } };
        QVERIFY(normalizeScienceWord(nitrate, {}));
        QCOMPARE(nitrate.text, QStringLiteral("NO₃"));

        const auto word = [](const char* t, int x, int w, int seq, float c) {
            return OcrCandidate{ QString::fromUtf8(t), QRect(x, 100, w, 30), seq == 0, c, seq, {} }; };
        // A check mark read as √ at the end of a line: the standard reading stays.
        QCOMPARE(joined(combineReadings({ word("korrekt", 100, 140, 0, 95), word("v", 300, 20, 1, 40) },
                                        { word("korrekt", 100, 140, 0, 95), word("√", 300, 20, 1, 80) })),
                 QStringLiteral("korrekt v"));
        // A root with its radicand as the next word stays.
        QCOMPARE(joined(combineReadings({ word("V", 100, 20, 0, 40), word("16", 125, 30, 1, 95) },
                                        { word("√", 100, 20, 0, 80), word("16", 125, 30, 1, 95) })),
                 QStringLiteral("√ 16"));
        // Table borders: "3 / δ" for the plain number 37,5 is not taken; 10⁻⁴ for "10" is.
        QCOMPARE(joined(combineReadings({ word("37,5", 100, 60, 0, 70) }, { word("3", 100, 15, 0, 60), word("/", 118, 10, 1, 60),
                                                                           word("δ", 135, 20, 2, 60) })),
                 QStringLiteral("37,5"));
        QCOMPARE(joined(combineReadings({ word("10", 100, 40, 0, 70) }, { word("10⁻⁴", 100, 55, 0, 70) })),
                 QStringLiteral("10⁻⁴"));
    }

    /// A word whose characters stand \p advance pixels apart, each in a box of 12 × 14 pixels.
    static OcrCandidate spelled(const QString& text, int advance = 12, float confidence = 80.0f)
    {
        OcrCandidate w{ text, QRect(0, 0, int(text.size() - 1) * advance + 12, 14), true, confidence, 0, {} };
        for (qsizetype i = 0; i < text.size(); ++i)
        {
            w.symbols.push_back({ QString(text.at(i)), QRect(int(i) * advance, 0, 12, 14), 90.0f });
        }
        return w;
    }

    /// RC4 (review RC3 A2-H1): a printed Greek letter next to a Latin one stays. The Latin reading of the standard
    /// model alone does not change it; that model has no Greek letters.
    void printedGreekStaysNextToLatin()
    {
        const std::pair<const char*, const char*> cases[] = { { "pKα", "pKa" }, { "αKG", "aKG" }, { "εr", "er" },
                                                              { "λmax", "lmax" }, { "nπ*", "np*" }, { "Hδ+", "Hd+" } };
        for (const auto& [printed, fallback] : cases)
        {
            const QString text = QString::fromUtf8(printed);
            const OcrCandidate standard = spelled(QString::fromUtf8(fallback));
            OcrCandidate science = spelled(text);
            QVERIFY2(normalizeScienceWord(science, { &standard }), printed);
            QCOMPARE(science.text, text);
            QCOMPARE(joined(combineReadings({ standard }, { spelled(text) })), text);
        }
        // The science model wrote both letters for the one glyph, the standard model the Latin one: "(aq)".
        OcrCandidate standard{ QStringLiteral("(aq)"), QRect(0, 0, 48, 14), true, 80.0f, 0,
                               { { QStringLiteral("("), QRect(0, 0, 6, 14), 99.0f }, { QStringLiteral("a"), QRect(8, 0, 12, 14), 99.0f },
                                 { QStringLiteral("q"), QRect(22, 0, 12, 14), 99.0f }, { QStringLiteral(")"), QRect(36, 0, 6, 14), 99.0f } } };
        OcrCandidate state = standard;
        state.text = QStringLiteral("(αaq)");
        state.symbols.insert(state.symbols.begin() + 1, { QStringLiteral("α"), QRect(8, 0, 12, 14), 90.0f });
        QVERIFY(normalizeScienceWord(state, { &standard }));
        QCOMPARE(state.text, QStringLiteral("(aq)"));
    }

    /// RC4 (review RC3 A2-H1): where the page shows the Latin letter (the glyph matches the same letter in prose of this
    /// page), a misread Greek letter becomes that letter: pH read as ρH. Where it shows another glyph, ρ stays.
    void pageImageDecidesBetweenGreekAndLatin()
    {
        QImage page(400, 200, QImage::Format_Grayscale8);
        page.fill(255);
        const auto drawP = [&page](int x, int y)
        {
            QPainter p(&page);
            p.fillRect(x, y, 4, 30, Qt::black);
            p.setPen(QPen(Qt::black, 4));
            p.drawEllipse(QRect(x + 2, y + 2, 14, 16));
        };
        const auto drawRho = [&page](int x, int y)
        {
            QPainter p(&page);
            p.setPen(QPen(Qt::black, 3));
            p.drawEllipse(QRect(x + 4, y + 2, 12, 14));
            p.drawLine(x + 4, y + 10, x + 1, y + 28);
        };
        // Prose with two p between lowercase letters ("oppo").
        const auto sym = [](const char* t, int x, int y) { return OcrSymbol{ QString::fromUtf8(t), QRect(x, y, 19, 31), 99.0f }; };
        drawP(40, 20);
        drawP(60, 20);
        const OcrCandidate prose{ QStringLiteral("oppo"), QRect(20, 20, 80, 31), true, 96.0f, 0,
                                  { sym("o", 20, 20), sym("p", 40, 20), sym("p", 60, 20), sym("o", 80, 20) } };
        drawP(40, 100);
        drawRho(140, 100);
        const auto quantity = [&sym](const char* first, int x, float confidence)
        {
            return OcrCandidate{ QString::fromUtf8(first) + QLatin1Char('H'), QRect(x, 100, 40, 31), false, confidence, x,
                                 { sym(first, x, 100), sym("H", x + 20, 100) } };
        };
        const std::vector<OcrCandidate> standard{ prose, quantity("p", 40, 80), quantity("p", 140, 80) };
        const std::vector<OcrCandidate> science{ prose, quantity("ρ", 40, 80), quantity("ρ", 140, 80) };
        const PageEvidence evidence(page, standard, science);
        QVERIFY(evidence.showsLetter(QRect(40, 100, 19, 31), QLatin1Char('p')));
        QVERIFY(!evidence.showsLetter(QRect(140, 100, 19, 31), QLatin1Char('p')));
        QCOMPARE(joined(combineReadings(standard, science, &evidence)), QStringLiteral("oppo pH ρH"));
    }

    /// RC4 (review RC3 A2-M1): the standard model reads a raised digit as any ordinary digit (10² as 103).
    void exponentsOfPlainNumbers()
    {
        const std::pair<const char*, const char*> cases[] = { { "10²", "102" }, { "10²", "10" }, { "10²", "103" },
                                                              { "cm³", "cm3" }, { "m²", "m2" }, { "x₁", "x1" } };
        for (const auto& [printed, fallback] : cases)
        {
            QCOMPARE(joined(combineReadings({ spelled(QString::fromUtf8(fallback)) }, { spelled(QString::fromUtf8(printed)) })),
                     QString::fromUtf8(printed));
        }
        // Not only the exponent differs, or the raised digit stands inside the number: the plain number stays.
        QCOMPARE(joined(combineReadings({ spelled(QStringLiteral("103")) }, { spelled(QStringLiteral("70²")) })), QStringLiteral("103"));
        QCOMPARE(joined(combineReadings({ spelled(QStringLiteral("0,75")) }, { spelled(QStringLiteral("0,²5")) })), QStringLiteral("0,75"));

        // With the page image: the third character is raised (10²), or an ordinary digit on the baseline (103).
        for (const bool raised : { true, false })
        {
            QImage page(60, 40, QImage::Format_Grayscale8);
            page.fill(255);
            QRect third = raised ? QRect(34, 6, 8, 12) : QRect(34, 10, 10, 20);
            {
                QPainter p(&page);
                p.fillRect(QRect(10, 10, 10, 20), Qt::black);
                p.fillRect(QRect(22, 10, 10, 20), Qt::black);
                p.fillRect(third, Qt::black);
            }
            const auto number = [&third](const QString& text)
            {
                OcrCandidate w{ text, QRect(10, 6, 34, 24), true, 80.0f, 0, {} };
                const QRect boxes[] = { QRect(10, 10, 10, 20), QRect(22, 10, 10, 20), third };
                for (int i = 0; i < 3; ++i)
                {
                    w.symbols.push_back({ QString(text.at(i)), boxes[i], 90.0f });
                }
                return w;
            };
            const std::vector<OcrCandidate> standard{ number(QStringLiteral("103")) };
            const std::vector<OcrCandidate> science{ number(QStringLiteral("10²")) };
            const PageEvidence evidence(page, standard, science);
            QCOMPARE(joined(combineReadings(standard, science, &evidence)), raised ? QStringLiteral("10²") : QStringLiteral("103"));
        }
    }

    /// RC4 (review RC3 A2-M2, A3-L1): neighbouring characters with overlapping boxes are two characters; one glyph read
    /// twice is one. Characters without text and characters outside the BMP do not shift the positions.
    void overlappingCharacters()
    {
        for (const char* printed : { "ΔT", "HNO₃", "Fe³⁺" })
        {
            for (const int advance : { 12, 6 })
            {
                OcrCandidate w = spelled(QString::fromUtf8(printed), advance);
                QVERIFY2(normalizeScienceWord(w, {}), printed);
                QCOMPARE(w.text, QString::fromUtf8(printed));
            }
        }
        // A sliver on the edge of a wide glyph is a part of it.
        OcrCandidate sliver{ QStringLiteral("⇌f"), QRect(0, 0, 36, 26), true, 80.0f, 0,
                             { { QStringLiteral("⇌"), QRect(0, 0, 36, 26), 90.0f }, { QStringLiteral("f"), QRect(33, 0, 3, 26), 90.0f } } };
        QVERIFY(normalizeScienceWord(sliver, {}));
        QCOMPARE(sliver.text, QStringLiteral("⇌"));

        for (const bool withEmpty : { false, true })
        {
            const QString text = QString::fromUtf8("𝛥ΔTz");
            OcrCandidate w{ text, QRect(0, 0, 46, 14), true, 80.0f, 0,
                            { { QString::fromUtf8("𝛥"), QRect(0, 0, 12, 14), 90.0f }, { QStringLiteral("Δ"), QRect(12, 0, 12, 14), 90.0f },
                              { QStringLiteral("T"), QRect(18, 0, 12, 14), 90.0f }, { QStringLiteral("z"), QRect(34, 0, 12, 14), 90.0f } } };
            if (withEmpty)
            {
                w.symbols.insert(w.symbols.begin() + 1, { QString(), QRect(12, 0, 1, 1), 90.0f });
                w.symbols.push_back({ QString(), QRect(46, 0, 1, 1), 90.0f });
            }
            QVERIFY(normalizeScienceWord(w, {}));
            QCOMPARE(w.text, text);
        }
    }

    /// RC4 (review RC3 A2-H2): where table rules meet, the crossing line is straight: no arrow.
    void tableRulesAreNotArrows()
    {
        const auto rule = [](bool left, bool right, int thickness, int reach)
        {
            QImage gray(140, 60, QImage::Format_Grayscale8);
            gray.fill(255);
            QPainter ink(&gray);
            const int length = 2 * reach + thickness;
            ink.fillRect(10, 30, 112, thickness, Qt::black);
            if (left)
                ink.fillRect(10, 30 - reach, thickness, length, Qt::black);
            if (right)
                ink.fillRect(122 - thickness, 30 - reach, thickness, length, Qt::black);
            return gray;
        };
        for (const int thickness : { 1, 2, 4 })
        {
            for (const int reach : { 2, 6, 14 })
            {
                const QRect box(10, 30 - reach, 112, 2 * reach + thickness);
                QVERIFY(!arrowFromImage(rule(false, false, thickness, reach), box).has_value());
                QVERIFY(!arrowFromImage(rule(false, true, thickness, reach), box).has_value());
                QVERIFY(!arrowFromImage(rule(true, false, thickness, reach), box).has_value());
                QVERIFY(!arrowFromImage(rule(true, true, thickness, reach), box).has_value());
            }
        }
        // Boxes at and beyond the edge of the page image.
        const QImage page = rule(false, true, 4, 6).copy(10, 0, 112, 60);
        QVERIFY(!arrowFromImage(page, QRect(0, 24, 112, 16)).has_value());
        QVERIFY(!arrowFromImage(page, QRect(0, 30, 1, 1)).has_value());
        QVERIFY(!arrowFromImage(page, QRect(-5, -5, 1, 1)).has_value());
        QVERIFY(!arrowFromImage(page, page.rect().adjusted(-9, -9, 9, 9)).has_value());
    }

    /// Printed arrows stay arrows: filled heads, two heads, and the few pixels of a small arrow.
    void printedArrowHeads()
    {
        const auto arrow = [](bool left, bool right, int half, int length)
        {
            QImage gray(140, 60, QImage::Format_Grayscale8);
            gray.fill(255);
            QPainter ink(&gray);
            ink.fillRect(12, 29, 110, 3, Qt::black);
            for (int i = 0; i < length; ++i)   // filled triangles with the tips at 10 and 123
            {
                const int h = half * i / length;
                if (left)
                    ink.fillRect(10 + i, 30 - h, 1, 2 * h + 1, Qt::black);
                if (right)
                    ink.fillRect(123 - i, 30 - h, 1, 2 * h + 1, Qt::black);
            }
            return gray;
        };
        const QRect box(9, 20, 116, 21);
        QCOMPARE(arrowFromImage(arrow(false, true, 9, 18), box).value_or(QString()), QStringLiteral("→"));
        QCOMPARE(arrowFromImage(arrow(true, false, 9, 18), box).value_or(QString()), QStringLiteral("←"));
        QCOMPARE(arrowFromImage(arrow(true, true, 9, 18), box).value_or(QString()), QStringLiteral("↔"));
        // 13 × 5 pixels: a stroke of one pixel, a head of two pixels on each side.
        QImage small(30, 20, QImage::Format_Grayscale8);
        small.fill(255);
        {
            QPainter ink(&small);
            ink.fillRect(8, 10, 13, 1, Qt::black);
            ink.fillRect(19, 9, 1, 3, Qt::black);
            ink.fillRect(18, 8, 1, 5, Qt::black);
        }
        QCOMPARE(arrowFromImage(small, QRect(8, 8, 13, 5)).value_or(QString()), QStringLiteral("→"));
    }

    /// RC3: a long stroke with a head in the page image is a reaction arrow; a dash and "=" are not.
    void arrowsFromTheImage()
    {
        QImage page(200, 60, QImage::Format_Grayscale8);
        const auto draw = [&](bool head, bool twoStrokes)
        {
            page.fill(255);
            QPainter p(&page);
            p.setPen(QPen(Qt::black, 3));
            p.drawLine(20, 30, 170, 30);
            if (twoStrokes)
                p.drawLine(20, 40, 170, 40);
            if (head)
            {
                p.drawLine(170, 30, 155, 20);
                p.drawLine(170, 30, 155, 40);
            }
        };
        draw(true, false);
        QCOMPARE(arrowFromImage(page, QRect(18, 18, 155, 24)).value_or(QString()), QStringLiteral("→"));
        page = page.mirrored(true, false);
        QCOMPARE(arrowFromImage(page, QRect(27, 18, 155, 24)).value_or(QString()), QStringLiteral("←"));
        draw(false, false);
        QVERIFY(!arrowFromImage(page, QRect(18, 28, 155, 5)).has_value());
        draw(false, true);
        QVERIFY(!arrowFromImage(page, QRect(18, 28, 155, 15)).has_value());
    }

    void combineLargePageIsFast()
    {
        // The overlap test compares every pair of words. A very dense page: 60 lines of 40 words in both readings.
        std::vector<OcrCandidate> standard, science;
        for (int line = 0; line < 60; ++line)
        {
            for (int i = 0; i < 40; ++i)
            {
                standard.push_back(word("Wort", 50 + i * 60, 50 + line * 40, 50, int(standard.size()), i == 0));
                science.push_back(word("Wort", 50 + i * 60, 50 + line * 40, 50, int(science.size()), i == 0));
            }
        }
        QElapsedTimer timer;
        timer.start();
        const auto words = combineReadings(standard, science);
        const qint64 ms = timer.elapsed();
        qInfo("combineReadings: %d + %d words in %lld ms", int(standard.size()), int(science.size()), ms);
        QCOMPARE(words.size(), standard.size());
        QVERIFY2(ms < 2000, qPrintable(QString::number(ms)));
    }
};

QTEST_MAIN(CoreTest)
#include "tst_core.moc"
