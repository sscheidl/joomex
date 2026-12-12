// SPDX-License-Identifier: MIT
// Compile with the pinned pure-rule portion of ocrengine.cpp and the Qt Core and Gui libraries.
#include "ocrengine.h"
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QTransform>
#include <iostream>

using namespace pdfninja;

static OcrCandidate candidate(const QString& text, int advance = 12)
{
    OcrCandidate result{ text, QRect(0, 0, (text.size() - 1) * advance + 12, 14), true, 80.0f };
    for (int i = 0; i < text.size(); ++i)
    {
        result.symbols.push_back({ QString(text.at(i)), QRect(i * advance, 0, 12, 14), 90.0f });
    }
    return result;
}

static void greek(const QString& printed, const QString& fallback)
{
    const auto standard = candidate(fallback);
    auto science = candidate(printed);
    const bool accepted = normalizeScienceWord(science, { &standard });
    std::cout << printed.toUtf8().constData() << " / " << fallback.toUtf8().constData()
              << " => " << (accepted ? "accepted " : "rejected ") << science.text.toUtf8().constData() << '\n';
}

static void numbers(const QString& printed, const QString& fallback)
{
    const auto words = combineReadings({ candidate(fallback) }, { candidate(printed) });
    std::cout << printed.toUtf8().constData() << " / " << fallback.toUtf8().constData() << " =>";
    for (const auto& word : words)
    {
        std::cout << " " << word.text.toUtf8().constData();
    }
    std::cout << '\n';
}

static void overlap(const QString& printed, int advance)
{
    auto word = candidate(printed, advance);
    const bool accepted = normalizeScienceWord(word, {});
    std::cout << printed.toUtf8().constData() << " advance " << advance
              << " => " << (accepted ? "accepted " : "rejected ") << word.text.toUtf8().constData() << '\n';
}

static void stroke(const char* label, bool left, bool right, bool second)
{
    QImage gray(140, 50, QImage::Format_Grayscale8);
    gray.fill(255);
    {
        QPainter ink(&gray);
        ink.fillRect(10, 23, 112, 4, Qt::black);
        if (left)
            ink.fillRect(10, 17, 4, 17, Qt::black);
        if (right)
            ink.fillRect(118, 17, 4, 17, Qt::black);
        if (second)
            ink.fillRect(10, 31, 112, 4, Qt::black);
    }
    const auto arrow = arrowFromImage(gray, QRect(10, 17, 112, 18));
    std::cout << label << " => " << (arrow ? arrow->toUtf8().constData() : "(none)") << '\n';
}

static void unicodeAlignment(bool includeEmptySymbol)
{
    OcrCandidate word{ QStringLiteral("𝛥ΔTz"), QRect(0, 0, 46, 14), true, 80.0f };
    word.symbols = {
        { QStringLiteral("𝛥"), QRect(0, 0, 12, 14), 90.0f },
        { QStringLiteral("Δ"), QRect(12, 0, 12, 14), 90.0f },
        { QStringLiteral("T"), QRect(18, 0, 12, 14), 90.0f },
        { QStringLiteral("z"), QRect(34, 0, 12, 14), 90.0f },
    };
    if (includeEmptySymbol)
    {
        word.symbols.push_back({ QString(), QRect(46, 0, 1, 1), 90.0f });
    }
    const bool accepted = normalizeScienceWord(word, {});
    std::cout << "non-BMP with " << (includeEmptySymbol ? "an empty symbol" : "four scalar symbols")
              << " => " << (accepted ? "accepted " : "rejected ") << word.text.toUtf8().constData() << '\n';
}

static void cropAndRotation()
{
    QImage gray(140, 50, QImage::Format_Grayscale8);
    gray.fill(255);
    {
        QPainter ink(&gray);
        ink.fillRect(0, 23, 112, 4, Qt::black);
        ink.fillRect(108, 17, 4, 17, Qt::black);
    }
    const auto atEdge = arrowFromImage(gray, QRect(0, 17, 112, 18));
    const auto onePixel = arrowFromImage(gray, QRect(0, 24, 1, 1));
    const auto outside = arrowFromImage(gray, QRect(-5, -5, 1, 1));
    const auto rotated = gray.transformed(QTransform().rotate(180));
    const auto rotatedArrow = arrowFromImage(rotated, QRect(28, 15, 112, 18));
    const auto vertical = gray.transformed(QTransform().rotate(90));
    const auto verticalArrow = arrowFromImage(vertical, QRect(15, 0, 18, 112));
    std::cout << "edge " << atEdge.value_or(QStringLiteral("none")).toUtf8().constData()
              << ", one pixel " << onePixel.value_or(QStringLiteral("none")).toUtf8().constData()
              << ", outside " << outside.value_or(QStringLiteral("none")).toUtf8().constData()
              << ", 180 degrees " << rotatedArrow.value_or(QStringLiteral("none")).toUtf8().constData()
              << ", 90 degrees " << verticalArrow.value_or(QStringLiteral("none")).toUtf8().constData() << '\n';

    QImage large(4500, 2200, QImage::Format_Grayscale8);
    large.fill(255);
    QElapsedTimer timer;
    timer.start();
    const auto largeArrow = arrowFromImage(large, large.rect());
    std::cout << "4500x2200 crop => " << largeArrow.value_or(QStringLiteral("none")).toUtf8().constData()
              << " in " << timer.nsecsElapsed() / 1000000.0 << " ms\n";
}

int main()
{
    greek(QStringLiteral("λmax"), QStringLiteral("lmax"));
    greek(QStringLiteral("εr"), QStringLiteral("er"));
    greek(QStringLiteral("pKα"), QStringLiteral("pKa"));
    greek(QStringLiteral("αKG"), QStringLiteral("aKG"));
    greek(QStringLiteral("nπ*"), QStringLiteral("np*"));
    greek(QStringLiteral("Hδ+"), QStringLiteral("Hd+"));
    numbers(QStringLiteral("10²"), QStringLiteral("102"));
    numbers(QStringLiteral("10²"), QStringLiteral("10"));
    numbers(QStringLiteral("10²"), QStringLiteral("103"));
    numbers(QStringLiteral("cm³"), QStringLiteral("cm3"));
    numbers(QStringLiteral("m²"), QStringLiteral("m2"));
    numbers(QStringLiteral("x₁"), QStringLiteral("x1"));
    overlap(QStringLiteral("ΔT"), 12);
    overlap(QStringLiteral("ΔT"), 6);
    overlap(QStringLiteral("HNO₃"), 6);
    overlap(QStringLiteral("Fe³⁺"), 6);
    stroke("straight rule", false, false, false);
    stroke("table T junction", false, true, false);
    stroke("table edges at both ends", true, true, false);
    stroke("two parallel strokes", false, false, true);
    unicodeAlignment(false);
    unicodeAlignment(true);
    cropAndRotation();
}
