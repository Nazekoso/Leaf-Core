#include "StartupEngine.h"
#include "UpdaterEngine.h"
#include "../core/Sys.h"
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
std::wstring g_testRoot;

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

void ReadRun(HKEY root, const wchar_t* key, REGSAM view, Source src, std::vector<Entry>& out) {
    HKEY k;
    if (RegOpenKeyExW(root, key, 0, KEY_READ | view, &k) != ERROR_SUCCESS) return;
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
        e.needsAdmin = root == HKEY_LOCAL_MACHINE;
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

void ReadFolder(const GUID& id, Source src, std::vector<Entry>& out) {
    std::wstring dir = Sys::KnownFolder(id);
    if (dir.empty()) return;
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (f.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN)) continue;   // desktop.ini is hidden
        Entry e; e.src = src; e.name = f.cFileName; e.needsAdmin = src == Source::FolderCommon;
        std::wstring full = dir + L"\\" + f.cFileName;
        if (Lower(PathFindExtensionW(f.cFileName)) == L".lnk") {
            std::wstring args;
            e.target = ResolveLink(full, args);
            e.command = e.target.empty() ? full : L"\"" + e.target + L"\"" + (args.empty() ? L"" : L" " + args);
        } else { e.command = full; e.target = full; }
        out.push_back(std::move(e));
    } while (FindNextFileW(h, &f));
    FindClose(h);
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
                    IActionCollection* acts = nullptr;
                    if (SUCCEEDED(def->get_Actions(&acts))) {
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

void SetTestRoot(const std::wstring& root) { g_testRoot = root; }

bool ApprovedEnabled(const std::vector<uint8_t>& v) { return v.empty() || (v[0] & 1) == 0; }

std::vector<uint8_t> ApprovedValue(bool enabled) {
    std::vector<uint8_t> v(12, 0);
    v[0] = enabled ? 0x02 : 0x03;
    if (!enabled) { FILETIME ft; GetSystemTimeAsFileTime(&ft); memcpy(&v[4], &ft, sizeof(ft)); }   // when it was disabled, like Task Manager
    return v;
}

std::wstring ResolveTarget(const std::wstring& command) {
    std::wstring file, args;
    if (!Updater::SplitCommand(command, file, args) || file.empty()) return L"";
    wchar_t ex[MAX_PATH * 2];
    if (ExpandEnvironmentStringsW(file.c_str(), ex, MAX_PATH * 2)) file = ex;
    // rundll32 / cmd wrappers: the interesting program is the first argument.
    std::wstring base = Lower(PathFindFileNameW(file.c_str()));
    if ((base == L"rundll32.exe" || base == L"rundll32") && !args.empty()) {
        std::wstring dll = args.substr(0, args.find(L','));
        std::wstring f2, a2;
        if (Updater::SplitCommand(dll, f2, a2) && ExpandEnvironmentStringsW(f2.c_str(), ex, MAX_PATH * 2)) file = ex;
    }
    if (file.find(L'\\') == std::wstring::npos) {
        wchar_t found[MAX_PATH];
        if (SearchPathW(nullptr, file.c_str(), L".exe", MAX_PATH, found, nullptr)) file = found;
    }
    return file;
}

const wchar_t* PathHint(const std::wstring& target, bool signedOk) {
    std::wstring t = Lower(target);
    std::wstring temp = Env(L"TEMP");
    if ((!temp.empty() && t.rfind(temp + L"\\", 0) == 0) || t.find(L"\\temp\\") != std::wstring::npos)
        return L"Se ejecuta desde una carpeta temporal.";
    std::wstring appdata = Env(L"APPDATA"), local = Env(L"LOCALAPPDATA"), pd = Env(L"ProgramData");
    bool data = (!appdata.empty() && t.rfind(appdata + L"\\", 0) == 0) || (!local.empty() && t.rfind(local + L"\\", 0) == 0) || (!pd.empty() && t.rfind(pd + L"\\", 0) == 0);
    if (data && !signedOk) return L"Programa sin firma digital en una carpeta de datos de usuario.";
    return nullptr;
}

std::vector<Entry> List() {
    std::vector<Entry> out;
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ReadRun(HKEY_CURRENT_USER, kRun, 0, Source::RunUser, out);
    ReadRun(HKEY_LOCAL_MACHINE, kRun, KEY_WOW64_64KEY, Source::RunMachine, out);
    ReadRun(HKEY_LOCAL_MACHINE, kRun, KEY_WOW64_32KEY, Source::RunMachine32, out);
    ReadRun(HKEY_CURRENT_USER, kRunOnce, 0, Source::RunOnceUser, out);
    ReadRun(HKEY_LOCAL_MACHINE, kRunOnce, KEY_WOW64_64KEY, Source::RunOnceMachine, out);
    ReadFolder(FOLDERID_Startup, Source::FolderUser, out);
    ReadFolder(FOLDERID_CommonStartup, Source::FolderCommon, out);
    if (ITaskService* svc = TaskService()) {
        ITaskFolder* root = nullptr;
        if (SUCCEEDED(svc->GetFolder(_bstr_t(L"\\"), &root))) { ReadTasks(root, out, 0); root->Release(); }
        svc->Release();
    }
    std::map<std::wstring, uint32_t> delays = BootDelays();
    std::map<std::wstring, int> seenTargets;
    for (auto& e : out) {
        if (e.src != Source::Task && !e.readOnly) {
            HKEY root; std::wstring key;
            if (ApprovedSlot(e, root, key)) e.enabled = ApprovedEnabled(ReadBinary(root, key, e.name));
        }
        if (e.target.empty()) e.target = ResolveTarget(e.command);
        e.exists = !e.target.empty() && GetFileAttributesW(e.target.c_str()) != INVALID_FILE_ATTRIBUTES;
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
        if (e.exists) ++seenTargets[Lower(e.target)];
    }
    for (auto& e : out) {
        if (!e.exists) e.suspicious = e.target.empty() ? L"No se pudo determinar qué programa ejecuta." : L"El programa que ejecuta ya no existe.";
        else if (const wchar_t* h = PathHint(e.target, e.signedOk)) e.suspicious = h;
        else if (seenTargets[Lower(e.target)] > 1 && e.src != Source::Task) e.suspicious = L"El mismo programa se inicia desde más de una entrada.";
    }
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
