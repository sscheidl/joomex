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
    if (MoveFileExW(source.c_str(), target.c_str(), flags))
    {
        return QString();
    }
    const DWORD error = GetLastError();
    if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS)
    {
        return QObject::tr("Die Zieldatei existiert bereits und wurde nicht überschrieben.");
    }
    if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED)
    {
        return QObject::tr("Die Zieldatei ist gesperrt oder schreibgeschützt (sie ist vielleicht in einem anderen "
                           "Programm geöffnet). Sie wurde nicht verändert.");
    }
    return QObject::tr("Die Datei konnte nicht an ihren Platz verschoben werden (Windows-Fehler %1). "
                       "Die Zieldatei wurde nicht verändert.").arg(error);
#else
    const QByteArray source = QFile::encodeName(from);
    const QByteArray target = QFile::encodeName(to);
    if (allowOverwrite)
    {
        if (::rename(source.constData(), target.constData()) == 0)
        {
            return QString();
        }
        return QObject::tr("Die Datei konnte nicht umbenannt werden: %1").arg(QString::fromLocal8Bit(std::strerror(errno)));
    }
    // No overwrite: a hard link fails atomically when the target exists.
    if (::link(source.constData(), target.constData()) == 0)
    {
        ::unlink(source.constData());
        return QString();
    }
    if (errno == EEXIST)
    {
        return QObject::tr("Die Zieldatei existiert bereits und wurde nicht überschrieben.");
    }
    return QObject::tr("Die Datei konnte nicht an ihren Platz gebracht werden: %1")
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
        result.error = QObject::tr("Der Zielordner existiert nicht.");
        return result;
    }
    if (target.exists() && !allowOverwrite)
    {
        result.error = QObject::tr("Die Zieldatei existiert bereits und wurde nicht überschrieben.");
        return result;
    }

    QTemporaryFile temporary(QDir(folder).filePath(QStringLiteral(".pdf-ninja-XXXXXX.tmp")));
    temporary.setAutoRemove(true);
    if (!temporary.open())
    {
        result.error = QObject::tr("Im Zielordner kann keine Datei angelegt werden (keine Schreibrechte?): %1")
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
        result.error = QObject::tr("Die Datei konnte nicht vollständig geschrieben werden (Speicherplatz, Netzwerk?): %1")
                           .arg(temporary.errorString());
        return result;
    }
    result.size = temporary.size();
    const QString temporaryPath = temporary.fileName();
    temporary.close();
    if (!flushClosedFileToDisk(temporaryPath))
    {
        result.error = QObject::tr("Die Datei konnte nicht vollständig auf das Laufwerk geschrieben werden.");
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
    temporary.setAutoRemove(false);
    result.ok = true;
    return result;
}

} // namespace pdfninja
