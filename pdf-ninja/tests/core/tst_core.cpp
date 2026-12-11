// PDF Ninja - unit tests of the core (geometry, document model, safe writing)
// SPDX-License-Identifier: MIT
#include "documentmodel.h"
#include "ocrengine.h"
#include "pagegeometry.h"
#include "rasterpage.h"
#include "safefile.h"

#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QIODevice>
#include <QTemporaryDir>
#include <QPainter>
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
        OcrCandidate std1{ QStringLiteral("pH"), QRect(100, 100, 40, 30), true, 80.0f, 0, { sym("p", 100, 18), sym("H", 120, 20) } };
        OcrCandidate rho{ QStringLiteral("ρH"), QRect(100, 100, 40, 30), true, 80.0f, 0, { sym("ρ", 100, 18), sym("H", 120, 20) } };
        QVERIFY(normalizeScienceWord(rho, { &std1 }));
        QCOMPARE(rho.text, QStringLiteral("pH"));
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
