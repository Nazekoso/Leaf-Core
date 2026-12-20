#include "AppsEngine.h"
#include <shellapi.h>
#include <shlobj.h>
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Management.Deployment.h>
#include <winrt/Windows.Storage.h>
#include <algorithm>
#pragma comment(lib, "windowsapp")

namespace Apps {

namespace {
std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
std::wstring Norm(std::wstring p) {   // lower case, no trailing backslash
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    return Lower(p);
}
std::wstring Env(const wchar_t* name) {
    wchar_t b[MAX_PATH]; DWORD n = GetEnvironmentVariableW(name, b, MAX_PATH);
    return n && n < MAX_PATH ? Norm(b) : L"";
}
bool Exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
int DateOf(const FILETIME& ft) {
    SYSTEMTIME st{}; FILETIME lt{};
    if (!FileTimeToLocalFileTime(&ft, &lt) || !FileTimeToSystemTime(&lt, &st)) return 0;
    return st.wYear * 10000 + st.wMonth * 100 + st.wDay;
}
}

std::vector<InstalledApp> ListStoreApps() {
    std::vector<InstalledApp> out;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {}   // already initialised on this thread: fine
    try {
        using namespace winrt::Windows::Management::Deployment;
        using namespace winrt::Windows::ApplicationModel;
        PackageManager pm;
        for (const Package& p : pm.FindPackagesForUserWithPackageTypes(L"", PackageTypes::Main)) {
            try {
                if (p.IsFramework() || p.IsResourcePackage()) continue;
                InstalledApp a;
                a.store = true;
                a.subkey = p.Id().FullName().c_str();
                try { a.name = p.DisplayName().c_str(); } catch (...) {}
                if (a.name.empty() || a.name.rfind(L"ms-resource:", 0) == 0) continue;   // no readable name: Windows hides these too
                try { a.publisher = p.PublisherDisplayName().c_str(); } catch (...) {}
                auto v = p.Id().Version();
                a.version = std::to_wstring(v.Major) + L"." + std::to_wstring(v.Minor) + L"." + std::to_wstring(v.Build) + L"." + std::to_wstring(v.Revision);
                try { a.location = p.InstalledLocation().Path().c_str(); } catch (...) {}
                try { FILETIME ft = winrt::clock::to_FILETIME(p.InstalledDate()); a.date = DateOf(ft); } catch (...) {}
                try { a.essential = p.SignatureKind() == PackageSignatureKind::System; } catch (...) {}
                bool dup = false;
                for (auto& o : out) if (o.name == a.name && o.version == a.version) { dup = true; break; }
                if (!dup) out.push_back(std::move(a));
            } catch (...) {}   // one unreadable package never hides the others
        }
    } catch (...) {}
    return out;
}

bool FolderSize(const std::wstring& dir, uint64_t& bytes, const std::atomic<bool>* cancel, uint64_t maxFiles) {
    bytes = 0;
    std::wstring root = Norm(dir);
    if (root.size() <= 3 || !Exists(dir)) return false;
    std::wstring users = Env(L"SystemDrive") + L"\\users";
    for (const std::wstring& p : { Env(L"ProgramFiles"), Env(L"ProgramFiles(x86)"), Env(L"ProgramData"), Env(L"USERPROFILE"),
                                   Env(L"LOCALAPPDATA"), Env(L"APPDATA"), users })
        if (!p.empty() && root == p) return false;
    std::wstring win = Env(L"SystemRoot");
    if (!win.empty() && (root == win || root.rfind(win + L"\\", 0) == 0)) return false;

    std::vector<std::wstring> stack{ dir };
    uint64_t files = 0;
    while (!stack.empty()) {
        if (cancel && *cancel) return false;
        std::wstring d = std::move(stack.back()); stack.pop_back();
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileExW((d + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;   // junctions / links: counted where they live
            if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (wcscmp(f.cFileName, L".") && wcscmp(f.cFileName, L"..")) stack.push_back(d + L"\\" + f.cFileName);
            } else {
                bytes += ((uint64_t)f.nFileSizeHigh << 32) | f.nFileSizeLow;
                if (++files >= maxFiles) { FindClose(h); return true; }
            }
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    return true;
}

std::wstring FamilyName(const std::wstring& name) {
    std::wstring s;
    int depth = 0;
    for (wchar_t c : name) {   // drop "(...)" and "[...]" parts
        if (c == L'(' || c == L'[') ++depth;
        else if (c == L')' || c == L']') { if (depth) --depth; }
        else if (!depth) s += c;
    }
    std::wstring out, tok;
    auto flush = [&] {
        if (tok.empty()) return;
        size_t v0 = (tok[0] == L'v' || tok[0] == L'V') ? 1 : 0;   // "26.06", "v8.50", "2026" (not "7-Zip")
        bool ver = v0 < tok.size() && iswdigit(tok[v0]) && tok.find_first_not_of(L"0123456789.", v0) == std::wstring::npos;
        std::wstring l = Lower(tok);
        bool bits = l == L"x64" || l == L"x86" || l == L"64-bit" || l == L"32-bit" || l == L"arm64" || l == L"-";
        if (!ver && !bits) { if (!out.empty()) out += L' '; out += l; }
        tok.clear();
    };
    for (wchar_t c : s) { if (c == L' ' || c == L'\t') flush(); else tok += c; }
    flush();
    return out;
}

const wchar_t* ReviewReason(const InstalledApp& a, const std::vector<InstalledApp>& all) {
    if (a.essential) return nullptr;
    if (!a.store && !a.uninstall.empty()) {
        std::wstring file, args;
        if (Updater::SplitCommand(a.uninstall, file, args) && file.find(L'\\') != std::wstring::npos) {
            wchar_t ex[2048];
            if (ExpandEnvironmentStringsW(file.c_str(), ex, 2048)) file = ex;
            if (!Exists(file)) return L"El desinstalador registrado ya no existe: puede ser una entrada que quedó tras borrar la aplicación.";
        }
    }
    if (!a.location.empty() && !Exists(a.location)) return L"La carpeta de instalación registrada ya no existe.";
    static const wchar_t* const kPromo[] = { L"wildtangent", L"mcafee webadvisor", L"mcafee livesafe", L"mcafee security scan", L"norton security scan",
        L"avast secure browser", L"avg secure browser", L"ccleaner browser", L"ask toolbar", L"yahoo toolbar", L"booking.com" };
    std::wstring ln = Lower(a.name);
    for (auto* p : kPromo) if (ln.find(p) != std::wstring::npos) return L"Software promocional o de prueba que suele venir preinstalado.";
    std::wstring fam = FamilyName(a.name);
    if (fam.size() >= 3)
        for (auto& o : all)
            if (&o != &a && !o.essential && o.version != a.version && FamilyName(o.name) == fam && Lower(o.publisher) == Lower(a.publisher))
                return L"Hay otra versión de esta aplicación instalada.";
    return nullptr;
}

bool OpenWindowsAppsSettings() {
    return (INT_PTR)ShellExecuteW(nullptr, L"open", L"ms-settings:appsfeatures", nullptr, nullptr, SW_SHOWNORMAL) > 32;
}

bool OpenFolder(const std::wstring& dir) {
    if (dir.empty() || !(GetFileAttributesW(dir.c_str()) & FILE_ATTRIBUTE_DIRECTORY) || !Exists(dir)) return false;
    return (INT_PTR)ShellExecuteW(nullptr, L"explore", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
}

}
