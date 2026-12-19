#include "Sys.h"
#include "Lang.h"
#include <shellapi.h>
#include <shlobj.h>

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

// Separators and units follow the interface language (Spanish 1.234 / 1,5 GB, English 1,234 / 1.5 GB,
// French 1 234 / 1,5 Go, German 1.234 / 1,5 GB).
std::wstring FormatCount(uint64_t n) {
    Lang::Id l = Lang::Current();
    wchar_t sep = l == Lang::En ? L',' : l == Lang::Fr ? L'\x202F' : L'.';
    std::wstring s = std::to_wstring(n), out;
    int c = 0;
    for (auto it = s.rbegin(); it != s.rend(); ++it) {
        if (c && c % 3 == 0) out.insert(out.begin(), sep);
        out.insert(out.begin(), *it);
        ++c;
    }
    return out;
}

std::wstring FormatBytes(uint64_t b) {
    Lang::Id l = Lang::Current();
    static const wchar_t* units[2][5] = { { L"B", L"KB", L"MB", L"GB", L"TB" }, { L"o", L"Ko", L"Mo", L"Go", L"To" } };
    const wchar_t* const* u8 = units[l == Lang::Fr ? 1 : 0];
    double v = (double)b;
    int u = 0;
    while (v >= 1024.0 && u < 4) { v /= 1024.0; ++u; }
    wchar_t buf[32];
    if (u == 0) swprintf_s(buf, L"%llu %s", (unsigned long long)b, u8[0]);
    else swprintf_s(buf, v < 10 ? L"%.2f %s" : (v < 100 ? L"%.1f %s" : L"%.0f %s"), v, u8[u]);
    if (l != Lang::En) for (wchar_t* p = buf; *p; ++p) if (*p == L'.') *p = L',';   // decimal comma
    return buf;
}

namespace Sys {

DWORD WindowsBuild() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    static DWORD build = [] {
        OSVERSIONINFOW vi{ sizeof(vi) };
        auto fn = (RtlGetVersionFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
        if (fn && fn(&vi) == 0) return vi.dwBuildNumber;
        return 0ul;
    }();
    return build;
}

bool IsElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION e{};
    DWORD sz = 0;
    bool r = GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &sz) && e.TokenIsElevated;
    CloseHandle(tok);
    return r;
}

bool RelaunchElevated(const std::wstring& args) {
    wchar_t path[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!n || n >= ARRAYSIZE(path)) return false;
    SHELLEXECUTEINFOW sei{ sizeof(sei) };
    sei.lpVerb = L"runas";
    sei.lpFile = path;
    sei.lpParameters = args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

std::wstring KnownFolder(const GUID& id) {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r;
}

std::wstring WindowsDir() {
    wchar_t buf[MAX_PATH];
    UINT n = GetWindowsDirectoryW(buf, MAX_PATH);
    return (n && n < MAX_PATH) ? std::wstring(buf, n) : L"";
}

float ParsePercent(const std::wstring& line) {
    size_t p = line.rfind(L'%');
    if (p == std::wstring::npos || p == 0) return -1;
    size_t b = p;
    while (b > 0 && (iswdigit(line[b - 1]) || line[b - 1] == L'.' || line[b - 1] == L',')) --b;
    if (b == p) return -1;
    std::wstring num = line.substr(b, p - b);
    for (auto& ch : num) if (ch == L',') ch = L'.';
    float v = (float)_wtof(num.c_str());
    return (v >= 0 && v <= 100) ? v : -1;
}

namespace {
enum class Enc { Unknown, Utf16, Bytes };

std::wstring DecodeBytes(const std::string& s) {
    if (s.empty()) return {};
    // Valid UTF-8 (winget) first, otherwise the console OEM code page (DISM, older tools).
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    UINT cp = n > 0 ? CP_UTF8 : CP_OEMCP;
    n = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
}

ProcResult Run(const std::wstring& exe, const std::wstring& args,
               const std::function<void(const std::wstring&, bool)>& onLine,
               const std::atomic<bool>* cancel, DWORD timeoutMs) {
    ProcResult res;
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 1 << 16)) { res.startError = GetLastError(); return res; }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    // Started suspended so it is inside the job before it can spawn anything.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi);
    if (!ok) res.startError = GetLastError();
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) { CloseHandle(rd); if (job) CloseHandle(job); return res; }
    if (job && !AssignProcessToJobObject(job, pi.hProcess)) { CloseHandle(job); job = nullptr; }
    ResumeThread(pi.hThread);
    res.started = true;
    CloseHandle(pi.hThread);
    const uint64_t t0 = GetTickCount64();
    auto kill = [&] {
        if (job) TerminateJobObject(job, 1);
        TerminateProcess(pi.hProcess, 1);
    };

    Enc enc = Enc::Unknown;
    std::string raw;          // undecoded bytes
    auto flush = [&](bool final) {
        if (enc == Enc::Unknown) {
            if (raw.size() < 2 && !final) return;
            size_t zeros = 0, n = std::min<size_t>(raw.size(), 200);
            for (size_t i = 1; i < n; i += 2) if (raw[i] == 0) ++zeros;
            enc = (n >= 2 && zeros * 4 >= n / 2 * 3) ? Enc::Utf16 : Enc::Bytes;   // >=75% zero high bytes
        }
        if (enc == Enc::Utf16) {
            size_t i = 0, start = 0;
            if (raw.size() >= 2 && (uint8_t)raw[0] == 0xFF && (uint8_t)raw[1] == 0xFE) start = i = 2;
            for (; i + 1 < raw.size(); i += 2) {
                wchar_t c = (wchar_t)((uint8_t)raw[i] | ((uint8_t)raw[i + 1] << 8));
                if (c == L'\r' || c == L'\n') {
                    std::wstring line((const wchar_t*)(raw.data() + start), (i - start) / 2);
                    bool overwrite = c == L'\r' && !(i + 3 < raw.size() && raw[i + 2] == '\n' && raw[i + 3] == 0);
                    if (!line.empty()) onLine(line, overwrite);
                    start = i + 2;
                }
            }
            if (final && start + 1 < raw.size()) onLine(std::wstring((const wchar_t*)(raw.data() + start), (raw.size() - start) / 2), false);
            raw.erase(0, final ? raw.size() : start);
        } else {
            size_t start = 0;
            for (size_t i = 0; i < raw.size(); ++i) {
                char c = raw[i];
                if (c == '\r' || c == '\n') {
                    bool overwrite = c == '\r' && !(i + 1 < raw.size() && raw[i + 1] == '\n');
                    if (c == '\r' && i + 1 == raw.size() && !final) break;   // wait to see if "\n" follows
                    std::wstring line = DecodeBytes(raw.substr(start, i - start));
                    if (!line.empty()) onLine(line, overwrite);
                    start = i + 1;
                }
            }
            if (final && start < raw.size()) onLine(DecodeBytes(raw.substr(start)), false), start = raw.size();
            raw.erase(0, start);
        }
    };

    char buf[8192];
    for (;;) {
        // Checked before reading so a process that floods its output can still be stopped.
        if (!res.cancelled && !res.timedOut) {
            if (cancel && cancel->load()) { res.cancelled = true; kill(); }
            else if (timeoutMs && GetTickCount64() - t0 > timeoutMs) { res.timedOut = true; kill(); }
        }
        DWORD avail = 0;
        bool pipeOk = PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) != FALSE;
        if (pipeOk && avail) {
            DWORD got = 0;
            if (ReadFile(rd, buf, std::min<DWORD>(avail, sizeof(buf)), &got, nullptr) && got) { raw.append(buf, got); flush(false); }
            continue;
        }
        if (!pipeOk || WaitForSingleObject(pi.hProcess, 40) == WAIT_OBJECT_0) {
            // Drain whatever is left after exit.
            DWORD got = 0;
            while (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail && ReadFile(rd, buf, std::min<DWORD>(avail, sizeof(buf)), &got, nullptr) && got)
                raw.append(buf, got);
            if (pipeOk || WaitForSingleObject(pi.hProcess, INFINITE) == WAIT_OBJECT_0) break;
        }
    }
    flush(true);
    GetExitCodeProcess(pi.hProcess, &res.exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    if (job) CloseHandle(job);
    return res;
}

}
