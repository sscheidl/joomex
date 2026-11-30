#include "winutil.hpp"

#include <knownfolders.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>
#include <random>

using Microsoft::WRL::ComPtr;

namespace hse {

std::wstring toWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::string toUtf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
    return out;
}

// ---------------------------------------------------------------- files

namespace {

struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE x) : h(x) {}
    ~Handle() { if (h != INVALID_HANDLE_VALUE && h != nullptr) CloseHandle(h); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    bool ok() const { return h != INVALID_HANDLE_VALUE && h != nullptr; }
};

DWORD writeAll(HANDLE h, std::string_view bytes) {
    std::size_t at = 0;
    while (at < bytes.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - at, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(h, bytes.data() + at, chunk, &written, nullptr)) return GetLastError();
        if (written == 0) return ERROR_WRITE_FAULT;
        at += written;
    }
    if (!FlushFileBuffers(h)) return GetLastError();
    return ERROR_SUCCESS;
}

}  // namespace

// ---------------------------------------------------------------- the project boundary

namespace {

// The resolved path of an open handle: normalized long names, as a DOS path ("\\?\D:\…" or
// "\\?\UNC\server\share\…"). Some network redirectors cannot normalize; then the path as opened.
std::optional<std::wstring> finalPathOf(HANDLE h, bool allowOpenedName = true) {
    for (const DWORD flags : {FILE_NAME_NORMALIZED | VOLUME_NAME_DOS, FILE_NAME_OPENED | VOLUME_NAME_DOS}) {
        if (!allowOpenedName && (flags & FILE_NAME_OPENED)) break;
        std::wstring buf(512, L'\0');
        for (int attempt = 0; attempt < 2; ++attempt) {
            const DWORD n = GetFinalPathNameByHandleW(h, buf.data(), static_cast<DWORD>(buf.size()), flags);
            if (n == 0) break;
            if (n < buf.size()) {
                buf.resize(n);
                return buf;
            }
            buf.assign(n + 1, L'\0');
        }
    }
    return std::nullopt;
}

// The state of an open file (see FileState), or nothing if the file system does not tell it.
std::optional<FileState> stateOf(HANDLE h) {
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandle(h, &info) || !GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic))) return std::nullopt;
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return std::nullopt;
    return FileState{{info.dwVolumeSerialNumber, (static_cast<ULONGLONG>(info.nFileIndexHigh) << 32) | info.nFileIndexLow},
                     (static_cast<ULONGLONG>(info.nFileSizeHigh) << 32) | info.nFileSizeLow, basic.LastWriteTime.QuadPart, basic.ChangeTime.QuadPart};
}

}  // namespace

std::optional<std::wstring> resolvedPath(const std::wstring& path) {
    Handle f(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!f.ok()) return std::nullopt;
    return finalPathOf(f.h);
}

bool within(const std::wstring& rootFinal, const std::wstring& final) {
    std::wstring r = rootFinal;
    while (!r.empty() && r.back() == L'\\') r.pop_back();
    if (r.empty() || final.size() <= r.size() + 1 || final[r.size()] != L'\\') return false;
    return CompareStringOrdinal(final.c_str(), static_cast<int>(r.size()), r.c_str(), static_cast<int>(r.size()), TRUE) == CSTR_EQUAL;
}

DWORD checkParentWithin(const std::wstring& path, const std::wstring& rootFinal) {
    if (rootFinal.empty()) return ERROR_PATH_NOT_FOUND;  // the project folder cannot be reached
    const std::wstring parent = parentOf(path);
    const auto final = resolvedPath(parent);
    if (!final) {
        const DWORD e = GetLastError();
        return e == ERROR_SUCCESS ? ERROR_PATH_NOT_FOUND : e;
    }
    // the project folder itself receives files too
    if (CompareStringOrdinal(final->c_str(), -1, rootFinal.c_str(), -1, TRUE) == CSTR_EQUAL) return ERROR_SUCCESS;
    return within(rootFinal, *final) ? ERROR_SUCCESS : ERROR_OUTSIDE_PROJECT;
}

DWORD CheckedFile::open(const std::wstring& path, const std::wstring& rootFinal, bool forDeletion) {
    if (forDeletion && rootFinal.empty()) return ERROR_PATH_NOT_FOUND;
    // Deletion checks the actual directory entry (no link followed) and holds it against writes while it is checked.
    const DWORD access = GENERIC_READ;
    const DWORD share = forDeletion ? FILE_SHARE_READ | FILE_SHARE_DELETE : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    const DWORD flags = forDeletion ? FILE_FLAG_OPEN_REPARSE_POINT : FILE_FLAG_SEQUENTIAL_SCAN;
    h_ = CreateFileW(path.c_str(), access, share, nullptr, OPEN_EXISTING, flags, nullptr);
    if (h_ == INVALID_HANDLE_VALUE) return GetLastError();
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(h_, &info)) return GetLastError();
    if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return ERROR_FILE_NOT_FOUND;
    if (forDeletion && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return ERROR_OUTSIDE_PROJECT;
    if (!rootFinal.empty()) {
        const auto final = finalPathOf(h_, !forDeletion);
        if (!final || !within(rootFinal, *final)) return ERROR_OUTSIDE_PROJECT;
        if (forDeletion) final_ = *final;
    }
    if (forDeletion) {
        const auto state = stateOf(h_);
        if (!state) return ERROR_GEN_FAILURE;
        state_ = *state;
    }
    size_ = (static_cast<ULONGLONG>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    time_ = info.ftLastWriteTime;
    identity_ = {info.dwVolumeSerialNumber, (static_cast<ULONGLONG>(info.nFileIndexHigh) << 32) | info.nFileIndexLow};
    return ERROR_SUCCESS;
}

CheckedFile::~CheckedFile() {
    if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
}

DWORD CheckedFile::recycle(bool* forGood) {
    if (final_.empty()) return ERROR_PATH_NOT_FOUND;
    // The shell works with the path, so the check's handle is closed first (nothing of ours stands in its way);
    // recycleFile checks right before the delete that the name still holds this file, unchanged.
    CloseHandle(h_);
    h_ = INVALID_HANDLE_VALUE;
#ifdef HSE_TEST_HOOKS
    // Test build only: a pause between the check and the move, to replace the file in it.
    wchar_t delay[16]{};
    const DWORD n = GetEnvironmentVariableW(L"HSE_TEST_RECYCLE_DELAY_MS", delay, 16);
    if (n && n < 16) Sleep(static_cast<DWORD>(std::clamp(_wtoi(delay), 0, 15000)));
#endif
    return recycleFile(final_, state_, forGood);
}

// ---------------------------------------------------------------- the Recycle Bin

namespace {

std::wstring dosName(const std::wstring& path) {
    return path.starts_with(L"\\\\?\\UNC\\") ? L"\\\\" + path.substr(8) : path.starts_with(L"\\\\?\\") ? path.substr(4) : path;
}

// The state of the file under `path` now (the name itself, no link followed), or nothing if it cannot be told.
std::optional<FileState> stateAt(const std::wstring& path) {
    Handle f(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    return f.ok() ? stateOf(f.h) : std::nullopt;
}

// Watches the one delete of recycleFile and stops it before it happens when Windows would delete the file for
// good, or when the name holds another file now or the file changed since the check. The sink lives on the stack
// for one PerformOperations call.
class RecycleSink final : public IFileOperationProgressSink {
public:
    FileState expected;
    ULONGLONG capacity = 0;             // of the drive's Recycle Bin
    bool seen = false;                  // the shell came to the delete
    bool permanent = false;             // it would have deleted the file for good
    bool replaced = false;              // another file stands under the name, or it changed
    bool recycled = false;              // the shell reported the item it created in the Recycle Bin
    HRESULT result = E_FAIL;

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == __uuidof(IFileOperationProgressSink)) {
            *ppv = static_cast<IFileOperationProgressSink*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    IFACEMETHODIMP_(ULONG) Release() override { return --refs_; }

    IFACEMETHODIMP PreDeleteItem(DWORD flags, IShellItem* item) override {
        seen = true;
        // the shell clears this flag where it can only delete for good (a drive without a Recycle Bin)
        if (!(flags & TSF_DELETE_RECYCLE_IF_POSSIBLE)) { permanent = true; return HRESULT_FROM_WIN32(ERROR_CANCELLED); }
        LPWSTR name = nullptr;
        std::optional<FileState> now;
        if (item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) {
            now = stateAt(name);
            CoTaskMemFree(name);
        }
        // the same file (volume and file index), with the same size, last write and last change as at the check
        if (!now || !(*now == expected)) { replaced = true; return HRESULT_FROM_WIN32(ERROR_CANCELLED); }
        // but not for a file larger than the Recycle Bin (measured 2026-11-28: the flag stays, the file is deleted)
        if (now->size > capacity) { permanent = true; return HRESULT_FROM_WIN32(ERROR_CANCELLED); }
        return S_OK;
    }
    IFACEMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT hr, IShellItem* inBin) override {
        result = hr;
        recycled = inBin != nullptr;
        return S_OK;
    }
    IFACEMETHODIMP StartOperations() override { return S_OK; }
    IFACEMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
    IFACEMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
    IFACEMETHODIMP ResetTimer() override { return S_OK; }
    IFACEMETHODIMP PauseTimer() override { return S_OK; }
    IFACEMETHODIMP ResumeTimer() override { return S_OK; }

private:
    ULONG refs_ = 1;
};

DWORD win32Of(HRESULT hr) {
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) return HRESULT_CODE(hr);
    return hr == E_ACCESSDENIED ? ERROR_ACCESS_DENIED : ERROR_GEN_FAILURE;
}

}  // namespace

std::optional<ULONGLONG> recycleBinCapacity(const std::wstring& path) {
#ifdef HSE_TEST_HOOKS
    // Test build only: a Recycle Bin of this many bytes, to measure the refusal without changing Windows' settings.
    wchar_t test[32]{};
    if (GetEnvironmentVariableW(L"HSE_TEST_RECYCLE_BIN_BYTES", test, 32) && test[0]) {
        if (std::wstring_view(test) == L"unknown") return std::nullopt;  // a drive whose Recycle Bin cannot be told
        return _wcstoui64(test, nullptr, 10);
    }
#endif
    const std::wstring dos = dosName(path);
    wchar_t mount[MAX_PATH + 1]{}, volume[MAX_PATH + 1]{};
    ULARGE_INTEGER total{};
    if (!GetVolumePathNameW(dos.c_str(), mount, MAX_PATH) || !GetVolumeNameForVolumeMountPointW(mount, volume, MAX_PATH)
        || !GetDiskFreeSpaceExW(mount, nullptr, &total, nullptr))
        return std::nullopt;
    ULONGLONG capacity = total.QuadPart / 20;  // Windows' default: 5 % of the drive
    const std::wstring v = volume;
    const auto open = v.find(L'{'), close = v.find(L'}');
    if (open != std::wstring::npos && close != std::wstring::npos && close > open) {
        // the size set in the Recycle Bin's properties, in MB, per drive and user
        const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\" + v.substr(open, close - open + 1);
        DWORD mb = 0, n = sizeof(mb);
        if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"MaxCapacity", RRF_RT_REG_DWORD, nullptr, &mb, &n) == ERROR_SUCCESS)
            capacity = static_cast<ULONGLONG>(mb) << 20;
    }
    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        // the policy "Maximum allowed Recycle Bin size", in percent of the drive
        DWORD percent = 0, n = sizeof(percent);
        if (RegGetValueW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"RecycleBinSize", RRF_RT_REG_DWORD, nullptr,
                         &percent, &n) == ERROR_SUCCESS)
            capacity = std::min(capacity, total.QuadPart / 100 * percent);
    }
    return capacity;
}

DWORD recycleFile(const std::wstring& path, const FileState& expected, bool* forGood) {
    if (forGood) *forGood = false;
    // A Recycle Bin whose size cannot be told (a network path, a drive Windows does not name) is not trusted: the
    // shell would delete a file too large for it for good without saying so (review of beta.3, Codex: fail closed).
    const auto capacity = recycleBinCapacity(path);
    if (!capacity) return ERROR_NO_RECYCLE_BIN;
    const std::wstring shellPath = dosName(path);  // the shell expects a regular DOS or UNC name
    // a worker thread: its own apartment for the shell's objects, for this call only
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) return win32Of(init);
    struct Uninit {
        bool on;
        ~Uninit() { if (on) CoUninitialize(); }
    } uninit{SUCCEEDED(init)};

    IFileOperation* op = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op));
    if (FAILED(hr)) return win32Of(hr);
    IShellItem* item = nullptr;
    RecycleSink sink;
    sink.expected = expected;
    sink.capacity = *capacity;
    hr = op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NO_UI | FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE);
    if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(shellPath.c_str(), nullptr, IID_PPV_ARGS(&item));
    if (SUCCEEDED(hr)) hr = op->DeleteItem(item, &sink);
    if (SUCCEEDED(hr)) hr = op->PerformOperations();
    BOOL aborted = FALSE;
    if (SUCCEEDED(hr)) op->GetAnyOperationsAborted(&aborted);
    if (item) item->Release();
    op->Release();
    if (sink.replaced) return ERROR_FILE_REPLACED_MEANWHILE;
    if (sink.permanent) return ERROR_NO_RECYCLE_BIN;
    if (FAILED(hr)) return win32Of(hr);
    if (!sink.seen || aborted) return ERROR_CANCELLED;
    if (FAILED(sink.result)) return win32Of(sink.result);
    if (forGood) *forGood = !sink.recycled;  // should Windows still have deleted it for good, it is said
    return ERROR_SUCCESS;
}

ReadResult CheckedFile::readAll(std::size_t maxBytes) {
    ReadResult r;
    if (size_ > maxBytes) { r.error = ERROR_FILE_TOO_LARGE; return r; }
    r.bytes.resize(static_cast<std::size_t>(size_));
    std::size_t at = 0;
    while (at < r.bytes.size()) {
        DWORD got = 0;
        const DWORD want = static_cast<DWORD>(std::min<std::size_t>(r.bytes.size() - at, 1u << 20));
        if (!ReadFile(h_, r.bytes.data() + at, want, &got, nullptr)) { r.error = GetLastError(); r.bytes.clear(); return r; }
        if (got == 0) break;  // the file became shorter while reading
        at += got;
    }
    r.bytes.resize(at);
    return r;
}

ReadResult readFileBytes(const std::wstring& path, std::size_t maxBytes, const std::wstring& rootFinal) {
    if (rootFinal.empty()) return {ERROR_PATH_NOT_FOUND, {}};  // the project folder cannot be reached
    CheckedFile f;
    if (const DWORD e = f.open(path, rootFinal); e != ERROR_SUCCESS) return {e, {}};
    return f.readAll(maxBytes);
}

DWORD createFoldersWithin(const std::wstring& folder, const std::wstring& rootFinal) {
    if (rootFinal.empty()) return ERROR_PATH_NOT_FOUND;  // the project folder cannot be reached
    // the deepest folder that exists must lie inside the project folder (or be it)
    std::wstring existing = folder;
    while (!existing.empty() && !isFolder(existing)) {
        const std::wstring up = parentOf(existing);
        if (up == existing) break;
        existing = up;
    }
    const auto final = resolvedPath(existing);
    if (!final) return ERROR_PATH_NOT_FOUND;
    const bool isRoot = CompareStringOrdinal(final->c_str(), -1, rootFinal.c_str(), -1, TRUE) == CSTR_EQUAL;
    if (!isRoot && !within(rootFinal, *final)) return ERROR_OUTSIDE_PROJECT;
    if (const DWORD e = createFolders(folder); e != ERROR_SUCCESS) return e;
    const auto made = resolvedPath(folder);
    if (!made) return ERROR_PATH_NOT_FOUND;
    const bool madeRoot = CompareStringOrdinal(made->c_str(), -1, rootFinal.c_str(), -1, TRUE) == CSTR_EQUAL;
    return madeRoot || within(rootFinal, *made) ? ERROR_SUCCESS : ERROR_OUTSIDE_PROJECT;
}

namespace {

// A name next to `path` that does not exist yet: "<name>.~hse-<random>.<ext>".
std::wstring sideName(const std::wstring& path, const wchar_t* ext) {
    std::random_device rd;  // one per call: the writers run on several worker threads
    for (;;) {
        wchar_t suffix[40];
        swprintf_s(suffix, L".~hse-%08x.%s", rd(), ext);
        std::wstring candidate = parentOf(path) + L"\\" + lastComponent(path) + suffix;
        if (GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) return candidate;
    }
}

// Writes and flushes a new temporary file next to `path`. A name taken meanwhile is retried with another
// name; an existing file is never opened for writing.
DWORD writeTemp(const std::wstring& path, std::string_view bytes, std::wstring& temp) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        temp = sideName(path, L"tmp");
        Handle f(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!f.ok()) {
            const DWORD e = GetLastError();
            if (e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS) continue;
            temp.clear();
            return e;
        }
        const DWORD e = writeAll(f.h, bytes);
        if (e != ERROR_SUCCESS) {
            CloseHandle(f.h);
            f.h = INVALID_HANDLE_VALUE;
            DeleteFileW(temp.c_str());
            temp.clear();
        }
        return e;
    }
    temp.clear();
    return ERROR_FILE_EXISTS;
}

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

}  // namespace

WriteResult replaceFileAtomic(const std::wstring& path, std::string_view bytes) {
    WriteResult r;
    std::wstring temp;
    if ((r.error = writeTemp(path, bytes, temp)) != ERROR_SUCCESS) return r;
    const std::wstring backup = sideName(path, L"bak");
    if (ReplaceFileW(path.c_str(), temp.c_str(), backup.c_str(), REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_IGNORE_ACL_ERRORS, nullptr, nullptr)) {
        DeleteFileW(backup.c_str());
        return r;
    }
    r.error = GetLastError();
    // ReplaceFileW may stop half way. Look at what is where instead of trusting the error code.
    const bool pathThere = exists(path), backupThere = exists(backup);
    if (!pathThere && backupThere) {
        // The old file was moved to the backup name and the new one did not arrive: put the new content
        // under the name, or else the old one.
        if (exists(temp) && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(backup.c_str());
            r.error = ERROR_SUCCESS;
            return r;
        }
        if (!MoveFileExW(backup.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) r.keptOld = backup;
    } else if (pathThere && backupThere) {
        r.keptOld = backup;  // unexpected: keep the old content where it is
    }
    // Without a backup there is nothing to put back: a missing file stays missing (no save becomes a
    // create). The new content is still in the editor, so the temporary file can go.
    if (exists(temp)) DeleteFileW(temp.c_str());
    return r;
}

WriteResult createFileAtomic(const std::wstring& path, std::string_view bytes) {
    WriteResult r;
    std::wstring temp;
    if ((r.error = writeTemp(path, bytes, temp)) != ERROR_SUCCESS) return r;
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) {
        r.error = GetLastError();
        if (r.error == ERROR_ALREADY_EXISTS) r.error = ERROR_FILE_EXISTS;
        DeleteFileW(temp.c_str());
    }
    return r;
}

DWORD createFolders(const std::wstring& folder) {
    if (folder.empty() || isFolder(folder)) return ERROR_SUCCESS;
    const std::wstring parent = parentOf(folder);
    if (!parent.empty() && parent != folder) {
        const DWORD e = createFolders(parent);
        if (e != ERROR_SUCCESS) return e;
    }
    if (!CreateDirectoryW(folder.c_str(), nullptr)) {
        const DWORD e = GetLastError();
        if (e != ERROR_ALREADY_EXISTS) return e;
    }
    return ERROR_SUCCESS;
}

bool isFolder(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool isFile(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::optional<std::wstring> actualName(const std::wstring& path) {
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileExW(path.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return std::nullopt;
    FindClose(h);
    return std::wstring(fd.cFileName);
}

std::string errorText(DWORD e) {
    switch (e) {
        case ERROR_ACCESS_DENIED:
        case ERROR_UNABLE_TO_REMOVE_REPLACED:
            return "Der Editor darf hier nicht schreiben. Vielleicht ist die Datei schreibgeschützt oder du hast in diesem Ordner keine Schreibrechte.";
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
        case ERROR_USER_MAPPED_FILE:
            return "Die Datei ist gerade in einem anderen Programm geöffnet. Schließe es und versuche es noch einmal.";
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL:
            return "Auf dem Laufwerk ist kein Platz mehr frei.";
        case ERROR_BAD_NETPATH:
        case ERROR_BAD_NET_NAME:
        case ERROR_NETNAME_DELETED:
        case ERROR_UNEXP_NET_ERR:
        case ERROR_NETWORK_UNREACHABLE:
        case ERROR_SEM_TIMEOUT:
        case ERROR_DEV_NOT_EXIST:
            return "Die Verbindung zum Netzlaufwerk ist unterbrochen.";
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            return "Die Datei oder der Ordner wurde nicht gefunden.";
        case ERROR_FILE_EXISTS:
        case ERROR_ALREADY_EXISTS:
            return "Eine Datei mit diesem Namen gibt es schon.";
        case ERROR_FILE_TOO_LARGE:
            return "Die Datei ist zu groß.";
        case ERROR_WRITE_PROTECT:
            return "Das Laufwerk ist schreibgeschützt.";
        case ERROR_FILE_REPLACED_MEANWHILE:
            return "Die Datei wurde inzwischen geändert oder durch eine andere ersetzt. Damit nichts Falsches gelöscht wird, "
                   "bleibt sie liegen. Öffne sie neu und prüfe sie vor dem Löschen.";
        case ERROR_NO_RECYCLE_BIN:
            return "Diese Datei kann nicht in den Papierkorb: Das Laufwerk hat keinen Papierkorb (wie manche Netzlaufwerke) "
                   "oder die Datei ist dafür zu groß. Damit nichts endgültig verloren geht, bleibt sie liegen. Frag deine "
                   "Lehrkraft, wenn sie weg soll.";
        case ERROR_OUTSIDE_PROJECT:
            return "Die Datei liegt nicht wirklich im Projektordner. Sie ist dort nur über eine Verknüpfung zu sehen, "
                   "die auf einen anderen Ordner zeigt. Lege die Datei selbst in den Projektordner.";
        default: {
            char buf[64];
            sprintf_s(buf, "Windows meldet den Fehler %lu.", static_cast<unsigned long>(e));
            return buf;
        }
    }
}

std::wstring parentOf(const std::wstring& path) {
    const auto cut = path.find_last_of(L"\\/");
    if (cut == std::wstring::npos) return {};
    if (cut == 2 && path.size() > 2 && path[1] == L':') return path.substr(0, 3);  // "C:\"
    return path.substr(0, cut);
}

std::wstring lastComponent(const std::wstring& path) {
    std::wstring p = path;
    while (p.size() > 1 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    const auto cut = p.find_last_of(L"\\/");
    return cut == std::wstring::npos ? p : p.substr(cut + 1);
}

std::wstring joinPath(const std::wstring& folder, const Segments& segs) {
    std::wstring out = folder;
    for (const auto& s : segs) {
        if (out.empty() || (out.back() != L'\\' && out.back() != L'/')) out += L'\\';
        out += toWide(s);
    }
    return out;
}

std::optional<Segments> segmentsBelow(const std::wstring& root, const std::wstring& path) {
    std::wstring r = root;
    while (!r.empty() && (r.back() == L'\\' || r.back() == L'/')) r.pop_back();
    if (path.size() <= r.size() + 1) return std::nullopt;
    if (CompareStringOrdinal(path.c_str(), static_cast<int>(r.size()), r.c_str(), static_cast<int>(r.size()), TRUE) != CSTR_EQUAL) return std::nullopt;
    if (path[r.size()] != L'\\' && path[r.size()] != L'/') return std::nullopt;
    Segments segs;
    std::size_t at = r.size() + 1;
    while (at <= path.size()) {
        const std::size_t cut = path.find_first_of(L"\\/", at);
        const std::wstring part = path.substr(at, cut == std::wstring::npos ? std::wstring::npos : cut - at);
        if (part.empty() || part == L"." || part == L"..") return std::nullopt;
        segs.push_back(toUtf8(part));
        if (cut == std::wstring::npos) break;
        at = cut + 1;
    }
    return segs;
}

// ---------------------------------------------------------------- dialogs

namespace {

void startIn(IFileDialog* d, const std::wstring& start) {
    if (start.empty()) return;
    ComPtr<IShellItem> item;
    if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&item)))) d->SetFolder(item.Get());
}

std::optional<std::wstring> resultPath(IFileDialog* d) {
    ComPtr<IShellItem> item;
    if (FAILED(d->GetResult(&item))) return std::nullopt;
    PWSTR p = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) || !p) return std::nullopt;
    std::wstring out(p);
    CoTaskMemFree(p);
    return out;
}

std::optional<std::wstring> openDialog(HWND owner, const std::wstring& start, const wchar_t* title, FILEOPENDIALOGOPTIONS extra,
                                       const COMDLG_FILTERSPEC* filters, UINT filterCount, const std::wstring& fallback = {}) {
    ComPtr<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return std::nullopt;
    FILEOPENDIALOGOPTIONS o = 0;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | extra);
    d->SetTitle(title);
    if (filterCount) d->SetFileTypes(filterCount, filters);
    startIn(d.Get(), fallback);  // replaced by `start` below if that folder exists
    startIn(d.Get(), start);
    if (FAILED(d->Show(owner))) return std::nullopt;
    return resultPath(d.Get());
}

}  // namespace

std::optional<std::wstring> pickFolder(HWND owner, const std::wstring& start) {
    return openDialog(owner, start, L"Projektordner wählen", FOS_PICKFOLDERS, nullptr, 0);
}

std::optional<std::wstring> pickPageFile(HWND owner, const std::wstring& start) {
    static const COMDLG_FILTERSPEC f[] = {{L"Webseiten (*.html, *.htm)", L"*.html;*.htm"}};
    return openDialog(owner, start, L"Seite öffnen", FOS_FILEMUSTEXIST, f, 1);
}

std::optional<std::wstring> pickPictureFile(HWND owner, const std::wstring& start, const std::wstring& fallback) {
    static const COMDLG_FILTERSPEC f[] = {
        {L"Bilder (*.png, *.jpg, *.gif, *.webp, *.svg)", L"*.png;*.jpg;*.jpeg;*.jfif;*.gif;*.webp;*.svg;*.bmp;*.ico;*.avif"},
        {L"Alle Dateien", L"*.*"},
    };
    return openDialog(owner, start, L"Bild einfügen (jpg, png, gif, webp, svg)", FOS_FILEMUSTEXIST, f, 2, fallback);
}

std::optional<std::wstring> pickLinkFile(HWND owner, const std::wstring& start, const std::wstring& fallback) {
    static const COMDLG_FILTERSPEC f[] = {
        {L"Webseiten (*.html, *.htm)", L"*.html;*.htm"},
        {L"Alle Dateien", L"*.*"},
    };
    return openDialog(owner, start, L"Ziel für den Link suchen", FOS_FILEMUSTEXIST, f, 2, fallback);
}

std::optional<std::wstring> pickSaveFile(HWND owner, const std::wstring& start, const std::wstring& name, bool askOverwrite) {
    ComPtr<IFileSaveDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return std::nullopt;
    static const COMDLG_FILTERSPEC f[] = {{L"Webseite (*.html)", L"*.html;*.htm"}};
    FILEOPENDIALOGOPTIONS o = 0;
    d->GetOptions(&o);
    o |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
    if (askOverwrite) o |= FOS_OVERWRITEPROMPT;
    else o &= ~FOS_OVERWRITEPROMPT;
    d->SetOptions(o);
    d->SetTitle(L"Speichern unter");
    d->SetFileTypes(1, f);
    d->SetDefaultExtension(L"html");
    d->SetFileName(name.c_str());
    startIn(d.Get(), start);
    if (FAILED(d->Show(owner))) return std::nullopt;
    return resultPath(d.Get());
}

// ---------------------------------------------------------------- settings

namespace {
constexpr const wchar_t* kKey = L"Software\\HtmlSchoolEditor";
}

std::wstring readSetting(const wchar_t* name) {
    wchar_t buf[2048];
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return {};
    return buf;
}

void writeSetting(const wchar_t* name, const std::wstring& value) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
}

std::optional<std::wstring> profileDataFolder(const wchar_t* sub) {
    PWSTR base = nullptr;
    std::optional<std::wstring> out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &base)) && base) {
        const std::wstring folder = std::wstring(base) + L"\\HtmlSchoolEditor\\" + sub;
        if (createFolders(folder) == ERROR_SUCCESS && isFolder(folder)) out = folder;
    }
    if (base) CoTaskMemFree(base);
    return out;
}

std::wstring localDataFolder(const wchar_t* sub) {
    PWSTR base = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &base)) && base) {
        out = std::wstring(base) + L"\\HtmlSchoolEditor\\" + sub;
        CoTaskMemFree(base);
        if (createFolders(out) == ERROR_SUCCESS) return out;
    } else if (base) {
        CoTaskMemFree(base);
    }
    wchar_t temp[MAX_PATH + 1];
    const DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    out = std::wstring(temp, n) + L"HtmlSchoolEditor\\" + sub;
    createFolders(out);
    return out;
}

}  // namespace hse
