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

/// Revision of a file's content: its size and the SHA-256 of its bytes. Two revisions are equal exactly when the
/// bytes are equal, whatever the name, the time stamps or the identity of the file.
QString contentRevision(const QByteArray& bytes);

/// contentRevision() of the file at \p path as it is now. Empty when the file does not exist or cannot be read
/// completely (for example while another program holds it locked).
QString fileRevision(const QString& path);

/// Writes a temporary file in the folder of \p targetPath with \p write, flushes it to the disk, calls \p verify
/// with the temporary path and then moves it to \p targetPath with one rename. \p confirm is called immediately before
/// the move and again before every repetition of it (a virus scanner can hold the file for a moment): it says whether
/// the target may still be replaced. All callbacks return an empty string on success or an error message. Without
/// \p allowOverwrite an existing target is never replaced (also not by a race). On any error the target and all other
/// files are unchanged and the temporary file is removed.
/// There is no fallback to direct overwriting.
///
/// A replaced file keeps its access rights (review of 2027-01-01, A1-H2): the temporary file gets the access control
/// list of the existing target before anything is written to it, and once more before the move (Windows; POSIX: private
/// until the move, then the permission bits of the target), and the result is read back.
/// When the rights differ and cannot be carried over, nothing is replaced. The owner of the file is not carried
/// over: the new file belongs to the user who saves. A read-only target is not replaced.
SafeWriteResult writeFileAtomically(const QString& targetPath, bool allowOverwrite,
                                    const std::function<QString(QIODevice* device)>& write,
                                    const std::function<QString(const QString& temporaryPath)>& verify,
                                    const std::function<QString()>& confirm = nullptr);

} // namespace pdfninja
