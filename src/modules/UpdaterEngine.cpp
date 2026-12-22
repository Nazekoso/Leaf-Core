#include "UpdaterEngine.h"
#include "../core/Lang.h"
#include "../core/Sys.h"
#include <shellapi.h>
#include <algorithm>

namespace Updater {

namespace {
int CellWidth(wchar_t c) {
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0xA4CF && c != 0x303F) || (c >= 0xAC00 && c <= 0xD7A3) ||
        (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6))
        return 2;
    if (c >= 0xDC00 && c <= 0xDFFF) return 0;   // low surrogate: counted with its high half
    return 1;
}

std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}

// Characters whose starting cell lies in [c0, c1).
std::wstring Slice(const std::wstring& line, int c0, int c1) {
    std::wstring out;
    int col = 0;
    for (wchar_t ch : line) {
        if (col >= c0 && col < c1) out += ch;
        else if (CellWidth(ch) == 0 && !out.empty() && col - 1 >= c0 && col - 1 < c1) out += ch;
        col += CellWidth(ch);
    }
    return Trim(out);
}

bool IsDashLine(const std::wstring& s) {
    if (s.size() < 10) return false;
    for (wchar_t c : s) if (c != L'-') return false;
    return true;
}

std::wstring LastSegment(const std::wstring& line) {
    // Spinner frames and progress bars are drawn with '\r'; keep what is finally visible.
    size_t p = line.find_last_of(L'\r');
    return p == std::wstring::npos ? line : line.substr(p + 1);
}
}

bool IsValidId(const std::wstring& id) {
    if (id.empty() || id.size() > 128 || id[0] == L'-' || id[0] == L'.') return false;
    for (wchar_t c : id)
        if (!(iswalnum(c) && c < 128) && c != L'.' && c != L'-' && c != L'_' && c != L'+') return false;
    return true;
}

std::vector<Package> ParseUpgradeTable(const std::vector<std::wstring>& raw) {
    std::vector<std::wstring> lines;
    for (auto& l : raw) lines.push_back(LastSegment(l));
    std::vector<Package> out;
    int table = 0;
    for (size_t i = 1; i < lines.size(); ++i) {
        if (!IsDashLine(lines[i])) continue;
        const std::wstring& header = lines[i - 1];
        std::vector<int> starts;
        int col = 0;
        wchar_t prev = L' ';
        for (wchar_t ch : header) {
            if (ch != L' ' && prev == L' ') starts.push_back(col);
            prev = ch;
            col += CellWidth(ch);
        }
        if (starts.size() < 4) continue;   // Name, Id, Version, Available[, Source]
        starts.push_back(1 << 20);
        for (size_t j = i + 1; j < lines.size(); ++j) {
            const std::wstring& row = lines[j];
            if (Trim(row).empty() || IsDashLine(row)) break;
            Package p;
            p.name = Slice(row, starts[0], starts[1]);
            p.id = Slice(row, starts[1], starts[2]);
            p.installed = Slice(row, starts[2], starts[3]);
            p.available = Slice(row, starts[3], starts[4]);
            if (starts.size() > 5) p.source = Slice(row, starts[4], starts[5]);
            if (p.id.empty() || p.available.empty()) break;   // footer such as "N actualizaciones disponibles."
            // A row whose id cell contains spaces means the columns did not line up: unusable.
            p.valid = IsValidId(p.id) && p.id.find(L'\x2026') == std::wstring::npos;
            p.explicitTarget = table > 0;
            out.push_back(std::move(p));
        }
        ++table;
    }
    return out;
}

ScanResult Scan(const std::atomic<bool>* cancel, DWORD timeoutMs) {
    ScanResult r;
    std::vector<std::wstring> lines;
    auto pr = Sys::Run(L"winget.exe", L"upgrade --accept-source-agreements --disable-interactivity",
        [&](const std::wstring& l, bool overwrite) { if (!overwrite) lines.push_back(l); }, cancel, timeoutMs);
    if (!pr.started) {
        r.startError = pr.startError;
        r.wingetMissing = pr.startError == ERROR_FILE_NOT_FOUND || pr.startError == ERROR_PATH_NOT_FOUND;
        return r;
    }
    r.exitCode = pr.exitCode;
    r.cancelled = pr.cancelled; r.timedOut = pr.timedOut;
    if (r.cancelled || r.timedOut) return r;   // partial output: never act on it
    r.packages = ParseUpgradeTable(lines);
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        std::wstring s = Trim(LastSegment(*it));
        if (s.size() > 3) { r.lastLine = s; break; }
    }
    return r;
}

UpgradeResult Upgrade(const Package& p, const std::function<void(const std::wstring&)>& onLine,
                      const std::atomic<bool>* cancel, DWORD timeoutMs) {
    UpgradeResult r;
    if (!p.valid || !IsValidId(p.id)) { r.startError = ERROR_INVALID_PARAMETER; return r; }
    std::wstring args = L"upgrade --id \"" + p.id + L"\" --exact --silent --accept-package-agreements --accept-source-agreements --disable-interactivity";
    if (IsValidId(p.source)) args += L" --source \"" + p.source + L"\"";
    auto pr = Sys::Run(L"winget.exe", args, [&](const std::wstring& l, bool) {
        std::wstring s = Trim(LastSegment(l));
        // Skip spinner frames; keep human-readable status lines.
        if (s.size() > 2) { r.lastLine = s; if (onLine) onLine(s); }
    }, cancel, timeoutMs);
    r.started = pr.started;
    r.cancelled = pr.cancelled; r.timedOut = pr.timedOut;
    r.startError = pr.startError;
    r.exitCode = pr.exitCode;
    return r;
}

std::wstring DescribeExit(DWORD code) {   // text only: in the interface language when it is shown
    wchar_t hex[24]; swprintf_s(hex, L" (0x%08X)", code);
    switch (code) {
    case 0: return T(L"Completado");
    case 0x8A15002B: return std::wstring(T(L"No hay una actualización aplicable")) + hex;
    case 0x8A150011: return std::wstring(T(L"El hash del instalador no coincide")) + hex;
    case 0x8A150014: return std::wstring(T(L"Paquete no encontrado")) + hex;
    case 0x8A150019: return std::wstring(T(L"Requiere permisos de administrador")) + hex;
    case 0x8A150109: return std::wstring(T(L"Se requiere reiniciar para terminar")) + hex;
    case 0x8A150101: return std::wstring(T(L"La aplicación está en uso")) + hex;
    case 0x8A150102: return std::wstring(T(L"Ya hay otra instalación en curso")) + hex;
    }
    wchar_t b[32]; swprintf_s(b, L"0x%08X", code);
    return Lang::Fmt(T(L"Error {0}"), { b });
}

// ---- Installed applications ----

namespace {
const wchar_t kUninstallKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
std::wstring g_testRoot;

std::wstring ReadStr(HKEY k, const wchar_t* name) {
    wchar_t buf[2048]; DWORD type = 0, size = sizeof(buf) - sizeof(wchar_t);
    if (RegQueryValueExW(k, name, nullptr, &type, (BYTE*)buf, &size) != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return L"";
    buf[size / sizeof(wchar_t)] = 0;
    return Trim(buf);
}
DWORD ReadDword(HKEY k, const wchar_t* name) {
    DWORD v = 0, type = 0, size = sizeof(v);
    return RegQueryValueExW(k, name, nullptr, &type, (BYTE*)&v, &size) == ERROR_SUCCESS && type == REG_DWORD ? v : 0;
}
std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
bool StartsWith(const std::wstring& s, const std::wstring& p) { return s.compare(0, p.size(), p) == 0; }
}

std::wstring InstalledApp::Key() const {
    return std::wstring(root == HKEY_CURRENT_USER ? L"arp:user\\" : view == KEY_WOW64_32KEY ? L"arp:x86\\" : L"arp:x64\\") + subkey;
}

bool IsEssential(const std::wstring& name, const std::wstring& publisher) {
    std::wstring n = Lower(name), p = Lower(publisher);
    if (p.find(L"microsoft") == std::wstring::npos) return false;
    for (const wchar_t* e : { L"microsoft edge", L"windows ", L"microsoft update health", L"microsoft .net", L"microsoft visual c++",
                              L"microsoft windows desktop runtime", L"microsoft asp.net core", L"microsoft gameinput", L"update for " })
        if (StartsWith(n, e)) return true;
    return false;
}

void SetTestRoot(const std::wstring& root) { g_testRoot = root; }
bool Testing() { return !g_testRoot.empty(); }

void Slot(const InstalledApp& a, HKEY& root, std::wstring& key, REGSAM& view) {
    root = a.root; key = kUninstallKey; view = a.view;
    if (g_testRoot.empty()) return;
    key = g_testRoot + (root == HKEY_CURRENT_USER ? L"\\HKCU" : view == KEY_WOW64_32KEY ? L"\\HKLM32" : L"\\HKLM64");
    root = HKEY_CURRENT_USER; view = 0;
}

std::vector<InstalledApp> ListInstalled(bool all) {
    std::vector<InstalledApp> out;
    struct Src { HKEY root; REGSAM view; } srcs[] = { { HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY }, { HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY }, { HKEY_CURRENT_USER, 0 } };
    for (auto& src : srcs) {
        HKEY base, root; std::wstring key; REGSAM view = 0;
        InstalledApp at; at.root = src.root; at.view = src.view;
        Slot(at, root, key, view);
        if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ | view, &base) != ERROR_SUCCESS) continue;
        wchar_t sub[256];
        for (DWORD i = 0;; ++i) {
            DWORD len = 256;
            LONG e = RegEnumKeyExW(base, i, sub, &len, nullptr, nullptr, nullptr, nullptr);
            if (e == ERROR_NO_MORE_ITEMS) break;
            if (e != ERROR_SUCCESS) continue;
            HKEY k;
            if (RegOpenKeyExW(base, sub, 0, KEY_READ | view, &k) != ERROR_SUCCESS) continue;
            InstalledApp a;
            a.name = ReadStr(k, L"DisplayName");
            a.publisher = ReadStr(k, L"Publisher");
            a.version = ReadStr(k, L"DisplayVersion");
            a.uninstall = ReadStr(k, L"UninstallString");
            a.location = ReadStr(k, L"InstallLocation");
            while (a.location.size() > 3 && (a.location.back() == L'\\' || a.location.back() == L'"')) a.location.pop_back();
            if (!a.location.empty() && a.location.front() == L'"') a.location.erase(0, 1);
            a.size = (uint64_t)ReadDword(k, L"EstimatedSize") * 1024;   // recorded in KB
            std::wstring d = ReadStr(k, L"InstallDate");
            if (d.size() == 8 && std::all_of(d.begin(), d.end(), iswdigit)) a.date = _wtoi(d.c_str());
            else {   // same fallback as Windows' own list: when the entry was last written
                FILETIME ft{}; SYSTEMTIME st{};
                if (RegQueryInfoKeyW(k, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &ft) == ERROR_SUCCESS &&
                    FileTimeToSystemTime(&ft, &st)) a.date = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
            }
            // Same rules as Windows' own list: hidden components, patches and child entries stay out.
            bool hidden = ReadDword(k, L"SystemComponent") == 1 || !ReadStr(k, L"ParentKeyName").empty() ||
                          ReadStr(k, L"ReleaseType") == L"Update" || ReadStr(k, L"ReleaseType") == L"Hotfix" || ReadStr(k, L"ReleaseType") == L"Security Update";
            RegCloseKey(k);
            if (!all && (a.name.empty() || hidden)) continue;
            a.root = src.root; a.view = src.view; a.subkey = sub;
            a.essential = IsEssential(a.name, a.publisher);
            bool dup = false;
            if (!all) for (auto& o : out) if (o.name == a.name && o.version == a.version) { dup = true; break; }
            if (!dup) out.push_back(std::move(a));
        }
        RegCloseKey(base);
    }
    std::sort(out.begin(), out.end(), [](const InstalledApp& x, const InstalledApp& y) { return _wcsicmp(x.name.c_str(), y.name.c_str()) < 0; });
    return out;
}

bool StillInstalled(const InstalledApp& a) {
    HKEY k, root; std::wstring key; REGSAM view = 0;
    Slot(a, root, key, view);
    if (RegOpenKeyExW(root, (key + L"\\" + a.subkey).c_str(), 0, KEY_READ | view, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k);
    return true;
}

int MatchApp(const Package& p, const std::vector<InstalledApp>& apps) {
    std::wstring n = Trim(p.name);
    bool cut = !n.empty() && n.back() == L'\x2026';
    if (cut) n = Trim(n.substr(0, n.size() - 1));
    if (n.empty()) return -1;
    int best = -1;
    for (size_t i = 0; i < apps.size(); ++i) {
        const std::wstring& a = apps[i].name;
        if (!(cut ? StartsWith(Lower(a), Lower(n)) : _wcsicmp(a.c_str(), n.c_str()) == 0)) continue;
        if (apps[i].version == p.installed) return (int)i;
        if (best < 0) best = (int)i;
    }
    return best;
}

std::wstring UninstallCommand(const InstalledApp& a) {
    std::wstring c = a.uninstall, l = Lower(c);
    size_t m = l.find(L"msiexec");
    if (m != std::wstring::npos) {
        size_t i = l.find(L"/i", m);
        if (i != std::wstring::npos && i + 2 < l.size() && (l[i + 2] == L'{' || l[i + 2] == L' ')) c[i + 1] = L'X';
    }
    return c;
}

bool SplitCommand(const std::wstring& cmd0, std::wstring& file, std::wstring& args) {
    std::wstring cmd = Trim(cmd0);
    file.clear(); args.clear();
    if (cmd.empty()) return false;
    if (cmd[0] == L'"') {
        size_t q = cmd.find(L'"', 1);
        if (q == std::wstring::npos) return false;
        file = cmd.substr(1, q - 1);
        args = Trim(cmd.substr(q + 1));
    } else {
        // Unquoted: the program ends at the first ".exe" followed by a space or the end.
        std::wstring l = Lower(cmd);
        size_t e = l.find(L".exe");
        while (e != std::wstring::npos && e + 4 < l.size() && l[e + 4] != L' ') e = l.find(L".exe", e + 4);
        if (e == std::wstring::npos) {
            size_t sp = cmd.find(L' ');
            file = cmd.substr(0, sp);
            if (sp != std::wstring::npos) args = Trim(cmd.substr(sp + 1));
        } else {
            file = cmd.substr(0, e + 4);
            args = Trim(cmd.substr(e + 4));
        }
    }
    return !file.empty();
}

namespace { std::atomic<bool> g_uninstalling{ false }; }
bool UninstallRunning() { return g_uninstalling; }

UninstallResult Uninstall(const InstalledApp& a) {
    UninstallResult r;
    std::wstring file, args;
    if (a.essential || a.store || !SplitCommand(UninstallCommand(a), file, args)) { r.startError = ERROR_INVALID_PARAMETER; return r; }
    if (g_uninstalling.exchange(true)) { r.startError = ERROR_BUSY; return r; }   // never two uninstallers at once
    struct Release { ~Release() { g_uninstalling = false; } } release;
#ifdef WT_TEST_HOOKS
    // UI tests: walk the whole flow without running any uninstaller.
    wchar_t dry[8];
    if (GetEnvironmentVariableW(L"WT_TEST_UNINSTALL_DRYRUN", dry, 8)) {
        Sleep(1500);
        if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES && file.find(L'\\') != std::wstring::npos) { r.startError = ERROR_FILE_NOT_FOUND; return r; }
        r.started = true; r.exitCode = 1602; return r;
    }
    if (Testing()) { r.startError = ERROR_ACCESS_DENIED; return r; }   // made-up entries may name real uninstallers
#endif
    wchar_t expanded[2048];
    if (ExpandEnvironmentStringsW(file.c_str(), expanded, 2048)) file = expanded;
    SHELLEXECUTEINFOW sei{ sizeof(sei) };
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.lpFile = file.c_str();
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    sei.nShow = SW_SHOWNORMAL;   // the uninstaller shows its own window: never a silent removal
    if (!ShellExecuteExW(&sei)) { r.startError = GetLastError(); return r; }
    r.started = true;
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, INFINITE);
        GetExitCodeProcess(sei.hProcess, &r.exitCode);
        CloseHandle(sei.hProcess);
    }
    // Many uninstallers hand over to a copy of themselves and exit at once: give the real one time
    // to finish before deciding.
    // A non-zero exit (cancelled, failed) ends the wait at once.
    for (int i = 0; r.exitCode == 0 && i < 60 && StillInstalled(a); ++i) Sleep(1000);
    r.removed = !StillInstalled(a);
    return r;
}

}
