#include "CleanerEngine.h"
#include "../core/Sys.h"
#include <shellapi.h>
#include <shlobj.h>

namespace Cleaner {

namespace {
std::wstring LongPath(const std::wstring& p) {
    if (p.rfind(L"\\\\?\\", 0) == 0) return p;
    if (p.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + p.substr(2);
    return L"\\\\?\\" + p;
}

std::wstring Describe(DWORD e) {
    wchar_t* buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, (LPWSTR)&buf, 0, nullptr);
    std::wstring s = buf ? buf : L"";
    LocalFree(buf);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ' || s.back() == L'.')) s.pop_back();
    return s;
}

void Fail(Stats& st, const std::wstring& path, DWORD e) {
    if (e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION || e == ERROR_USER_MAPPED_FILE) ++st.inUse;
    else if (e == ERROR_ACCESS_DENIED) ++st.denied;
    else {
        ++st.otherFailed;
        if (st.errors.size() < 12) st.errors.push_back(path + L": " + Describe(e));
    }
}

struct Walker {
    const std::atomic<bool>& cancel;
    const std::function<void(const Stats&)>& tick;
    Stats st;
    uint64_t lastTick = 0;

    void RemoveFile(const std::wstring& full, uint64_t size) {
        // An exclusive handle proves nobody else has the file open, so its space is freed at once.
        HANDLE h = CreateFileW(full.c_str(), DELETE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            FILE_DISPOSITION_INFO di{ TRUE };
            BOOL ok = SetFileInformationByHandle(h, FileDispositionInfo, &di, sizeof(di));
            DWORD e = ok ? 0 : GetLastError();
            CloseHandle(h);
            if (ok) { ++st.deleted; st.bytes += size; } else Fail(st, full, e);
            return;
        }
        DWORD e = GetLastError();
        if (e != ERROR_SHARING_VIOLATION) { Fail(st, full, e); return; }
        // Open elsewhere: only deletable if that program allowed it (FILE_SHARE_DELETE). Never forced.
        if (DeleteFileW(full.c_str())) { ++st.deleted; ++st.pending; st.pendingBytes += size; }
        else Fail(st, full, GetLastError());
    }

    void Walk(const std::wstring& dir, bool isRoot) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            if (isRoot) { st.rootUnreadable = true; st.rootError = e; }
            else if (e != ERROR_FILE_NOT_FOUND) Fail(st, dir, e);
            return;
        }
        do {
            if (cancel.load()) break;
            const wchar_t* n = fd.cFileName;
            if (n[0] == L'.' && (n[1] == 0 || (n[1] == L'.' && n[2] == 0))) continue;
            std::wstring full = dir + L"\\" + n;
            DWORD a = fd.dwFileAttributes;
            if (a & FILE_ATTRIBUTE_REPARSE_POINT) {
                // Junction / symlink: remove the link itself, never descend into its target.
                BOOL ok = (a & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(full.c_str()) : DeleteFileW(full.c_str());
                if (ok) ++st.deleted; else Fail(st, full, GetLastError());
            } else if (a & FILE_ATTRIBUTE_DIRECTORY) {
                if (a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(full.c_str(), a & ~FILE_ATTRIBUTE_READONLY);
                Walk(full, false);
                if (cancel.load()) break;
                if (RemoveDirectoryW(full.c_str())) ++st.dirsRemoved;
                else {
                    DWORD e = GetLastError();
                    // Not empty = something inside was locked and already counted.
                    if (e != ERROR_DIR_NOT_EMPTY) Fail(st, full, e);
                }
            } else {
                uint64_t size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                if (a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(full.c_str(), a & ~FILE_ATTRIBUTE_READONLY);
                RemoveFile(full, size);
            }
            uint64_t now = GetTickCount64();
            if (tick && now - lastTick > 120) { lastTick = now; tick(st); }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
};
}

bool IsSafeTempRoot(const std::wstring& root) {
    if (root.size() < 8) return false;
    DWORD a = GetFileAttributesW(root.c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY) || (a & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    std::wstring r = root;
    while (!r.empty() && r.back() == L'\\') r.pop_back();
    size_t s = r.find_last_of(L'\\');
    return s != std::wstring::npos && _wcsicmp(r.c_str() + s + 1, L"Temp") == 0;
}

Stats CleanFolderContents(const std::wstring& root, const std::atomic<bool>& cancel, const std::function<void(const Stats&)>& tick) {
    Walker w{ cancel, tick };
    std::wstring r = root;
    while (!r.empty() && r.back() == L'\\') r.pop_back();
    if (!IsSafeTempRoot(r)) { w.st.rootUnreadable = true; w.st.rootError = ERROR_PATH_NOT_FOUND; return w.st; }
    w.Walk(LongPath(r), true);   // the root itself is never removed
    if (tick) tick(w.st);
    return w.st;
}

std::wstring UserTempPath() {
    std::wstring la = Sys::KnownFolder(FOLDERID_LocalAppData);
    return la.empty() ? L"" : la + L"\\Temp";
}

std::wstring WindowsTempPath() {
    std::wstring w = Sys::WindowsDir();
    return w.empty() ? L"" : w + L"\\Temp";
}

BinResult EmptyRecycleBin() {
    BinResult r;
    SHQUERYRBINFO qi{ sizeof(qi) };
    r.queryHr = SHQueryRecycleBinW(nullptr, &qi);
    if (SUCCEEDED(r.queryHr)) {
        r.items = qi.i64NumItems; r.bytes = qi.i64Size;
        if (r.items == 0) { r.wasEmpty = true; return r; }
    } else {
        r.countsKnown = false;   // Windows did not answer: never report "empty"
    }
    r.hr = SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
    if (!r.countsKnown) return r;
    if (FAILED(r.hr)) {
        // Some items may still have gone; report what actually left the bin.
        SHQUERYRBINFO after{ sizeof(after) };
        if (SUCCEEDED(SHQueryRecycleBinW(nullptr, &after)) && after.i64NumItems < r.items) {
            r.items -= after.i64NumItems; r.bytes -= after.i64Size;
        } else { r.items = 0; r.bytes = 0; }
    }
    return r;
}

bool LaunchCleanmgr(DWORD* err) {
    SHELLEXECUTEINFOW sei{ sizeof(sei) };
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"open";
    sei.lpFile = L"cleanmgr.exe";
    sei.nShow = SW_SHOWNORMAL;
    BOOL ok = ShellExecuteExW(&sei);
    if (!ok && err) *err = GetLastError();
    return ok != FALSE;
}

}
