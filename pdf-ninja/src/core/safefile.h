// PDF Ninja - writing a file next to its target and moving it into place atomically
// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

#include <functional>

class QIODevice;

namespace pdfninja
{

struct SafeWriteResult
{
    bool ok = false;
    QString error;
    qint64 size = 0;
};

/// Writes a temporary file in the folder of \p targetPath with \p write, flushes it to the disk, calls \p verify
/// with the temporary path and then moves it to \p targetPath with one rename. Both callbacks return an empty string
/// on success or an error message. Without \p allowOverwrite an existing target is never replaced (also not by a
/// race). On any error the target and all other files are unchanged and the temporary file is removed.
/// There is no fallback to direct overwriting.
SafeWriteResult writeFileAtomically(const QString& targetPath, bool allowOverwrite,
                                    const std::function<QString(QIODevice* device)>& write,
                                    const std::function<QString(const QString& temporaryPath)>& verify);

} // namespace pdfninja
