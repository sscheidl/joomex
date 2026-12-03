// PDF Ninja - writing a file next to its target and moving it into place atomically
// SPDX-License-Identifier: MIT
#include "safefile.h"

#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QTemporaryFile>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace pdfninja
{

/// Flushes the data of the still open temporary file to the disk (POSIX: fsync on its descriptor).
/// On Windows Qt opens files with CreateFile and QFileDevice::handle() can be -1, so the flush is done after closing,
/// with flushClosedFileToDisk().
static bool flushToDisk(QTemporaryFile& file)
{
    if (!file.flush())
    {
        return false;
    }
#ifdef Q_OS_WIN
    return true;
#else
    return ::fsync(file.handle()) == 0;
#endif
}

/// Windows: FlushFileBuffers through a new handle; it writes all cached data of the file, also data written through
/// the handle that has just been closed.
static bool flushClosedFileToDisk(const QString& path)
{
#ifdef Q_OS_WIN
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    const HANDLE handle = CreateFileW(native.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    const bool ok = FlushFileBuffers(handle) != 0;
    CloseHandle(handle);
    return ok;
#else
    Q_UNUSED(path);
    return true;
#endif
}

#ifdef Q_OS_WIN
static bool fileId(const QString& path, DWORD* volume, DWORD* high, DWORD* low)
{
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    // No access rights are needed to read the identity; FILE_FLAG_BACKUP_SEMANTICS also opens folders.
    const HANDLE handle = CreateFileW(native.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const bool ok = GetFileInformationByHandle(handle, &info) != 0;
    CloseHandle(handle);
    *volume = info.dwVolumeSerialNumber;
    *high = info.nFileIndexHigh;
    *low = info.nFileIndexLow;
    return ok;
}
#endif

QString fileIdentity(const QString& path)
{
    if (!QFileInfo::exists(path))
    {
        return QString();
    }
#ifdef Q_OS_WIN
    DWORD volume = 0, high = 0, low = 0;
    if (!fileId(path, &volume, &high, &low))
    {
        return QString();
    }
    return QStringLiteral("%1:%2:%3").arg(volume).arg(high).arg(low);
#else
    struct stat info
    {
    };
    if (::stat(QFile::encodeName(path).constData(), &info) != 0)
    {
        return QString();
    }
    return QStringLiteral("%1:%2:%3").arg(qulonglong(info.st_dev)).arg(qulonglong(info.st_ino))
        .arg(qlonglong(info.st_mtime));
#endif
}

bool isSameFile(const QString& a, const QString& b)
{
    const QFileInfo fa(a);
    const QFileInfo fb(b);
    if (fa.exists() && fb.exists())
    {
#ifdef Q_OS_WIN
        DWORD va = 0, ha = 0, la = 0, vb = 0, hb = 0, lb = 0;
        if (fileId(a, &va, &ha, &la) && fileId(b, &vb, &hb, &lb))
        {
            return va == vb && ha == hb && la == lb;
        }
#else
        struct stat sa
        {
        };
        struct stat sb
        {
        };
        if (::stat(QFile::encodeName(a).constData(), &sa) == 0 && ::stat(QFile::encodeName(b).constData(), &sb) == 0)
        {
            return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
        }
#endif
        return fa.canonicalFilePath().compare(fb.canonicalFilePath(), Qt::CaseInsensitive) == 0;
    }
#ifdef Q_OS_WIN
    return fa.absoluteFilePath().compare(fb.absoluteFilePath(), Qt::CaseInsensitive) == 0;
#else
    return fa.absoluteFilePath() == fb.absoluteFilePath();
#endif
}

/// Moves \p from to \p to in one step. Returns an empty string on success.
static QString moveIntoPlace(const QString& from, const QString& to, bool allowOverwrite)
{
#ifdef Q_OS_WIN
    const std::wstring source = QDir::toNativeSeparators(from).toStdWString();
    const std::wstring target = QDir::toNativeSeparators(to).toStdWString();
    DWORD flags = MOVEFILE_WRITE_THROUGH;
    if (allowOverwrite)
    {
        flags |= MOVEFILE_REPLACE_EXISTING;
    }
    // A virus scanner can hold a file that has just been written for a moment; a few short retries cover that.
    // Every attempt is the same single atomic move, so a retry never changes the target partially.
    DWORD error = ERROR_SUCCESS;
    for (int attempt = 0; attempt < 6; ++attempt)
    {
        if (MoveFileExW(source.c_str(), target.c_str(), flags))
        {
            return QString();
        }
        error = GetLastError();
        if (error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION && error != ERROR_ACCESS_DENIED)
        {
            break;
        }
        Sleep(DWORD(50) << attempt); // 50 ms ... 1.6 s, about 3 s in total
    }
    if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS)
    {
        return QObject::tr("The target file already exists and was not overwritten.");
    }
    if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED)
    {
        return QObject::tr("The target file is locked or read-only (it may be open in another program). "
                           "It was not changed.");
    }
    return QObject::tr("The file could not be moved into place (Windows error %1). "
                       "The target file was not changed.").arg(error);
#else
    const QByteArray source = QFile::encodeName(from);
    const QByteArray target = QFile::encodeName(to);
    if (allowOverwrite)
    {
        if (::rename(source.constData(), target.constData()) == 0)
        {
            return QString();
        }
        return QObject::tr("The file could not be renamed: %1").arg(QString::fromLocal8Bit(std::strerror(errno)));
    }
    // No overwrite: a hard link fails atomically when the target exists.
    if (::link(source.constData(), target.constData()) == 0)
    {
        ::unlink(source.constData());
        return QString();
    }
    if (errno == EEXIST)
    {
        return QObject::tr("The target file already exists and was not overwritten.");
    }
    return QObject::tr("The file could not be moved into place: %1")
        .arg(QString::fromLocal8Bit(std::strerror(errno)));
#endif
}

SafeWriteResult writeFileAtomically(const QString& targetPath, bool allowOverwrite,
                                    const std::function<QString(QIODevice* device)>& write,
                                    const std::function<QString(const QString& temporaryPath)>& verify)
{
    SafeWriteResult result;
    const QFileInfo target(targetPath);
    const QString folder = target.absolutePath();
    if (!QFileInfo(folder).isDir())
    {
        result.error = QObject::tr("The target folder does not exist.");
        return result;
    }
    if (target.exists() && !allowOverwrite)
    {
        result.error = QObject::tr("The target file already exists and was not overwritten.");
        return result;
    }

    // QTemporaryFile keeps its handle open after close() (it only seeks to the start) until the object is
    // destroyed. Windows cannot move a file with an open handle, so the object lives only while writing; afterwards
    // the temporary file is removed explicitly on every error path.
    QString temporaryPath;
    {
        QTemporaryFile temporary(QDir(folder).filePath(QStringLiteral(".pdf-ninja-XXXXXX.tmp")));
        temporary.setAutoRemove(true);
        if (!temporary.open())
        {
            result.error = QObject::tr("Cannot create a file in the target folder (no write permission?): %1")
                               .arg(temporary.errorString());
            return result;
        }

        const QString writeError = write(&temporary);
        if (!writeError.isEmpty())
        {
            result.error = writeError;
            return result;
        }
        if (temporary.error() != QFileDevice::NoError || !flushToDisk(temporary))
        {
            result.error = QObject::tr("The file could not be written completely (disk space, network?): %1")
                               .arg(temporary.errorString());
            return result;
        }
        result.size = temporary.size();
        temporaryPath = temporary.fileName();
        temporary.setAutoRemove(false);
    } // the handle is closed here

    struct RemoveUnlessKept
    {
        QString path;
        bool keep = false;
        ~RemoveUnlessKept()
        {
            if (!keep)
            {
                QFile::remove(path);
            }
        }
    } cleanup{ temporaryPath };

    if (!flushClosedFileToDisk(temporaryPath))
    {
        result.error = QObject::tr("The file could not be written completely to the drive.");
        return result;
    }

    if (verify)
    {
        const QString verifyError = verify(temporaryPath);
        if (!verifyError.isEmpty())
        {
            result.error = verifyError;
            return result;
        }
    }

#ifndef Q_OS_WIN
    // A temporary file is private (0600); the result gets the usual permissions of a new file (0666 & ~umask).
    // On Windows the file inherits the permissions of the folder.
    const mode_t mask = ::umask(0);
    ::umask(mask);
    ::chmod(QFile::encodeName(temporaryPath).constData(), 0666 & ~mask);
#endif
    const QString moveError = moveIntoPlace(temporaryPath, target.absoluteFilePath(), allowOverwrite);
    if (!moveError.isEmpty())
    {
        result.error = moveError;
        return result;
    }
    cleanup.keep = true;
    result.ok = true;
    return result;
}

} // namespace pdfninja
