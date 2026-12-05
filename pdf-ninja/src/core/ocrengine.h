// PDF Ninja - local text recognition
// SPDX-License-Identifier: MIT
#pragma once

#include <QRect>
#include <QString>

#include <atomic>
#include <memory>
#include <vector>

class QImage;

namespace pdfninja
{

struct OcrWord
{
    QString text;
    QRect bounds;  ///< Device pixels (top-left origin), in reading order.
    bool startsLine = false;
};

class OcrEngine
{
public:
    OcrEngine();
    ~OcrEngine();

    bool initialize();
    bool recognize(const QImage& image, int dpi, const std::atomic_bool* cancel, std::vector<OcrWord>& words);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace pdfninja
