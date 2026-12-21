#include "SelfUpdateEngine.h"
#include "../core/Settings.h"
#include "../core/Sys.h"
#include "../core/Version.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <sstream>
#pragma comment(lib, "winhttp")
#pragma comment(lib, "bcrypt")
#pragma comment(lib, "version")
#pragma comment(lib, "windowsapp")

#define SU_WIDE2(s) L##s
#define SU_WIDE(s) SU_WIDE2(s)

namespace SelfUpdate {

namespace {
constexpr wchar_t kAsset[] = L"LeafCore.exe";
constexpr uint64_t kMaxExe = 256ull << 20, kMaxJson = 8ull << 20;

std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
bool StartsWithI(const std::wstring& s, const std::wstring& p) { return s.size() >= p.size() && _wcsnicmp(s.c_str(), p.c_str(), p.size()) == 0; }
std::wstring UpdateDir() { return Settings::Dir() + L"\\update"; }
std::wstring PreviousExe() { return Settings::Dir() + L"\\previous\\LeafCore.exe"; }

std::wstring TestApi() {   // hooks build only: a local server instead of GitHub
#ifdef WT_TEST_HOOKS
    wchar_t b[512]; DWORD n = GetEnvironmentVariableW(L"LC_TEST_UPDATE_API", b, 512);
    if (n && n < 512) return b;
#endif
    return {};
}

struct Http {
    HINTERNET s = nullptr, c = nullptr, r = nullptr;
    ~Http() { for (HINTERNET h : { r, c, s }) if (h) WinHttpCloseHandle(h); }
};

// GET with the system proxy. WinHTTP validates the certificate and refuses redirects from HTTPS to HTTP.
Result Get(const std::wstring& url, uint64_t maxBytes, const std::atomic<bool>* cancel, const std::function<bool(const char*, DWORD)>& sink) {
    URL_COMPONENTS u{ sizeof(u) };
    u.dwHostNameLength = u.dwUrlPathLength = u.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) return Result::BadData;
    const bool https = u.nScheme == INTERNET_SCHEME_HTTPS;
    if (!https && TestApi().empty()) return Result::BadData;
    std::wstring host(u.lpszHostName, u.dwHostNameLength), path(u.lpszUrlPath, u.dwUrlPathLength + u.dwExtraInfoLength);
    Http h;
    h.s = WinHttpOpen(L"LeafCore/" SU_WIDE(LC_VERSION), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!h.s) return Result::Network;
    WinHttpSetTimeouts(h.s, 15000, 15000, 15000, 30000);
    h.c = WinHttpConnect(h.s, host.c_str(), u.nPort, 0);
    if (h.c) h.r = WinHttpOpenRequest(h.c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0);
    if (!h.r || !WinHttpSendRequest(h.r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(h.r, nullptr)) return Result::Network;
    DWORD code = 0, sz = sizeof(code);
    WinHttpQueryHeaders(h.r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &sz, nullptr);
    if (code == 403 || code == 429) return Result::RateLimit;
    if (code != 200) return Result::Network;
    char buf[32768];
    for (uint64_t total = 0;;) {
        if (cancel && cancel->load()) return Result::Cancelled;
        DWORD got = 0;
        if (!WinHttpReadData(h.r, buf, sizeof(buf), &got)) return Result::Network;
        if (!got) return Result::Ok;
        if ((total += got) > maxBytes) return Result::BadData;
        if (!sink(buf, got)) return Result::Disk;
    }
}

struct Sha {
    BCRYPT_HASH_HANDLE h = nullptr;
    Sha() { BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0); }
    ~Sha() { if (h) BCryptDestroyHash(h); }
    void Add(const void* p, DWORD n) { if (h) BCryptHashData(h, (PUCHAR)p, n, 0); }
    std::wstring Hex() {
        UCHAR d[32]; wchar_t t[3]; std::wstring s;
        if (!h || BCryptFinishHash(h, d, 32, 0) != 0) return {};
        for (UCHAR b : d) { swprintf_s(t, L"%02x", b); s += t; }
        return s;
    }
};

bool FlushFile(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    BOOL ok = FlushFileBuffers(f);
    CloseHandle(f);
    return ok != FALSE;
}

std::wstring SelfPath() {
    std::wstring p(32768, L'\0');
    p.resize(GetModuleFileNameW(nullptr, p.data(), (DWORD)p.size()));
    return p;
}

std::wstring Arg(int argc, wchar_t** argv, const wchar_t* name) {   // --name=value
    size_t n = wcslen(name);
    for (int i = 1; i < argc; ++i) if (wcsncmp(argv[i], name, n) == 0) return argv[i] + n;
    return {};
}

HANDLE Launch(const std::wstring& exe, const std::wstring& args) {
    std::wstring cmd = L"\"" + exe + L"\" " + args, dir = exe.substr(0, exe.find_last_of(L'\\') + 1);
    STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) return nullptr;
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

// SwapExe, asking for administrator rights only if the folder of the app needs them.
Result SwapElevating(const std::wstring& src, const std::wstring& dst, const std::wstring& sha) {
    Result r = SwapExe(src, dst, sha);
    if (r != Result::Denied || Sys::IsElevated()) return r;
    std::wstring self = SelfPath(), args = L"--swap-exe \"--src=" + src + L"\" \"--dst=" + dst + L"\" --sha=" + sha;
    SHELLEXECUTEINFOW ei{ sizeof(ei) };
    ei.fMask = SEE_MASK_NOCLOSEPROCESS;
    ei.lpVerb = L"runas"; ei.lpFile = self.c_str(); ei.lpParameters = args.c_str(); ei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&ei) || !ei.hProcess) return Result::Declined;
    WaitForSingleObject(ei.hProcess, INFINITE);
    DWORD code = (DWORD)Result::Disk;
    GetExitCodeProcess(ei.hProcess, &code);
    CloseHandle(ei.hProcess);
    return (Result)code;
}

int Fail(const std::wstring& dst, Result r) {   // the version that was installed opens again and explains it
    if (HANDLE p = Launch(dst, L"--update-failed=" + std::to_wstring((int)r))) CloseHandle(p);
    return (int)r;
}

// The independent updater: a copy of the exe that was running, in %LOCALAPPDATA%\LeafCore\update.
int Apply(int argc, wchar_t** argv) {
    std::wstring src = Arg(argc, argv, L"--src="), dst = Arg(argc, argv, L"--dst="), sha = Arg(argc, argv, L"--sha="), from = Arg(argc, argv, L"--from=");
    HANDLE app = OpenProcess(SYNCHRONIZE, FALSE, wcstoul(Arg(argc, argv, L"--pid=").c_str(), nullptr, 10));
    if (HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, Arg(argc, argv, L"--ready=").c_str())) { SetEvent(ready); CloseHandle(ready); }   // the app may close now
    if (app) {
        DWORD w = WaitForSingleObject(app, 60000);
        CloseHandle(app);
        if (w != WAIT_OBJECT_0) return (int)Result::Busy;   // still open: nothing was touched, the app tells the user
    }
    HANDLE lock = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 40 && (lock = Lock()) == INVALID_HANDLE_VALUE; ++i) Sleep(250);
    if (lock == INVALID_HANDLE_VALUE) return Fail(dst, Result::Busy);

    // Keep the current version first (through a temporary name, so the copy is never half written).
    std::wstring prev = PreviousExe(), tmp = prev + L".tmp", oldSha = Sha256(dst);
    CreateDirectoryW((Settings::Dir() + L"\\previous").c_str(), nullptr);
    if (oldSha.empty() || !CopyFileW(dst.c_str(), tmp.c_str(), FALSE) || Sha256(tmp) != oldSha || !FlushFile(tmp) ||
        !MoveFileExW(tmp.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return Fail(dst, Result::Disk);
    if (Result r = SwapElevating(src, dst, sha); r != Result::Ok) return Fail(dst, r);

    // The new version must show its first frame; otherwise the previous one returns.
    std::wstring name = L"Local\\LeafCoreUpdated" + std::to_wstring(GetCurrentProcessId());
    HANDLE shown = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
    HANDLE p = Launch(dst, L"--updated-from=" + from + L" --shown=" + name);
    bool ok = false;
    if (p) {
        HANDLE both[2] = { shown, p };
        ok = WaitForMultipleObjects(2, both, FALSE, 45000) == WAIT_OBJECT_0;
        if (!ok) { TerminateProcess(p, 1); WaitForSingleObject(p, 5000); }   // only the process started above
        CloseHandle(p);
    }
    if (shown) CloseHandle(shown);
    if (ok) return 0;
    if (Result r = SwapElevating(prev, dst, oldSha); r != Result::Ok) {
        MessageBoxW(nullptr, (L"Leaf Core: " + prev).c_str(), L"Leaf Core", MB_ICONERROR);   // where the working copy is
        return (int)r;
    }
    return Fail(dst, Result::NotStarted);
}
}

bool Parse(std::wstring s, Version& v) {
    v = {};
    if (!s.empty() && (s[0] == L'v' || s[0] == L'V')) s.erase(0, 1);
    s = s.substr(0, s.find(L'+'));
    size_t dash = s.find(L'-');
    std::wstring core = s.substr(0, dash);
    int used = 0;
    if (swscanf_s(core.c_str(), L"%d.%d.%d%n", &v.n[0], &v.n[1], &v.n[2], &used) != 3 || (size_t)used != core.size() || core.find_first_not_of(L"0123456789.") != std::wstring::npos) return false;
    if (dash == std::wstring::npos) return true;
    std::wistringstream in(s.substr(dash + 1));
    for (std::wstring part; std::getline(in, part, L'.');) {
        if (part.empty()) return false;
        v.pre.push_back(part);
    }
    return !v.pre.empty();
}

int Compare(const Version& a, const Version& b) {
    for (int i = 0; i < 3; ++i) if (a.n[i] != b.n[i]) return a.n[i] < b.n[i] ? -1 : 1;
    if (a.pre.empty() || b.pre.empty()) return (int)a.pre.empty() - (int)b.pre.empty();
    auto num = [](const std::wstring& s) { return s.find_first_not_of(L"0123456789") == std::wstring::npos; };
    for (size_t i = 0; i < std::min(a.pre.size(), b.pre.size()); ++i) {
        const std::wstring &x = a.pre[i], &y = b.pre[i];
        if (x == y) continue;
        if (num(x) && num(y)) { auto p = _wcstoui64(x.c_str(), nullptr, 10), q = _wcstoui64(y.c_str(), nullptr, 10); if (p != q) return p < q ? -1 : 1; continue; }
        if (num(x) != num(y)) return num(x) ? -1 : 1;
        return x < y ? -1 : 1;
    }
    return a.pre.size() == b.pre.size() ? 0 : a.pre.size() < b.pre.size() ? -1 : 1;
}

std::wstring Current() { return SU_WIDE(LC_VERSION); }
std::wstring Repo() { return SU_WIDE(LC_REPO); }
bool IsBeta(const std::wstring& version) { Version v; return Parse(version, v) && !v.pre.empty(); }

bool PickRelease(const std::string& json, const std::wstring& current, Release& out, bool& bad) {
    bad = false;
    Version best;
    if (!Parse(current, best)) { bad = true; return false; }
    const bool betas = !best.pre.empty();
    const std::wstring base = TestApi().empty() ? L"https://github.com/" SU_WIDE(LC_REPO) L"/releases/download/" : L"http://127.0.0.1:";
    bool found = false;
    try {
        using namespace winrt::Windows::Data::Json;
        for (auto const& item : JsonArray::Parse(winrt::to_hstring(json))) {
            JsonObject o = item.GetObject();
            Version v;
            std::wstring tag{ o.GetNamedString(L"tag_name", L"") };
            if (o.GetNamedBoolean(L"draft", false) || !Parse(tag, v) || Compare(v, best) <= 0) continue;
            if (!betas && (o.GetNamedBoolean(L"prerelease", false) || !v.pre.empty())) continue;
            for (auto const& e : o.GetNamedArray(L"assets", JsonArray())) {
                JsonObject a = e.GetObject();
                if (a.GetNamedString(L"name", L"") != kAsset || a.GetNamedString(L"state", L"") != L"uploaded") continue;
                Release r;
                r.version = tag.substr(tag[0] == L'v' || tag[0] == L'V' ? 1 : 0);
                r.url = a.GetNamedString(L"browser_download_url", L"");
                r.size = (uint64_t)a.GetNamedNumber(L"size", 0);
                auto dg = a.GetNamedValue(L"digest", JsonValue::CreateNullValue());   // null in releases older than mid-2025
                std::wstring d = dg.ValueType() == JsonValueType::String ? Lower(std::wstring(dg.GetString())) : L"";
                if (d.rfind(L"sha256:", 0) != 0 || d.size() != 71 || d.find_first_not_of(L"0123456789abcdef", 7) != std::wstring::npos) continue;
                if (!StartsWithI(r.url, base) || !r.size || r.size > kMaxExe) continue;
                r.sha256 = d.substr(7);
                auto body = o.GetNamedValue(L"body", JsonValue::CreateNullValue());
                if (body.ValueType() == JsonValueType::String) r.notes = body.GetString();
                out = std::move(r); best = v; found = true;
            }
        }
    } catch (...) { bad = true; return false; }
    return found;
}

std::wstring PlainNotes(const std::wstring& md, size_t maxLines) {
    std::wistringstream in(md);
    std::wstring out;
    size_t n = 0;
    for (std::wstring l; n < maxLines && std::getline(in, l);) {   // the bullet points are the summary
        size_t i = l.find_first_not_of(L" \t");
        if (i == std::wstring::npos || (l[i] != L'-' && l[i] != L'*') || i + 1 >= l.size() || l[i + 1] != L' ') continue;
        std::wstring t;
        for (size_t k = i + 2; k < l.size(); ++k) {
            if (l[k] == L'\r' || l[k] == L'`' || (l[k] == L'*' && k + 1 < l.size() && l[k + 1] == L'*') || (l[k] == L'*' && l[k - 1] == L'*')) continue;
            if (l[k] == L'[') continue;
            if (l[k] == L']' && k + 1 < l.size() && l[k + 1] == L'(') { size_t e = l.find(L')', k); if (e != std::wstring::npos) { k = e; continue; } }
            t += l[k];
        }
        if (t.empty()) continue;
        out += (out.empty() ? L"" : L"\n") + std::wstring(L"\x2022 ") + t;
        ++n;
    }
    return out;
}

Result Check(Release& out, bool& found) {
    found = false;
    try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}   // already initialised: fine
    std::wstring api = TestApi();
    if (api.empty()) api = L"https://api.github.com/repos/" SU_WIDE(LC_REPO) L"/releases?per_page=20";
    std::string json;
    Result r = Get(api, kMaxJson, nullptr, [&](const char* p, DWORD n) { json.append(p, n); return true; });
    if (r != Result::Ok) return r;
    bool bad = false;
    found = PickRelease(json, Current(), out, bad);
    return bad ? Result::BadData : Result::Ok;
}

Result Download(const Release& rel, const std::function<void(float)>& progress, const std::atomic<bool>& cancel, std::wstring& file) {
    CreateDirectoryW(UpdateDir().c_str(), nullptr);
    file = UpdateDir() + L"\\LeafCore-" + rel.version + L".exe";
    std::wstring part = file + L".part";
    HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return Result::Disk;
    Sha sha;
    uint64_t got = 0;
    Result r = Get(rel.url, rel.size, &cancel, [&](const char* p, DWORD n) {
        DWORD wr = 0;
        if (!WriteFile(f, p, n, &wr, nullptr) || wr != n) return false;
        sha.Add(p, n); got += n;
        progress((float)((double)got / rel.size));
        return true;
    });
    if (r == Result::Ok && !FlushFileBuffers(f)) r = Result::Disk;
    CloseHandle(f);
    if (r == Result::Ok && got != rel.size) r = Result::Network;   // cut short
    if (r == Result::Ok && sha.Hex() != rel.sha256) r = Result::BadHash;
    if (r == Result::Ok && !MoveFileExW(part.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) r = Result::Disk;
    DWORD type = 0;
    if (r == Result::Ok && (!GetBinaryTypeW(file.c_str(), &type) || type != SCS_64BIT_BINARY || FileVersion(file) != rel.version)) { DeleteFileW(file.c_str()); r = Result::BadData; }
    if (r != Result::Ok) DeleteFileW(part.c_str());
    return r;
}

HANDLE Lock() {
    CreateDirectoryW(UpdateDir().c_str(), nullptr);
    return CreateFileW((UpdateDir() + L"\\lock").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
}

Result StartInstall(const std::wstring& file, const std::wstring& sha256, HANDLE& process) {
    std::wstring self = SelfPath(), updater = UpdateDir() + L"\\LeafCoreUpdater.exe";
    if (!CopyFileW(self.c_str(), updater.c_str(), FALSE)) return Result::Disk;
    std::wstring name = L"Local\\LeafCoreUpdater" + std::to_wstring(GetCurrentProcessId());
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
    process = Launch(updater, L"--apply-update --pid=" + std::to_wstring(GetCurrentProcessId()) + L" --ready=" + name + L" --from=" + Current() +
                              L" --sha=" + sha256 + L" \"--src=" + file + L"\" \"--dst=" + self + L"\"");
    // Close only once the updater is really running (an antivirus may block it).
    HANDLE both[2] = { ready, process };
    bool ok = process && ready && WaitForMultipleObjects(2, both, FALSE, 20000) == WAIT_OBJECT_0;
    if (ready) CloseHandle(ready);
    if (!ok && process) { TerminateProcess(process, 1); CloseHandle(process); process = nullptr; }
    return ok ? Result::Ok : Result::NotStarted;
}

std::wstring PreviousVersion() {
    std::wstring v = FileVersion(PreviousExe());
    Version p;
    return Parse(v, p) && v != Current() ? v : L"";
}

Result PreparePrevious(std::wstring& file, std::wstring& sha256) {
    CreateDirectoryW(UpdateDir().c_str(), nullptr);
    file = UpdateDir() + L"\\LeafCore-previous.exe";   // a copy: the updater overwrites `previous`
    if (!CopyFileW(PreviousExe().c_str(), file.c_str(), FALSE)) return Result::Disk;
    sha256 = Sha256(file);
    return sha256.empty() ? Result::Disk : Result::Ok;
}

void CleanUp() {
    HANDLE lock = Lock();
    if (lock == INVALID_HANDLE_VALUE) return;   // an update is running
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((UpdateDir() + L"\\LeafCore*.exe*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do DeleteFileW((UpdateDir() + L"\\" + fd.cFileName).c_str()); while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    CloseHandle(lock);
}

std::wstring Sha256(const std::wstring& file) {
    HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    Sha sha; char buf[65536]; DWORD got = 0; BOOL ok;
    while ((ok = ReadFile(f, buf, sizeof(buf), &got, nullptr)) && got) sha.Add(buf, got);
    CloseHandle(f);
    return ok ? sha.Hex() : L"";
}

std::wstring FileVersion(const std::wstring& file) {
    DWORD n = GetFileVersionInfoSizeW(file.c_str(), nullptr);
    std::vector<BYTE> b(n);
    void* p = nullptr; UINT len = 0;
    if (!n || !GetFileVersionInfoW(file.c_str(), 0, n, b.data()) || !VerQueryValueW(b.data(), L"\\StringFileInfo\\0c0a04b0\\ProductVersion", &p, &len) || !len) return {};
    return (const wchar_t*)p;
}

Result SwapExe(const std::wstring& src, const std::wstring& dst, const std::wstring& sha256) {
    std::wstring tmp = dst + L".new";
    if (!CopyFileW(src.c_str(), tmp.c_str(), FALSE)) {
        DWORD e = GetLastError();
        DeleteFileW(tmp.c_str());
        return e == ERROR_ACCESS_DENIED ? Result::Denied : Result::Disk;
    }
    // Hash the copy that will be installed, in its final folder: nobody can change it in between.
    if (!FlushFile(tmp)) { DeleteFileW(tmp.c_str()); return Result::Disk; }
    if (sha256.empty() || Sha256(tmp) != sha256) { DeleteFileW(tmp.c_str()); return Result::BadHash; }
    for (int i = 0; i < 20; ++i) {   // an antivirus may hold the old file for a moment
        if (MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return Result::Ok;
        Sleep(250);
    }
    DeleteFileW(tmp.c_str());
    return Result::InUse;
}

bool RunHelper(int argc, wchar_t** argv, int& exitCode) {
    if (argc < 2) return false;
    if (wcscmp(argv[1], L"--apply-update") == 0) { exitCode = Apply(argc, argv); return true; }
    if (wcscmp(argv[1], L"--swap-exe") == 0) { exitCode = (int)SwapExe(Arg(argc, argv, L"--src="), Arg(argc, argv, L"--dst="), Arg(argc, argv, L"--sha=")); return true; }
    return false;
}

}
