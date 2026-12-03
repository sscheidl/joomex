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

/// True when both paths name the same existing file, also through different spellings (drive letter vs. UNC path,
/// 8.3 short names, junctions, symbolic links, case). Windows: volume serial number and file index; POSIX: device and
/// inode. When one of the files does not exist, the absolute paths are compared (case-insensitively on Windows).
bool isSameFile(const QString& a, const QString& b);

/// Identity of an existing file (Windows: volume serial number and file index; POSIX: device and inode), empty when
/// the file does not exist or its identity cannot be read. A file replaced by another one gets another identity.
QString fileIdentity(const QString& path);

/// Writes a temporary file in the folder of \p targetPath with \p write, flushes it to the disk, calls \p verify
/// with the temporary path and then moves it to \p targetPath with one rename. Both callbacks return an empty string
/// on success or an error message. Without \p allowOverwrite an existing target is never replaced (also not by a
/// race). On any error the target and all other files are unchanged and the temporary file is removed.
/// There is no fallback to direct overwriting.
SafeWriteResult writeFileAtomically(const QString& targetPath, bool allowOverwrite,
                                    const std::function<QString(QIODevice* device)>& write,
                                    const std::function<QString(const QString& temporaryPath)>& verify);

} // namespace pdfninja
