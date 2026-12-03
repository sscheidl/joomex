// PDF Ninja - unit tests of the core (geometry, document model, safe writing)
// SPDX-License-Identifier: MIT
#include "documentmodel.h"
#include "pagegeometry.h"
#include "rasterpage.h"
#include "safefile.h"

#include <QFile>
#include <QIODevice>
#include <QTemporaryDir>
#include <QtTest>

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
};

QTEST_MAIN(CoreTest)
#include "tst_core.moc"
