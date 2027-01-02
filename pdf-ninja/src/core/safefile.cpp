// PDF Ninja - writing a file next to its target and moving it into place atomically
// SPDX-License-Identifier: MIT
#include "safefile.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QObject>
#include <QRandomGenerator>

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
static bool flushToDisk(QFile& file)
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

QString contentRevision(const QByteArray& bytes)
{
    return QStringLiteral("%1:%2").arg(bytes.size())
        .arg(QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()));
}

QString fileRevision(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return QString();
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray block(1 << 20, Qt::Uninitialized);
    qint64 size = 0;
    for (;;)
    {
        const qint64 count = file.read(block.data(), block.size());
        if (count < 0)
        {
            return QString();
        }
        if (count == 0)
        {
            break;
        }
        hash.addData(QByteArrayView(block.constData(), count));
        size += count;
    }
    return QStringLiteral("%1:%2").arg(size).arg(QString::fromLatin1(hash.result().toHex()));
}

#ifdef Q_OS_WIN
/// The access control list of a file (its DACL): the entries in their order, each with its type, flags, rights and
/// account, and whether the list is protected from inheritance. The descriptor is kept to write the same list to
/// another file.
struct AccessList
{
    bool ok = false;
    bool isProtected = false;
    QList<QByteArray> entries;
    QByteArray descriptor;
};

static AccessList readAccessList(const std::wstring& path)
{
    AccessList list;
    DWORD needed = 0;
    if (GetFileSecurityW(path.c_str(), DACL_SECURITY_INFORMATION, nullptr, 0, &needed) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || needed == 0)
    {
        return list;
    }
    list.descriptor.resize(qsizetype(needed));
    PSECURITY_DESCRIPTOR descriptor = list.descriptor.data();
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    PACL acl = nullptr;
    if (!GetFileSecurityW(path.c_str(), DACL_SECURITY_INFORMATION, descriptor, needed, &needed) ||
        !GetSecurityDescriptorControl(descriptor, &control, &revision) ||
        !GetSecurityDescriptorDacl(descriptor, &present, &acl, &defaulted))
    {
        return list;
    }
    list.isProtected = (control & SE_DACL_PROTECTED) != 0;
    if (!present || !acl)
    {
        // No list at all: everybody has every right. Not the same as an empty list (nobody has any right).
        list.entries << QByteArrayLiteral("no access control list");
        list.ok = true;
        return list;
    }
    for (DWORD index = 0; index < acl->AceCount; ++index)
    {
        void* entry = nullptr;
        if (!GetAce(acl, index, &entry))
        {
            return list;
        }
        list.entries << QByteArray(static_cast<const char*>(entry), static_cast<const ACE_HEADER*>(entry)->AceSize);
    }
    list.ok = true;
    return list;
}

/// False only when the volume of \p path is known to keep no access control lists (FAT, exFAT).
static bool volumeKeepsAccessLists(const std::wstring& path)
{
    wchar_t root[MAX_PATH + 1] = {};
    DWORD flags = 0;
    if (!GetVolumePathNameW(path.c_str(), root, MAX_PATH) ||
        !GetVolumeInformationW(root, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0))
    {
        return true;
    }
    return (flags & FILE_PERSISTENT_ACLS) != 0;
}
#endif

/// Gives the new file \p temporary the access rights of the existing \p target it is about to replace. Returns an
/// empty string when both have the same rights afterwards, otherwise an error message.
static QString carryAccessRights(const QString& target, const QString& temporary)
{
    const QString message = QObject::tr("\"%1\" has access rights of its own, and they could not be given to the new "
                                        "file. It was not replaced, so that its protection is kept. Please save "
                                        "under another name.").arg(QFileInfo(target).fileName());
#ifdef Q_OS_WIN
    const std::wstring targetNative = QDir::toNativeSeparators(target).toStdWString();
    const std::wstring temporaryNative = QDir::toNativeSeparators(temporary).toStdWString();
    if (!volumeKeepsAccessLists(targetNative))
    {
        return QString();
    }
    AccessList wanted = readAccessList(targetNative);
    if (!wanted.ok)
    {
        return message;
    }
    const auto sameAs = [&wanted](const AccessList& other)
    {
        return other.ok && other.isProtected == wanted.isProtected && other.entries == wanted.entries;
    };
    // The usual case: both files have only the rights inherited from their folder.
    if (sameAs(readAccessList(temporaryNative)))
    {
        return QString();
    }
    // The list is written as it is, entries inherited earlier included (a file moved here from another folder keeps
    // the rights of that folder). With the request flag the list stays marked as inherited where it was.
    SetSecurityDescriptorControl(wanted.descriptor.data(), SE_DACL_AUTO_INHERIT_REQ, SE_DACL_AUTO_INHERIT_REQ);
    if (!SetFileSecurityW(temporaryNative.c_str(), DACL_SECURITY_INFORMATION, wanted.descriptor.data()) ||
        !sameAs(readAccessList(temporaryNative)))
    {
        return message;
    }
    return QString();
#else
    struct stat wanted
    {
    };
    struct stat got
    {
    };
    const QByteArray temporaryName = QFile::encodeName(temporary);
    const mode_t bits = S_IRWXU | S_IRWXG | S_IRWXO | S_ISUID | S_ISGID | S_ISVTX;
    if (::stat(QFile::encodeName(target).constData(), &wanted) != 0 ||
        ::chmod(temporaryName.constData(), wanted.st_mode & bits) != 0 ||
        ::stat(temporaryName.constData(), &got) != 0 || (got.st_mode & bits) != (wanted.st_mode & bits))
    {
        return message;
    }
    return QString();
#endif
}

/// Creates the empty temporary file for \p target, before a byte of the document is written. On Windows a file that
/// will replace another one has the access rights of that file from here on (review of 2027-01-02, A3): nobody else can
/// open it while it still has the rights of the folder, because it is created without sharing. On POSIX it is private
/// to the user until it is moved.
static QString createTemporaryFile(const QString& folder, const QString& target, QString* error)
{
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        const QString path = QDir(folder).filePath(
            QStringLiteral(".pdf-ninja-%1.tmp").arg(QRandomGenerator::global()->generate64(), 16, 16, QLatin1Char('0')));
#ifdef Q_OS_WIN
        const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
        const HANDLE handle = CreateFileW(native.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
        {
            const DWORD code = GetLastError();
            if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS)
            {
                continue;
            }
            *error = QObject::tr("Cannot create a file in the target folder (no write permission?): %1")
                         .arg(qt_error_string(int(code)));
            return QString();
        }
        const QString rightsError = target.isEmpty() ? QString() : carryAccessRights(target, path);
        CloseHandle(handle);
        if (!rightsError.isEmpty())
        {
            QFile::remove(path);
            *error = rightsError;
            return QString();
        }
        return path;
#else
        Q_UNUSED(target);
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        {
            return path;
        }
        if (!QFileInfo::exists(path))
        {
            *error = QObject::tr("Cannot create a file in the target folder (no write permission?): %1").arg(file.errorString());
            return QString();
        }
#endif
    }
    *error = QObject::tr("Cannot create a file in the target folder (no write permission?): %1").arg(folder);
    return QString();
}

/// Moves \p from to \p to in one step. \p ready is asked before every attempt; an error message ends the saving.
/// Returns an empty string on success.
static QString moveIntoPlace(const QString& from, const QString& to, bool allowOverwrite, const std::function<QString()>& ready)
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
    // The target can change while waiting, so everything that allows the replacement is looked at again each time
    // (review of 2027-01-02, A1). What remains is the moment between that look and the move: Windows has no
    // "replace only if unchanged".
    constexpr int attempts = 6;
    for (int attempt = 0; attempt < attempts; ++attempt)
    {
        if (const QString refused = ready(); !refused.isEmpty())
        {
            return refused;
        }
        if (MoveFileExW(source.c_str(), target.c_str(), flags))
        {
            return QString();
        }
        error = GetLastError();
        if (error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION && error != ERROR_ACCESS_DENIED)
        {
            break;
        }
        if (attempt + 1 < attempts)
        {
            Sleep(DWORD(50) << attempt); // 50 ms ... 0.8 s, about 1.5 s in total
        }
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
    if (const QString refused = ready(); !refused.isEmpty())
    {
        return refused;
    }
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
                                    const std::function<QString(const QString& temporaryPath)>& verify,
                                    const std::function<QString()>& confirm)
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
#ifndef Q_OS_WIN
    // rename() replaces a file whatever its own permission bits say; a read-only file is kept (on Windows the move
    // itself refuses it).
    if (target.exists() && ::access(QFile::encodeName(target.absoluteFilePath()).constData(), W_OK) != 0)
    {
        result.error = QObject::tr("The target file is locked or read-only (it may be open in another program). "
                                   "It was not changed.");
        return result;
    }
#endif

    const QString replaced = allowOverwrite && target.exists() ? target.absoluteFilePath() : QString();
    const QString temporaryPath = createTemporaryFile(folder, replaced, &result.error);
    if (temporaryPath.isEmpty())
    {
        return result;
    }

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

    {
        QFile temporary(temporaryPath);
        if (!temporary.open(QIODevice::ReadWrite | QIODevice::ExistingOnly))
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
    } // the handle is closed here: Windows cannot move a file with an open handle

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

    const auto ready = [&]() -> QString
    {
        if (confirm)
        {
            if (const QString refused = confirm(); !refused.isEmpty())
            {
                return refused;
            }
        }
        // A file that replaces another one keeps the access rights of that file (review of 2027-01-01, A1-H2), as they
        // are now: they can have changed while the new file was written and checked.
        if (allowOverwrite && QFileInfo::exists(target.absoluteFilePath()))
        {
            return carryAccessRights(target.absoluteFilePath(), temporaryPath);
        }
#ifndef Q_OS_WIN
        // The private temporary file becomes a new file with the usual permissions of one (0666 & ~umask). On Windows
        // it has the permissions of the folder.
        const mode_t mask = ::umask(0);
        ::umask(mask);
        ::chmod(QFile::encodeName(temporaryPath).constData(), 0666 & ~mask);
#endif
        return QString();
    };
    const QString moveError = moveIntoPlace(temporaryPath, target.absoluteFilePath(), allowOverwrite, ready);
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
