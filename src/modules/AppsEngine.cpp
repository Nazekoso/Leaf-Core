#include "AppsEngine.h"
#include "CopyEngine.h"
#include "StartupEngine.h"
#include "../core/Settings.h"
#include "../core/Sys.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <msi.h>
#include <restartmanager.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Management.Deployment.h>
#include <winrt/Windows.Storage.h>
#include <algorithm>
#pragma comment(lib, "windowsapp")
#pragma comment(lib, "msi")
#pragma comment(lib, "rstrtmgr")
#pragma comment(lib, "shlwapi")

namespace Apps {

namespace {
std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
std::wstring Norm(std::wstring p) {   // lower case, no trailing backslash
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    return Lower(p);
}
std::wstring Env(const wchar_t* name) {
    wchar_t b[MAX_PATH], l[MAX_PATH]; DWORD n = GetEnvironmentVariableW(name, b, MAX_PATH);
    if (!n || n >= MAX_PATH) return L"";
    n = GetLongPathNameW(b, l, MAX_PATH);   // TEMP comes as C:\Users\LONGNA~1\... for long user names
    return Norm(n && n < MAX_PATH ? l : b);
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

// ---- "Para revisar": the reason, what can be done about it, and taking out a dead entry ----
namespace {
using Startup::Presence;

const wchar_t kReviewed[] = L"appsReviewed", kCopies[] = L"aplicaciones", kExt[] = L".lcapp";

bool Has(const std::wstring& lower, std::initializer_list<const wchar_t*> any) {
    for (auto* k : any) if (lower.find(k) != std::wstring::npos) return true;
    return false;
}
bool Shared(const InstalledApp& a) { return a.root == HKEY_LOCAL_MACHINE; }   // installed for everybody
bool Under(const std::wstring& child, const std::wstring& parent) {           // both from Norm(); also when they are the same
    return !parent.empty() && child.compare(0, parent.size(), parent) == 0 && (child.size() == parent.size() || parent.back() == L'\\' || child[parent.size()] == L'\\');
}

// i18n-table
const wchar_t* WhyText(Why w) {
    switch (w) {
    case Why::NoUninstaller: return L"El desinstalador registrado ya no existe: puede ser una entrada que quedó tras borrar la aplicación.";
    case Why::NoFolder: return L"La carpeta de instalación registrada ya no existe.";
    case Why::Unknown: return L"No se puede comprobar si su desinstalador funciona.";
    case Why::Promo: return L"Software promocional o de prueba que suele venir preinstalado.";
    case Why::OtherVersion: return L"Hay otra versión de esta aplicación instalada.";
    default: return nullptr;
    }
}
// end-table

struct Value { std::wstring name; DWORD type; std::vector<BYTE> data; };
struct Node { std::wstring path; std::vector<Value> values; };   // path: below the entry, "" for the entry itself
using Tree = std::vector<Node>;                                  // parents before their children

DWORD ReadTree(HKEY parent, REGSAM view, const std::wstring& key, const std::wstring& path, Tree& out, int depth = 0) {
    HKEY k;
    if (depth > 16) return ERROR_NOT_SUPPORTED;
    if (LONG r = RegOpenKeyExW(parent, (path.empty() ? key : key + L"\\" + path).c_str(), REG_OPTION_OPEN_LINK, KEY_READ | view, &k)) return (DWORD)r;
    struct Close { HKEY k; ~Close() { RegCloseKey(k); } } close{ k };
    DWORD subs = 0, vals = 0, maxName = 0, maxData = 0;
    if (LONG r = RegQueryInfoKeyW(k, nullptr, nullptr, nullptr, &subs, nullptr, nullptr, &vals, &maxName, &maxData, nullptr, nullptr)) return (DWORD)r;
    Node n; n.path = path;
    std::wstring name(maxName + 2, 0);
    for (DWORD i = 0; i < vals; ++i) {
        Value v; DWORD nl = (DWORD)name.size(), size = maxData;
        v.data.resize(maxData + 2);
        if (LONG r = RegEnumValueW(k, i, name.data(), &nl, nullptr, &v.type, v.data.data(), &size)) return (DWORD)r;   // it is changing right now
        if (v.type == REG_LINK) return ERROR_NOT_SUPPORTED;
        v.name.assign(name.data(), nl); v.data.resize(size);
        n.values.push_back(std::move(v));
    }
    out.push_back(std::move(n));
    for (DWORD i = 0; i < subs; ++i) {
        wchar_t b[256]; DWORD len = 256;
        if (LONG r = RegEnumKeyExW(k, i, b, &len, nullptr, nullptr, nullptr, nullptr)) return (DWORD)r;
        if (DWORD r = ReadTree(parent, view, key, path.empty() ? b : path + L"\\" + b, out, depth + 1)) return r;
    }
    return 0;
}
DWORD ReadEntry(const InstalledApp& a, Tree& t) {
    HKEY root; std::wstring key; REGSAM view = 0;
    Updater::Slot(a, root, key, view);
    t.clear();
    if (!root || a.subkey.empty() || a.subkey.find(L'\\') != std::wstring::npos) return ERROR_INVALID_NAME;
    return ReadTree(root, view, key + L"\\" + a.subkey, L"", t);
}

std::string Serialize(const InstalledApp& a, const Tree& t) {
    using Copies::Hex;
    std::string s = "leafcore-app=1\nhive=" + std::string(a.root == HKEY_CURRENT_USER ? "user" : a.view == KEY_WOW64_32KEY ? "machine32" : "machine64")
        + "\nsubkey=" + Hex(a.subkey) + "\nkeys=" + std::to_string(t.size()) + "\n";
    for (size_t i = 0; i < t.size(); ++i) {
        const std::string k = "k" + std::to_string(i);
        s += k + "=" + Hex(t[i].path) + "\n" + k + ".n=" + std::to_string(t[i].values.size()) + "\n";
        for (size_t j = 0; j < t[i].values.size(); ++j) {
            auto& v = t[i].values[j];
            s += k + "." + std::to_string(j) + "=" + std::to_string(v.type) + ":" + Hex(v.name) + ":" + Hex(v.data.data(), v.data.size()) + "\n";
        }
    }
    return s;
}

bool Parse(const std::string& text, InstalledApp& a, Tree& t, std::wstring& when) {
    using Copies::Unhex; using Copies::Wide;
    Copies::Fields kv; std::vector<BYTE> b;
    if (!Copies::ReadFields(text, kv) || kv["leafcore-app"] != "1" || kv["end"] != "1" || !Unhex(kv["when"], b)) return false;
    when = Wide(b);
    const std::string h = kv["hive"];
    if (h != "user" && h != "machine32" && h != "machine64") return false;
    a.root = h == "user" ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
    a.view = h == "machine32" ? KEY_WOW64_32KEY : h == "machine64" ? KEY_WOW64_64KEY : 0;
    if (!Unhex(kv["subkey"], b)) return false;
    a.subkey = Wide(b);
    if (a.subkey.empty() || a.subkey.find_first_of(std::wstring(L"\\\0", 2)) != std::wstring::npos) return false;
    const size_t n = strtoul(kv["keys"].c_str(), nullptr, 10);
    for (size_t i = 0; i < n; ++i) {
        const std::string k = "k" + std::to_string(i);
        if (!kv.count(k) || !kv.count(k + ".n") || !Unhex(kv[k], b)) return false;
        Node node; node.path = Wide(b);
        if (node.path.empty() != (i == 0) || node.path.find(L'\0') != std::wstring::npos || (i && node.path[0] == L'\\')) return false;
        const size_t m = strtoul(kv[k + ".n"].c_str(), nullptr, 10);
        for (size_t j = 0; j < m; ++j) {
            const std::string& v = kv[k + "." + std::to_string(j)];
            const size_t p = v.find(':'), q = p == std::string::npos ? p : v.find(':', p + 1);
            Value val; val.type = strtoul(v.c_str(), nullptr, 10);
            if (q == std::string::npos || val.type == REG_LINK || !Unhex(v.substr(p + 1, q - p - 1), b)) return false;
            val.name = Wide(b);
            if (!Unhex(v.substr(q + 1), val.data)) return false;
            node.values.push_back(std::move(val));
        }
        t.push_back(std::move(node));
    }
    if (t.empty()) return false;
    auto str = [&](const wchar_t* name) {
        for (auto& v : t[0].values) if (_wcsicmp(v.name.c_str(), name) == 0 && (v.type == REG_SZ || v.type == REG_EXPAND_SZ)) { std::wstring w = Wide(v.data); return w.substr(0, wcsnlen(w.c_str(), w.size())); }
        return std::wstring();
    };
    a.name = str(L"DisplayName"); a.publisher = str(L"Publisher"); a.version = str(L"DisplayVersion"); a.uninstall = str(L"UninstallString"); a.location = str(L"InstallLocation");
    return true;
}

DWORD LoadCopy(const std::wstring& file, InstalledApp& a, Tree& t, std::wstring& when) {
    std::string text; bool trusted = false;
    if (DWORD r = Copies::Load(file, text, trusted)) return r;
    if (!Parse(text, a, t, when)) return ERROR_FILE_CORRUPT;
    return Shared(a) && Sys::IsElevated() && !trusted ? ERROR_INVALID_OWNER : 0;
}

std::wstring StringOf(const InstalledApp& a, const wchar_t* value) {
    HKEY root; std::wstring key; REGSAM view = 0;
    Updater::Slot(a, root, key, view);
    wchar_t b[2048]; DWORD n = sizeof(b);
    if (!root || a.subkey.empty()) return L"";
    const DWORD v = view == KEY_WOW64_32KEY ? RRF_SUBKEY_WOW6432KEY : view == KEY_WOW64_64KEY ? RRF_SUBKEY_WOW6464KEY : 0;
    return RegGetValueW(root, (key + L"\\" + a.subkey).c_str(), value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND | v, nullptr, b, &n) == ERROR_SUCCESS ? b : L"";
}

// The product code of a Windows Installer entry, or "".
std::wstring ProductCode(const InstalledApp& a) {
    GUID g;
    return a.subkey.size() == 38 && SUCCEEDED(CLSIDFromString(a.subkey.c_str(), &g)) ? a.subkey : L"";
}
bool UsesMsi(const std::wstring& cmd) { return Lower(cmd).find(L"msiexec") != std::wstring::npos; }

// An uninstaller of this same app, other than the registered one, that is certain to be there.
std::wstring OtherUninstaller(const InstalledApp& a, const std::vector<InstalledApp>& all) {
    if (std::wstring c = ProductCode(a); !c.empty() && MsiQueryProductStateW(c.c_str()) == INSTALLSTATE_DEFAULT) return L"MsiExec.exe /X" + c;
    std::wstring quiet = StringOf(a, L"QuietUninstallString");
    if (!quiet.empty() && !UsesMsi(quiet) && Startup::Locate(quiet, Shared(a)).state == Presence::Present) return quiet;
    if (a.location.empty() || ProtectedFolder(a.location)) return L"";
    const std::wstring dir = Norm(a.location);
    for (auto& o : all) if (o.Key() != a.Key() && !o.location.empty() && Norm(o.location) == dir) return L"";   // whose would it be?
    if (Startup::Probe(a.location + L"\\unins000.exe") == Presence::Present && Startup::Probe(a.location + L"\\unins000.dat") == Presence::Present)
        return L"\"" + a.location + L"\\unins000.exe\"";
    return L"";
}

int CompareVersions(const std::wstring& a, const std::wstring& b) {
    size_t i = 0, k = 0;
    while (i < a.size() || k < b.size()) {
        unsigned long long x = 0, y = 0;
        while (i < a.size() && !iswdigit(a[i])) ++i;
        while (i < a.size() && iswdigit(a[i])) x = x * 10 + (a[i++] - L'0');
        while (k < b.size() && !iswdigit(b[k])) ++k;
        while (k < b.size() && iswdigit(b[k])) y = y * 10 + (b[k++] - L'0');
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

int Bits(const std::wstring& name) {   // as its name says: 64, 32 or 0
    std::wstring l = Lower(name);
    return Has(l, { L"x64", L"64-bit", L"64 bit", L"arm64" }) ? 64 : Has(l, { L"x86", L"32-bit", L"32 bit" }) ? 32 : 0;
}
bool SameApp(const InstalledApp& a, const InstalledApp& o) {
    // A Store package next to a desktop program is a part of it (WinRAR's context menu) or another edition, not an old version.
    if (o.essential || o.store || a.store || o.version == a.version) return false;
    if (Bits(a.name) && Bits(o.name) && Bits(a.name) != Bits(o.name)) return false;   // 32 and 64 bits are meant to live together
    std::wstring fam = FamilyName(a.name);
    return fam.size() >= 3 && FamilyName(o.name) == fam && Lower(o.publisher) == Lower(a.publisher);
}

std::wstring Seen(const InstalledApp& a, const Review& r) {   // the warning the user saw: anything new brings it back
    std::wstring s = a.Key() + L"\n" + a.version + L"\n" + a.uninstall + L"\n" + std::to_wstring((int)r.why);
    for (auto& o : r.versions) s += L"\n" + o.Key() + L"\n" + o.version;
    return s;
}
}

// i18n-table
const wchar_t* Help(Why w, const Review& r) {
    switch (w) {
    case Why::NoUninstaller:
        if (r.driver) return L"Parece un controlador, así que Leaf Core no quita su entrada. Reinstálalo desde la página del fabricante o quítalo desde el Administrador de dispositivos.";
        if (!r.other.empty()) return L"Leaf Core ha encontrado otro desinstalador de esta misma aplicación que sí funciona. Úsalo para quitarla del todo.";
        return L"No hay nada que ejecutar para desinstalarla. Puedes quitarla de la lista: solo se borra su entrada en Windows, y Leaf Core guarda antes una copia para restaurarla.";
    case Why::NoFolder: return r.removable ? L"Tampoco tiene un desinstalador registrado, así que solo queda la entrada. Puedes quitarla de la lista: Leaf Core guarda antes una copia para restaurarla."
                                           : L"Su desinstalador sigue disponible: úsalo para terminar de quitarla. Si la moviste de sitio y funciona, márcala como revisada.";
    case Why::Unknown: return L"Está en una unidad de red, extraíble o desconectada, Windows impide leerlo o no se pudo abrir. Conecta la unidad y pulsa Comprobar de nuevo, o prueba a desinstalarla. Leaf Core no la quita de la lista porque puede seguir funcionando.";
    case Why::Promo: return L"No es peligrosa. Si no la usas, desinstálala con su propio desinstalador. Si te sirve, márcala como revisada y dejará de avisar.";
    case Why::OtherVersion:
        if (r.leftover) return L"Comparten carpeta y desinstalador, y esta es la entrada antigua: la aplicación se actualizó encima. Quita solo esta entrada de la lista; la versión nueva sigue instalada.";
        if (r.shared) return L"Atención: comparten carpeta o desinstalador, así que desinstalar una quitará también la otra. Si la aplicación te funciona, márcala como revisada.";
        return L"Elige cuál desinstalar con su propio desinstalador. Si necesitas las dos, márcala como revisada.";
    default: return nullptr;
    }
}
// end-table

int Options(const InstalledApp& a, const Review& r) {
    if (r.why == Why::None) return 0;
    int o = MarkReviewed;
    if (r.removable) o |= TakeOut;
    if (!r.other.empty()) o |= UseOther;
    if (r.why != Why::NoUninstaller && !r.removable && !a.uninstall.empty()) o |= RunUninstaller;
    if (r.why == Why::Unknown) o |= CheckAgain;
    if (r.driver && r.why == Why::NoUninstaller) o |= DeviceManager;
    return o;
}

Review Inspect(const InstalledApp& a, const std::vector<InstalledApp>& all, bool failed) {
    Review r;
    if (a.essential || a.store) return r;
    const std::wstring ln = Lower(a.name), text = ln + L"\n" + Lower(a.publisher) + L"\n" + Lower(a.uninstall);
    r.security = Copies::Security(text);
    r.driver = Has(ln, { L"driver", L"controlador", L"chipset", L"treiber", L"pilote" }) || Has(text, { L"dpinst", L"pnputil", L"\nrealtek", L"\nsynaptics", L"\nelan ", L"\nnvidia", L"\nintel", L"\nadvanced micro", L"\namd" });

    Startup::Located un;
    if (!a.uninstall.empty()) un = Startup::Locate(a.uninstall, Shared(a));
    const bool noFolder = !a.location.empty() && Startup::Probe(a.location, true) == Presence::Missing;
    if (!a.uninstall.empty() && un.state == Presence::Missing) {
        r.why = Why::NoUninstaller;
        r.other = OtherUninstaller(a, all);
        r.removable = r.other.empty();
    } else if (noFolder) {
        r.why = Why::NoFolder;
        // Without an uninstaller either, only the entry is left. Unless its icon still shows a program somewhere.
        std::wstring icon = StringOf(a, L"DisplayIcon");
        if (size_t c = icon.find_last_of(L','); c != std::wstring::npos && icon.find_last_of(L'\\') < c) icon.resize(c);
        r.removable = a.uninstall.empty() && ProductCode(a).empty() && (icon.empty() || Startup::Locate(icon, Shared(a)).state == Presence::Missing);
    } else if (!a.uninstall.empty() && (failed || un.state == Presence::Unknown)) r.why = Why::Unknown;
    if (r.why == Why::None)
        if (Has(ln, { L"wildtangent", L"mcafee webadvisor", L"mcafee livesafe", L"mcafee security scan", L"norton security scan", L"avast secure browser", L"avg secure browser",
                      L"ccleaner browser", L"ask toolbar", L"yahoo toolbar", L"booking.com" })) r.why = Why::Promo;
    if (r.why == Why::None) {
        const std::wstring dir = Norm(a.location), cmd = Lower(a.uninstall);
        for (auto& o : all) {
            if (!SameApp(a, o)) continue;
            r.why = Why::OtherVersion;
            const bool sameDir = !dir.empty() && Norm(o.location) == dir, sameCmd = !cmd.empty() && !UsesMsi(cmd) && Lower(o.uninstall) == cmd;
            r.shared |= sameDir || sameCmd;
            // Updated in place: one folder and one uninstaller hold a single version, the newer one.
            r.leftover |= sameDir && sameCmd && CompareVersions(a.version, o.version) < 0 && a.date <= o.date;
            r.versions.push_back(o);
        }
        r.removable = r.leftover;
    }
    if (r.driver) r.removable = false;
    r.text = WhyText(r.why);
    if (r.why == Why::None) return r;
    r.reviewed = Copies::Marked(kReviewed, Seen(a, r));
    if (r.removable) { Tree t; if (ReadEntry(a, t)) r.removable = false; else r.stamp = Serialize(a, t); }
    return r;
}

bool SetReviewed(const InstalledApp& a, Review& r, bool on) {
    if (!Copies::SetMarked(kReviewed, Seen(a, r), on)) return false;
    r.reviewed = on;
    return true;
}

std::wstring Where(const InstalledApp& a) {
    HKEY root; std::wstring key; REGSAM view = 0;
    Updater::Slot(a, root, key, view);
    if (view == KEY_WOW64_32KEY) key.insert(wcslen(L"Software\\"), L"WOW6432Node\\");
    return (root == HKEY_LOCAL_MACHINE ? L"HKEY_LOCAL_MACHINE\\" : L"HKEY_CURRENT_USER\\") + key + L"\\" + a.subkey;
}

namespace {
DWORD WriteEntry(const InstalledApp& a, const Tree& t, bool over = false) {   // only when there is none with that name, unless `over`
    HKEY root, k; std::wstring key; REGSAM view = 0; DWORD made = 0;
    Updater::Slot(a, root, key, view);
    key += L"\\" + a.subkey;
    LONG r = 0;
    for (size_t i = 0; i < t.size() && !r; ++i) {
        r = RegCreateKeyExW(root, (i ? key + L"\\" + t[i].path : key).c_str(), 0, nullptr, 0, KEY_SET_VALUE | view, nullptr, &k, &made);
        if (r) break;
        if (!i && !over && made == REG_OPENED_EXISTING_KEY) { RegCloseKey(k); return ERROR_ALREADY_EXISTS; }
        for (auto& v : t[i].values) if (!r) r = RegSetValueExW(k, v.name.c_str(), 0, v.type, v.data.data(), (DWORD)v.data.size());
        RegCloseKey(k);
    }
    return (DWORD)r;
}
// Deleting goes key by key: one that Windows protects would leave the entry half gone.
DWORD MayDelete(const InstalledApp& a, const Tree& t) {
    HKEY root, k; std::wstring key; REGSAM view = 0;
    Updater::Slot(a, root, key, view);
    for (auto& n : t) {
        if (LONG r = RegOpenKeyExW(root, (key + L"\\" + a.subkey + (n.path.empty() ? L"" : L"\\" + n.path)).c_str(), 0, KEY_READ | KEY_SET_VALUE | KEY_CREATE_SUB_KEY | DELETE | view, &k)) return (DWORD)r;
        RegCloseKey(k);
    }
    return 0;
}
DWORD DeleteEntry(const InstalledApp& a) {
    HKEY root, k; std::wstring key; REGSAM view = 0;
    Updater::Slot(a, root, key, view);
    LONG r = RegOpenKeyExW(root, key.c_str(), 0, KEY_READ | KEY_SET_VALUE | DELETE | view, &k);
    if (r) return (DWORD)r;
    r = RegDeleteTreeW(k, a.subkey.c_str());
    RegCloseKey(k);
    return (DWORD)r;
}
}

Removal Remove(const InstalledApp& a, const std::string& stamp) {
    Removal r;
#ifdef WT_TEST_HOOKS
    wchar_t dry[8];   // UI tests: the flow runs, nothing is written
    if (!Updater::Testing() && GetEnvironmentVariableW(L"WT_TEST_UNINSTALL_DRYRUN", dry, 8)) { Sleep(300); return r; }
#endif
    auto stop = [&](Removal::Step s, DWORD err) { r.step = s; r.err = err; return r; };
    if (a.store || a.essential) return stop(Removal::NotAllowed, 0);
    const std::vector<InstalledApp> all = Updater::ListInstalled();
    const InstalledApp* now = nullptr;
    for (auto& x : all) if (x.Key() == a.Key()) now = &x;
    if (!now) return stop(Removal::Changed, ERROR_FILE_NOT_FOUND);
    Tree t, left;
    if (DWORD err = ReadEntry(*now, t)) return stop(Removal::Changed, err);
    const std::string s = Serialize(*now, t);
    if (s != stamp) return stop(Removal::Changed, 0);
    Review w = Inspect(*now, all);
    if (!w.removable) return stop(w.driver || now->essential ? Removal::NotAllowed : Removal::Found, 0);
    if (DWORD err = MayDelete(*now, t)) return stop(Removal::Delete, err);
    InstalledApp back; Tree bt; std::wstring when;
    DWORD err = Copies::Save(kCopies, kExt, s + "when=" + Copies::Hex(Copies::Now()) + "\nend=1\n", Shared(a), r.file);
    if (!err && ((err = LoadCopy(r.file, back, bt, when)) != 0 || Serialize(back, bt) != s)) { DeleteFileW(r.file.c_str()); if (!err) err = ERROR_CRC; }
    if (err) { r.file.clear(); return stop(Removal::Backup, err); }

    err = DeleteEntry(*now);
    if (!err) { err = ReadEntry(*now, left); if (err == ERROR_FILE_NOT_FOUND) return r; if (!err) err = ERROR_CAN_NOT_COMPLETE; }
    // Not gone, or only in part: as it was.
    DWORD state = ReadEntry(*now, left);
    if (state == 0 && Serialize(*now, left) != s) { WriteEntry(*now, t, true); state = ReadEntry(*now, left); }
    if (state == 0 && Serialize(*now, left) == s) { DeleteFileW(r.file.c_str()); r.file.clear(); }   // whole again: the copy is of no use
    return stop(Removal::Delete, err);
}

std::vector<Saved> ListSaved() {
    std::vector<Saved> out;
    for (auto& f : Copies::List(kCopies, kExt)) { Saved s; Tree t; s.file = f; if (LoadCopy(f, s.a, t, s.when) == 0) out.push_back(std::move(s)); }
    return out;
}

DWORD Restore(const std::wstring& file) {
    InstalledApp a; Tree t, now; std::wstring when;
    if (DWORD r = LoadCopy(file, a, t, when)) return r;
    DWORD r = ReadEntry(a, now);
    if (r == 0) return ERROR_ALREADY_EXISTS;
    if (r != ERROR_FILE_NOT_FOUND) return r;
    if ((r = WriteEntry(a, t)) == ERROR_ALREADY_EXISTS) return r;
    if (!r) r = ReadEntry(a, now);
    if (!r && Serialize(a, now) != Serialize(a, t)) r = ERROR_CRC;
    if (r) { DeleteEntry(a); return r; }
    DeleteFileW(file.c_str());
    return 0;
}

// ---- The folder an app left behind ----
namespace {
std::wstring RealPath(const std::wstring& dir) {   // lower case, links resolved; "" when it cannot be told
    HANDLE h = CreateFileW(dir.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    std::wstring p(32768, 0);
    p.resize(GetFinalPathNameByHandleW(h, p.data(), (DWORD)p.size(), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS));
    CloseHandle(h);
    return p.compare(0, 4, L"\\\\?\\") == 0 && p.size() > 6 && p[5] == L':' ? Norm(p.substr(4)) : L"";
}
std::wstring FullPath(const std::wstring& dir) {   // the same, without resolving links
    wchar_t b[4096]; DWORD n = GetFullPathNameW(dir.c_str(), 4096, b, nullptr);
    if (!n || n >= 4096) return L"";
    std::wstring f = b; n = GetLongPathNameW(f.c_str(), b, 4096);
    return n && n < 4096 ? Norm(b) : L"";
}
bool Rooted(const std::wstring& p) { return p.size() > 3 && iswalpha(p[0]) && p[1] == L':' && p[2] == L'\\'; }

// Files of a folder. false: cancelled, unreadable, or something in it is a link.
bool Walk(const std::wstring& dir, uint64_t& bytes, std::vector<std::wstring>& files, bool& link, const std::atomic<bool>* cancel) {
    std::vector<std::wstring> stack{ dir };
    while (!stack.empty()) {
        if ((cancel && *cancel) || files.size() > 400000) return false;
        std::wstring d = std::move(stack.back()); stack.pop_back();
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileExW((L"\\\\?\\" + d + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) return false;
        do {
            if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..")) continue;
            if (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) { link = true; FindClose(h); return false; }
            std::wstring p = d + L"\\" + f.cFileName;
            if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) stack.push_back(p);
            else { bytes += ((uint64_t)f.nFileSizeHigh << 32) | f.nFileSizeLow; files.push_back(p); }
        } while (FindNextFileW(h, &f));
        const bool end = GetLastError() == ERROR_NO_MORE_FILES;
        FindClose(h);
        if (!end) return false;
    }
    return true;
}

// A program running from the folder, or using one of its files. "?" when it cannot be told.
std::wstring UsedBy(const std::wstring& dir, std::vector<std::wstring> files) {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return L"?";
    PROCESSENTRY32W e{ sizeof(e) }; std::wstring who;
    for (BOOL ok = Process32FirstW(s, &e); ok && who.empty(); ok = Process32NextW(s, &e)) {
        wchar_t b[4096]; DWORD n = 4096; b[0] = 0;
        if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID)) { if (!QueryFullProcessImageNameW(p, 0, b, &n)) b[0] = 0; CloseHandle(p); }
        if (b[0] ? Under(Norm(b), dir) : std::any_of(files.begin(), files.end(), [&](auto& f) { return _wcsicmp(PathFindFileNameW(f.c_str()), e.szExeFile) == 0; })) who = e.szExeFile;
    }
    CloseHandle(s);
    if (!who.empty() || files.empty()) return who;
    // Then what Windows knows about its files, programs and libraries first.
    // shortcut: 500 files, ask about all of them if a folder in use ever gets past this
    std::stable_partition(files.begin(), files.end(), [](auto& f) { std::wstring x = Lower(PathFindExtensionW(f.c_str())); return x == L".exe" || x == L".dll"; });
    if (files.size() > 500) files.resize(500);
    std::vector<LPCWSTR> names; for (auto& f : files) names.push_back(f.c_str());
    DWORD session = 0, reasons = 0; wchar_t key[CCH_RM_SESSION_KEY + 1] = {};
    if (RmStartSession(&session, 0, key)) return L"?";
    UINT need = 0, have = 1; RM_PROCESS_INFO info[1] = {};
    DWORD r = RmRegisterResources(session, (UINT)names.size(), names.data(), 0, nullptr, 0, nullptr);
    if (!r) r = RmGetList(session, &need, &have, info, &reasons);
    RmEndSession(session);
    if (r == ERROR_MORE_DATA || (!r && have)) return info[0].strAppName[0] ? info[0].strAppName : L"?";
    return r ? L"?" : L"";
}

// Does the drive keep what is deleted, and is there room without pushing older things out?
FolderState BinRoom(const std::wstring& dir, uint64_t bytes) {
    for (HKEY root : { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE }) {
        DWORD v = 0, n = sizeof(v);
        if (RegGetValueW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoRecycleFiles", RRF_RT_REG_DWORD, nullptr, &v, &n) == 0 && v) return FolderState::NoBin;
    }
    const std::wstring drive = dir.substr(0, 3);
    wchar_t vol[64]; SHQUERYRBINFO q{ sizeof(q) };
    if (!GetVolumeNameForVolumeMountPointW(drive.c_str(), vol, 64) || FAILED(SHQueryRecycleBinW(drive.c_str(), &q))) return FolderState::NoBin;
    std::wstring guid = vol; guid = guid.substr(guid.find(L'{')); guid.resize(guid.find(L'}') + 1);
    const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\" + guid;
    DWORD mb = 0, nuke = 0, n = sizeof(mb);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"NukeOnDelete", RRF_RT_REG_DWORD, nullptr, &nuke, &n) == 0 && nuke) return FolderState::NoBin;
    n = sizeof(mb);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"MaxCapacity", RRF_RT_REG_DWORD, nullptr, &mb, &n)) return FolderState::NoBin;
    return FitsInBin((uint64_t)q.i64Size, bytes, (uint64_t)mb << 20) ? FolderState::Ok : FolderState::TooBig;
}

// Stops the deletion when Windows is about to do it for real, and keeps where the folder went.
struct BinOnly : Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IFileOperationProgressSink> {
    std::wstring binned; HRESULT result = E_FAIL;
    IFACEMETHODIMP PreDeleteItem(DWORD flags, IShellItem*) override { return flags & TSF_DELETE_RECYCLE_IF_POSSIBLE ? S_OK : E_ABORT; }
    IFACEMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT hr, IShellItem* made) override {
        result = hr; LPWSTR p = nullptr;
        if (made && SUCCEEDED(made->GetDisplayName(SIGDN_FILESYSPATH, &p))) { binned = p; CoTaskMemFree(p); }
        return S_OK;
    }
    IFACEMETHODIMP StartOperations() override { return S_OK; }
    IFACEMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
    IFACEMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return E_ABORT; }
    IFACEMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return E_ABORT; }
    IFACEMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return E_ABORT; }
    IFACEMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return E_ABORT; }
    IFACEMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
    IFACEMETHODIMP ResetTimer() override { return S_OK; }
    IFACEMETHODIMP PauseTimer() override { return S_OK; }
    IFACEMETHODIMP ResumeTimer() override { return S_OK; }
};
}

// i18n-table
const wchar_t* Help(FolderState s) {
    switch (s) {
    case FolderState::Unknown: return L"Leaf Core no ha podido comprobarla entera, así que no ofrece moverla a la Papelera. Ábrela y decide tú.";
    case FolderState::Link: return L"Contiene enlaces a otras carpetas, así que Leaf Core no la mueve. Ábrela y decide tú.";
    case FolderState::Protected: return L"Es de Windows, personal o guarda varias aplicaciones, así que Leaf Core no la mueve.";
    case FolderState::Shared: return L"También la usa {0}, así que Leaf Core no la mueve.";
    case FolderState::InUse: return L"La está usando {0}. Ciérralo y pulsa Comprobar de nuevo para poder enviarla a la Papelera.";
    case FolderState::NoBin: return L"Su unidad no tiene Papelera y Leaf Core no borra nada para siempre. Ábrela y decide tú.";
    case FolderState::TooBig: return L"No cabe en la Papelera y Leaf Core no borra nada para siempre. Vacía la Papelera, o ábrela y decide tú.";
    default: return nullptr;
    }
}
// end-table

bool FitsInBin(uint64_t used, uint64_t bytes, uint64_t capacity) { return bytes <= capacity && used <= capacity - bytes; }

bool ProtectedFolder(const std::wstring& dir0) {
    if (!Rooted(dir0)) return true;
    wchar_t full[4096]; DWORD len = GetFullPathNameW(dir0.c_str(), 4096, full, nullptr);   // "..", "/" and the like
    const std::wstring dir = len && len < 4096 ? Norm(full) : L"";
    if (!Rooted(dir)) return true;
    std::vector<std::wstring> roots = { Env(L"SystemRoot"), Env(L"ProgramFiles"), Env(L"ProgramFiles(x86)"), Env(L"ProgramW6432"), Env(L"CommonProgramFiles"), Env(L"CommonProgramFiles(x86)"),
                                        Env(L"ProgramData"), Env(L"PUBLIC"), Env(L"USERPROFILE"), Env(L"APPDATA"), Env(L"LOCALAPPDATA"), Env(L"TEMP"), Norm(Settings::Dir()) };
    for (const GUID& id : { FOLDERID_Desktop, FOLDERID_Documents, FOLDERID_Downloads, FOLDERID_Music, FOLDERID_Pictures, FOLDERID_Videos, FOLDERID_SavedGames, FOLDERID_Contacts, FOLDERID_Favorites,
                            FOLDERID_Links, FOLDERID_SavedSearches, FOLDERID_LocalAppDataLow, FOLDERID_StartMenu, FOLDERID_Programs, FOLDERID_Startup, FOLDERID_SkyDrive, FOLDERID_UserProgramFiles,
                            FOLDERID_UserProfiles, FOLDERID_PublicDesktop, FOLDERID_PublicDocuments, FOLDERID_PublicDownloads, FOLDERID_CommonStartMenu, FOLDERID_CommonPrograms, FOLDERID_CommonStartup, FOLDERID_Fonts })
        roots.push_back(Norm(Sys::KnownFolder(id)));
    wchar_t self[4096]; GetModuleFileNameW(nullptr, self, 4096); roots.push_back(Norm(self));
    for (auto& r : roots) if (r.size() > 3 && Under(r, dir)) return true;   // it is one of them, or holds one
    if (Under(dir, Env(L"SystemRoot")) || dir.find(L"\\windowsapps\\") != std::wstring::npos || dir.find(L"\\$recycle.bin") != std::wstring::npos) return true;
    // Another person's profile, and the first level of this one.
    const std::wstring users = Norm(Sys::KnownFolder(FOLDERID_UserProfiles)), me = Env(L"USERPROFILE");
    if (Under(dir, users) && (!Under(dir, me) || std::count(dir.begin() + me.size(), dir.end(), L'\\') < 2)) return true;
    // Where launchers and people keep many apps together, on any drive.
    const std::wstring leaf = PathFindFileNameW(dir.c_str());
    for (auto* n : { L"common", L"steamapps", L"steamlibrary", L"steam", L"games", L"juegos", L"jeux", L"spiele", L"my games", L"epic games", L"gog games", L"gog galaxy", L"xboxgames", L"riot games", L"ea games",
                     L"origin games", L"ubisoft", L"ubisoft game launcher", L"battle.net", L"rockstar games", L"amazon games", L"itch", L"launcher", L"launchers", L"program files", L"program files (x86)",
                     L"programs", L"programas", L"programmes", L"programme", L"apps", L"aplicaciones", L"applications", L"windowsapps", L"software", L"tools", L"portable", L"windows", L"users", L"downloads",
                     L"descargas", L"documents", L"documentos", L"desktop", L"escritorio", L"plugins", L"plug-ins", L"mediacore", L"common files", L"package cache", L"packages", L"bin", L"data", L"backup" })
        if (leaf == n) return true;
    return Exists(dir + L"\\steamapps") || Exists(dir + L"\\windowsapps");
}

FolderCheck CheckFolder(const InstalledApp& a, const std::atomic<bool>* cancel) {
    FolderCheck c;
    auto stop = [&](FolderState s, std::wstring who = L"") { c.state = s; c.who = std::move(who); return c; };
    if (a.location.empty()) return stop(FolderState::None);
    const Presence p = Startup::Probe(a.location, true);
    if (p == Presence::Missing) return stop(FolderState::None);
    const std::wstring dir = FullPath(a.location);
    if (p != Presence::Present || a.store || dir.empty() || !(GetFileAttributesW(dir.c_str()) & FILE_ATTRIBUTE_DIRECTORY)) return stop(FolderState::Unknown);
    if (ProtectedFolder(dir)) return stop(FolderState::Protected);
    if (GetDriveTypeW(dir.substr(0, 3).c_str()) != DRIVE_FIXED) return stop(FolderState::NoBin);
    if (RealPath(dir) != dir) return stop(FolderState::Link);
    // Any other app in it, around it, or that uninstalls from it.
    std::vector<InstalledApp> all = Updater::ListInstalled(true), store = ListStoreApps();
    all.insert(all.end(), store.begin(), store.end());
    for (auto& o : all) {
        if (!o.store && o.Key() == a.Key()) continue;
        const std::wstring at = o.location.empty() ? L"" : Norm(o.location), un = o.store || o.uninstall.empty() || UsesMsi(o.uninstall) ? L"" : Norm(Startup::Locate(o.uninstall).target);
        std::wstring icon = o.store ? L"" : Norm(StringOf(o, L"DisplayIcon"));
        if (!icon.empty() && icon[0] == L'"') icon.erase(0, 1);
        if (Under(at, dir) || Under(un, dir) || Under(icon, dir) || (!at.empty() && Under(dir, at) && !ProtectedFolder(at))) return stop(FolderState::Shared, o.name.empty() ? o.subkey : o.name);
    }
    std::vector<std::wstring> files; bool link = false;
    if (!Walk(dir, c.bytes, files, link, cancel)) return stop(link ? FolderState::Link : FolderState::Unknown);
    if (std::wstring who = UsedBy(dir, std::move(files)); !who.empty()) return stop(who == L"?" ? FolderState::Unknown : FolderState::InUse, who == L"?" ? L"" : who);
    return stop(BinRoom(dir, c.bytes));
}

FolderCheck RecycleFolder(const InstalledApp& a, DWORD& err, std::wstring* binned) {
    err = 0;
#ifdef WT_TEST_HOOKS
    wchar_t dry[8];
    if (!Updater::Testing() && GetEnvironmentVariableW(L"WT_TEST_UNINSTALL_DRYRUN", dry, 8)) { FolderCheck c; c.state = FolderState::Ok; return c; }
#endif
    FolderCheck c = CheckFolder(a);
    if (c.state != FolderState::Ok) return c;
    const std::wstring dir = FullPath(a.location);
    if (Updater::Testing() && !Under(dir, FullPath(Env(L"TEMP")))) { err = ERROR_ACCESS_DENIED; return c; }   // tests only move their own folders
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        using Microsoft::WRL::ComPtr;
        ComPtr<IFileOperation> op; ComPtr<IShellItem> item; ComPtr<BinOnly> sink = Microsoft::WRL::Make<BinOnly>();
        BOOL aborted = FALSE;
        HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op));
        if (SUCCEEDED(hr)) hr = op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT | FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE);
        if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(&item));
        if (SUCCEEDED(hr)) hr = op->DeleteItem(item.Get(), sink.Get());
        if (SUCCEEDED(hr)) hr = op->PerformOperations();
        if (SUCCEEDED(hr)) hr = sink->result;
        if (SUCCEEDED(hr) && SUCCEEDED(op->GetAnyOperationsAborted(&aborted)) && aborted) hr = E_ABORT;
        if (binned) *binned = sink->binned;
        err = SUCCEEDED(hr) ? 0 : HRESULT_FACILITY(hr) == FACILITY_WIN32 ? HRESULT_CODE(hr) : (DWORD)hr;
        if (!err && (sink->binned.empty() || Exists(dir))) err = ERROR_CAN_NOT_COMPLETE;
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return c;
}

bool OpenWindowsAppsSettings() {
    return (INT_PTR)ShellExecuteW(nullptr, L"open", L"ms-settings:appsfeatures", nullptr, nullptr, SW_SHOWNORMAL) > 32;
}

bool OpenFolder(const std::wstring& dir) {
    if (dir.empty() || !(GetFileAttributesW(dir.c_str()) & FILE_ATTRIBUTE_DIRECTORY) || !Exists(dir)) return false;
    return (INT_PTR)ShellExecuteW(nullptr, L"explore", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
}

}
