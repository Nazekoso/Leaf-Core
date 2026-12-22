#include "StartupEngine.h"
#include "UpdaterEngine.h"
#include "../core/Settings.h"
#include "../core/Sys.h"
#include <aclapi.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <softpub.h>
#include <wintrust.h>
#include <wincrypt.h>
#include <winevt.h>
#include <taskschd.h>
#include <comdef.h>
#include <algorithm>
#include <map>
#pragma comment(lib, "wintrust")
#pragma comment(lib, "crypt32")
#pragma comment(lib, "version")
#pragma comment(lib, "wevtapi")
#pragma comment(lib, "taskschd")
#pragma comment(lib, "shlwapi")

namespace Startup {

namespace {
const wchar_t* kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* kRunOnce = L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";
const wchar_t* kApproved = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\";
std::wstring g_testRoot, g_testFolder;

std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }

// Where Task Manager keeps the mark for an entry: root, subkey, value name.
bool ApprovedSlot(const Entry& e, HKEY& root, std::wstring& key) {
    const wchar_t* sub = nullptr;
    switch (e.src) {
    case Source::RunUser: root = HKEY_CURRENT_USER; sub = L"Run"; break;
    case Source::RunMachine: root = HKEY_LOCAL_MACHINE; sub = L"Run"; break;
    case Source::RunMachine32: root = HKEY_LOCAL_MACHINE; sub = L"Run32"; break;
    case Source::FolderUser: root = HKEY_CURRENT_USER; sub = L"StartupFolder"; break;
    case Source::FolderCommon: root = HKEY_LOCAL_MACHINE; sub = L"StartupFolder"; break;
    default: return false;
    }
    key = std::wstring(kApproved) + sub;
    if (!g_testRoot.empty()) { key = g_testRoot + L"\\" + (root == HKEY_LOCAL_MACHINE ? L"HKLM\\" : L"HKCU\\") + sub; root = HKEY_CURRENT_USER; }
    return true;
}

// Where the entry itself lives.
bool RunSlot(Source s, HKEY& root, std::wstring& key, REGSAM& view) {
    root = s == Source::RunUser || s == Source::RunOnceUser ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
    view = s == Source::RunMachine32 ? KEY_WOW64_32KEY : root == HKEY_LOCAL_MACHINE ? KEY_WOW64_64KEY : 0;
    switch (s) {
    case Source::RunUser: case Source::RunMachine: case Source::RunMachine32: key = kRun; break;
    case Source::RunOnceUser: case Source::RunOnceMachine: key = kRunOnce; break;
    default: return false;
    }
    if (!g_testRoot.empty()) { key = g_testRoot + L"\\Entries\\" + std::to_wstring((int)s); root = HKEY_CURRENT_USER; view = 0; }
    return true;
}
std::wstring FolderOf(Source s) {
    if (!g_testRoot.empty()) return g_testFolder.empty() ? L"" : g_testFolder + (s == Source::FolderUser ? L"\\user" : L"\\common");
    return Sys::KnownFolder(s == Source::FolderUser ? FOLDERID_Startup : FOLDERID_CommonStartup);
}

std::vector<uint8_t> ReadBinary(HKEY root, const std::wstring& key, const std::wstring& name, REGSAM view = 0) {
    std::vector<uint8_t> v;
    HKEY k;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | view, &k) != ERROR_SUCCESS) return v;
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(k, name.c_str(), nullptr, &type, nullptr, &size) == ERROR_SUCCESS && type == REG_BINARY && size <= 64) {
        v.resize(size);
        if (RegQueryValueExW(k, name.c_str(), nullptr, &type, v.data(), &size) != ERROR_SUCCESS) v.clear();
    }
    RegCloseKey(k);
    return v;
}

void ReadRun(Source src, std::vector<Entry>& out) {
    HKEY k, root; std::wstring key; REGSAM view = 0;
    if (!RunSlot(src, root, key, view) || RegOpenKeyExW(root, key.c_str(), 0, KEY_READ | view, &k) != ERROR_SUCCESS) return;
    for (DWORD i = 0;; ++i) {
        wchar_t name[512]; DWORD nl = 512, type = 0, size = 0;
        LONG r = RegEnumValueW(k, i, name, &nl, nullptr, &type, nullptr, &size);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || !nl) continue;
        std::wstring v(size / sizeof(wchar_t) + 1, L'\0');
        DWORD sz = (DWORD)(v.size() * sizeof(wchar_t)); nl = 512;
        if (RegEnumValueW(k, i, name, &nl, nullptr, &type, (BYTE*)v.data(), &sz) != ERROR_SUCCESS) continue;
        v.resize(wcsnlen(v.c_str(), v.size()));
        Entry e; e.src = src; e.name = name; e.command = v;
        e.readOnly = src == Source::RunOnceUser || src == Source::RunOnceMachine;
        e.needsAdmin = src != Source::RunUser && src != Source::RunOnceUser;
        out.push_back(std::move(e));
    }
    RegCloseKey(k);
}

std::wstring ResolveLink(const std::wstring& lnk, std::wstring& args) {
    std::wstring path;
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) return path;
    IPersistFile* pf = nullptr;
    if (SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf)))) {
        if (SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) {
            wchar_t p[MAX_PATH] = {}, a[1024] = {};
            if (SUCCEEDED(sl->GetPath(p, MAX_PATH, nullptr, SLGP_RAWPATH))) {
                wchar_t ex[MAX_PATH]; path = ExpandEnvironmentStringsW(p, ex, MAX_PATH) ? ex : p;
            }
            if (SUCCEEDED(sl->GetArguments(a, 1024))) args = a;
        }
        pf->Release();
    }
    sl->Release();
    return path;
}

std::wstring LinkCommand(const std::wstring& lnk) {   // "" when the shortcut names no file
    std::wstring args, target = ResolveLink(lnk, args);
    return target.empty() ? L"" : L"\"" + target + L"\"" + (args.empty() ? L"" : L" " + args);
}

void ReadFolder(Source src, std::vector<Entry>& out) {
    std::wstring dir = FolderOf(src);
    if (dir.empty()) return;
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (f.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN)) continue;   // desktop.ini is hidden
        Entry e; e.src = src; e.name = f.cFileName; e.needsAdmin = src == Source::FolderCommon;
        std::wstring full = dir + L"\\" + f.cFileName;
        if (Lower(PathFindExtensionW(f.cFileName)) == L".lnk") e.command = LinkCommand(full);
        if (e.command.empty()) { e.command = full; e.target = full; }   // a program, or a shortcut to something that is not a file
        out.push_back(std::move(e));
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

// Fills the program of the task's first action; returns how the task signs in. A task with more
// actions, or with a password that only Windows knows, could not be put back whole.
int TaskProgram(ITaskDefinition* def, Entry& e) {
    LONG count = 0; TASK_LOGON_TYPE logon = TASK_LOGON_NONE;
    IActionCollection* acts = nullptr;
    if (SUCCEEDED(def->get_Actions(&acts))) {
        acts->get_Count(&count);
        IAction* a = nullptr;
        if (SUCCEEDED(acts->get_Item(1, &a))) {
            IExecAction* ex = nullptr;
            if (SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&ex)))) {
                BSTR p = nullptr, args = nullptr;
                ex->get_Path(&p); ex->get_Arguments(&args);
                std::wstring sp = p ? p : L"", sa = args ? args : L"";
                e.command = (sp.find(L' ') != std::wstring::npos && sp.front() != L'"' ? L"\"" + sp + L"\"" : sp) + (sa.empty() ? L"" : L" " + sa);
                SysFreeString(p); SysFreeString(args); ex->Release();
            }
            a->Release();
        }
        acts->Release();
    }
    IPrincipal* pr = nullptr;
    bool known = SUCCEEDED(def->get_Principal(&pr)) && SUCCEEDED(pr->get_LogonType(&logon));
    if (pr) pr->Release();
    e.restorable = count == 1 && known && logon != TASK_LOGON_PASSWORD && logon != TASK_LOGON_INTERACTIVE_TOKEN_OR_PASSWORD;
    return (int)logon;
}

// Logon-triggered tasks outside \Microsoft\Windows\ (those belong to Windows itself).
void ReadTasks(ITaskFolder* folder, std::vector<Entry>& out, int depth) {
    if (!folder || depth > 8) return;
    IRegisteredTaskCollection* tasks = nullptr;
    if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, &tasks))) {
        LONG n = 0; tasks->get_Count(&n);
        for (LONG i = 1; i <= n; ++i) {
            IRegisteredTask* t = nullptr;
            if (FAILED(tasks->get_Item(_variant_t(i), &t))) continue;
            ITaskDefinition* def = nullptr;
            if (SUCCEEDED(t->get_Definition(&def))) {
                bool logon = false;
                ITriggerCollection* trs = nullptr;
                if (SUCCEEDED(def->get_Triggers(&trs))) {
                    LONG tc = 0; trs->get_Count(&tc);
                    for (LONG j = 1; j <= tc && !logon; ++j) {
                        ITrigger* tr = nullptr;
                        if (SUCCEEDED(trs->get_Item(j, &tr))) { TASK_TRIGGER_TYPE2 ty; if (SUCCEEDED(tr->get_Type(&ty)) && ty == TASK_TRIGGER_LOGON) logon = true; tr->Release(); }
                    }
                    trs->Release();
                }
                if (logon) {
                    Entry e; e.src = Source::Task; e.needsAdmin = true;
                    BSTR path = nullptr; if (SUCCEEDED(t->get_Path(&path)) && path) { e.name = path; SysFreeString(path); }
                    VARIANT_BOOL en = VARIANT_TRUE; t->get_Enabled(&en); e.enabled = en != VARIANT_FALSE;
                    TaskProgram(def, e);
                    if (!e.command.empty()) out.push_back(std::move(e));   // COM-handler tasks have no program to show
                }
                def->Release();
            }
            t->Release();
        }
        tasks->Release();
    }
    ITaskFolderCollection* subs = nullptr;
    if (SUCCEEDED(folder->GetFolders(0, &subs))) {
        LONG n = 0; subs->get_Count(&n);
        for (LONG i = 1; i <= n; ++i) {
            ITaskFolder* f = nullptr;
            if (FAILED(subs->get_Item(_variant_t(i), &f))) continue;
            BSTR p = nullptr; f->get_Path(&p);
            bool windows = p && _wcsnicmp(p, L"\\Microsoft\\Windows", 18) == 0;
            SysFreeString(p);
            if (!windows) ReadTasks(f, out, depth + 1);
            f->Release();
        }
        subs->Release();
    }
}

ITaskService* TaskService() {
    ITaskService* svc = nullptr;
    if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&svc)))) return nullptr;
    if (FAILED(svc->Connect(_variant_t(), _variant_t(), _variant_t(), _variant_t()))) { svc->Release(); return nullptr; }
    return svc;
}

// Signer name of an embedded Authenticode signature (no network: revocation not checked).
bool Signature(const std::wstring& file, std::wstring& signer) {
    WINTRUST_FILE_INFO fi{ sizeof(fi) }; fi.pcwszFilePath = file.c_str();
    WINTRUST_DATA wd{ sizeof(wd) };
    wd.dwUIChoice = WTD_UI_NONE; wd.fdwRevocationChecks = WTD_REVOKE_NONE; wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi; wd.dwStateAction = WTD_STATEACTION_VERIFY; wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    bool ok = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd) == ERROR_SUCCESS;
    if (ok && wd.hWVTStateData) {
        if (CRYPT_PROVIDER_DATA* pd = WTHelperProvDataFromStateData(wd.hWVTStateData))
            if (CRYPT_PROVIDER_SGNR* sg = WTHelperGetProvSignerFromChain(pd, 0, FALSE, 0))
                if (sg->csCertChain && sg->pasCertChain && sg->pasCertChain[0].pCert) {
                    wchar_t n[256] = {};
                    if (CertGetNameStringW(sg->pasCertChain[0].pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, n, 256) > 1) signer = n;
                }
    }
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    return ok;
}

std::wstring CompanyName(const std::wstring& file) {
    DWORD h = 0, n = GetFileVersionInfoSizeW(file.c_str(), &h);
    if (!n) return L"";
    std::vector<uint8_t> buf(n);
    if (!GetFileVersionInfoW(file.c_str(), 0, n, buf.data())) return L"";
    struct LangCp { WORD lang, cp; } *tr = nullptr; UINT tl = 0;
    if (!VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &tl) || tl < sizeof(LangCp)) return L"";
    wchar_t q[64]; swprintf_s(q, L"\\StringFileInfo\\%04x%04x\\CompanyName", tr[0].lang, tr[0].cp);
    wchar_t* v = nullptr; UINT vl = 0;
    return VerQueryValueW(buf.data(), q, (void**)&v, &vl) && vl > 1 ? std::wstring(v) : L"";
}

// Boot degradation per program file name (lower case), from Windows' own performance log.
std::map<std::wstring, uint32_t> BootDelays() {
    std::map<std::wstring, uint32_t> out;
    EVT_HANDLE q = EvtQuery(nullptr, L"Microsoft-Windows-Diagnostics-Performance/Operational",
                            L"*[System[(EventID>=101 and EventID<=110)]]", EvtQueryChannelPath | EvtQueryReverseDirection);
    if (!q) return out;
    EVT_HANDLE ev[32]; DWORD got = 0;
    int seen = 0;
    while (seen < 2000 && EvtNext(q, 32, ev, 2000, 0, &got)) {
        for (DWORD i = 0; i < got; ++i, ++seen) {
            DWORD used = 0, props = 0;
            EvtRender(nullptr, ev[i], EvtRenderEventXml, 0, nullptr, &used, &props);
            std::wstring xml(used / sizeof(wchar_t) + 1, L'\0');
            if (EvtRender(nullptr, ev[i], EvtRenderEventXml, (DWORD)(xml.size() * sizeof(wchar_t)), xml.data(), &used, &props)) {
                auto field = [&](const wchar_t* name) {
                    std::wstring tag = std::wstring(L"<Data Name='") + name + L"'>";
                    size_t a = xml.find(tag); if (a == std::wstring::npos) return std::wstring();
                    a += tag.size(); size_t b = xml.find(L'<', a);
                    return b == std::wstring::npos ? std::wstring() : xml.substr(a, b - a);
                };
                std::wstring file = Lower(field(L"Name")), deg = field(L"DegradationTime");
                if (!file.empty() && !deg.empty()) { uint32_t d = (uint32_t)_wtoi(deg.c_str()); auto& m = out[file]; m = std::max(m, d); }
            }
            EvtClose(ev[i]);
        }
    }
    EvtClose(q);
    return out;
}

std::wstring Env(const wchar_t* n) { wchar_t b[MAX_PATH]; DWORD r = GetEnvironmentVariableW(n, b, MAX_PATH); return r && r < MAX_PATH ? Lower(b) : L""; }
}

std::wstring Entry::Key() const { return std::to_wstring((int)src) + L"|" + name; }

void SetTestRoot(const std::wstring& root, const std::wstring& folder) { g_testRoot = root; g_testFolder = folder; }

bool ApprovedEnabled(const std::vector<uint8_t>& v) { return v.empty() || (v[0] & 1) == 0; }

std::vector<uint8_t> ApprovedValue(bool enabled) {
    std::vector<uint8_t> v(12, 0);
    v[0] = enabled ? 0x02 : 0x03;
    if (!enabled) { FILETIME ft; GetSystemTimeAsFileTime(&ft); memcpy(&v[4], &ft, sizeof(ft)); }   // when it was disabled, like Task Manager
    return v;
}

// ---- "Para revisar": is the program there, why an entry is marked, and removing a dead one -------
namespace {

std::wstring Trimmed(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}
bool Has(const std::wstring& lower, std::initializer_list<const wchar_t*> any) {
    for (auto* k : any) if (lower.find(k) != std::wstring::npos) return true;
    return false;
}
bool Rooted(const std::wstring& p) { return p.size() > 3 && iswalpha(p[0]) && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/'); }
bool Gone(DWORD err) { return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND; }

DWORD Attributes(const std::wstring& path, DWORD& err) {
    DWORD a = GetFileAttributesW((path.size() >= MAX_PATH - 12 && Rooted(path) ? L"\\\\?\\" + path : path).c_str());
    err = a == INVALID_FILE_ATTRIBUTES ? GetLastError() : 0;
    return a;
}

Presence ProbeFile(const std::wstring& raw) {
    const bool unc = raw.compare(0, 2, L"\\\\") == 0;
    if (!unc && !Rooted(raw)) return Presence::Unknown;   // relative to a folder nobody knows, a URL...
    std::wstring p(GetFullPathNameW(raw.c_str(), 0, nullptr, nullptr), L'\0');
    if (p.empty()) return Presence::Unknown;
    p.resize(GetFullPathNameW(raw.c_str(), (DWORD)p.size(), p.data(), nullptr));
    DWORD err = 0, a = Attributes(p, err);
    if (!err && (a & FILE_ATTRIBUTE_DIRECTORY)) err = ERROR_FILE_NOT_FOUND;   // "C:\App" of "C:\App Two\x.exe"
    const Presence r = Judge(unc ? DRIVE_REMOTE : GetDriveTypeW(p.substr(0, 3).c_str()), err);
    if (r != Presence::Missing) return r;
    // A Store package moves to a new folder with every version. And the way to the file must be plain
    // folders: a link may lead to a disk that is not connected now.
    if (Lower(p).find(L"\\windowsapps\\") != std::wstring::npos) return Presence::Unknown;
    for (size_t k = p.find_last_of(L'\\'); k != std::wstring::npos && k >= 2; k = k > 2 ? p.find_last_of(L'\\', k - 1) : std::wstring::npos) {
        a = Attributes(p.substr(0, k == 2 ? 3 : k), err);
        if (err ? !Gone(err) || k == 2 : (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return Presence::Unknown;
    }
    return r;
}

// Every file Windows could mean by `path`: with the extensions it adds, and in the folders a 32-bit
// program is sent to. Found there and not where the entry says: ambiguous.
Presence ProbeProgram(const std::wstring& path, bool programFiles) {
    Presence r = ProbeFile(path);
    if (r != Presence::Missing) return r;
    for (auto* x : { L".exe", L".com", L".bat", L".cmd", L".lnk", L".pif" }) if (ProbeFile(path + x) == Presence::Present) return Presence::Present;
    const std::wstring l = Lower(path);
    auto elsewhere = [&](const wchar_t* from, const wchar_t* to) {
        size_t k = l.find(from);
        return k != std::wstring::npos && ProbeFile(path.substr(0, k) + to + path.substr(k + wcslen(from))) == Presence::Present;
    };
    if (elsewhere(L"\\system32\\", L"\\SysWOW64\\") || elsewhere(L"\\sysnative\\", L"\\System32\\")
        || (programFiles && elsewhere(L"\\program files\\", L"\\Program Files (x86)\\"))) return Presence::Unknown;
    return r;
}

// A name without a folder: PATH, then App Paths.
std::wstring FindByName(const std::wstring& name, const wchar_t* ext) {
    wchar_t b[MAX_PATH * 2];
    DWORD n = SearchPathW(nullptr, name.c_str(), ext, ARRAYSIZE(b), b, nullptr);
    if (n && n < ARRAYSIZE(b)) return b;
    std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + name + (name.find(L'.') == std::wstring::npos ? L".exe" : L"");
    for (HKEY root : { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE }) {
        DWORD sz = sizeof(b);
        if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, b, &sz) != ERROR_SUCCESS) continue;
        std::wstring p = b;
        if (p.size() > 2 && p.front() == L'"') p = p.substr(1, p.find(L'"', 1) - 1);
        if (ProbeFile(p) == Presence::Present) return p;
    }
    return L"";
}

// What a host program (rundll32, cmd, powershell, wscript...) is asked to run, or "".
std::wstring HostedFile(const std::wstring& host, const std::wstring& args) {
    std::wstring b = Lower(PathFindFileNameW(host.c_str()));
    if (b.size() > 4 && b.ends_with(L".exe")) b.resize(b.size() - 4);
    if (b == L"rundll32") {
        if (!args.empty() && args[0] == L'"') return args.substr(1, args.find(L'"', 1) - 1);
        return Trimmed(args.substr(0, args.find(L',')));
    }
    if (b == L"cmd") {
        std::wstring l = Lower(args);
        size_t k = std::min(l.find(L"/c"), l.find(L"/k"));
        if (k == std::wstring::npos || args.find_first_of(L"&|<>^") != std::wstring::npos) return L"";
        std::wstring rest = Trimmed(args.substr(k + 2)), file, more;
        if (std::count(rest.begin(), rest.end(), L'"') > 2 && rest.front() == L'"' && rest.back() == L'"') rest = Trimmed(rest.substr(1, rest.size() - 2));
        // Without quotes, cmd cuts at the first space: a folder with spaces would look like a missing file.
        return Updater::SplitCommand(rest, file, more) && (rest[0] == L'"' || more.empty() || *PathFindExtensionW(file.c_str())) ? file : L"";
    }
    const bool script = b == L"wscript" || b == L"cscript", ps = b == L"powershell" || b == L"pwsh";
    if ((!script && !ps) || args.empty()) return L"";
    std::wstring r; int n = 0;
    if (LPWSTR* v = CommandLineToArgvW((L"x " + args).c_str(), &n)) {
        for (int i = 1; i < n && r.empty(); ++i) {
            if (script && v[i][0] != L'/') r = v[i];
            else if (ps && i + 1 < n && (_wcsicmp(v[i], L"-file") == 0 || _wcsicmp(v[i], L"-f") == 0)) r = v[i + 1];
        }
        LocalFree(v);
    }
    return r;
}

bool Shared(const Entry& e) { return e.src != Source::RunUser && e.src != Source::RunOnceUser && e.src != Source::FolderUser; }
bool WindowsTask(const Entry& e) { return e.src == Source::Task && _wcsnicmp(e.name.c_str(), L"\\Microsoft\\", 11) == 0; }

// i18n-table
const wchar_t* WhyText(Why w, bool target) {
    switch (w) {
    case Why::Missing: return L"El programa que ejecuta ya no existe.";
    case Why::Unknown: return target ? L"No se puede comprobar si el programa existe." : L"No se pudo determinar qué programa ejecuta.";
    case Why::Temp: return L"Se ejecuta desde una carpeta temporal.";
    case Why::Unsigned: return L"Programa sin firma digital en una carpeta de datos de usuario.";
    case Why::Duplicate: return L"El mismo programa se inicia desde más de una entrada.";
    default: return nullptr;
    }
}
// end-table

Why PathWhy(const std::wstring& target, bool signedOk) {
    std::wstring t = Lower(target), temp = Env(L"TEMP");
    if ((!temp.empty() && t.rfind(temp + L"\\", 0) == 0) || t.find(L"\\temp\\") != std::wstring::npos) return Why::Temp;
    for (auto* v : { L"APPDATA", L"LOCALAPPDATA", L"ProgramData" })
        if (std::wstring d = Env(v); !signedOk && !d.empty() && t.rfind(d + L"\\", 0) == 0) return Why::Unsigned;
    return Why::None;
}

const wchar_t* kReviewed = L"startupReviewed";
std::wstring Mark(const Entry& e) {   // the warning the user saw: another command or reason brings it back
    uint64_t h = 1469598103934665603ull;
    for (wchar_t c : e.Key() + L"\n" + e.command + L"\n" + std::to_wstring((int)e.why)) { h ^= (uint16_t)c; h *= 1099511628211ull; }
    wchar_t b[20]; swprintf_s(b, L"%016llx;", (unsigned long long)h);
    return b;
}

// ---- Copies ----
struct Copy {
    Entry e;                                   // src, name, command
    std::wstring when, sddl;                   // sddl: the task's permissions
    DWORD type = 0, markType = 0, attrs = 0;   // registry types; file attributes
    int logon = 0;
    std::vector<BYTE> data, mark;              // value, shortcut file or task XML; StartupApproved value
    bool hasMark = false;
};

std::string Hex(const void* p, size_t n) {
    static const char d[] = "0123456789abcdef"; std::string s;
    for (size_t i = 0; i < n; ++i) { BYTE b = ((const BYTE*)p)[i]; s += d[b >> 4]; s += d[b & 15]; }
    return s;
}
std::string Hex(const std::wstring& s) { return Hex(s.data(), s.size() * 2); }
bool Unhex(const std::string& s, std::vector<BYTE>& out) {
    auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    out.clear();
    if (s.size() % 2) return false;
    for (size_t i = 0; i < s.size(); i += 2) { int a = v(s[i]), b = v(s[i + 1]); if (a < 0 || b < 0) return false; out.push_back((BYTE)(a * 16 + b)); }
    return true;
}
std::wstring Wide(const std::vector<BYTE>& b) { return std::wstring((const wchar_t*)b.data(), b.size() / 2); }

std::string Serialize(const Copy& c) {
    return "leafcore-startup=1\nsrc=" + std::to_string((int)c.e.src) + "\nname=" + Hex(c.e.name) + "\ncommand=" + Hex(c.e.command) + "\nwhen=" + Hex(c.when)
        + "\ntype=" + std::to_string(c.type) + "\nattrs=" + std::to_string(c.attrs) + "\nlogon=" + std::to_string(c.logon) + "\nsddl=" + Hex(c.sddl)
        + "\ndata=" + Hex(c.data.data(), c.data.size()) + (c.hasMark ? "\nmarktype=" + std::to_string(c.markType) + "\nmark=" + Hex(c.mark.data(), c.mark.size()) : "") + "\nend=1\n";
}

bool Parse(const std::string& text, Copy& c) {
    std::map<std::string, std::string> kv;
    for (size_t i = 0; i < text.size();) {
        size_t n = text.find('\n', i), q = text.find('=', i);
        if (n == std::string::npos || q == std::string::npos || q > n) return false;
        kv[text.substr(i, q - i)] = text.substr(q + 1, n - q - 1);
        i = n + 1;
    }
    std::vector<BYTE> name, cmd, when, sddl;
    if (kv["leafcore-startup"] != "1" || kv["end"] != "1" || !Unhex(kv["name"], name) || !Unhex(kv["command"], cmd) || !Unhex(kv["when"], when)
        || !Unhex(kv["sddl"], sddl) || !Unhex(kv["data"], c.data) || c.data.empty()) return false;
    const int src = atoi(kv["src"].c_str());
    if (kv["src"].empty() || src < 0 || src > (int)Source::Task) return false;
    c.e.src = (Source)src; c.e.name = Wide(name); c.e.command = Wide(cmd); c.when = Wide(when); c.sddl = Wide(sddl);
    c.e.needsAdmin = Shared(c.e);
    c.type = strtoul(kv["type"].c_str(), nullptr, 10); c.attrs = strtoul(kv["attrs"].c_str(), nullptr, 10); c.logon = atoi(kv["logon"].c_str());
    c.hasMark = kv.count("marktype") != 0;
    if (c.hasMark) { c.markType = strtoul(kv["marktype"].c_str(), nullptr, 10); if (!Unhex(kv["mark"], c.mark)) return false; }
    // Only what Remove() can have written: one plain value, one shortcut or one task.
    const bool folder = c.e.src == Source::FolderUser || c.e.src == Source::FolderCommon;
    if (c.e.name.empty() || c.e.name.find(L'\0') != std::wstring::npos) return false;
    if (folder) return c.e.name.find_first_of(L"\\/:") == std::wstring::npos && Lower(c.e.name).ends_with(L".lnk");
    if (c.e.src == Source::Task) return c.e.name[0] == L'\\' && !WindowsTask(c.e);
    return c.type == REG_SZ || c.type == REG_EXPAND_SZ;
}

std::wstring CopyDir() { std::wstring d = Settings::Dir(); return d.empty() ? d : d + L"\\inicio"; }

bool ReadAll(HANDLE h, std::vector<BYTE>& out) {
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > (8 << 20)) return false;
    out.resize((size_t)sz.QuadPart); DWORD n = 0;
    return ReadFile(h, out.data(), (DWORD)out.size(), &n, nullptr) && n == out.size();
}

// A copy that is put back with administrator rights must have been written with them: the folder is
// the user's, and any program of theirs could leave a file there.
bool AdminOnly(HANDLE h) {
    PSID owner = nullptr; PACL acl = nullptr; PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr, &acl, nullptr, &sd) != ERROR_SUCCESS) return false;
    auto admin = [](PSID s) { return IsWellKnownSid(s, WinBuiltinAdministratorsSid) || IsWellKnownSid(s, WinLocalSystemSid); };
    bool ok = owner && acl && admin(owner);
    for (DWORD i = 0; ok && i < acl->AceCount; ++i) {
        ACCESS_ALLOWED_ACE* a = nullptr;
        if (!GetAce(acl, i, (void**)&a)) ok = false;
        else if (a->Header.AceType == ACCESS_ALLOWED_ACE_TYPE) ok = admin(&a->SidStart) || !(a->Mask & (FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL));
        else if (a->Header.AceType != ACCESS_DENIED_ACE_TYPE) ok = false;
    }
    LocalFree(sd);
    return ok;
}

DWORD LoadCopy(const std::wstring& file, Copy& c) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | READ_CONTROL, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    std::vector<BYTE> b;
    DWORD r = ReadAll(h, b) && Parse(std::string((const char*)b.data(), b.size()), c) ? 0 : ERROR_FILE_CORRUPT;
    if (!r && c.e.needsAdmin && Sys::IsElevated() && !AdminOnly(h)) r = ERROR_INVALID_OWNER;
    CloseHandle(h);
    return r;
}

DWORD SaveCopy(const Copy& c, std::wstring& file) {
    std::wstring dir = CopyDir();
    if (dir.empty()) return ERROR_PATH_NOT_FOUND;
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return GetLastError();
    SECURITY_ATTRIBUTES sa{ sizeof(sa) }; PSECURITY_DESCRIPTOR sd = nullptr;
    if (c.e.needsAdmin && Sys::IsElevated()) {
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAD:P(A;;FA;;;BA)(A;;FA;;;SY)(A;;FR;;;AU)", SDDL_REVISION_1, &sd, nullptr)) return GetLastError();
        sa.lpSecurityDescriptor = sd;
    }
    SYSTEMTIME t; GetLocalTime(&t);
    HANDLE h = INVALID_HANDLE_VALUE; DWORD err = 0;
    for (int i = 0; i < 100; ++i) {
        wchar_t n[64]; swprintf_s(n, L"\\%04d%02d%02d-%02d%02d%02d-%02d.lcstart", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, i);
        file = dir + n;
        h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, sd ? &sa : nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        err = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        if (err != ERROR_FILE_EXISTS) break;
    }
    if (sd) LocalFree(sd);
    if (err) return err;
    const std::string s = Serialize(c); DWORD n = 0;
    if (!WriteFile(h, s.data(), (DWORD)s.size(), &n, nullptr) || n != s.size() || !FlushFileBuffers(h)) { err = GetLastError(); if (!err) err = ERROR_WRITE_FAULT; }
    CloseHandle(h);
    Copy back;   // it has to be readable, and say the same
    if (!err && (err = LoadCopy(file, back)) == 0 && Serialize(back) != s) err = ERROR_CRC;
    if (err) DeleteFileW(file.c_str());
    return err;
}

DWORD Win32(HRESULT hr) { return SUCCEEDED(hr) ? 0 : HRESULT_FACILITY(hr) == FACILITY_WIN32 ? HRESULT_CODE(hr) : (DWORD)hr; }
struct Com { HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); ~Com() { if (SUCCEEDED(hr)) CoUninitialize(); } };

DWORD QueryRaw(HKEY root, const std::wstring& key, REGSAM view, const std::wstring& name, DWORD& type, std::vector<BYTE>& data) {
    HKEY k; LONG r = RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | view, &k);
    if (r) return (DWORD)r;
    DWORD n = 0;
    r = RegQueryValueExW(k, name.c_str(), nullptr, &type, nullptr, &n);
    if (!r) { data.resize(n); r = RegQueryValueExW(k, name.c_str(), nullptr, &type, data.data(), &n); data.resize(n); }
    RegCloseKey(k);
    return (DWORD)r;
}
DWORD SetRaw(HKEY root, const std::wstring& key, REGSAM view, const std::wstring& name, DWORD type, const std::vector<BYTE>& data) {
    HKEY k; LONG r = RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE | view, nullptr, &k, nullptr);
    if (r) return (DWORD)r;
    r = RegSetValueExW(k, name.c_str(), 0, type, data.data(), (DWORD)data.size());
    RegCloseKey(k);
    return (DWORD)r;
}
DWORD DeleteRaw(HKEY root, const std::wstring& key, REGSAM view, const std::wstring& name) {
    HKEY k; LONG r = RegOpenKeyExW(root, key.c_str(), 0, KEY_SET_VALUE | view, &k);
    if (r) return (DWORD)r;
    r = RegDeleteValueW(k, name.c_str());
    RegCloseKey(k);
    return (DWORD)r;
}

// The folder of a task and the task's own name. create: makes the folder when it is gone.
ComPtr<ITaskFolder> TaskFolderOf(const std::wstring& path, std::wstring& name, bool create = false) {
    ComPtr<ITaskFolder> f, top; ComPtr<ITaskService> svc;
    svc.Attach(TaskService());
    size_t k = path.find_last_of(L'\\');
    if (!svc || k == std::wstring::npos) return f;
    name = path.substr(k + 1);
    std::wstring dir = k ? path.substr(0, k) : L"\\";
    if (FAILED(svc->GetFolder(_bstr_t(dir.c_str()), &f)) && create && SUCCEEDED(svc->GetFolder(_bstr_t(L"\\"), &top)))
        top->CreateFolder(_bstr_t(dir.c_str()), _variant_t(), &f);
    return f;
}
bool TaskAllowed(const Entry& e) { return g_testRoot.empty() ? !WindowsTask(e) : e.name.compare(0, 13, L"\\LeafCoreTest") == 0; }

// The entry as it is now, with everything needed to put it back. 0, or ERROR_FILE_NOT_FOUND when it is gone.
DWORD ReadNow(const Entry& e, Copy& c) {
    c = {}; c.e.src = e.src; c.e.name = e.name; c.e.needsAdmin = Shared(e);
    HKEY root; std::wstring key; REGSAM view = 0;
    if (RunSlot(e.src, root, key, view)) {
        if (DWORD r = QueryRaw(root, key, view, e.name, c.type, c.data)) return r;
        if (c.type != REG_SZ && c.type != REG_EXPAND_SZ) return ERROR_INVALID_DATATYPE;
        std::wstring v = Wide(c.data);
        c.e.command = v.substr(0, wcsnlen(v.c_str(), v.size()));
    } else if (e.src == Source::Task) {
        if (!TaskAllowed(e)) return ERROR_NOT_SUPPORTED;
        std::wstring name; ComPtr<IRegisteredTask> t; ComPtr<ITaskDefinition> def;
        ComPtr<ITaskFolder> f = TaskFolderOf(e.name, name);
        if (!f) return ERROR_FILE_NOT_FOUND;
        if (HRESULT hr = f->GetTask(_bstr_t(name.c_str()), &t); FAILED(hr)) return Win32(hr);
        BSTR xml = nullptr, sd = nullptr;
        if (HRESULT hr = t->get_Xml(&xml); FAILED(hr)) return Win32(hr);
        c.data.assign((BYTE*)xml, (BYTE*)xml + SysStringByteLen(xml)); SysFreeString(xml);
        if (HRESULT hr = t->GetSecurityDescriptor(DACL_SECURITY_INFORMATION, &sd); FAILED(hr)) return Win32(hr);
        c.sddl = sd ? sd : L""; SysFreeString(sd);
        if (HRESULT hr = t->get_Definition(&def); FAILED(hr)) return Win32(hr);
        c.logon = TaskProgram(def.Get(), c.e);
    } else {
        std::wstring dir = FolderOf(e.src), p = dir + L"\\" + e.name;
        if (dir.empty() || e.name.find_first_of(L"\\/:") != std::wstring::npos) return ERROR_INVALID_NAME;
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_PATH_NOT_FOUND ? ERROR_FILE_NOT_FOUND : GetLastError();
        const bool ok = ReadAll(h, c.data);
        CloseHandle(h);
        if (!ok) return ERROR_READ_FAULT;
        c.attrs = GetFileAttributesW(p.c_str());
        c.e.command = LinkCommand(p);
        c.e.restorable = Lower(e.name).ends_with(L".lnk");
    }
    if (ApprovedSlot(e, root, key)) {
        DWORD r = QueryRaw(root, key, 0, e.name, c.markType, c.mark);
        c.hasMark = r == 0;
        if (r && r != ERROR_FILE_NOT_FOUND) return r;
    }
    return 0;
}

DWORD DropMark(const Entry& e) {
    HKEY root; std::wstring key;
    DWORD r = ApprovedSlot(e, root, key) ? DeleteRaw(root, key, 0, e.name) : 0;
    return r == ERROR_FILE_NOT_FOUND ? 0 : r;
}

DWORD PutBack(const Copy& c) {   // the mark first: a disabled entry must not come back enabled, not even for a moment
    HKEY root; std::wstring key; REGSAM view = 0;
    if (c.hasMark && ApprovedSlot(c.e, root, key)) if (DWORD r = SetRaw(root, key, 0, c.e.name, c.markType, c.mark)) return r;
    DWORD r = 0;
    if (RunSlot(c.e.src, root, key, view)) r = SetRaw(root, key, view, c.e.name, c.type, c.data);
    else if (c.e.src == Source::Task) {
        if (!TaskAllowed(c.e)) return ERROR_NOT_SUPPORTED;
        std::wstring name; ComPtr<IRegisteredTask> t;
        ComPtr<ITaskFolder> f = TaskFolderOf(c.e.name, name, true);
        r = !f ? ERROR_PATH_NOT_FOUND : Win32(f->RegisterTask(_bstr_t(name.c_str()), _bstr_t(Wide(c.data).c_str()), TASK_CREATE, _variant_t(), _variant_t(),
                                                              (TASK_LOGON_TYPE)c.logon, _variant_t(), &t));
        BSTR sd = nullptr;   // its permissions, only when they are not the ones a new task gets
        if (!r && SUCCEEDED(t->GetSecurityDescriptor(DACL_SECURITY_INFORMATION, &sd)) && c.sddl != (sd ? sd : L"")) r = Win32(t->SetSecurityDescriptor(_bstr_t(c.sddl.c_str()), TASK_DONT_ADD_PRINCIPAL_ACE));
        SysFreeString(sd);
    } else {
        std::wstring p = FolderOf(c.e.src) + L"\\" + c.e.name; DWORD n = 0;
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) r = GetLastError();
        else {
            const bool ok = WriteFile(h, c.data.data(), (DWORD)c.data.size(), &n, nullptr) && n == c.data.size() && FlushFileBuffers(h);
            CloseHandle(h);
            if (!ok) { DeleteFileW(p.c_str()); r = ERROR_WRITE_FAULT; }
            else if (c.attrs & ~FILE_ATTRIBUTE_NORMAL) SetFileAttributesW(p.c_str(), c.attrs);
        }
    }
    if (r && c.hasMark) DropMark(c.e);
    return r;
}
}

Presence Judge(UINT driveType, DWORD err) {
    return !err ? Presence::Present : driveType == DRIVE_FIXED && Gone(err) ? Presence::Missing : Presence::Unknown;
}

Located Locate(const std::wstring& command, bool shared) {
    Located r;
    const std::wstring raw = Lower(command);
    std::wstring cmd(ExpandEnvironmentStringsW(command.c_str(), nullptr, 0), L'\0'), file, args;
    cmd.resize(wcsnlen(cmd.data(), ExpandEnvironmentStringsW(command.c_str(), cmd.data(), (DWORD)cmd.size())));
    cmd = Trimmed(cmd);
    if (!Updater::SplitCommand(cmd, file, args)) return r;
    // A variable without a value, or one that is another folder for each user.
    const bool vague = std::count(file.begin(), file.end(), L'%') > 1
        || (shared && Has(raw, { L"%appdata%", L"%localappdata%", L"%userprofile%", L"%homepath%", L"%username%", L"%temp%", L"%tmp%", L"%onedrive%" }));
    const bool pf = Has(raw, { L"%programfiles%", L"%commonprogramfiles%" }), quoted = cmd[0] == L'"';
    r.target = file;
    if (Rooted(file)) r.state = Presence::Missing;   // unless something below says otherwise
    DWORD err = 0, whole = Attributes(quoted && args.empty() ? file : cmd, err);
    if (!err && Rooted(file) && (whole & FILE_ATTRIBUTE_DIRECTORY)) { r.state = Presence::Present; r.target = quoted ? file : cmd; return r; }   // opens a folder
    // Without quotes Windows tries every cut at a space: "C:\A", "C:\A B", "C:\A B\c.exe"...
    for (size_t at = quoted ? cmd.size() : cmd.find(L' ');; at = cmd.find(L' ', at + 1)) {
        const std::wstring cand = quoted ? file : cmd.substr(0, at);
        const bool named = cand.find_first_of(L"\\/") == std::wstring::npos;
        if (!cand.empty() && cand.find_first_of(L"\"<>|?*") == std::wstring::npos && cand.find(L':', 2) == std::wstring::npos) {
            std::wstring found = named ? FindByName(cand, L".exe") : L"";
            Presence p = named ? found.empty() ? Presence::Unknown : Presence::Present : ProbeProgram(cand, pf);
            if (p == Presence::Present) {
                r.state = p; r.target = named ? found : cand;
                if (!quoted) args = at == std::wstring::npos ? L"" : Trimmed(cmd.substr(at));
                break;
            }
            if (p == Presence::Unknown) r.state = p;
        } else if (quoted) r.state = Presence::Unknown;
        if (quoted || at == std::wstring::npos) break;
    }
    if (r.state == Presence::Present)
        if (std::wstring in = HostedFile(r.target, args); !in.empty()) {
            const bool dll = Lower(PathFindFileNameW(r.target.c_str())).rfind(L"rundll32", 0) == 0;
            if (dll && in.find_first_of(L"\\/") == std::wstring::npos) {
                std::wstring f = FindByName(in, L".dll");
                r.state = f.empty() ? Presence::Unknown : Presence::Present; r.target = f.empty() ? in : f;
            } else if (dll || Rooted(in) || in.compare(0, 2, L"\\\\") == 0) {
                r.state = ProbeProgram(in, pf); r.target = in;
                if (dll && r.state == Presence::Missing && ProbeFile(in + L".dll") == Presence::Present) r.state = Presence::Present;
            }
        }
    if (r.state == Presence::Missing && vague) r.state = Presence::Unknown;
    return r;
}

std::wstring ResolveTarget(const std::wstring& command) { return Locate(command).target; }

const wchar_t* PathHint(const std::wstring& target, bool signedOk) { return WhyText(PathWhy(target, signedOk), true); }

void Flag(std::vector<Entry>& list) {
    std::map<std::wstring, int> same;
    for (auto& e : list) if (e.exists && e.enabled) ++same[Lower(e.target)];
    const std::wstring marks = Settings::Get(kReviewed);
    for (auto& e : list) {
        // A dead entry is one also when it is off; the other warnings are about what does start.
        e.why = e.presence == Presence::Missing ? Why::Missing : !e.enabled ? Why::None : e.presence == Presence::Unknown ? Why::Unknown : PathWhy(e.target, e.signedOk);
        if (e.why == Why::None && e.enabled && e.src != Source::Task && same[Lower(e.target)] > 1) e.why = Why::Duplicate;
        e.suspicious = WhyText(e.why, !e.target.empty());
        e.removable = e.why == Why::Missing && e.restorable && !WindowsTask(e);
        e.reviewed = e.why != Why::None && marks.find(Mark(e)) != std::wstring::npos;
        e.security = Has(Lower(e.name + L"\n" + e.command + L"\n" + e.publisher), { L"bitdefender", L"kaspersky", L"\\eset", L"eset ", L"avast", L"\\avg", L"avg ", L"norton",
            L"mcafee", L"malwarebytes", L"sophos", L"trend micro", L"defender", L"securityhealth", L"antivirus", L"crowdstrike", L"sentinelone", L"avira", L"f-secure", L"panda security" });
    }
}

bool SetReviewed(Entry& e, bool on) {
    std::wstring v = Settings::Get(kReviewed), m = Mark(e);
    if (size_t k = v.find(m); k != std::wstring::npos) v.erase(k, m.size());
    if (on) v += m;
    if (!Settings::Set(kReviewed, v)) return false;
    e.reviewed = on;
    return true;
}

std::wstring Where(const Entry& e) {
    HKEY root; std::wstring key; REGSAM view = 0;
    if (e.src == Source::Task) return e.name;
    if (!RunSlot(e.src, root, key, view)) return FolderOf(e.src) + L"\\" + e.name;
    if (view == KEY_WOW64_32KEY) key.insert(wcslen(L"Software\\"), L"WOW6432Node\\");
    return (root == HKEY_LOCAL_MACHINE ? L"HKEY_LOCAL_MACHINE\\" : L"HKEY_CURRENT_USER\\") + key;
}

Removal Remove(const Entry& e) {
    Removal r;
#ifdef WT_TEST_HOOKS
    wchar_t dry[8];   // UI tests: the flow runs, nothing is written
    if (g_testRoot.empty() && GetEnvironmentVariableW(L"WT_TEST_STARTUP_DRYRUN", dry, 8)) { Sleep(300); return r; }
#endif
    Com com;
    auto stop = [&](Removal::Step s, DWORD err) { r.step = s; r.err = err; return r; };
    Copy c;
    if (DWORD err = ReadNow(e, c)) return stop(err == ERROR_NOT_SUPPORTED ? Removal::NotAllowed : Removal::Changed, err);
    if (c.e.command != e.command) return stop(Removal::Changed, 0);
    if (!c.e.restorable || WindowsTask(e)) return stop(Removal::NotAllowed, 0);
    if (Locate(c.e.command, Shared(e)).state != Presence::Missing) return stop(Removal::Found, 0);
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t w[32]; swprintf_s(w, L"%04d-%02d-%02d %02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    c.when = w;
    if (DWORD err = SaveCopy(c, r.file)) { r.file.clear(); return stop(Removal::Backup, err); }

    HKEY root; std::wstring key; REGSAM view = 0; DWORD err = 0;
    if (RunSlot(e.src, root, key, view)) err = DeleteRaw(root, key, view, e.name);
    else if (e.src == Source::Task) {
        std::wstring name; ComPtr<ITaskFolder> f = TaskFolderOf(e.name, name);
        err = f ? Win32(f->DeleteTask(_bstr_t(name.c_str()), 0)) : ERROR_FILE_NOT_FOUND;
    } else {
        std::wstring p = FolderOf(e.src) + L"\\" + e.name;
        if (c.attrs & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (!DeleteFileW(p.c_str())) { err = GetLastError(); SetFileAttributesW(p.c_str(), c.attrs); }
    }
    if (!err && (err = DropMark(e)) != 0) PutBack(c);   // all or nothing
    if (!err) { Copy left; DWORD now = ReadNow(e, left); if (now != ERROR_FILE_NOT_FOUND) err = now ? now : ERROR_CAN_NOT_COMPLETE; }   // is it really gone?
    if (!err) return r;
    Copy left;
    if (ReadNow(e, left) == 0) { DeleteFileW(r.file.c_str()); r.file.clear(); }   // still there: the copy is of no use
    return stop(Removal::Delete, err);
}

std::vector<Saved> ListSaved() {
    std::vector<Saved> out;
    std::wstring dir = CopyDir();
    WIN32_FIND_DATAW f;
    HANDLE h = dir.empty() ? INVALID_HANDLE_VALUE : FindFirstFileW((dir + L"\\*.lcstart").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        Copy c; std::wstring p = dir + L"\\" + f.cFileName;
        if (LoadCopy(p, c) == 0) out.push_back({ p, c.when, c.e });
    } while (FindNextFileW(h, &f));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.file > b.file; });
    return out;
}

DWORD Restore(const std::wstring& file) {
    Com com;
    Copy c, now;
    if (DWORD r = LoadCopy(file, c)) return r;
    DWORD r = ReadNow(c.e, now);
    if (r == 0) return ERROR_ALREADY_EXISTS;
    if (r != ERROR_FILE_NOT_FOUND) return r;
    if ((r = PutBack(c)) != 0) return r;
    if ((r = ReadNow(c.e, now)) != 0) return r;
    if (now.e.command != c.e.command || now.hasMark != c.hasMark || now.mark != c.mark || (c.e.src != Source::Task && now.data != c.data)) return ERROR_CRC;
    DeleteFileW(file.c_str());
    return 0;
}

std::vector<Entry> List() {
    std::vector<Entry> out;
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (Source s : { Source::RunUser, Source::RunMachine, Source::RunMachine32, Source::RunOnceUser, Source::RunOnceMachine }) ReadRun(s, out);
    for (Source s : { Source::FolderUser, Source::FolderCommon }) ReadFolder(s, out);
    if (ITaskService* svc = g_testRoot.empty() ? TaskService() : nullptr) {
        ITaskFolder* root = nullptr;
        if (SUCCEEDED(svc->GetFolder(_bstr_t(L"\\"), &root))) { ReadTasks(root, out, 0); root->Release(); }
        svc->Release();
    }
    std::map<std::wstring, uint32_t> delays = BootDelays();
    for (auto& e : out) {
        if (e.src != Source::Task && !e.readOnly) {
            HKEY root; std::wstring key;
            if (ApprovedSlot(e, root, key)) e.enabled = ApprovedEnabled(ReadBinary(root, key, e.name));
        }
        if (e.target.empty()) { Located l = Locate(e.command, Shared(e)); e.target = l.target; e.presence = l.state; }
        e.exists = e.presence == Presence::Present;
        if (e.exists) {
            std::wstring signer;
            e.signedOk = Signature(e.target, signer);
            e.publisher = !signer.empty() ? signer : CompanyName(e.target);
        }
        std::wstring lp = Lower(e.publisher);
        e.microsoftOrDriver = lp.find(L"microsoft") != std::wstring::npos;
        for (const wchar_t* k : { L"realtek", L"synaptics", L"elan", L"nvidia", L"advanced micro devices", L"intel", L"conexant", L"dolby", L"waves",
                                  L"bitdefender", L"kaspersky", L"eset", L"avast", L"avg ", L"norton", L"mcafee", L"malwarebytes", L"sophos", L"trend micro" })
            if (lp.find(k) != std::wstring::npos) e.microsoftOrDriver = true;
        // The program itself, or the one a launcher starts ("Update.exe --processStart Discord.exe").
        auto d = delays.find(Lower(PathFindFileNameW(e.target.c_str())));
        if (d == delays.end()) {
            std::wstring c = Lower(e.command);
            for (size_t at = c.find(L".exe"); at != std::wstring::npos && d == delays.end(); at = c.find(L".exe", at + 4)) {
                size_t b = c.find_last_of(L" \\\"/", at);
                d = delays.find(c.substr(b == std::wstring::npos ? 0 : b + 1, at + 4 - (b == std::wstring::npos ? 0 : b + 1)));
            }
        }
        if (e.exists && d != delays.end()) {
            e.delayMs = d->second;
            e.impact = d->second >= 1000 ? Impact::High : d->second >= 300 ? Impact::Medium : Impact::Low;
        }
    }
    Flag(out);
    std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    if (SUCCEEDED(co)) CoUninitialize();
    return out;
}

DWORD SetEnabled(const Entry& e, bool enable) {
    if (e.readOnly) return ERROR_NOT_SUPPORTED;
#ifdef WT_TEST_HOOKS
    wchar_t dry[8];   // UI tests: the flow runs, nothing is written
    if (g_testRoot.empty() && GetEnvironmentVariableW(L"WT_TEST_STARTUP_DRYRUN", dry, 8)) { Sleep(300); return 0; }
#endif
    if (e.src == Source::Task) {
        if (!g_testRoot.empty()) return ERROR_NOT_SUPPORTED;
        HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        DWORD err = ERROR_NOT_FOUND;
        if (ITaskService* svc = TaskService()) {
            std::wstring folder = e.name.substr(0, e.name.find_last_of(L'\\')), name = e.name.substr(e.name.find_last_of(L'\\') + 1);
            ITaskFolder* f = nullptr;
            if (SUCCEEDED(svc->GetFolder(_bstr_t(folder.empty() ? L"\\" : folder.c_str()), &f))) {
                IRegisteredTask* t = nullptr;
                if (SUCCEEDED(f->GetTask(_bstr_t(name.c_str()), &t))) {
                    HRESULT hr = t->put_Enabled(enable ? VARIANT_TRUE : VARIANT_FALSE);
                    err = SUCCEEDED(hr) ? 0 : HRESULT_FACILITY(hr) == FACILITY_WIN32 ? HRESULT_CODE(hr) : ERROR_ACCESS_DENIED;
                    t->Release();
                }
                f->Release();
            }
            svc->Release();
        }
        if (SUCCEEDED(co)) CoUninitialize();
        return err;
    }
    HKEY root; std::wstring key;
    if (!ApprovedSlot(e, root, key)) return ERROR_NOT_SUPPORTED;
    HKEY k;
    LONG r = RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE | (root == HKEY_LOCAL_MACHINE ? KEY_WOW64_64KEY : 0), nullptr, &k, nullptr);
    if (r != ERROR_SUCCESS) return (DWORD)r;
    std::vector<uint8_t> v = ApprovedValue(enable);
    r = RegSetValueExW(k, e.name.c_str(), 0, REG_BINARY, v.data(), (DWORD)v.size());
    RegCloseKey(k);
    return (DWORD)r;
}

int MatchApp(const Entry& e, const std::vector<Updater::InstalledApp>& apps) {
    auto dirOf = [](const std::wstring& p) { size_t k = p.find_last_of(L'\\'); return k == std::wstring::npos ? std::wstring() : p.substr(0, k); };
    auto under = [](const std::wstring& path, const std::wstring& dir) { return dir.size() >= 4 && path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0 && path[dir.size()] == L'\\'; };
    auto alnum = [](const std::wstring& s) { std::wstring r; for (wchar_t c : s) if (iswalnum(c)) r += (wchar_t)towlower(c); return r; };
    std::wstring t = Lower(e.target);
    int best = -1; size_t bestLen = 0;
    size_t wa = t.find(L"\\windowsapps\\");
    if (wa != std::wstring::npos) {                  // 0) Store package: its folder is the package full name
        // Family = name + publisher id: the Run entry may still point to an older version's folder.
        auto family = [](const std::wstring& full) { size_t u = full.find(L'_'), p = full.rfind(L"__");
                                                     return u == std::wstring::npos || p == std::wstring::npos ? full : full.substr(0, u) + L"|" + full.substr(p + 2); };
        std::wstring pkg = t.substr(wa + 13); pkg = family(pkg.substr(0, pkg.find(L'\\')));
        for (size_t i = 0; i < apps.size(); ++i) if (apps[i].store && !apps[i].essential && family(Lower(apps[i].subkey)) == pkg) return (int)i;
        return -1;
    }
    wchar_t wd[MAX_PATH]; std::wstring win = GetWindowsDirectoryW(wd, MAX_PATH) ? Lower(wd) : L"c:\\windows";
    if (!t.empty()) {
        for (size_t i = 0; i < apps.size(); ++i) {   // 1) inside the install folder (the deepest one wins)
            if (apps[i].essential || apps[i].store) continue;
            std::wstring loc = Lower(apps[i].location);
            while (!loc.empty() && (loc.back() == L'\\' || loc.back() == L'"')) loc.pop_back();
            if (!loc.empty() && loc[0] == L'"') loc.erase(0, 1);
            if (std::count(loc.begin(), loc.end(), L'\\') >= 2 && under(t, loc) && loc.size() > bestLen) { best = (int)i; bestLen = loc.size(); }
        }
        if (best >= 0) return best;
        std::wstring td = dirOf(t);
        bool shared = false;
        for (size_t i = 0; i < apps.size(); ++i) {   // 2) the uninstaller sits in the program's folder
            if (apps[i].essential || apps[i].store) continue;
            std::wstring file, args;
            if (!Updater::SplitCommand(apps[i].uninstall, file, args)) continue;
            std::wstring ud = Lower(dirOf(file));
            if (std::count(ud.begin(), ud.end(), L'\\') < 2 || ud == win || under(ud, win) || !(td == ud || under(td, ud)) || ud.size() < bestLen) continue;
            shared = ud.size() == bestLen;           // e.g. every Steam game uninstalls through steam.exe
            best = (int)i; bestLen = ud.size();
        }
        if (best >= 0 && !shared) return best;
        best = -1;
    }
    std::wstring n = e.name;                         // 3) same name, ignoring spaces and case
    size_t k = n.find_last_of(L'\\'); if (k != std::wstring::npos) n = n.substr(k + 1);
    if (e.src == Source::FolderUser || e.src == Source::FolderCommon) { size_t d = n.find_last_of(L'.'); if (d != std::wstring::npos && d > 0) n.resize(d); }
    n = alnum(n);
    if (n.size() < 4) return -1;
    for (size_t i = 0; i < apps.size(); ++i) {
        if (apps[i].essential || apps[i].store || alnum(apps[i].name) != n) continue;
        if (best >= 0) return -1;                    // ambiguous
        best = (int)i;
    }
    return best;
}

}
