// Engine self-tests. Everything runs inside a private sandbox under %TEMP%; no real data is touched.
#include "../src/core/Common.h"
#include "../src/core/Settings.h"
#include "../src/core/Sys.h"
#include "../src/modules/CleanerEngine.h"
#include "../src/modules/UpdaterEngine.h"
#include "../src/modules/AppsEngine.h"
#include "../src/modules/AdviceEngine.h"
#include "../src/modules/StartupEngine.h"
#include "../src/modules/SystemEngine.h"
#include "../src/modules/CpuTempEngine.h"
#include "../src/modules/DrivesEngine.h"
#include "../src/modules/DriveToolsEngine.h"
#include "../src/modules/FixesEngine.h"
#include "../src/modules/MemoryEngine.h"
#include "../src/modules/NetEngine.h"
#include "../src/modules/SelfUpdateEngine.h"
#include "../src/core/Version.h"
#include "../src/modules/LeafMotion.h"
#include "../src/core/Lang.h"
#include "../src/ui/Ui.h"
#include <shlobj.h>
#include <winioctl.h>
#include <cstdio>
#include <set>
#include <tlhelp32.h>
#include <msi.h>
#include <sddl.h>
#include <shellapi.h>
#include <winrt/Windows.Foundation.h>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; wprintf(L"  FAIL %S:%d  %S\n", __FILE__, __LINE__, #c); } else wprintf(L"  ok   %S\n", #c); } while (0)

static void WriteFile(const std::wstring& p, size_t n) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    std::string data(n, 'x'); DWORD w;
    ::WriteFile(h, data.data(), (DWORD)n, &w, nullptr);
    CloseHandle(h);
}
static bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

static void RemoveTree(const std::wstring& dir) {
    Sys::Run(L"cmd.exe", L"/c rd /s /q \"" + dir + L"\"", [](auto&, bool) {});
}

static void TestCleaner(const std::wstring& box) {
    wprintf(L"[cleaner]\n");
    std::wstring temp = box + L"\\Temp", precious = box + L"\\precious";
    CreateDirectoryW(temp.c_str(), nullptr);
    CreateDirectoryW(precious.c_str(), nullptr);
    WriteFile(precious + L"\\keep.txt", 10);
    WriteFile(temp + L"\\a.txt", 100);
    WriteFile(temp + L"\\ro.txt", 50);
    SetFileAttributesW((temp + L"\\ro.txt").c_str(), FILE_ATTRIBUTE_READONLY);
    CreateDirectoryW((temp + L"\\sub").c_str(), nullptr);
    CreateDirectoryW((temp + L"\\sub\\deep").c_str(), nullptr);
    WriteFile(temp + L"\\sub\\deep\\x.bin", 4096);
    CreateDirectoryW((temp + L"\\busy").c_str(), nullptr);
    WriteFile(temp + L"\\busy\\locked.txt", 7);
    auto r = Sys::Run(L"cmd.exe", L"/c mklink /J \"" + temp + L"\\link\" \"" + precious + L"\"", [](auto&, bool) {});
    CHECK(r.started && r.exitCode == 0);
    CHECK(Exists(temp + L"\\link\\keep.txt"));
    HANDLE lock = CreateFileW((temp + L"\\busy\\locked.txt").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);

    CHECK(Cleaner::IsSafeTempRoot(temp));
    CHECK(!Cleaner::IsSafeTempRoot(precious));
    CHECK(!Cleaner::IsSafeTempRoot(L"C:\\Windows"));
    CHECK(!Cleaner::IsSafeTempRoot(L"C:\\"));

    std::atomic<bool> cancel{ false };
    int ticks = 0;
    Cleaner::Stats st = Cleaner::CleanFolderContents(temp, cancel, [&](const Cleaner::Stats&) { ++ticks; });
    wprintf(L"  deleted=%llu bytes=%llu dirs=%llu inUse=%llu denied=%llu other=%llu\n", st.deleted, st.bytes, st.dirsRemoved, st.inUse, st.denied, st.otherFailed);
    CHECK(Exists(temp));                               // root folder kept
    CHECK(Exists(precious + L"\\keep.txt"));           // junction target untouched
    CHECK(!Exists(temp + L"\\link"));                  // junction itself removed
    CHECK(!Exists(temp + L"\\a.txt"));
    CHECK(!Exists(temp + L"\\ro.txt"));                // read-only handled
    CHECK(!Exists(temp + L"\\sub"));                   // nested dirs removed
    CHECK(Exists(temp + L"\\busy\\locked.txt"));       // locked file skipped, walk continued
    CHECK(st.inUse == 1);
    CHECK(st.deleted == 4);                            // 3 files + 1 link
    CHECK(st.bytes == 100 + 50 + 4096);
    CHECK(st.dirsRemoved == 2);
    CHECK(!st.rootUnreadable);
    CHECK(ticks >= 1);
    CloseHandle(lock);

    // A second pass now cleans the previously locked file; root still kept.
    st = Cleaner::CleanFolderContents(temp, cancel);
    CHECK(st.deleted == 1 && st.inUse == 0 && Exists(temp) && !Exists(temp + L"\\busy"));

    // A file another program holds open but allows deleting: deleted, space reported as pending.
    WriteFile(temp + L"\\shared.txt", 777);
    HANDLE sh = CreateFileW((temp + L"\\shared.txt").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    st = Cleaner::CleanFolderContents(temp, cancel);
    CHECK(st.deleted == 1 && st.pending == 1 && st.pendingBytes == 777 && st.bytes == 0 && st.inUse == 0);
    CloseHandle(sh);
    CHECK(!Exists(temp + L"\\shared.txt"));

    // A junction named Temp must be rejected as a root (never clean through a link).
    CreateDirectoryW((box + L"\\j").c_str(), nullptr);
    Sys::Run(L"cmd.exe", L"/c mklink /J \"" + box + L"\\j\\Temp\" \"" + precious + L"\"", [](auto&, bool) {});
    CHECK(Exists(box + L"\\j\\Temp\\keep.txt"));
    CHECK(!Cleaner::IsSafeTempRoot(box + L"\\j\\Temp"));
    st = Cleaner::CleanFolderContents(box + L"\\j\\Temp", cancel);
    CHECK(st.rootUnreadable && Exists(precious + L"\\keep.txt"));

    // Real paths are resolved (not cleaned here).
    CHECK(Cleaner::UserTempPath().size() > 8);
    CHECK(_wcsicmp(Cleaner::WindowsTempPath().c_str(), (Sys::WindowsDir() + L"\\Temp").c_str()) == 0);
}

static void TestSettings(const std::wstring& box) {
    wprintf(L"[settings]\n");
    Settings::OverrideDir(box + L"\\cfg");
    CHECK(Settings::GetTheme().empty());
    Settings::SetTheme(L"dark");
    CHECK(Settings::GetTheme() == L"dark");
    CHECK(Settings::Set(L"season", L"autumn"));
    CHECK(Settings::Get(L"season") == L"autumn" && Settings::GetTheme() == L"dark");   // keys coexist
    Settings::SetTheme(L"");
    CHECK(Settings::GetTheme().empty() && Settings::Get(L"season") == L"autumn");
    CHECK(Settings::Get(L"seasonx").empty());
    Settings::SetTheme(L"dark");
    Settings::IdSet ids{ L"Google.Chrome.EXE", L"7zip.7zip" };
    CHECK(Settings::SaveExclusions(ids));
    auto back = Settings::LoadExclusions();
    CHECK(back.size() == 2);
    CHECK(back.count(L"google.chrome.exe") == 1);      // case-insensitive
    CHECK(back.count(L"Google.Chrome") == 0);          // exact IDs only, no prefix matching
    CHECK(!Exists(box + L"\\cfg\\exclusions.txt.tmp"));
}

static void TestProcess() {
    wprintf(L"[process]\n");
    std::vector<std::wstring> lines;
    auto r = Sys::Run(L"cmd.exe", L"/c echo uno& echo dos& exit 3", [&](const std::wstring& l, bool) { lines.push_back(l); });
    CHECK(r.started && r.exitCode == 3);
    CHECK(lines.size() == 2 && lines[0] == L"uno" && lines[1] == L"dos");
    // UTF-16 output (cmd /u) is detected and decoded.
    lines.clear();
    r = Sys::Run(L"cmd.exe", L"/u /c echo \u00F1and\u00FA", [&](const std::wstring& l, bool) { lines.push_back(l); });
    CHECK(lines.size() == 1 && lines[0] == L"\u00F1and\u00FA");
    auto bad = Sys::Run(L"no-such-program-xyz.exe", L"", [](auto&, bool) {});
    CHECK(!bad.started && bad.startError != 0);
    std::atomic<bool> cancel{ true };
    r = Sys::Run(L"cmd.exe", L"/c ping -n 30 127.0.0.1 >nul", [](auto&, bool) {}, &cancel);
    CHECK(r.cancelled);
}

static void TestPercent() {
    wprintf(L"[progress parsing]\n");
    CHECK(fabsf(Sys::ParsePercent(L"[==========                 20.0%                           ]") - 20.f) < 0.01f);
    CHECK(fabsf(Sys::ParsePercent(L"Verificaci\u00F3n 45% completada.") - 45.f) < 0.01f);
    CHECK(fabsf(Sys::ParsePercent(L"[=====   10,5% ]") - 10.5f) < 0.01f);
    CHECK(Sys::ParsePercent(L"Sin progreso aqu\u00ED") < 0);
    CHECK(Sys::ParsePercent(L"250%") < 0);
}

static void TestWingetParse() {
    wprintf(L"[winget parser]\n");
    std::vector<std::wstring> out = {
        L"   - ", L"   \\ ",
        L"Nombre                                                             Id                              Versi\u00F3n            Disponible         Origen",
        L"-----------------------------------------------------------------------------------------------------------------------------------------------",
        L"7-Zip 26.00 (x64)                                                  7zip.7zip                       26.00              26.06              winget",
        L"Microsoft Visual C++ 2015-2019 Redistributable (x64) - 14.29.30157 Microsoft.VCRedist.2015+.x64    14.29.30157.0      14.52.37029.0      winget",
        L"Hytale Launcher                                                    HypixelStudios.Hytale           2026.01.16-2e2291a 2026.12.03-bbec887 winget",
        L"Truncada App                                                       Some.Very.Long.Package\u2026         1.0                2.0                winget",
        std::wstring(L"\u65E5\u672C\u8A9E\u30A2\u30D7\u30EA") + std::wstring(67 - 12, L' ') + L"Jp.App                          1.0                1.1                winget",
        L"3 actualizaciones disponibles.",
        L"",
        L"Los siguientes paquetes tienen una actualizaci\u00F3n disponible, pero requieren un destino expl\u00EDcito:",
        L"Nombre       Id               Versi\u00F3n Disponible Origen",
        L"-------------------------------------------------------",
        L"Pinned Thing Pinned.Thing     1.0     1.2        winget",
    };
    auto pk = Updater::ParseUpgradeTable(out);
    CHECK(pk.size() == 6);
    if (pk.size() == 6) {
        CHECK(pk[0].name == L"7-Zip 26.00 (x64)" && pk[0].id == L"7zip.7zip" && pk[0].installed == L"26.00" && pk[0].available == L"26.06" && pk[0].source == L"winget");
        CHECK(pk[1].id == L"Microsoft.VCRedist.2015+.x64" && pk[1].valid);
        CHECK(pk[2].available == L"2026.12.03-bbec887");
        CHECK(!pk[3].valid);                           // truncated id: never auto-updated
        CHECK(pk[4].name == L"\u65E5\u672C\u8A9E\u30A2\u30D7\u30EA" && pk[4].id == L"Jp.App" && pk[4].valid);   // wide chars keep columns aligned
        CHECK(pk[5].id == L"Pinned.Thing" && pk[5].explicitTarget);
    }
    CHECK(Updater::IsValidId(L"Microsoft.VCRedist.2015+.x64"));
    CHECK(!Updater::IsValidId(L"Bad Id"));
    CHECK(!Updater::IsValidId(L"a\"b"));
    CHECK(!Updater::IsValidId(L""));
    CHECK(Updater::ParseUpgradeTable({ L"No se encontr\u00F3 ning\u00FAn paquete instalado que coincida." }).empty());
}

static int CountProcs(const wchar_t* exe) {
    int n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{ sizeof(pe) };
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) if (_wcsicmp(pe.szExeFile, exe) == 0) ++n;
    CloseHandle(snap);
    return n;
}

// Timeout and cancel must kill the whole process tree (cmd.exe and the ping.exe it starts).
static void TestKill() {
    int before = CountProcs(L"PING.EXE");
    uint64_t t0 = GetTickCount64();
    auto r = Sys::Run(L"cmd.exe", L"/c ping -n 30 127.0.0.1 >nul", [](auto&, bool) {}, nullptr, 1500);
    uint64_t el = GetTickCount64() - t0;
    Sleep(300);
    wprintf(L"  timeout: elapsed=%llu ms timedOut=%d\n", el, (int)r.timedOut);
    CHECK(r.started && r.timedOut && !r.cancelled);
    CHECK(el < 5000);
    CHECK(CountProcs(L"PING.EXE") == before);   // grandchild killed too

    std::atomic<bool> cancel{ false };
    std::thread([&] { Sleep(700); cancel = true; }).detach();
    t0 = GetTickCount64();
    r = Sys::Run(L"cmd.exe", L"/c ping -n 30 127.0.0.1", [](auto&, bool) {}, &cancel);
    el = GetTickCount64() - t0;
    Sleep(300);
    CHECK(r.cancelled && !r.timedOut && el < 5000);
    CHECK(CountProcs(L"PING.EXE") == before);

    // A normal run is unaffected by the timeout.
    r = Sys::Run(L"cmd.exe", L"/c exit 7", [](auto&, bool) {}, nullptr, 10000);
    CHECK(r.started && !r.timedOut && r.exitCode == 7);
}

// Aplicaciones helpers: version-free names, the folder-size guards, review hints (read-only).
static void TestAppsHelpers(const std::wstring& box) {
    wprintf(L"[apps]\n");
    CHECK(Apps::FamilyName(L"AIDA64 Extreme v8.50 (64-bit)") == L"aida64 extreme");
    CHECK(Apps::FamilyName(L"AIDA64 Extreme v7.70") == L"aida64 extreme");
    CHECK(Apps::FamilyName(L"7-Zip 26.06 (x64)") == L"7-zip");
    uint64_t b = 0;
    wchar_t win[MAX_PATH]; GetWindowsDirectoryW(win, MAX_PATH);
    CHECK(!Apps::FolderSize(L"C:\\", b));                       // drive roots are refused
    CHECK(!Apps::FolderSize(win, b));                           // Windows folder is refused
    CHECK(!Apps::FolderSize(std::wstring(win) + L"\\System32", b));
    wchar_t pf[MAX_PATH]; GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
    CHECK(!Apps::FolderSize(pf, b));
    std::wstring d = box + L"\\appsize";
    CreateDirectoryW(d.c_str(), nullptr); CreateDirectoryW((d + L"\\sub").c_str(), nullptr);
    for (auto* f : { L"\\a.bin", L"\\sub\\b.bin" }) {
        HANDLE h = CreateFileW((d + f).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        char buf[1000] = {}; DWORD w; WriteFile(h, buf, 1000, &w, nullptr); CloseHandle(h);
    }
    CHECK(Apps::FolderSize(d, b) && b == 2000);
    Apps::InstalledApp a; a.name = L"Foo 1.0"; a.publisher = L"X"; a.version = L"1.0"; a.uninstall = d + L"\\missing-uninstall.exe";
    CHECK(Apps::Inspect(a, { a }).text != nullptr);              // uninstaller gone: worth a look
    a.uninstall = d + L"\\a.bin";
    Apps::InstalledApp a2 = a; a2.name = L"Foo 2.0"; a2.version = L"2.0";
    CHECK(Apps::Inspect(a, { a }).text == nullptr);
    CHECK(Apps::Inspect(a, { a, a2 }).text != nullptr);          // two versions of the same app
    a.essential = true;
    CHECK(Apps::Inspect(a, { a, a2 }).text == nullptr);          // Windows components never flagged
    auto store = Apps::ListStoreApps();
    CHECK(!store.empty());
    bool frameworks = false; for (auto& s : store) if (!s.store || s.name.empty()) frameworks = true;
    CHECK(!frameworks);
}

// Inicio de Windows: the StartupApproved format, target resolution, hints, and a toggle written
// only under HKCU\Software\LeafCoreSelftest (removed afterwards). Real startup entries are only read.
static void TestStartup() {
    wprintf(L"[startup]\n");
    CHECK(Startup::ApprovedEnabled({}));
    CHECK(Startup::ApprovedEnabled({ 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }));
    CHECK(Startup::ApprovedEnabled({ 0x06, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }));
    CHECK(!Startup::ApprovedEnabled({ 0x03, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8 }));
    CHECK(Startup::ApprovedValue(false).size() == 12 && Startup::ApprovedValue(false)[0] == 0x03);
    CHECK(Startup::ApprovedEnabled(Startup::ApprovedValue(true)) && !Startup::ApprovedEnabled(Startup::ApprovedValue(false)));
    {   // startup entry -> installed application
        std::vector<Updater::InstalledApp> apps(4);
        apps[0].name = L"Epic Games Launcher"; apps[0].location = L"C:\\Program Files (x86)\\Epic Games\\";
        apps[1].name = L"Roblox Player"; apps[1].uninstall = L"C:\\Users\\u\\AppData\\Local\\Roblox\\Versions\\v1\\RobloxPlayerLauncher.exe -uninstall";
        apps[2].name = L"Steam"; apps[3].name = L"Windows Thing"; apps[3].essential = true; apps[3].location = L"C:\\Program Files\\Thing";
        Startup::Entry e; e.name = L"EpicGamesLauncher"; e.target = L"C:\\Program Files (x86)\\Epic Games\\Launcher\\Portal\\Binaries\\Win64\\EpicGamesLauncher.exe";
        CHECK(Startup::MatchApp(e, apps) == 0);
        e.name = L"RobloxPlayerBeta"; e.target = L"C:\\Users\\u\\AppData\\Local\\Roblox\\Versions\\v1\\RobloxPlayerBeta.exe";
        CHECK(Startup::MatchApp(e, apps) == 1);
        e.name = L"Steam"; e.target = L"D:\\Juegos\\steam.exe";
        CHECK(Startup::MatchApp(e, apps) == 2);
        e.name = L"Thing"; e.target = L"C:\\Program Files\\Thing\\thing.exe";
        CHECK(Startup::MatchApp(e, apps) == -1);   // essential apps are never offered
        e.name = L"AF_counter_4126040"; e.target = L"";
        CHECK(Startup::MatchApp(e, apps) == -1);
        apps.resize(6);
        apps[4].name = L"Roblox"; apps[4].store = true; apps[4].subkey = L"ROBLOXCorporation.RobloxGDK_2.7_x64__55nm";
        apps[5].name = L"Logitech G HUB"; apps[5].uninstall = L"\"C:\\Program Files\\LGHUB\\lghub_software_manager.exe\"";
        e.name = L"RobloxPlayerBeta"; e.target = L"C:\\Program Files\\WindowsApps\\ROBLOXCorporation.RobloxGDK_2.6_x64__55nm\\RobloxPlayerBeta.exe";   // older version folder
        CHECK(Startup::MatchApp(e, apps) == 4);
        e.name = L"LGHUB"; e.target = L"C:\\Program Files\\LGHUB\\system_tray\\lghub_system_tray.exe";
        CHECK(Startup::MatchApp(e, apps) == 5);
        {   // several apps uninstalled by the same program (Steam games): the name decides
            std::vector<Updater::InstalledApp> st(3);
            st[0].name = L"Beholder"; st[0].uninstall = L"\"C:\\Program Files (x86)\\Steam\\steam.exe\" steam://uninstall/1";
            st[1].name = L"Portal"; st[1].uninstall = L"\"C:\\Program Files (x86)\\Steam\\steam.exe\" steam://uninstall/2";
            st[2].name = L"Steam"; st[2].uninstall = L"C:\\Program Files (x86)\\Steam\\uninstall.exe";
            Startup::Entry se; se.name = L"Steam"; se.target = L"C:\\Program Files (x86)\\Steam\\steam.exe";
            CHECK(Startup::MatchApp(se, st) == 2);
        }
        apps[5].uninstall = L"C:\\Windows\\System32\\cmd.exe /c x";
        e.name = L"Something"; e.target = L"C:\\Windows\\System32\\x.exe";
        CHECK(Startup::MatchApp(e, apps) == -1);   // never matched through Windows' own folders
    }
    wchar_t win[MAX_PATH]; GetWindowsDirectoryW(win, MAX_PATH);
    std::wstring np = std::wstring(win) + L"\\System32\\notepad.exe";
    CHECK(_wcsicmp(Startup::ResolveTarget(L"\"" + np + L"\" /background").c_str(), np.c_str()) == 0);
    CHECK(_wcsicmp(Startup::ResolveTarget(L"%SystemRoot%\\System32\\notepad.exe -x").c_str(), np.c_str()) == 0);
    CHECK(_wcsicmp(Startup::ResolveTarget(L"notepad.exe").c_str(), np.c_str()) == 0);   // PATH lookup
    CHECK(_wcsicmp(Startup::ResolveTarget(L"rundll32.exe \"" + np + L"\",Entry").c_str(), np.c_str()) == 0);
    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    CHECK(Startup::PathHint(std::wstring(tmp) + L"x.exe", true) != nullptr);
    wchar_t ad[MAX_PATH]; GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH);
    CHECK(Startup::PathHint(std::wstring(ad) + L"\\x\\x.exe", false) != nullptr);
    CHECK(Startup::PathHint(std::wstring(ad) + L"\\x\\x.exe", true) == nullptr);
    CHECK(Startup::PathHint(np, true) == nullptr);

    Startup::SetTestRoot(L"Software\\LeafCoreSelftest");
    Startup::Entry e; e.src = Startup::Source::RunUser; e.name = L"LeafCoreSelftestEntry";
    CHECK(Startup::SetEnabled(e, false) == 0);
    HKEY k; std::vector<uint8_t> v(64); DWORD sz = 64, ty = 0;
    bool read = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\LeafCoreSelftest\\HKCU\\Run", 0, KEY_READ, &k) == ERROR_SUCCESS;
    if (read) { read = RegQueryValueExW(k, e.name.c_str(), nullptr, &ty, v.data(), &sz) == ERROR_SUCCESS; RegCloseKey(k); v.resize(sz); }
    CHECK(read && ty == REG_BINARY && !Startup::ApprovedEnabled(v));
    CHECK(Startup::SetEnabled(e, true) == 0);
    e.src = Startup::Source::RunOnceUser; e.readOnly = true;
    CHECK(Startup::SetEnabled(e, false) == ERROR_NOT_SUPPORTED);   // RunOnce is never toggled
    e.src = Startup::Source::Task; e.readOnly = false;
    CHECK(Startup::SetEnabled(e, false) == ERROR_NOT_SUPPORTED);   // no task is touched in the selftest
    Startup::SetTestRoot(L"");
    CHECK(RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\LeafCoreSelftest") == ERROR_SUCCESS);

    auto list = Startup::List();   // read-only
    bool named = true; for (auto& x : list) if (x.name.empty() || x.command.empty()) named = false;
    CHECK(named);
    wprintf(L"  (%d startup entries read)\n", (int)list.size());
}

// "Para revisar": when a program is really gone, and taking a dead entry out and back. Everything runs
// on HKCU\\Software\\LeafCoreTest-<pid> and folders of the sandbox; one task without triggers is created and deleted.
// "Para revisar" in Aplicaciones, on made-up lists under HKCU\Software\LeafCoreTest-<pid> and folders of
// the sandbox. What goes to the Recycle Bin is taken out of it again, that item alone.
static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
static void TestAppsFix(const std::wstring& box) {
    wprintf(L"[apps: para revisar]\n");
    using namespace Apps;
    wchar_t lb[MAX_PATH]; GetLongPathNameW(box.c_str(), lb, MAX_PATH);
    const std::wstring dir = std::wstring(lb) + L"\\apli caciones", root = L"Software\\LeafCoreTest-" + std::to_wstring(GetCurrentProcessId()) + L"-u", q = L"\"";
    CreateDirectoryW(dir.c_str(), nullptr); WriteFile(dir + L"\\there.exe", 1);
    Updater::SetTestRoot(root);
    CHECK(Updater::ListInstalled().empty());   // from here on, nothing real is listed
    auto set = [&](const std::wstring& key, const wchar_t* name, DWORD type, const void* d, DWORD n) { return RegSetKeyValueW(HKEY_CURRENT_USER, (root + L"\\" + key).c_str(), name, type, d, n) == 0; };
    auto str = [&](const std::wstring& key, const wchar_t* name, const std::wstring& v, DWORD type = REG_SZ) { return set(key, name, type, v.c_str(), (DWORD)(v.size() + 1) * 2); };
    auto drop = [&](const std::wstring& key) { return RegDeleteTreeW(HKEY_CURRENT_USER, (root + L"\\" + key).c_str()) == 0; };
    auto add = [&](const std::wstring& key, const std::wstring& name, const std::wstring& un, const std::wstring& loc = L"", const std::wstring& ver = L"1.0", const std::wstring& pub = L"Leaf") {
        bool ok = str(key, L"DisplayName", name) && str(key, L"DisplayVersion", ver) && str(key, L"Publisher", pub);
        if (!un.empty()) ok &= str(key, L"UninstallString", un);
        if (!loc.empty()) ok &= str(key, L"InstallLocation", loc);
        return ok;
    };
    auto app = [&](const std::wstring& name) { for (auto& a : Updater::ListInstalled()) if (a.name == name) return a; return InstalledApp(); };
    auto look = [&](const std::wstring& name) { auto all = Updater::ListInstalled(); for (auto& a : all) if (a.name == name) return Inspect(a, all); return Review(); };
    auto dump = [&] { std::wstring s; Sys::Run(L"reg.exe", L"query \"HKCU\\" + root + L"\" /s", [&](auto& l, bool) { s += l + L"\n"; }); return s; };
    const std::wstring gone = dir + L"\\Old\\unins000.exe";

    // Only a certain "it is not there" offers taking the entry out.
    struct Case { const wchar_t* name; std::wstring key, un, loc; Why why; bool out; };
    const Case cases[] = {
        { L"Gone quoted", L"HKLM32\\a1", q + gone + q, dir + L"\\Old\\", Why::NoUninstaller, true }, { L"Gone unquoted", L"HKLM64\\a2", gone + L" /x", L"", Why::NoUninstaller, true },
        { L"Gone variable", L"HKCU\\a3", L"\"%SystemDrive%\\LeafCoreNope\\u.exe\" -y", L"", Why::NoUninstaller, true }, { L"Alive", L"HKLM64\\a4", q + dir + L"\\there.exe\" /u", dir, Why::None, false },
        { L"Alive spaces", L"HKLM64\\a5", dir + L"\\there.exe /u", L"", Why::None, false }, { L"Network", L"HKLM64\\a6", L"\\\\localhost\\leafcore-no-such-share\\u.exe", L"", Why::Unknown, false },
        { L"Other user", L"HKLM64\\a7", L"%APPDATA%\\LeafCoreNope\\u.exe", L"", Why::Unknown, false }, { L"Msi", L"HKLM64\\a8", L"MsiExec.exe /X{00000000-1111-2222-3333-444444444444}", L"", Why::None, false },
        { L"Rundll", L"HKLM64\\a9", L"rundll32.exe \"" + dir + L"\\gone.dll\",Un", L"", Why::NoUninstaller, true }, { L"Folder gone", L"HKLM64\\b1", q + dir + L"\\there.exe\"", dir + L"\\Old", Why::NoFolder, false },
        { L"Only the entry", L"HKCU\\b2", L"", dir + L"\\Old", Why::NoFolder, true }, { L"Nothing registered", L"HKCU\\b3", L"", L"", Why::None, false },
        { L"Leaf driver", L"HKLM64\\b4", gone, L"", Why::NoUninstaller, false }, { L"Booking.com", L"HKCU\\b5", q + dir + L"\\there.exe\"", L"", Why::Promo, false } };
    for (auto& c : cases) if (!add(c.key, c.name, c.un, c.loc)) CHECK(!"could not write a test entry");
    for (auto& c : cases) {
        Review r = look(c.name); InstalledApp a = app(c.name);
        const bool ok = a.name == c.name && r.why == c.why && r.removable == c.out && (r.text != nullptr) == (c.why != Why::None) && ((Options(a, r) & TakeOut) != 0) == c.out;
        wprintf(L"  %s   %s\n", ok ? L"ok" : L"FAIL", c.name); if (!ok) { ++g_fail; wprintf(L"       why %d removable %d\n", (int)r.why, r.removable); }
        if (!c.out) CHECK(Remove(a, r.stamp).step != Removal::Done && app(c.name).name == c.name);   // checked again, whatever the caller says
    }
    CHECK(Inspect(app(L"Alive"), { app(L"Alive") }, true).why == Why::Unknown);   // it could not be opened a moment ago
    for (int w = 1; w < (int)Why::Count; ++w)   // a reason without a text, an explanation or something to do is not finished
        for (int k = 0; k < 16; ++k) {
            InstalledApp a; if (k & 1) a.uninstall = L"x"; Review r; r.why = (Why)w; r.removable = k & 2; r.driver = k & 4; if (k & 8) r.other = L"y";
            if (!Options(a, r) || !Help(r.why, r)) { wprintf(L"  reason %d has no solution\n", w); CHECK(!"apps reason without a solution"); }
        }
    // Hidden ones, updates and Windows' own never come up.
    const DWORD yes = 1;
    CHECK(add(L"HKLM64\\h1", L"Hidden", gone) && set(L"HKLM64\\h1", L"SystemComponent", REG_DWORD, &yes, 4) && add(L"HKLM64\\h2", L"Patch", gone) && str(L"HKLM64\\h2", L"ReleaseType", L"Security Update")
        && add(L"HKLM64\\h3", L"Microsoft Edge", gone, L"", L"1", L"Microsoft Corporation"));
    CHECK(app(L"Hidden").name.empty() && app(L"Patch").name.empty() && look(L"Microsoft Edge").why == Why::None && Remove(app(L"Microsoft Edge"), "").step == Removal::NotAllowed);
    CHECK(Updater::ListInstalled(true).size() == Updater::ListInstalled().size() + 2);
    {   InstalledApp h; for (auto& a : Updater::ListInstalled(true)) if (a.name == L"Hidden") h = a;
        CHECK(h.name == L"Hidden" && Remove(h, "").step == Removal::Changed); }
    for (auto* k : { L"HKLM64\\h1", L"HKLM64\\h2", L"HKLM64\\h3" }) drop(k);

    // Another uninstaller of the same app, only when it is certain.
    CreateDirectoryW((dir + L"\\Inno").c_str(), nullptr); WriteFile(dir + L"\\Inno\\unins000.exe", 1);
    CHECK(add(L"HKCU\\o1", L"Inno app", gone, dir + L"\\Inno") && look(L"Inno app").other.empty());   // without its data file it cannot work
    WriteFile(dir + L"\\Inno\\unins000.dat", 1);
    Review inno = look(L"Inno app");
    CHECK(inno.other == q + dir + L"\\Inno\\unins000.exe\"" && !inno.removable && (Options(app(L"Inno app"), inno) & UseOther));
    CHECK(add(L"HKCU\\o2", L"Neighbour", q + dir + L"\\there.exe\"", dir + L"\\Inno") && look(L"Inno app").other.empty()); drop(L"HKCU\\o2");   // it could be the other one's
    CHECK(str(L"HKCU\\o1", L"QuietUninstallString", q + dir + L"\\there.exe\" /S") && look(L"Inno app").other == q + dir + L"\\there.exe\" /S");
    CHECK(str(L"HKCU\\o1", L"QuietUninstallString", gone + L" /S") && look(L"Inno app").other == q + dir + L"\\Inno\\unins000.exe\"");
    wchar_t code[39] = L""; for (DWORD i = 0; MsiEnumProductsW(i, code) == ERROR_SUCCESS; ++i) if (MsiQueryProductStateW(code) == INSTALLSTATE_DEFAULT) break;
    if (code[0]) { CHECK(add(L"HKLM64\\" + std::wstring(code), L"Msi app", gone) && look(L"Msi app").other == L"MsiExec.exe /X" + std::wstring(code)); drop(L"HKLM64\\" + std::wstring(code)); }
    else wprintf(L"  (Windows Installer: no product to ask about)\n");
    drop(L"HKCU\\o1");

    // Two versions.
    const std::wstring two = q + dir + L"\\there.exe\"";
    CHECK(add(L"HKLM64\\v1", L"Tool 1.0", two, dir + L"\\A") && add(L"HKLM32\\v2", L"Tool 2.0", two + L" /2", dir + L"\\B", L"2.0"));
    CreateDirectoryW((dir + L"\\A").c_str(), nullptr); CreateDirectoryW((dir + L"\\B").c_str(), nullptr);
    Review v = look(L"Tool 1.0");
    CHECK(v.why == Why::OtherVersion && v.versions.size() == 1 && v.versions[0].version == L"2.0" && !v.shared && !v.leftover && !v.removable && look(L"Tool 2.0").why == Why::OtherVersion);
    CHECK(str(L"HKLM32\\v2", L"InstallLocation", dir + L"\\A") && look(L"Tool 1.0").shared && !look(L"Tool 1.0").removable);   // same folder, two uninstallers: not certain
    CHECK(str(L"HKLM32\\v2", L"UninstallString", two) && look(L"Tool 1.0").leftover && look(L"Tool 1.0").removable && !look(L"Tool 2.0").removable);
    CHECK(str(L"HKLM64\\v1", L"InstallDate", L"20260202") && str(L"HKLM32\\v2", L"InstallDate", L"20260101") && !look(L"Tool 1.0").removable);   // the old one was put on top later
    drop(L"HKLM64\\v1"); drop(L"HKLM32\\v2");
    CHECK(add(L"HKLM64\\v1", L"Tool 1.0 (x64)", two) && add(L"HKLM32\\v2", L"Tool 2.0 (x86)", two + L" /2", L"", L"2.0") && look(L"Tool 1.0 (x64)").why == Why::None);   // meant to live together
    drop(L"HKLM64\\v1"); drop(L"HKLM32\\v2");
    {   InstalledApp a, s; a.name = L"WinRAR 7.30 (x64)"; a.version = L"7.30.0"; a.publisher = s.publisher = L"win.rar GmbH"; s.name = L"WinRAR"; s.version = L"1.0.0.3"; s.store = true;
        CHECK(Inspect(a, { a, s }).why == Why::None && Inspect(s, { a, s }).why == Why::None); }   // its own context-menu package, not another version

    // ---- Taking out and putting back, with every type of value and keys inside ----
    const BYTE raw[5] = { 0, 1, 2, 255, 0 }; const uint64_t big = 0x1122334455667788; const wchar_t multi[] = L"one\0two\0";
    for (std::wstring k : { L"HKLM32\\a1", L"HKLM64\\a2", L"HKCU\\a3" }) {
        CHECK(set(k, L"", REG_SZ, L"def", 8) && set(k, L"bin", REG_BINARY, raw, 5) && set(k, L"none", REG_NONE, raw, 3) && set(k, L"empty", REG_BINARY, nullptr, 0) && set(k, L"dw", REG_DWORD, &yes, 4) && set(k, L"be", REG_DWORD_BIG_ENDIAN, raw, 4)
            && set(k, L"qw", REG_QWORD, &big, 8) && set(k, L"multi", REG_MULTI_SZ, multi, sizeof(multi)) && set(k, L"odd", REG_SZ, L"no end", 12) && set(k, L"weird", 0x1234, raw, 5) && str(k, L"exp", L"%TEMP%\\x", REG_EXPAND_SZ)
            && str(k + L"\\Inside\\Deep", L"v|=\n\x00F1", L"\x65E5\x672C") && set(k + L"\\Inside", L"", REG_DWORD, &yes, 4));
    }
    const std::wstring before = dump();
    for (auto* n : { L"Gone quoted", L"Gone unquoted", L"Gone variable", L"Only the entry" }) {
        InstalledApp a = app(n); Review r = look(n); const size_t count = Updater::ListInstalled().size();
        Removal m = Remove(a, r.stamp);
        CHECK(m.step == Removal::Done && Exists(m.file) && !Updater::StillInstalled(a) && Updater::ListInstalled().size() == count - 1);
        auto saved = ListSaved();
        CHECK(saved.size() == 1 && saved[0].a.name == n && saved[0].a.Key() == a.Key() && !saved[0].when.empty());
        CHECK(Restore(m.file) == 0 && dump() == before && !Exists(m.file) && ListSaved().empty());
    }
    InstalledApp a = app(L"Gone quoted"); Review r = look(L"Gone quoted");
    {   // Changed since it was shown, or replaced by something new.
        CHECK(str(L"HKLM32\\a1", L"Comments", L"new") && Remove(a, r.stamp).step == Removal::Changed && Updater::StillInstalled(a));
        RegDeleteKeyValueW(HKEY_CURRENT_USER, (root + L"\\HKLM32\\a1").c_str(), L"Comments");
        CHECK(Remove(a, "").step == Removal::Changed && dump() == before);
        CreateDirectoryW((dir + L"\\Old").c_str(), nullptr); WriteFile(gone, 1);
        CHECK(Remove(a, r.stamp).step == Removal::Found && dump() == before);   // the uninstaller came back
        DeleteFileW(gone.c_str()); RemoveDirectoryW((dir + L"\\Old").c_str());
        Removal m = Remove(a, r.stamp);
        CHECK(m.step == Removal::Done && add(L"HKLM32\\a1", L"Reinstalled", two) && Restore(m.file) == ERROR_ALREADY_EXISTS && Exists(m.file) && app(L"Reinstalled").uninstall == two);
        CHECK(drop(L"HKLM32\\a1") && Restore(m.file) == 0 && dump() == before);
    }
    {   // No copy, no removal.
        Settings::OverrideDir(box + L"\\cfg-blocked2"); Settings::Dir(); WriteFile(box + L"\\cfg-blocked2\\aplicaciones", 1);
        Removal m = Remove(a, r.stamp);
        CHECK(m.step == Removal::Backup && m.err != 0 && m.file.empty() && dump() == before);
        Settings::OverrideDir(box + L"\\cfg");
    }
    {   // A damaged copy, and one for all users that no administrator's Leaf Core wrote.
        Removal m = Remove(a, r.stamp);
        const std::wstring bad = box + L"\\cfg\\aplicaciones\\bad.lcapp", without = dump();
        auto forge = [&](const std::string& s) { HANDLE h = CreateFileW(bad.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD n; ::WriteFile(h, s.data(), (DWORD)s.size(), &n, nullptr); CloseHandle(h); return Restore(bad); };
        const std::string body = "\nsubkey=4500\nkeys=1\nk0=\nk0.n=1\nk0.0=1:4100:41000000\nwhen=\nend=1\n", up = "\nsubkey=2e002e005c004500\nkeys=1\nk0=\nk0.n=0\nwhen=\nend=1\n";
        CHECK(forge("x") == ERROR_FILE_CORRUPT && forge("leafcore-app=1\nhive=user\nsubkey=4500\nkeys=1\n") == ERROR_FILE_CORRUPT && forge("leafcore-app=1\nhive=user" + up) == ERROR_FILE_CORRUPT);
        CHECK((!Sys::IsElevated() || forge("leafcore-app=1\nhive=machine64" + body) == ERROR_INVALID_OWNER) && dump() == without);
        CHECK(forge("leafcore-app=1\nhive=user" + body) == 0 && drop(L"HKCU\\E"));   // the same one, well made, for this user
        DeleteFileW(bad.c_str());
        CHECK(Restore(m.file) == 0 && dump() == before);
    }
    {   // Windows does not let it be deleted (as without administrator rights): it stays whole and no copy is left behind.
        HKEY k; PSECURITY_DESCRIPTOR sd = nullptr, old = nullptr; DWORD n = 0;
        CHECK(RegOpenKeyExW(HKEY_CURRENT_USER, (root + L"\\HKLM32\\a1").c_str(), 0, READ_CONTROL | WRITE_DAC, &k) == 0);
        RegGetKeySecurity(k, DACL_SECURITY_INFORMATION, nullptr, &n); std::vector<BYTE> sb(n); old = sb.data(); RegGetKeySecurity(k, DACL_SECURITY_INFORMATION, old, &n);
        ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;CI;KR;;;WD)(A;CI;RCWD;;;WD)", SDDL_REVISION_1, &sd, nullptr);
        CHECK(RegSetKeySecurity(k, DACL_SECURITY_INFORMATION, sd) == 0);
        Removal m = Remove(a, r.stamp);
        CHECK(m.step == Removal::Delete && m.err == ERROR_ACCESS_DENIED && m.file.empty() && ListSaved().empty());
        CHECK(RegSetKeySecurity(k, DACL_SECURITY_INFORMATION, old) == 0 && dump() == before);
        LocalFree(sd); RegCloseKey(k);
    }
    {   // "Revisada": tied to the entry and what was said about it.
        Review x = look(L"Network"); InstalledApp na = app(L"Network");
        CHECK(Blocks(x) && SetReviewed(na, x, true) && !Blocks(look(L"Network")) && Blocks(look(L"Other user")));
        CHECK(str(L"HKLM64\\a6", L"DisplayVersion", L"2.0") && Blocks(look(L"Network")) && str(L"HKLM64\\a6", L"DisplayVersion", L"1.0") && !Blocks(look(L"Network")));
        CHECK(SetReviewed(na, x, false) && Blocks(look(L"Network")) && Settings::Get(L"appsReviewed").empty());
    }

    // ---- The folder ----
    wchar_t pf[MAX_PATH], up[MAX_PATH], pd[MAX_PATH]; GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH); GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH); GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH);
    const std::wstring win = Sys::WindowsDir(), U = up;
    for (const std::wstring& p : { std::wstring(L"C:\\"), std::wstring(L"D:"), win, win + L"\\System32", win + L"\\Temp\\App", std::wstring(pf), std::wstring(pf) + L"\\", std::wstring(pd), U, U + L"\\Documents", U + L"\\Anything", U + L"\\AppData",
             U + L"\\AppData\\Local", U + L"\\AppData\\Roaming", U + L"\\AppData\\Local\\Programs", U + L"\\..\\Public\\Documents\\X", std::wstring(L"C:\\Users"), std::wstring(L"C:\\Users\\Someone Else\\AppData\\Local\\App"), Sys::KnownFolder(FOLDERID_Desktop),
             Sys::KnownFolder(FOLDERID_Downloads), std::wstring(L"D:\\Steam\\steamapps\\common"), std::wstring(L"D:\\SteamLibrary"), std::wstring(L"D:\\Games"), std::wstring(L"E:\\Epic Games"), std::wstring(pf) + L"\\WindowsApps\\X_1", std::wstring(L"\\\\server\\share\\app"),
             std::wstring(L"relative\\app"), std::wstring(L""), Settings::Dir() })
        if (!ProtectedFolder(p)) { wprintf(L"  not protected: %s\n", p.c_str()); CHECK(!"ProtectedFolder"); }
    CHECK(!ProtectedFolder(std::wstring(pf) + L"\\LeafNope") && !ProtectedFolder(L"D:\\Games\\Some Game") && !ProtectedFolder(L"D:\\Steam\\steamapps\\common\\Some Game") && !ProtectedFolder(U + L"\\AppData\\Local\\Programs\\LeafNope"));
    CHECK(FitsInBin(10, 5, 15) && !FitsInBin(11, 5, 15) && !FitsInBin(0, 16, 15) && !FitsInBin(~0ull, 1, 100));
    const std::wstring lib = std::wstring(lb) + L"\\my library", game = lib + L"\\Game One", other = lib + L"\\Keep";
    auto folder = [&](const std::wstring& loc) { InstalledApp x = app(L"Gone quoted"); x.location = loc; return CheckFolder(x); };
    auto make = [&] { for (auto& d : { lib, game, game + L"\\saves", other }) CreateDirectoryW(d.c_str(), nullptr); WriteFile(game + L"\\game.exe", 3000); WriteFile(game + L"\\saves\\one.sav", 500); WriteFile(other + L"\\k.txt", 1); };
    make();
    CHECK(folder(game).state == FolderState::Ok && folder(game).bytes == 3500 && folder(game + L"\\").state == FolderState::Ok);
    CHECK(folder(L"").state == FolderState::None && folder(dir + L"\\Old").state == FolderState::None && folder(game + L"\\game.exe").state != FolderState::Ok && folder(L"\\\\localhost\\leafcore-no-such-share\\x").state == FolderState::Unknown);
    CHECK(folder(U).state == FolderState::Protected && folder(L"C:\\").state != FolderState::Ok && folder(game + L"\\..\\..\\..").state == FolderState::Protected);
    CHECK(folder(dir).state == FolderState::Shared);   // others uninstall from it
    CHECK(add(L"HKLM64\\s1", L"Add-on", two, game + L"\\addon") && folder(game).state == FolderState::Shared && folder(game).who == L"Add-on");
    CHECK(str(L"HKLM64\\s1", L"InstallLocation", lib) && folder(game).state == FolderState::Shared && str(L"HKLM64\\s1", L"InstallLocation", L"D:\\") && folder(game).state == FolderState::Ok);
    CHECK(set(L"HKLM64\\s1", L"SystemComponent", REG_DWORD, &yes, 4) && str(L"HKLM64\\s1", L"InstallLocation", game) && folder(game).state == FolderState::Shared); drop(L"HKLM64\\s1");   // hidden ones count too
    Sys::Run(L"cmd.exe", L"/c mklink /J \"" + lib + L"\\Link\" \"" + game + q, [](auto&, bool) {});
    CHECK(folder(lib + L"\\Link").state == FolderState::Link && folder(lib + L"\\Link\\saves").state == FolderState::Link);
    Sys::Run(L"cmd.exe", L"/c mklink /J \"" + game + L"\\saves\\in\" \"" + other + q, [](auto&, bool) {});
    CHECK(folder(game).state == FolderState::Link && RemoveDirectoryW((game + L"\\saves\\in").c_str()) && folder(game).state == FolderState::Ok);
    {   // A program running from it, and a file somebody holds open.
        CopyFileW((win + L"\\System32\\ping.exe").c_str(), (game + L"\\runs.exe").c_str(), FALSE);
        STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{}; std::wstring cmd = q + game + L"\\runs.exe\" -n 60 127.0.0.1";
        CHECK(CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
        FolderCheck c = folder(game); DWORD err = 0; InstalledApp x = app(L"Gone quoted"); x.location = game;
        CHECK(c.state == FolderState::InUse && _wcsicmp(c.who.c_str(), L"runs.exe") == 0 && RecycleFolder(x, err).state == FolderState::InUse && Exists(game + L"\\saves\\one.sav"));
        TerminateProcess(pi.hProcess, 0); WaitForSingleObject(pi.hProcess, 5000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        for (int i = 0; i < 50 && !DeleteFileW((game + L"\\runs.exe").c_str()) && Exists(game + L"\\runs.exe"); ++i) Sleep(100);
        HANDLE h = CreateFileW((game + L"\\saves\\one.sav").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(folder(game).state == FolderState::InUse && RecycleFolder(x, err).state == FolderState::InUse && Exists(game + L"\\game.exe"));
        CloseHandle(h);
    }
    {   // To the Recycle Bin, whole, and out of it again: that item alone.
        InstalledApp x = app(L"Gone quoted"); x.location = game; DWORD err = 0; std::wstring bin; SHQUERYRBINFO b0{ sizeof(b0) }, b1{ sizeof(b1) };
        const std::wstring drive = game.substr(0, 3); SHQueryRecycleBinW(drive.c_str(), &b0);
        FolderCheck c = RecycleFolder(x, err, &bin);
        CHECK(c.state == FolderState::Ok && err == 0 && !Exists(game) && Exists(other + L"\\k.txt"));
        const size_t at = bin.rfind(L"\\$R");
        CHECK(Lower(bin).find(L"\\$recycle.bin\\") == 2 && at != std::wstring::npos && Exists(bin + L"\\saves\\one.sav") && Exists(bin + L"\\game.exe"));
        if (at != std::wstring::npos && Lower(bin).find(L"\\$recycle.bin\\") == 2) {
            std::wstring info = bin; info[at + 2] = L'I';
            CHECK(MoveFileW(bin.c_str(), game.c_str()) && Exists(game + L"\\saves\\one.sav") && DeleteFileW(info.c_str()));
        }
        SHQueryRecycleBinW(drive.c_str(), &b1);
        CHECK(b0.i64NumItems == b1.i64NumItems && b0.i64Size == b1.i64Size);   // the user's bin is as it was
    }
    CHECK(dump() == before);
    Updater::SetTestRoot(L"");
    CHECK(RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str()) == 0);
}

static void TestStartupFix(const std::wstring& box) {
    wprintf(L"[startup: para revisar]\n");
    using namespace Startup;
    const std::wstring dir = box + L"\\ini cio", there = dir + L"\\app.exe", gone = dir + L"\\gone.exe", win = Sys::WindowsDir(), sys = win + L"\\System32";
    CreateDirectoryW(dir.c_str(), nullptr); WriteFile(there, 1); WriteFile(dir + L"\\lib.dll", 1); WriteFile(dir + L"\\s.vbs", 1);
    auto is = [](const std::wstring& c, Presence p, bool shared = false) { return Locate(c, shared).state == p; };
    const auto Y = Presence::Present, N = Presence::Missing, U = Presence::Unknown;
    // Only "not found" on a fixed drive means gone.
    for (UINT d : { DRIVE_FIXED, DRIVE_REMOVABLE, DRIVE_REMOTE, DRIVE_CDROM, DRIVE_RAMDISK, DRIVE_UNKNOWN, DRIVE_NO_ROOT_DIR })
        for (DWORD e : { ERROR_FILE_NOT_FOUND, ERROR_PATH_NOT_FOUND, ERROR_ACCESS_DENIED, ERROR_NOT_READY, ERROR_BAD_NETPATH, ERROR_SHARING_VIOLATION, ERROR_INVALID_NAME, ERROR_CANT_ACCESS_FILE })
            if ((Judge(d, e) == N) != (d == DRIVE_FIXED && (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND))) CHECK(!"Judge");
    CHECK(Judge(DRIVE_REMOTE, 0) == Y && Judge(DRIVE_FIXED, ERROR_FILE_NOT_FOUND) == N);
    // Quotes, arguments, spaces without quotes, variables, extensions.
    CHECK(is(L"\"" + there + L"\" -x", Y) && is(there + L" -x \"y z\"", Y) && is(there, Y) && is(dir + L"\\app -x", Y));
    CHECK(is(L"\"" + gone + L"\" -x", N) && is(gone + L" --url=http://a.b/?c -x", N) && is(gone, N) && is(dir + L"\\nodir\\x.exe", N));
    CHECK(Locate(gone + L" -x").target == gone && Locate(there + L" -x").target == there);
    SetEnvironmentVariableW(L"LC_T", dir.c_str());
    CHECK(is(L"\"%LC_T%\\app.exe\"", Y) && is(L"%LC_T%\\gone.exe /a", N) && is(L"%LC_NOPE%\\gone.exe", U));
    SetEnvironmentVariableW(L"LC_T", nullptr);
    CHECK(is(L"%APPDATA%\\LeafCoreNope\\x.exe", N) && is(L"%APPDATA%\\LeafCoreNope\\x.exe", U, true));   // another user may have it
    CHECK(is(dir, Y) && is(L"\"" + dir + L"\"", Y));   // opens a folder
    // Not certain: network, no such drive, no folder, relative, URL, Store, broken quotes, nothing.
    std::wstring freeDrive; for (wchar_t c = L'Z'; c > L'C'; --c) { std::wstring r{ c, L':', L'\\' }; if (GetDriveTypeW(r.c_str()) == DRIVE_NO_ROOT_DIR) { freeDrive = r; break; } }
    CHECK(!freeDrive.empty() && is(freeDrive + L"app\\x.exe", U) && is(L"\\\\localhost\\leafcore-no-such-share\\x.exe", U));
    CHECK(is(L"leafcore-nope.exe -x", U) && is(L"sub\\x.exe", U) && is(L"steam://run/1", U) && is(L"\"" + gone, U) && is(L"", U) && is(L"   ", U));
    CHECK(is(L"C:\\Program Files\\WindowsApps\\Leaf.Nope_1.0_x64__abc\\x.exe", N));   // an earlier version of a Store app: nothing leads from it to the new one
    // Data that cannot be a command, and data that might be.
    CHECK(NoCommand(L"1") && NoCommand(L"01234567-89ab-4cde-8f01-23456789abcd") && NoCommand(L"{01234567-89AB-4CDE-8F01-23456789ABCD}") && NoCommand(L"") && NoCommand(L"  "));
    CHECK(!NoCommand(L"notepad") && !NoCommand(L"leafcore-nope") && !NoCommand(L"abc") && !NoCommand(L"1 -x") && !NoCommand(L"1.exe") && !NoCommand(L"C:\\1") && !NoCommand(L"%1%") && !NoCommand(gone));
    {   // "7" is a program when PATH leads to one.
        std::wstring path(32768, 0); path.resize(GetEnvironmentVariableW(L"PATH", path.data(), 32768));
        WriteFile(dir + L"\\71.bat", 1);
        CHECK(NoCommand(L"71")); SetEnvironmentVariableW(L"PATH", (path + L";" + dir).c_str()); CHECK(!NoCommand(L"71")); SetEnvironmentVariableW(L"PATH", path.c_str());
    }
    for (int w = 1; w < (int)Why::Count; ++w)   // a reason without a text, an explanation or something to do is not finished
        for (int k = 0; k < 8; ++k) {
            Entry e; e.why = (Why)w; e.removable = Dead(e.why) && (k & 1); e.enabled = k & 2; e.readOnly = k & 4;
            if (!Options(e) || !Help(e)) { wprintf(L"  reason %d has no solution\n", w); CHECK(!"startup reason without a solution"); }
        }
    const std::wstring priv = box + L"\\private"; auto icacls = [](const std::wstring& a) { Sys::Run(L"icacls.exe", a, [](auto&, bool) {}); };
    CreateDirectoryW(priv.c_str(), nullptr); WriteFile(priv + L"\\x.exe", 1);
    icacls(L"\"" + priv + L"\\x.exe\" /deny *S-1-1-0:(RA)"); icacls(L"\"" + priv + L"\" /deny *S-1-1-0:(RD)");
    CHECK(!is(priv + L"\\x.exe", N));   // it cannot be read, but it is there
    icacls(L"\"" + priv + L"\" /reset"); icacls(L"\"" + priv + L"\\x.exe\" /reset");
    Sys::Run(L"cmd.exe", L"/c mklink /J \"" + box + L"\\junction\" \"" + dir + L"\"", [](auto&, bool) {});
    CHECK(is(box + L"\\junction\\app.exe", Y) && is(box + L"\\junction\\gone.exe", U));
    // PATH, App Paths, 32-bit folders.
    CHECK(is(L"notepad.exe x.txt", Y) && is(L"notepad", Y));
    CHECK(is(sys + L"\\leafcore-nope.exe", N) && Exists(win + L"\\SysWOW64\\msvbvm60.dll") == (is(sys + L"\\msvbvm60.dll", U)));
    // Programs that run another file.
    const std::wstring q = L"\"";
    CHECK(is(L"rundll32.exe \"" + dir + L"\\lib.dll\",Go", Y) && is(L"rundll32.exe " + dir + L"\\nolib.dll,Go", N) && is(L"rundll32.exe shell32.dll,Go", Y) && is(L"rundll32 leafcore-nope.dll,Go", U));
    CHECK(is(L"wscript.exe //B \"" + dir + L"\\s.vbs\"", Y) && is(L"cscript \"" + dir + L"\\no.vbs\" /a", N) && is(L"wscript.exe //B " + freeDrive + L"s.vbs", U));
    CHECK(is(L"powershell.exe -NoProfile -File \"" + dir + L"\\no.ps1\"", N) && is(L"powershell.exe -Command \"& 'C:\\nope.ps1'\"", Y));
    CHECK(is(L"cmd.exe /c \"" + gone + q, N) && is(L"cmd /c \"\"" + gone + L"\" -x\"", N) && is(L"cmd.exe /c start \"\" \"" + gone + q, Y) && is(L"cmd.exe /c \"" + gone + L"\" & exit", Y) && is(L"cmd.exe /c " + dir + L"\\x.bat", Y));

    // ---- Taking out and putting back ----
    const std::wstring root = L"Software\\LeafCoreTest-" + std::to_wstring(GetCurrentProcessId()), folders = box + L"\\startup";
    for (auto* f : { L"", L"\\user", L"\\common" }) CreateDirectoryW((folders + f).c_str(), nullptr);
    SetTestRoot(root, folders);
    auto set = [&](const std::wstring& key, const wchar_t* name, DWORD type, const void* d, DWORD n) { return RegSetKeyValueW(HKEY_CURRENT_USER, (root + key).c_str(), name, type, d, n) == 0; };
    auto get = [&](const std::wstring& key, const wchar_t* name, DWORD& type) { std::vector<BYTE> v(4096); DWORD n = 4096; type = 0;
        if (RegGetValueW(HKEY_CURRENT_USER, (root + key).c_str(), name, RRF_RT_ANY | RRF_NOEXPAND, &type, v.data(), &n)) v.clear(); else v.resize(n); return v; };
    auto entry = [&](const wchar_t* name) { for (auto& e : List()) if (e.name == name) return e; Entry none; none.name = L"?"; return none; };
    auto str = [&](const std::wstring& key, const wchar_t* name, const std::wstring& v, DWORD type = REG_SZ) { return set(key, name, type, v.c_str(), (DWORD)(v.size() + 1) * 2); };
    CHECK(str(L"\\Entries\\0", L"Dead", q + gone + L"\" -x") && str(L"\\Entries\\0", L"Alive", there) && str(L"\\Entries\\0", L"Net", L"\\\\localhost\\leafcore-no-such-share\\x.exe"));
    CHECK(str(L"\\Entries\\2", L"Dead", L"%SystemDrive%\\LeafCoreNope\\x.exe", REG_EXPAND_SZ) && str(L"\\Entries\\3", L"!Once", gone));
    const BYTE off[12] = { 3, 0, 0, 0, 9, 8, 7, 6, 5, 4, 3, 2 };
    CHECK(set(L"\\HKCU\\Run", L"Dead", REG_BINARY, off, 12) && set(L"\\HKLM\\Run32", L"Dead", REG_BINARY, off, 12));
    CHECK(List().size() == 5);
    Entry dead = entry(L"Dead"), alive = entry(L"Alive"), net = entry(L"Net");
    CHECK(dead.why == Why::Missing && dead.removable && !dead.enabled && alive.why != Why::Missing && !alive.removable && net.why == Why::Unknown && !net.removable);
    CHECK(Remove(alive).step == Removal::Found && Remove(net).step == Removal::Found && entry(L"Alive").name == L"Alive");   // checked again, whatever the caller says
    Entry stale = dead; stale.command += L" ";
    CHECK(Remove(stale).step == Removal::Changed && entry(L"Dead").name == L"Dead");
    Entry never = dead; never.name = L"NotThere";
    CHECK(Remove(never).step == Removal::Changed);
    DWORD ty = 0, ty2 = 0;
    for (int src : { 0, 2, 3 }) {
        const wchar_t* name = src == 3 ? L"!Once" : L"Dead";
        const std::wstring key = L"\\Entries\\" + std::to_wstring(src), mark = src == 0 ? L"\\HKCU\\Run" : L"\\HKLM\\Run32";
        Entry e; for (auto& x : List()) if ((int)x.src == src && x.name == name) e = x;
        auto before = get(key, name, ty), m0 = get(mark, name, ty2); const DWORD t0 = ty, mt0 = ty2;
        Removal r = Remove(e);
        CHECK(e.removable && r.step == Removal::Done && Exists(r.file) && get(key, name, ty).empty() && (src == 3 || get(mark, name, ty2).empty()));
        CHECK(ListSaved().size() == 1 && ListSaved()[0].e.name == name && ListSaved()[0].e.command == e.command && ListSaved()[0].e.needsAdmin == (src == 2));
        CHECK(Restore(r.file) == 0 && get(key, name, ty) == before && ty == t0 && get(mark, name, ty2) == m0 && ty2 == mt0 && !Exists(r.file) && ListSaved().empty());
    }
    {   // A number and an identifier instead of a program, switched off: marked, taken out and put back.
        CHECK(str(L"\\Entries\\0", L"AF_counter", L"1") && str(L"\\Entries\\0", L"AF_uuid", L"01234567-89ab-4cde-8f01-23456789abcd") && str(L"\\Entries\\0", L"Word", L"leafcore-nope") && set(L"\\HKCU\\Run", L"AF_uuid", REG_BINARY, off, 12));
        for (auto* n : { L"AF_counter", L"AF_uuid" }) {
            Entry e = entry(n); auto before = get(L"\\Entries\\0", n, ty);
            CHECK(e.why == Why::NoProgram && e.removable && e.suspicious && Options(e) == TakeOut);
            Removal r = Remove(e);
            CHECK(r.step == Removal::Done && get(L"\\Entries\\0", n, ty).empty() && Restore(r.file) == 0 && get(L"\\Entries\\0", n, ty) == before && entry(n).enabled == e.enabled);
        }
        Entry w = entry(L"Word");
        CHECK(w.why == Why::Unknown && !w.removable && Remove(w).step == Removal::Found);
        for (auto* n : { L"AF_counter", L"AF_uuid", L"Word" }) RegDeleteKeyValueW(HKEY_CURRENT_USER, (root + L"\\Entries\\0").c_str(), n);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, (root + L"\\HKCU\\Run").c_str(), L"AF_uuid");
    }
    CHECK(entry(L"Alive").command == there && List().size() == 5);   // the neighbours were never touched
    {   // Something new took its place: it is not overwritten, and the copy is kept.
        Removal r = Remove(entry(L"Dead"));
        CHECK(r.step == Removal::Done && str(L"\\Entries\\0", L"Dead", there) && Restore(r.file) == ERROR_ALREADY_EXISTS && Exists(r.file) && entry(L"Dead").command == there);
        CHECK(RegDeleteKeyValueW(HKEY_CURRENT_USER, (root + L"\\Entries\\0").c_str(), L"Dead") == 0 && Restore(r.file) == 0 && entry(L"Dead").command == dead.command);
    }
    {   // No copy, no removal.
        Settings::OverrideDir(box + L"\\cfg-blocked"); Settings::Dir(); WriteFile(box + L"\\cfg-blocked\\inicio", 1);
        Removal r = Remove(dead);
        CHECK(r.step == Removal::Backup && r.err != 0 && r.file.empty() && entry(L"Dead").command == dead.command);
        Settings::OverrideDir(box + L"\\cfg");
    }
    {   // A damaged or forged copy is refused and changes nothing.
        Removal r = Remove(entry(L"Dead"));
        const std::wstring bad = box + L"\\cfg\\inicio\\bad.lcstart";
        auto forge = [&](const std::string& s) { HANDLE h = CreateFileW(bad.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD n; ::WriteFile(h, s.data(), (DWORD)s.size(), &n, nullptr); CloseHandle(h); return Restore(bad); };
        CHECK(forge("leafcore-startup=1\nsrc=0\nname=4100\n") == ERROR_FILE_CORRUPT && forge("x") == ERROR_FILE_CORRUPT);
        const std::string evil = "leafcore-startup=1\nsrc=1\nname=45007600\ncommand=45007600\nwhen=\ntype=1\nattrs=0\nlogon=0\nsddl=\ndata=450076000000\nend=1\n";
        CHECK(!Sys::IsElevated() || forge(evil) == ERROR_INVALID_OWNER);   // "for all users", but not written by an administrator's Leaf Core
        CHECK(get(L"\\Entries\\1", L"Ev", ty).empty());
        DeleteFileW(bad.c_str());
        CHECK(Restore(r.file) == 0);
    }
    {   // A shortcut in the Startup folder.
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const std::wstring lnk = folders + L"\\user\\Dead link.lnk", other = folders + L"\\user\\Other.lnk";
        for (auto& f : { lnk, other }) {
            ComPtr<IShellLinkW> sl; ComPtr<IPersistFile> pf;
            CHECK(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl))) && SUCCEEDED(sl.As(&pf)));
            sl->SetPath(f == lnk ? gone.c_str() : there.c_str()); sl->SetArguments(L"-min"); pf->Save(f.c_str(), TRUE);
        }
        auto bytes = [](const std::wstring& f) { HANDLE h = CreateFileW(f.c_str(), GENERIC_READ, 7, nullptr, OPEN_EXISTING, 0, nullptr); std::string s(65536, 0); DWORD n = 0; ReadFile(h, s.data(), 65536, &n, nullptr); CloseHandle(h); s.resize(n); return s; };
        SetFileAttributesW(lnk.c_str(), FILE_ATTRIBUTE_READONLY);
        const std::string b0 = bytes(lnk);
        Entry e = entry(L"Dead link.lnk");
        CHECK(e.why == Why::Missing && e.removable && entry(L"Other.lnk").why != Why::Missing);
        Removal r = Remove(e);
        CHECK(r.step == Removal::Done && !Exists(lnk) && Exists(other) && Exists(there));
        CHECK(Restore(r.file) == 0 && bytes(lnk) == b0 && (GetFileAttributesW(lnk.c_str()) & FILE_ATTRIBUTE_READONLY));
        SetFileAttributesW(lnk.c_str(), FILE_ATTRIBUTE_NORMAL);
        CoUninitialize();
    }
    {   // One scheduled task, disabled and without triggers.
        const std::wstring name = L"LeafCoreTest-" + std::to_wstring(GetCurrentProcessId()), xml = box + L"\\task.xml";
        const std::wstring x = L"\xFEFF<?xml version=\"1.0\" encoding=\"UTF-16\"?><Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\"><Triggers/><Settings><Enabled>false</Enabled></Settings>"
                               L"<Actions><Exec><Command>" + gone + L"</Command><Arguments>-t</Arguments></Exec></Actions></Task>";
        HANDLE h = CreateFileW(xml.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD n; ::WriteFile(h, x.data(), (DWORD)x.size() * 2, &n, nullptr); CloseHandle(h);
        auto run = [&](const std::wstring& a, std::wstring* out = nullptr) { return Sys::Run(L"schtasks.exe", a, [&](auto& l, bool) { if (out) *out += l + L"\n"; }).exitCode; };
        const std::wstring q1 = L"/query /xml /tn \"" + name + q; std::wstring before, after;
        if (run(L"/create /tn \"" + name + L"\" /xml \"" + xml + q) == 0) {
            run(q1, &before);
            Entry e; e.src = Source::Task; e.name = L"\\" + name; e.command = q + gone + L"\" -t";
            Entry foreign = e; foreign.name = L"\\Microsoft\\Windows\\Defrag\\ScheduledDefrag";
            CHECK(Remove(foreign).step == Removal::NotAllowed);
            Removal r = Remove(e);
            CHECK(r.step == Removal::Done && run(q1) != 0);
            const DWORD back = Restore(r.file);
            run(q1, &after);
            CHECK(back == 0 && run(q1) == 0 && after == before && before.find(L"<Enabled>false</Enabled>") != std::wstring::npos);
            run(L"/delete /f /tn \"" + name + q);
            CHECK(run(q1) != 0);
        } else wprintf(L"  (task not tested: it could not be created)\n");
    }
    {   // "Revisado": tied to the entry, its command and the reason; survives a new reading; can be taken back.
        Entry e = entry(L"Net");
        CHECK(Blocks(e) && SetReviewed(e, true) && !Blocks(e) && !Blocks(entry(L"Net")) && entry(L"Net").reviewed && Blocks(entry(L"Dead")));
        CHECK(str(L"\\Entries\\0", L"Net", L"\\\\localhost\\leafcore-no-such-share\\y.exe") && Blocks(entry(L"Net")));
        CHECK(str(L"\\Entries\\0", L"Net", L"\\\\localhost\\leafcore-no-such-share\\x.exe") && !Blocks(entry(L"Net")));
        e = entry(L"Net");
        CHECK(SetReviewed(e, false) && Blocks(entry(L"Net")) && Settings::Get(L"startupReviewed").empty());
        std::vector<Entry> two(2); two[0].name = L"a"; two[1].name = L"b"; two[0].target = two[1].target = there; two[0].signedOk = two[1].signedOk = true;
        Flag(two); const Why w = two[0].why;   // the sandbox is under Temp: that reason comes first
        two[0].target = two[1].target = sys + L"\\notepad.exe"; Flag(two);
        CHECK(w == Why::Temp && two[0].why == Why::Duplicate && two[1].why == Why::Duplicate);
        two[1].enabled = false; Flag(two);
        CHECK(two[0].why == Why::None && two[1].why == Why::None);   // switching one off settles it
    }
    SetTestRoot(L"");
    CHECK(RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str()) == 0);
}

// The widget layer, on a real but hidden window: animations settle and lists fade.
static void TestUi() {
    wprintf(L"[ui]\n");
    HWND w = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, L"STATIC", L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, nullptr, nullptr);
    Gfx gfx; CHECK(w && gfx.Init(w));
    Ui ui(gfx); ui.dt = 0.016f;
    auto frame = [&](auto draw) { ui.BeginFrame(); gfx.Begin(96); gfx.Clear(D2D1::ColorF(0, 0, 0, 0)); draw(); ui.EndFrame(); gfx.dc()->EndDraw(); };
    // A startup row: "Desinstalar" (id + 11) disabled beside the switch (id + 13), which used to share a value with it.
    for (int k = 0; k < 4; ++k) {
        const Id id = MakeId("row", k); const bool on = k & 1, can = (k & 2) != 0;
        for (int i = 0; i < 200; ++i) frame([&] { ui.Button(id + 10, { 0, 0, 90, 32 }, L"a", BtnStyle::Secondary, true); ui.Button(id + 11, { 100, 0, 90, 32 }, L"b", BtnStyle::Secondary, can); ui.Switch(id + 13, { 200, 0, 46, 26 }, on, true, L"c"); });
        CHECK(ui.AnimAt(PartId(id + 13, Part::Value)) == (on ? 1.f : 0.f) && !ui.Animating());
    }
    std::set<Id> keys; size_t n = 0;
    for (Id i = 0; i < 2000; ++i) { keys.insert(MakeId("x") + i); ++n; for (int p = 0; p <= (int)Part::SegW; ++p) { keys.insert(PartId(MakeId("x") + i, (Part)p)); ++n; } }
    CHECK(keys.size() == n);   // no widget's animation is on another's id
    // Keyboard: the row ends up clear of the fade, except at the ends, where there is none; and it stays put.
    CHECK(Ui::Reveal(0, 0, 66, 300, 1000) == 0 && Ui::Reveal(500, 520, 66, 300, 1000) == 520 - Ui::kFade - 4 && Ui::Reveal(0, 280, 66, 300, 1000) == 280 + 66 + Ui::kFade + 4 - 300);
    CHECK(Ui::Reveal(900, 1234, 66, 300, 1000) == 1000 && Ui::Reveal(100, 200, 66, 300, 1000) == 100);
    bool stable = true; for (float h : { 66.f, 262.f, 299.f, 300.f, 420.f }) { float s = Ui::Reveal(0, 700, h, 300, 1000); if (Ui::Reveal(s, 700, h, 300, 1000) != s) stable = false; }
    CHECK(stable);
    // The fade itself, read back from the picture: list from y = 50 to 250, white content everywhere.
    auto column = [&](float scroll, float max) {
        std::vector<int> a(300, -1); ComPtr<ID2D1Bitmap1> cpu; ComPtr<ID2D1Image> img; ComPtr<ID2D1Bitmap1> src;
        frame([&] { ui.BeginList({ 20, 50, 300, 200 }, scroll, max); gfx.FillRect({ 0, 0, 400, 300 }, D2D1::ColorF(1, 1, 1, 1)); ui.EndList(); });
        gfx.dc()->GetTarget(&img);
        if (!img || FAILED(img.As(&src)) || FAILED(gfx.dc()->CreateBitmap({ 400, 300 }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, src->GetPixelFormat()), &cpu)) || FAILED(cpu->CopyFromBitmap(nullptr, src.Get(), nullptr))) return a;
        D2D1_MAPPED_RECT m; if (FAILED(cpu->Map(D2D1_MAP_OPTIONS_READ, &m))) return a;
        for (int y = 0; y < 300; ++y) a[y] = m.bits[y * m.pitch + 100 * 4 + 3];
        cpu->Unmap(); return a;
    };
    auto none = column(0, 0), top = column(0, 500), mid = column(250, 500), end = column(500, 500), few = column(7, 500);
    CHECK(none[41] == 0 && none[43] == 255 && none[256] == 255 && none[259] == 0);          // nothing to scroll: no fade
    CHECK(top[43] == 255 && top[150] == 255 && top[256] < 20 && top[225] == 255);           // at the top, only below
    CHECK(mid[43] < 20 && mid[256] < 20 && mid[56] > 80 && mid[56] < 180 && mid[75] == 255 && mid[225] == 255);
    CHECK(end[43] < 20 && end[256] == 255 && few[43] > 150 && few[43] < 250);               // it grows with the first pixels scrolled
    bool smooth = true; for (int y = 43; y < 75; ++y) if (mid[y + 1] < mid[y] || mid[y + 1] - mid[y] > 20) smooth = false;
    CHECK(smooth);
    DestroyWindow(w);
}

// Monitor del sistema: instance parsing, Task Manager's GPU rule, and two real samples (read-only).
static void TestCpuTemp() {
    wprintf(L"[cputemp]\n");
    CHECK(std::fabs(CpuTemp::DecodeTctl(360u << 21, 0) - 45.0) < 1e-9);              // 360/8 = 45 °C
    CHECK(std::fabs(CpuTemp::DecodeTctl((760u << 21) | 0x80000, 0) - 46.0) < 1e-9);   // range select: -49
    CHECK(std::fabs(CpuTemp::DecodeTctl((760u << 21) | 0x30000, 0) - 46.0) < 1e-9);   // TJ_SEL: -49
    CHECK(std::fabs(CpuTemp::DecodeTctl(560u << 21, -20) - 50.0) < 1e-9);
    CHECK(CpuTemp::DecodeTctl(0, 0) == -1 && CpuTemp::DecodeTctl(2000u << 21, 0) == -1);
    CHECK(CpuTemp::TdieOffset(L"AMD Ryzen 7 9800X3D 8-Core Processor") == 0 && CpuTemp::TdieOffset(L"AMD Ryzen 7 1700X") == -20);
    CpuTemp::Reader r;   // without PawnIO this must simply be unavailable
    double t = r.Read();
    CHECK(r.Available() ? (t == -1 || (t > 0 && t < 125)) : t == -1);
    wprintf(L"  cpu temperature: %s %.1f\n", r.Available() ? L"PawnIO" : L"unavailable", t);
}

static void TestEndProcess() {
    SysMon::Proc sv; sv.pid = 900; sv.name = L"svchost.exe"; sv.created = 1;
    CHECK(SysMon::EndBlockReason(sv) != nullptr);
    SysMon::Proc self; self.pid = GetCurrentProcessId(); self.name = L"x.exe"; self.created = 1;
    CHECK(SysMon::EndBlockReason(self) != nullptr);
    SysMon::Proc nq; nq.pid = 999; nq.name = L"x.exe";   // could not be queried
    CHECK(SysMon::EndBlockReason(nq) != nullptr);
    CHECK(SysMon::EndProcess(4, 1) == ERROR_PROCESS_IS_PROTECTED);
    // A child of our own: a wrong creation time is refused (PID reuse), the right one ends it.
    wchar_t cmd[] = L"ping.exe -n 60 127.0.0.1";
    STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{};
    CHECK(CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
    FILETIME c, e, k, u; GetProcessTimes(pi.hProcess, &c, &e, &k, &u);
    uint64_t created = ((uint64_t)c.dwHighDateTime << 32) | c.dwLowDateTime;
    SysMon::Proc ch; ch.pid = pi.dwProcessId; ch.name = L"PING.EXE"; ch.created = created;
    CHECK(SysMon::EndBlockReason(ch) == nullptr);
    CHECK(SysMon::EndProcess(pi.dwProcessId, created + 1) == ERROR_NOT_FOUND);
    CHECK(WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT);
    CHECK(SysMon::EndProcess(pi.dwProcessId, created) == 0);
    CHECK(WaitForSingleObject(pi.hProcess, 2000) == WAIT_OBJECT_0);
    CHECK(SysMon::EndProcess(pi.dwProcessId, created) == ERROR_NOT_FOUND);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
}

static void TestSysMon() {
    wprintf(L"[sysmon]\n");
    DWORD pid = 0; std::wstring t, l;
    CHECK(SysMon::ParseGpuInstance(L"pid_1234_luid_0x00000000_0x0000D1E2_phys_0_eng_0_engtype_3D", pid, t, l) && pid == 1234 && t == L"3D" && l == L"0x00000000_0x0000D1E2");
    CHECK(!SysMon::ParseGpuInstance(L"luid_0x00000000_0x0000D1E2_phys_0", pid, t, l));
    CHECK(SysMon::GpuBusiest({ { L"3D", 20 }, { L"3D", 15 }, { L"VideoDecode", 30 }, { L"Copy", 1 } }) == 35);
    CHECK(SysMon::GpuBusiest({ { L"3D", 80 }, { L"3D", 70 } }) == 100);
    SysMon::Sampler sm;
    sm.Take(); Sleep(1000);
    SysMon::Sample s = sm.Take();
    CHECK(s.cpu >= 0 && s.cpu <= 100 && !s.cores.empty());
    CHECK(s.memTotal > 0 && s.memUsed > 0 && s.memUsed <= s.memTotal && s.commitLimit >= s.commitUsed);
    CHECK(s.procs.size() > 20);
    bool self = false; for (auto& p : s.procs) if (p.pid == GetCurrentProcessId() && p.mem > 0) self = true;
    CHECK(self);
    CHECK(s.gpuTemp == -1 || (s.gpuTemp > 0 && s.gpuTemp < 130));
    wprintf(L"  cpu %.1f%%  cores %d  ram %llu/%llu MB  gpu '%s' %.1f%%  vram %llu/%llu MB  temp %d  disks %d  procs %d\n", s.cpu, (int)s.cores.size(),
            s.memUsed >> 20, s.memTotal >> 20, s.gpuName.c_str(), s.gpu, s.gpuMemUsed >> 20, s.gpuMemTotal >> 20, s.gpuTemp, (int)s.disks.size(), (int)s.procs.size());
}

static void TestUninstallHelpers() {
    using namespace Updater;
    std::wstring f, a;
    CHECK(SplitCommand(L"\"C:\\Program Files\\7-Zip\\Uninstall.exe\"", f, a) && f == L"C:\\Program Files\\7-Zip\\Uninstall.exe" && a.empty());
    CHECK(SplitCommand(L"C:\\Program Files (x86)\\App\\unins000.exe /LOG", f, a) && f == L"C:\\Program Files (x86)\\App\\unins000.exe" && a == L"/LOG");
    CHECK(SplitCommand(L"MsiExec.exe /I{AAAA-BBBB}", f, a) && f == L"MsiExec.exe" && a == L"/I{AAAA-BBBB}");
    CHECK(SplitCommand(L"\"C:\\a b\\setup.exe\" --uninstall --channel=stable", f, a) && f == L"C:\\a b\\setup.exe" && a == L"--uninstall --channel=stable");
    CHECK(!SplitCommand(L"   ", f, a));
    InstalledApp msi; msi.uninstall = L"MsiExec.exe /I{AAAA-BBBB}";
    CHECK(UninstallCommand(msi) == L"MsiExec.exe /X{AAAA-BBBB}");   // remove, not change/repair
    InstalledApp exe; exe.uninstall = L"\"C:\\Tools\\Install\\uninst.exe\" /I";
    CHECK(UninstallCommand(exe) == exe.uninstall);                    // only msiexec is touched
    CHECK(IsEssential(L"Microsoft Edge", L"Microsoft Corporation"));
    CHECK(IsEssential(L"Microsoft Visual C++ 2022 X64 Minimum Runtime", L"Microsoft Corporation"));
    CHECK(!IsEssential(L"Microsoft Teams", L"Microsoft Corporation"));
    CHECK(!IsEssential(L"Windows Terminal Preview", L"Some Vendor"));
    std::vector<InstalledApp> apps(3);
    apps[0].name = L"AIDA64 Extreme v7.70"; apps[0].version = L"7.70";
    apps[1].name = L"Eclipse Temurin JRE con Hotspot 21.0.12.1+1 (x64)"; apps[1].version = L"21.0.12.101";
    apps[2].name = L"AIDA64 Extreme v7.70"; apps[2].version = L"7.71";
    Package p; p.name = L"Eclipse Temurin JRE con Hotspot\x2026"; p.installed = L"21.0.12.101";
    CHECK(MatchApp(p, apps) == 1);                                    // name cut by WinGet
    p.name = L"AIDA64 Extreme v7.70"; p.installed = L"7.71";
    CHECK(MatchApp(p, apps) == 2);                                    // same name: the version decides
    p.name = L"Otra"; CHECK(MatchApp(p, apps) == -1);
    // Read-only look at this PC's installed-apps list: nothing is run or removed.
    std::vector<InstalledApp> real = ListInstalled();
    CHECK(!real.empty());
    CHECK(real.empty() || StillInstalled(real.front()));
    bool keys = true; for (auto& x : real) keys = keys && !x.subkey.empty() && !x.name.empty();
    CHECK(keys);
}

static void TestLang() {
    using namespace Lang;
    for (Lang::Id id : { En, Fr, De }) CHECK(MissingRows(id) == 0);   // empty text or placeholders that differ from Spanish
    SetForTest(En);
    CHECK(std::wstring(T(L"Ajustes")) == L"Settings");
    CHECK(std::wstring(T(L"texto sin traducir")) == L"texto sin traducir");   // unknown text falls back to Spanish
    CHECK(Fmt(T(L"Paso {0}: {1}"), { L"2", L"DISM" }) == L"Step 2: DISM");
    CHECK(FormatBytes(1536ull * 1024) == L"1.50 MB");
    CHECK(FormatCount(12345) == L"12,345");
    SetForTest(Fr);
    CHECK(std::wstring(T(L"Limpieza")) == L"Nettoyage");
    CHECK(FormatBytes(1536ull * 1024).find(L"Mo") != std::wstring::npos);
    SetForTest(De);
    CHECK(std::wstring(T(L"Iniciar limpieza")) == L"Bereinigung starten");
    CHECK(FormatBytes(1536ull * 1024) == L"1,50 MB");
    SetForTest(Es);
    CHECK(std::wstring(T(L"Ajustes")) == L"Ajustes");
    CHECK(FormatBytes(1536ull * 1024) == L"1,50 MB");
    LazyText lt = Lazy(L"Limpieza terminada");   // built again in the language of the moment
    SetForTest(En); CHECK(Show(lt) == L"Cleanup finished");
    SetForTest(Es); CHECK(Show(lt) == L"Limpieza terminada");
}

static void TestLeafMotion() {
    LeafMotion::Run r(1.0, 7);
    CHECK(r.Running() && r.Busy(1.1));
    for (double t = 1.0; t < 3.0; t += 1 / 60.0) r.Step(t);
    r.Finish(LeafMotion::End::Ok, 3.0);
    CHECK(!r.Running() && r.Busy(3.5));
    LeafMotion::Pose p{};
    bool finite = true;
    for (double t = 3.0; t < 7.0; t += 1 / 60.0) { p = r.Step(t); finite = finite && std::isfinite(p.psi) && std::isfinite(p.s) && std::isfinite(p.roll); }
    CHECK(finite);
    CHECK(!r.Busy(7.0));
    CHECK(std::fabs(p.s - 1) < 0.05f && p.a > 0.95f);   // a fresh leaf at rest after the exit
    // A result that arrives at once still gets the minimum run; an error too; a stop does not.
    for (LeafMotion::End k : { LeafMotion::End::Ok, LeafMotion::End::Error }) {
        LeafMotion::Run q(10.0, 3);
        q.Step(10.0); q.Step(10.02);
        q.Finish(k, 10.02);
        CHECK(q.EndTime() >= 10.0 + LeafMotion::Run::kMinRun - 0.05);
        // The pose stays continuous across the hand-over from the glide (loop) to the result.
        LeafMotion::Pose a{}, b{}; double t = 10.04;
        for (; t < q.EndTime() - 0.5 / 60; t += 1 / 60.0) a = q.Step(t);
        b = q.Step(t + 2 / 60.0);
        CHECK(std::fabs(b.roll - a.roll) < 15.f && std::fabs(b.psi - a.psi) < 8.f && std::fabs(b.s - a.s) < 0.05f);
    }
    LeafMotion::Run c(20.0, 5); c.Step(20.0); c.Finish(LeafMotion::End::Cancel, 20.02);
    CHECK(c.EndTime() == 20.02);
}

static void TestDrives() {
    using namespace Drives;
    // NVMe health log: 37 C, 5 % used, spare 100/10, 2,000,000 data units, 1234 h, 0 media errors.
    uint8_t log[512] = {};
    log[1] = (uint8_t)((273 + 37) & 0xFF); log[2] = (uint8_t)((273 + 37) >> 8);
    log[3] = 100; log[4] = 10; log[5] = 5;
    uint64_t units = 2000000; for (int i = 0; i < 8; ++i) log[48 + i] = (uint8_t)(units >> (8 * i));
    log[128] = 0xD2; log[129] = 0x04;
    Health n; DecodeNvmeHealth(log, n);
    CHECK(n.source && n.tempC == 37 && n.lifePct == 95 && n.sparePct == 100 && n.powerOnHours == 1234 && n.mediaErrors == 0);
    CHECK(std::fabs(n.writtenTB - 1.024) < 0.001);
    CHECK(Assess(Kind::NvmeSsd, n).state == State::Good);
    log[5] = 120; Health worn; DecodeNvmeHealth(log, worn); CHECK(worn.lifePct == 0 && Assess(Kind::NvmeSsd, worn).state == State::Bad);
    log[5] = 5; log[0] = 0x08; Health ro; DecodeNvmeHealth(log, ro); CHECK(Assess(Kind::NvmeSsd, ro).state == State::Bad);
    // ATA SMART table: 5 reallocated = 3, 9 hours = 14265, 194 temp = 31, 197 pending = 0, 231 life 87.
    uint8_t ata[512] = {};
    auto put = [&](int slot, int id, int cur, uint64_t raw) {
        uint8_t* a = ata + 2 + slot * 12; a[0] = (uint8_t)id; a[3] = (uint8_t)cur;
        for (int i = 0; i < 6; ++i) a[5 + i] = (uint8_t)(raw >> (8 * i)); };
    put(0, 5, 100, 3); put(1, 9, 99, 14265); put(2, 194, 31, 0x0000001F0012001Full); put(3, 197, 100, 0); put(4, 231, 87, 0);
    Health a; DecodeAtaSmart(ata, true, a);
    CHECK(a.reallocated == 3 && a.powerOnHours == 14265 && a.tempC == 31 && a.pending == 0 && a.lifePct == 87);
    CHECK(Assess(Kind::SataSsd, a).state == State::Watch);
    Health hdd; DecodeAtaSmart(ata, false, hdd); CHECK(hdd.lifePct == -1);   // no wear attribute on an HDD
    Health none; CHECK(Assess(Kind::Hdd, none).state == State::Unknown);
    Health bad; bad.source = true; bad.pending = 2; CHECK(Assess(Kind::Hdd, bad).state == State::Bad);
    CHECK(VendorOf(L"Samsung SSD 990 PRO 1TB") == L"Samsung" && VendorOf(L"WDC WD40EFPX-68C6CN0") == L"Western Digital");
    CHECK(VendorOf(L"WD BLACK SN850X") == L"Western Digital" && VendorOf(L"ST2000DM008-2FR102") == L"Seagate" && VendorOf(L"STORAGE X") == L"");
    CHECK(NeedsRepair(7) && NeedsRepair(13) && !NeedsRepair(4) && ScanClean(4) && ScanClean(0) && !ScanClean(7));
    // Real inventory, read-only: the Windows volume is found under exactly one disk, no disk twice.
    auto disks = List();
    int sys = 0; std::vector<int> nums;
    for (auto& d : disks) { nums.push_back(d.number); for (auto& v : d.vols) if (v.system) ++sys;
        wprintf(L"    disk %d %s [%s] vols=%zu temp=%d life=%d\n", d.number, d.model.c_str(), KindText(d.kind), d.vols.size(), d.h.tempC, d.h.lifePct); }
    std::sort(nums.begin(), nums.end());
    CHECK(!disks.empty() && sys == 1 && std::adjacent_find(nums.begin(), nums.end()) == nums.end());
    // Opt-in, read-only checks against the real volumes (online scan = chkdsk /scan, fragmentation
    // analysis): WT_SELFTEST_REAL_DRIVES=1. Nothing is repaired, trimmed or defragmented.
    wchar_t flag[4];
    if (GetEnvironmentVariableW(L"WT_SELFTEST_REAL_DRIVES", flag, 4) && Sys::IsElevated())
        for (auto& d : disks) for (auto& v : d.vols) {
            int days = DaysSinceOptimized(v);
            int rec = d.kind == Kind::Hdd ? DefragRecommended(v) : -2;
            auto r = Scan(v);
            wprintf(L"    %c: scan ok=%d status=%d err=%lu  days=%d defragRec=%d\n", v.letter, r.ok, r.status, r.error, days, rec);
            CHECK(r.ok && r.status >= 0);
            if (d.kind == Kind::Hdd) CHECK(rec == 0 || rec == 1);
        }
}

// A disk in memory with what the tools have to face: unreadable places that heal when written (or
// not), and fake capacity, both kinds: past the end everything is lost, or it lands on the beginning.
struct FakeDisk : DriveTools::BlockDev {
    std::vector<uint8_t> mem; uint64_t claimed, real; bool wraps; uint32_t sector = 512;
    std::set<uint64_t> bad, dead;   // 4 KB places: unreadable until written / for ever
    int writes = 0;
    FakeDisk(uint64_t claimed_, uint64_t real_, bool wraps_) : mem((size_t)real_), claimed(claimed_), real(real_), wraps(wraps_) {
        uint64_t x = 1; for (size_t i = 0; i + 8 <= mem.size(); i += 8) { x = x * 6364136223846793005ull + 1442695040888963407ull; memcpy(&mem[i], &x, 8); } }
    uint64_t Size() const override { return claimed; }
    uint32_t Sector() const override { return sector; }
    DWORD Read(uint64_t off, void* p, uint32_t len) override {
        if (off + len > claimed || off % sector || len % sector) return ERROR_INVALID_PARAMETER;
        for (uint64_t b = off / 4096; b <= (off + len - 1) / 4096; ++b) if (bad.count(b) || dead.count(b)) return ERROR_CRC;
        for (uint32_t i = 0; i < len; i += sector) {
            uint64_t o = off + i;
            if (o >= real && !wraps) memset((uint8_t*)p + i, 0, sector); else memcpy((uint8_t*)p + i, &mem[(size_t)(o % real)], sector);
        }
        return 0;
    }
    DWORD Write(uint64_t off, const void* p, uint32_t len) override {
        if (off + len > claimed || off % sector || len % sector) return ERROR_INVALID_PARAMETER;
        ++writes;
        for (uint64_t b = off / 4096; b <= (off + len - 1) / 4096; ++b) bad.erase(b);
        for (uint32_t i = 0; i < len; i += sector) { uint64_t o = off + i; if (o < real || wraps) memcpy(&mem[(size_t)(o % real)], (const uint8_t*)p + i, sector); }
        return 0;
    }
};

static void TestDriveTools(const std::wstring& box) {
    using namespace DriveTools;
    wprintf(L"[drive tools]\n");
    const uint64_t M = 1ull << 20;
    // Surface: finds exactly the unreadable places and writes nothing.
    {
        FakeDisk d(64 * M, 64 * M, false);
        auto before = d.mem;
        d.bad = { 1000, 1001, 9000 }; d.dead = { 12000 };
        float last = 0;
        Surface s = ScanSurface(d, true, nullptr, [&](const Surface& x) { last = x.frac; });
        CHECK(s.done && s.bad.size() == 3 && s.bad[0].off == 1000 * 4096 && s.bad[0].len == 8192 && s.bad[1].off == 9000 * 4096 && s.bad[2].off == 12000 * 4096);
        CHECK(d.writes == 0 && d.mem == before && last == 1.f && s.read == 64 * M);
        CHECK(std::count(s.cells.begin(), s.cells.end(), (uint8_t)Bad) >= 3 && std::count(s.cells.begin(), s.cells.end(), (uint8_t)Unread) == 0);
        // Repair: the ones that can be written come back, the dead one is reported, nothing else changes.
        SectorRepair r = RepairSectors(d, s.bad, nullptr, nullptr);
        CHECK(r.rewritten == 3 * 4096 && r.failed == 4096 && r.left.size() == 1 && r.left[0].off == 12000 * 4096 && !r.error);
        s = ScanSurface(d, true, nullptr, nullptr);
        CHECK(s.bad.size() == 1);
        memset(&before[1000 * 4096], 0, 8192); memset(&before[9000 * 4096], 0, 4096); memset(&before[12000 * 4096], 0, 4096); memset(&d.mem[12000 * 4096], 0, 4096);
        CHECK(d.mem == before);
        std::atomic<bool> stop{ true };
        CHECK(ScanSurface(d, true, &stop, nullptr).cancelled);
    }
    // Real capacity: the right size, and the contents come back exactly as they were.
    struct Case { uint64_t claimed, real; bool wraps; } cases[] = {
        { 512 * M, 512 * M, false }, { 1024 * M, 128 * M, true }, { 1024 * M, 128 * M, false }, { 2048 * M, 200 * M, true },
        { 2048 * M, 200 * M, false }, { 1000 * M, 333 * M, true }, { 1000 * M, 777 * M, false }, { 64 * M, 64 * M, false } };
    for (auto& c : cases) {
        FakeDisk d(c.claimed, c.real, c.wraps);
        auto before = d.mem;
        Capacity r = ProbeCapacity(d, nullptr, nullptr);
        bool fake = c.real < c.claimed;
        wprintf(L"    claimed %llu MB, real %llu MB: verdict %d, found %llu MB\n", c.claimed / M, c.real / M, (int)r.verdict, r.real / M);
        CHECK(r.verdict == (fake ? Verdict::Fake : Verdict::Genuine) && r.real <= c.real && r.real + 2 * M >= c.real && (!fake || r.wraps == c.wraps));
        CHECK(r.restored && d.mem == before);
    }
    // A failing disk is not called fake, and one that cannot be read at the start is left alone.
    { FakeDisk d(512 * M, 512 * M, false); auto before = d.mem; for (uint64_t b = 60000; b < 75000; ++b) d.dead.insert(b);
      CHECK(ProbeCapacity(d, nullptr, nullptr).verdict == Verdict::Damaged && d.mem == before); }
    { FakeDisk d(512 * M, 512 * M, false); d.dead = { 5000 }; CHECK(ProbeCapacity(d, nullptr, nullptr).verdict == Verdict::Damaged && d.writes == 0); }
    // The full test: capacity and every bad place.
    for (auto& c : cases) if (c.claimed <= 1024 * M) { FakeDisk d(c.claimed, c.real, c.wraps); FullTest t = TestAll(d, nullptr, nullptr); CHECK(t.fake == (c.real < c.claimed) && t.real <= c.real && t.real + 2 * M >= c.real && !t.error); }
    { FakeDisk d(128 * M, 128 * M, false); d.bad = { 100 }; d.dead = { 20000, 20001 }; FullTest t = TestAll(d, nullptr, nullptr); CHECK(!t.fake && t.bad.size() == 1 && t.bad[0].off == 20000 * 4096 && t.bad[0].len == 8192); }

    // Boot sectors: only a copy with a real file system behind it is put back, and the damaged one is kept.
    {
        FakeDisk d(64 * M, 64 * M, false);
        std::fill(d.mem.begin(), d.mem.end(), (uint8_t)0);
        const Extent part{ M, 32 * M };
        uint8_t* p = &d.mem[(size_t)M]; const uint64_t sectors = part.len / 512;
        auto boot = [&](uint8_t* b) { memset(b, 0, 512); memcpy(b + 3, "NTFS    ", 8); b[11] = 0; b[12] = 2; b[13] = 8; uint64_t t = sectors - 1, mft = 100; memcpy(b + 0x28, &t, 8); memcpy(b + 0x30, &mft, 8); b[510] = 0x55; b[511] = 0xAA; };
        boot(p); boot(p + part.len - 512); memcpy(p + 100 * 4096, "FILE", 4);
        BootFs fs;
        CHECK(CheckBoot(d, part, &fs) == Boot::Fine && fs == BootFs::Ntfs && RestoreBoot(d, part, box + L"\\b.bin") == ERROR_INVALID_DATA);
        auto good = d.mem;
        memset(p, 0xEE, 512);
        CHECK(CheckBoot(d, part, &fs) == Boot::Restorable && fs == BootFs::Ntfs);
        CHECK(RestoreBoot(d, part, box + L"\\no\\such\\b.bin") != 0 && p[0] == 0xEE);        // without the copy there is no change
        CHECK(RestoreBoot(d, part, box + L"\\b.bin") == 0 && d.mem == good && CheckBoot(d, part, nullptr) == Boot::Fine);
        memset(p, 0xEE, 512); memset(p + 100 * 4096, 0, 4);
        CHECK(CheckBoot(d, part, nullptr) == Boot::Unknown);                                    // the copy leads nowhere
        memcpy(p + 3, "-FVE-FS-", 8);
        CHECK(CheckBoot(d, part, nullptr) == Boot::BitLocker && RestoreBoot(d, part, box + L"\\b.bin") != 0);
        // exFAT: 12 sectors with a checksum, the copy right after.
        std::fill(d.mem.begin(), d.mem.end(), (uint8_t)0);
        auto ex = [&](uint8_t* b) { memcpy(b + 3, "EXFAT   ", 8); uint64_t t = sectors; memcpy(b + 72, &t, 8); b[108] = 9; b[510] = 0x55; b[511] = 0xAA; b[2000] = 7;
            uint32_t s = 0; for (int i = 0; i < 512 * 11; ++i) if (i != 106 && i != 107 && i != 112) s = ((s << 31) | (s >> 1)) + b[i]; for (int i = 0; i < 128; ++i) memcpy(b + 512 * 11 + i * 4, &s, 4); };
        ex(p); ex(p + 12 * 512); good = d.mem;
        p[2000] = 8; CHECK(CheckBoot(d, part, &fs) == Boot::Restorable && fs == BootFs::ExFat && RestoreBoot(d, part, box + L"\\b.bin") == 0 && d.mem == good);
        p[2000] = 8; p[12 * 512 + 2000] = 9; CHECK(CheckBoot(d, part, nullptr) == Boot::Unknown);
    }
    // Rates from two readings of the counters: 100 MB read in one second, busy half of it.
    { Activity a, b; a.ok = b.ok = true; b.readBytes = 100000000; b.now = 10000000; b.idle = 5000000; b.reads = 100; b.readTime = 5000000;
      Rates r = RatesBetween(a, b); CHECK(std::fabs(r.readMBs - 100) < 0.01 && std::fabs(r.busy - 0.5) < 0.01 && std::fabs(r.latencyMs - 5) < 0.01 && r.writeMBs == 0);
      CHECK(RatesBetween(b, a).readMBs == 0); }

    // Erasing refuses a disk with Windows on it (an invented one, with a number that does not exist).
    { Disk w; w.number = 9999; w.size = 1ull << 40; w.vols.resize(1); w.vols[0].letter = L'C'; w.vols[0].system = true;
      Renewed r = Renew(w, RenewMode::Quick, 0, nullptr, nullptr); CHECK(!r.ok && r.error == ERROR_ACCESS_DENIED);
      CHECK(ProbeDisk(w, nullptr, nullptr).error == ERROR_ACCESS_DENIED && RepairDiskSectors(w, { { 0, 4096 } }, nullptr, nullptr).error == ERROR_ACCESS_DENIED); }
    // The disk of Windows is protected, and nobody gets to write on a disk that is not the one expected.
    for (auto& d : Drives::List()) {
        bool sys = std::any_of(d.vols.begin(), d.vols.end(), [](auto& v) { return v.system; });
        Protect p = WhyProtected(d);
        wprintf(L"    disk %d protected=%d\n", d.number, (int)p);
        if (sys) {
            CHECK(p == Protect::Windows);
        }
        if (Sys::IsElevated()) {
            DWORD e = 0; Disk other = d; other.serial += L"x"; CHECK(!OpenDisk(other, false, &e) && e == ERROR_DEVICE_REINITIALIZATION_NEEDED);
            other = d; other.size += 512; CHECK(!OpenDisk(other, false, &e) && e == ERROR_DEVICE_REINITIALIZATION_NEEDED);
            CHECK(OpenDisk(d, false, &e) && e == 0);
        }
    }
}

// The destructive tools for real, only on a mounted VHD given on purpose: WT_SELFTEST_VHD=<disk number>.
// Anything that is not a VHD is refused here, before the tools' own checks.
static void TestVhd(const std::wstring& box) {
    using namespace DriveTools;
    wchar_t env[16]; if (!GetEnvironmentVariableW(L"WT_SELFTEST_VHD", env, 16)) return;
    wprintf(L"[vhd %s]\n", env);
    const uint64_t M = 1ull << 20;
    const int n = _wtoi(env);
    auto find = [&](Disk& out) { for (auto& d : Drives::List()) if (d.number == n && d.fileBacked && WhyProtected(d) == Protect::No) { out = d; return true; } return false; };
    Disk d;
    if (!find(d)) { CHECK(!"WT_SELFTEST_VHD is not a mounted VHD"); return; }
    // What the disk looks like now, for the output: a failed CHECK does not say which part failed.
    auto look = [&](const wchar_t* when, const std::wstring& file) {
        Disk x; bool ok = find(x);
        wprintf(L"    %s: found=%d offline=%d readonly=%d vols=%zu noletter=%zu file=%d\n", when, ok, x.offline, x.readOnly, x.vols.size(), x.noLetter.size(), Exists(file));
        for (auto* l : { &x.vols, &x.noLetter }) for (auto& v : *l) { SetLastError(0); wchar_t fs[32]; BOOL g = GetVolumeInformationW(v.guidPath.c_str(), nullptr, 0, nullptr, nullptr, nullptr, fs, 32);
            wprintf(L"      %c: fs=%s raw=%d dirty=%d info error=%lu\n", v.letter ? v.letter : L'-', v.fs.c_str(), v.raw, v.dirty, g ? 0 : GetLastError()); }
    };
    auto show = [](const Renewed& r) { wprintf(L"    ok=%d error=%lu usable=%llu letter=%c bad=%llu fake=%d\n", r.ok, r.error, r.usable, r.letter ? r.letter : L'-', r.badBytes, r.fake); };
    // As new, quick: one NTFS partition that works.
    Renewed r = Renew(d, RenewMode::Quick, 0, nullptr, nullptr); show(r);
    CHECK(r.ok && r.letter && find(d) && d.vols.size() == 1 && d.vols[0].fs == L"NTFS");
    if (!r.ok) return;
    std::wstring f = std::wstring(1, d.vols[0].letter) + L":\\prueba.bin";
    WriteFile(f, 5000000);
    CHECK(Exists(f));
    // An open file stops everything before anything is written.
    HANDLE lock = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    { Renewed x = Renew(d, RenewMode::Quick, 0, nullptr, nullptr); CHECK(!x.ok && x.error == ERROR_SHARING_VIOLATION && Exists(f)); }
    CloseHandle(lock);
    // The capacity test on a genuine disk with files: they are still there afterwards.
    {
        DWORD e = 0;
        { VolumeLocks l(d); CHECK(!l.Error()); auto dev = OpenDisk(d, true, &e); CHECK(dev && !e);
          if (dev) { Capacity c = ProbeCapacity(*dev, nullptr, nullptr); wprintf(L"    probe verdict=%d real=%llu restored=%d error=%lu\n", (int)c.verdict, c.real, c.restored, c.error); CHECK(c.verdict == Verdict::Genuine && c.restored); } }
        Sleep(500);
        look(L"after the probe", f);
        auto s = Drives::Scan(d.vols[0]); wprintf(L"    scan ok=%d status=%d error=%lu\n", s.ok, s.status, s.error);
        CHECK(Exists(f) && s.ok && Drives::ScanClean(s.status));   // 0 or 4: Windows uses both for "no errors"
    }
    // Break the first sector of the partition: Windows stops recognising it, and it is recovered with its files.
    {
        DWORD e = 0; const Extent part{ d.vols[0].offset, d.vols[0].length };
        { VolumeLocks l(d); auto dev = OpenDisk(d, true, &e); alignas(4096) static uint8_t junk[4096]; memset(junk, 0xEE, sizeof(junk)); CHECK(dev && !l.Error() && dev->Write(part.off, junk, 4096) == 0); }
        Sleep(500);
        look(L"first sector broken", f);
        Disk b; CHECK(find(b) && b.vols.size() == 1 && b.vols[0].raw && !Exists(f));
        Report rep = Analyze(b, nullptr, nullptr);
        CHECK(std::any_of(rep.found.begin(), rep.found.end(), [](auto& x) { return x.p == Problem::BootSector; }));
        { VolumeLocks l(b); auto dev = OpenDisk(b, true, &e); CHECK(dev && RestoreBoot(*dev, part, box + L"\\boot.bin") == 0); }
        Sleep(500);
        CHECK(find(b) && b.vols.size() == 1 && b.vols[0].fs == L"NTFS" && Exists(f));
        // The first 4 KB also held the rest of $Boot, which only matters for starting up: chkdsk leaves it clean.
        auto c = Drives::Chkdsk(b.vols[0], false, nullptr); wprintf(L"    chkdsk /f code=%lu\n", c.code); CHECK(c.ran && c.code <= 2 && Exists(f));
    }
    // Read-only and offline, and back.
    {
        auto set = [&](DWORDLONG bits) { HANDLE h = CreateFileW((L"\\\\.\\PhysicalDrive" + std::to_wstring(n)).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            SET_DISK_ATTRIBUTES a{}; a.Version = sizeof(a); a.Attributes = bits; a.AttributesMask = DISK_ATTRIBUTE_OFFLINE | DISK_ATTRIBUTE_READ_ONLY; DWORD k = 0; BOOL ok = DeviceIoControl(h, IOCTL_DISK_SET_DISK_ATTRIBUTES, &a, sizeof(a), nullptr, 0, &k, nullptr); CloseHandle(h); return ok; };
        Disk b;
        CHECK(set(DISK_ATTRIBUTE_READ_ONLY) && find(b) && b.readOnly == 1 && MakeUsable(b) == 0 && find(b) && b.readOnly == 0);
        CHECK(set(DISK_ATTRIBUTE_OFFLINE) && find(b) && b.offline == 1 && MakeUsable(b) == 0);
        Sleep(1000); look(L"online again", f);
        CHECK(find(b) && b.offline == 0 && b.vols.size() == 1 && Exists(f));
    }
    CHECK(find(d));
    Speed s = MeasureSpeed(d, true, nullptr, nullptr);
    wprintf(L"    speed read %.0f write %.0f MB/s, %.0f / %.0f IOPS, error %lu\n", s.readMBs, s.writeMBs, s.readIops, s.writeIops, s.error);
    CHECK(!s.error && s.readMBs > 0 && s.readIops > 0 && Exists(f));
    // The size a fake disk would be cut to: partition table, volume and free space agree.
    const uint64_t real = 200 * M + 12345 * 512;
    r = Renew(d, RenewMode::RealSize, real, nullptr, nullptr); show(r);
    CHECK(r.ok && find(d) && d.gpt == 0 && d.partitions == 1 && d.vols.size() == 1 && d.vols[0].offset + d.vols[0].length <= real && d.vols[0].total > 180 * M && d.vols[0].total < real);
    // Everything written and read back, then ready to use at full size.
    r = Renew(d, RenewMode::Full, 0, nullptr, nullptr); show(r);
    CHECK(r.ok && !r.fake && !r.badBytes && find(d) && d.gpt == 1 && d.vols.size() == 1 && d.vols[0].total > d.size * 9 / 10);
}

static void TestSelfUpdate(const std::wstring& box) {
    using namespace SelfUpdate;
    wprintf(L"[self update]\n");
    auto cmp = [](const wchar_t* a, const wchar_t* b) { Version x, y; return Parse(a, x) && Parse(b, y) ? Compare(x, y) : 99; };
    CHECK(cmp(L"0.9.0-beta.1", L"v0.9.0-beta.2") < 0 && cmp(L"0.9.0-beta.10", L"0.9.0-beta.9") > 0);
    CHECK(cmp(L"1.0.0", L"1.0.0-beta.4") > 0 && cmp(L"0.10.0", L"0.9.9") > 0 && cmp(L"v1.2.3", L"1.2.3+build") == 0);
    Version v;
    CHECK(!Parse(L"", v) && !Parse(L"1.2", v) && !Parse(L"1.2.3x", v) && !Parse(L"1.2.3-", v) && !Parse(L"1.-2.3", v) && !Parse(L"latest", v));
    CHECK(Parse(Current(), v) && IsBeta(L"1.0.0-beta.1") && !IsBeta(L"1.0.0"));

    const std::string hash(64, 'a'), base = "https://github.com/" LC_REPO "/releases/download/";
    auto rel = [&](std::string tag, bool pre, std::string url, std::string digest, bool draft = false, std::string name = "LeafCore.exe") {
        return "{\"tag_name\":\"" + tag + "\",\"draft\":" + (draft ? "true" : "false") + ",\"prerelease\":" + (pre ? "true" : "false") +
               ",\"body\":\"- one\",\"assets\":[{\"name\":\"" + name + "\",\"state\":\"uploaded\",\"size\":100,\"browser_download_url\":\"" + url + "\",\"digest\":" + digest + "}]}"; };
    const std::string ok = "\"sha256:" + hash + "\"";
    auto pick = [&](const std::string& items, const wchar_t* cur) { Release r; bool bad; return PickRelease("[" + items + "]", cur, r, bad) && !bad ? r.version : bad ? L"bad" : L""; };
    const std::string b2 = rel("v0.9.0-beta.2", true, base + "v0.9.0-beta.2/LeafCore.exe", ok), b3 = rel("v0.9.0-beta.3", true, base + "x/LeafCore.exe", ok), s1 = rel("v1.0.0", false, base + "v1.0.0/LeafCore.exe", ok);
    CHECK(pick(b2 + "," + b3, L"0.9.0-beta.1") == L"0.9.0-beta.3");       // newest, whatever the order
    CHECK(pick(b3 + "," + s1 + "," + b2, L"0.9.0-beta.1") == L"1.0.0");    // betas move on to the stable version
    CHECK(pick(b2, L"0.9.0-beta.2") == L"" && pick(b2, L"0.9.0") == L"");  // same version; never back to a beta
    CHECK(pick(rel("v1.1.0-beta.1", true, base + "x/LeafCore.exe", ok), L"1.0.0") == L"");   // stable users get no betas
    CHECK(pick(rel("v1.1.0", true, base + "x/LeafCore.exe", ok), L"1.0.0") == L"");
    CHECK(pick(rel("v2.0.0", false, base + "x/LeafCore.exe", "null"), L"1.0.0") == L"");      // no hash
    CHECK(pick(rel("v2.0.0", false, base + "x/LeafCore.exe", "\"sha256:zz\""), L"1.0.0") == L"");
    CHECK(pick(rel("v2.0.0", false, "http://github.com/" LC_REPO "/releases/download/x/LeafCore.exe", ok), L"1.0.0") == L"");
    CHECK(pick(rel("v2.0.0", false, "https://github.com.evil.example/LeafCore.exe", ok), L"1.0.0") == L"");
    CHECK(pick(rel("v2.0.0", false, base + "x/LeafCore.exe", ok, true), L"1.0.0") == L"");    // draft
    CHECK(pick(rel("v2.0.0", false, base + "x/Other.exe", ok, false, "Other.exe"), L"1.0.0") == L"");
    CHECK(pick("{", L"1.0.0") == L"bad" && pick("", L"1.0.0") == L"");
    CHECK(PlainNotes(L"## Title\r\n- **Bold** and `code`\r\ntext\r\n* [link](https://x.y) end\r\n- c", 2) == L"\x2022 Bold and code\n\x2022 link end");

    // Replacing the exe: verified copy, atomic rename, nothing touched on any failure.
    std::wstring dir = box + L"\\upd", src = dir + L"\\new.exe", dst = dir + L"\\app.exe";
    CreateDirectoryW(dir.c_str(), nullptr);
    WriteFile(src, 3); WriteFile(dst, 10);
    const std::wstring sha = Sha256(src), old = Sha256(dst);
    CHECK(sha == L"cd2eb0837c9b4c962c22d2ff8b5441b7b45805887f051d39bf133b583baf6860");   // "xxx"
    CHECK(SwapExe(src, dst, std::wstring(64, L'0')) == Result::BadHash && Sha256(dst) == old && !Exists(dst + L".new"));
    HANDLE lock = CreateFileW(dst.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(SwapExe(src, dst, sha) == Result::InUse && Sha256(dst) == old && !Exists(dst + L".new"));
    CloseHandle(lock);
    CHECK(SwapExe(src, dst, sha) == Result::Ok && Sha256(dst) == sha && Exists(src));
    CHECK(SwapExe(dir + L"\\missing.exe", dst, sha) == Result::Disk && Sha256(dst) == sha);
    CHECK(PreviousVersion() == L"");
    HANDLE a = Lock(), b = Lock();   // one update at a time
    CHECK(a != INVALID_HANDLE_VALUE && b == INVALID_HANDLE_VALUE);
    CloseHandle(a); b = Lock(); CHECK(b != INVALID_HANDLE_VALUE); CloseHandle(b);
}

// Stands for a Windows deployment that never answers.
static winrt::Windows::Foundation::IAsyncOperation<int> Slow(std::chrono::milliseconds t) { auto c = co_await winrt::get_cancellation_token(); c.enable_propagation(); co_await winrt::resume_after(t); co_return 7; }

static void TestMemoryAndNetwork() {
    wprintf(L"[memory and network]\n");
    {   // SMBIOS: two modules, an empty slot, one given in the extended field, and cut tables.
        using namespace Memory;
        std::vector<BYTE> t(8, 0);
        auto device = [&](WORD size, DWORD ext, const char* slot) {
            BYTE d[0x22]{}; d[0] = 17; d[1] = sizeof(d); memcpy(d + 0x0C, &size, 2); d[0x10] = 2; memcpy(d + 0x1C, &ext, 4);
            t.insert(t.end(), d, d + sizeof(d)); for (const char* s : { "Bank", slot }) t.insert(t.end(), s, s + strlen(s) + 1); t.push_back(0);
        };
        device(16384, 0, "DIMM_A1"); device(0, 0, "DIMM_A2"); device(0x7FFF, 32768, "DIMM_B1");
        const BYTE end[] = { 127, 4, 0, 0, 0, 0 }; t.insert(t.end(), end, end + 6);
        DWORD len = (DWORD)t.size() - 8; memcpy(t.data() + 4, &len, 4);
        Board b = ParseSmbios(t.data(), t.size());
        CHECK(b.slots == 3 && b.modules.size() == 2 && b.modules[0].slot == L"DIMM_A1" && b.modules[0].mb == 16384 && b.modules[1].slot == L"DIMM_B1" && b.modules[1].mb == 32768);
        bool safe = true; for (size_t n = 0; n < t.size(); ++n) { std::vector<BYTE> cutTable(t.begin(), t.begin() + n); safe &= ParseSmbios(cutTable.data(), n).slots <= 3; }
        CHECK(safe);
        auto judge = [](uint64_t installed, uint64_t usable, uint64_t trunc = 0, uint64_t rem = 0, uint64_t cpus = 0) { State s; s.installedMb = installed; s.usableMb = usable; s.truncate = trunc; s.remove = rem; s.cpus = cpus; return Judge(s); };
        CHECK(judge(32768, 32690) == Cause::Fine && judge(16384, 13900) == Cause::Fine && judge(8192, 6144) == Cause::Fine && judge(0, 8000) == Cause::Fine);   // normal reservations
        CHECK(judge(32768, 16290) == Cause::Missing && judge(8192, 3300) == Cause::Missing);
        CHECK(judge(32768, 16290, 16ull << 30) == Cause::Limited && judge(32768, 32690, 64ull << 30) == Cause::Fine && judge(32768, 30000, 0, 2048) == Cause::Limited && judge(32768, 32690, 0, 0, 4) == Cause::Limited);
    }
    using namespace Net;
    State good; good.linked = good.address = good.gateway = good.dns = good.dhcp = good.hardware = true; good.internet = 1;
    auto with = [&](auto change) { State s = good; s.internet = 0; change(s); return s; };
    const State dead = with([](State&) {});
    CHECK(Judge(good) == Cause::Fine && Judge(dead) == Cause::NoInternet && Judge(with([](State& s) { s.internet = -1; })) == Cause::Fine);
    CHECK(Judge(with([](State& s) { s.linked = false; })) == Cause::Off && Judge(with([](State& s) { s.address = false; })) == Cause::NoAddress);
    CHECK(Judge(with([](State& s) { s.gateway = false; })) == Cause::NoGateway && Judge(with([](State& s) { s.dns = false; })) == Cause::NoDns && Judge(with([](State& s) { s.linked = false; s.internet = 1; })) == Cause::Fine);
    // The repair stops at the first step that works, and skips the ones that do not apply.
    auto run = [&](State start, Step cure, std::string& log) {
        State now = start; log.clear();
        auto act = [&](char c, Step s) { return [&, c, s](const State&) { log += c; if (s == cure) now = good; }; };
        Ops o; o.read = [&] { return now; }; o.settle = [&](int) { return now; };
        o.flush = act('f', Step::Flush); o.renew = act('r', Step::Renew); o.restart = act('a', Step::Restart);
        return Repair(o, [](Step) {});
    };
    std::string log; Result r = run(dead, Step::Flush, log);
    CHECK(r.solved == Step::Flush && log == "f");
    r = run(dead, Step::Renew, log); CHECK(r.solved == Step::Renew && log == "fr");
    r = run(dead, Step::Restart, log); CHECK(r.solved == Step::Restart && r.after == Cause::Fine && log == "fra");
    r = run(dead, Step::None, log); CHECK(r.solved == Step::None && r.after == Cause::NoInternet && log == "fra");
    r = run(with([](State& s) { s.dhcp = false; }), Step::Restart, log); CHECK(r.solved == Step::Restart && log == "fa");   // a fixed address is not renewed
    r = run(with([](State& s) { s.hardware = false; }), Step::None, log); CHECK(log == "fr");                              // a virtual adapter is not restarted
    r = run(with([](State& s) { s.linked = false; }), Step::None, log); CHECK(r.before == Cause::Off && log.empty());
    r = run(good, Step::None, log); CHECK(r.before == Cause::Fine && log == "f");                                          // working: never more than the caches
}

// Every registry access goes to a private key under HKCU: the real settings are never read or written.
static void TestFixes(const std::wstring& box) {
    using namespace Fixes;
    wprintf(L"[fixes]\n");
    const std::wstring root = L"Software\\LeafCoreSelftest" + std::to_wstring(GetCurrentProcessId()), dir = box + L"\\fixes";
    Settings::OverrideDir(dir);
    OverrideRegistry(root);
    auto full = [&](const wchar_t* k) { return root + L"\\" + k; };
    auto setNum = [&](const wchar_t* k, const wchar_t* n, DWORD v) { return RegSetKeyValueW(HKEY_CURRENT_USER, full(k).c_str(), n, REG_DWORD, &v, 4) == 0; };
    auto setStr = [&](const wchar_t* k, const wchar_t* n, const std::wstring& v, DWORD type = REG_SZ) { return RegSetKeyValueW(HKEY_CURRENT_USER, full(k).c_str(), n, type, v.c_str(), (DWORD)(v.size() + 1) * 2) == 0; };
    auto num = [&](const wchar_t* k, const wchar_t* n) { DWORD v = 0, s = 4; return RegGetValueW(HKEY_CURRENT_USER, full(k).c_str(), n, RRF_RT_REG_DWORD, nullptr, &v, &s) ? -1 : (int)v; };
    auto str = [&](const wchar_t* k, const wchar_t* n) { wchar_t v[256]{}; DWORD s = sizeof(v); return RegGetValueW(HKEY_CURRENT_USER, full(k).c_str(), n, RRF_RT_REG_SZ | RRF_RT_REG_MULTI_SZ, nullptr, v, &s) ? std::wstring(L"<none>") : std::wstring(v); };
    const wchar_t* sys = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", *cmd = L"HKLM\\Software\\Policies\\Microsoft\\Windows\\System";
    const wchar_t* logon = L"HKLM\\Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", *mem = L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
    const int tools = Find("tools"), shell = Find("shell"), page = Find("pagefile"), folders = Find("folders"), memory = Find("memory"), stuck = Find("netstuck"), dns = Find("dns");

    // The table: unique ids, and every text present in the four languages.
    CHECK(tools >= 0 && shell >= 0 && page >= 0 && folders >= 0 && memory >= 0 && stuck >= 0 && dns >= 0 && Find("nope") < 0);
    bool unique = true, texts = true;
    for (int i = 0; i < (int)All().size(); ++i) { unique &= Find(All()[i].id) == i; for (auto* t : { All()[i].title, All()[i].desc, All()[i].effect }) texts &= t && Lang::Has(t); }
    CHECK(unique && texts);
    // Defender: a service that always exists and a fake MpCmdRun.exe stand for it, whatever this PC has.
    const int defender = Find("defender");
    const wchar_t* def = L"HKLM\\Software\\Policies\\Microsoft\\Windows Defender";
    CreateDirectoryW(dir.c_str(), nullptr); CreateDirectoryW((dir + L"\\mp").c_str(), nullptr); WriteFile(dir + L"\\mp\\MpCmdRun.exe", 1);
    CHECK(setStr(L"HKLM\\Software\\Microsoft\\Windows Defender", L"InstallLocation", dir + L"\\mp"));
    Svc state = Svc::Ready;
    OverrideServices([&](const wchar_t*) { return state; });
    CHECK(Diagnose(defender).status == Status::Ok && setNum(def, L"DisableAntiSpyware", 1) && Diagnose(defender).status == Status::Issue);
    // A piece this Windows does not have is not a fault: nothing is offered and Apply touches nothing.
    state = Svc::Missing;
    bool absent = true;
    for (const char* id : { "defender", "search", "update", "firewall", "wmi", "fonts", "dns" }) absent &= Diagnose(Find(id)).status == Status::Absent && Diagnose(Find(id)).note;
    CHECK(absent);
    // Apply is only called on this one: with the private registry and the fake exe a bug here could not touch the PC.
    CHECK(!Apply(defender, [](LazyText) {}).ok && num(def, L"DisableAntiSpyware") == 1 && !CanUndo(defender));
    // A disabled service is a choice: explained, not offered. Defender and the font cache do not depend on it.
    state = Svc::Disabled;
    CHECK(Diagnose(Find("search")).status == Status::Unavailable && Diagnose(Find("search")).note && Diagnose(defender).status == Status::Issue && Diagnose(Find("fonts")).status == Status::NoCheck);
    state = Svc::Ready;
    CHECK(NoneMatch({ dir + L"\\nothing*", dir + L"\\none\\x*" }) && !NoneMatch({ dir + L"\\nothing*", dir + L"\\m*" }));
    RegDeleteTreeW(HKEY_CURRENT_USER, full(def).c_str());
    // An operation that does not end is cancelled at the limit; one that ends gives its result.
    auto slow = Slow(std::chrono::seconds(30)); ULONGLONG t0 = GetTickCount64();
    CHECK(!WaitOrCancel(slow, std::chrono::milliseconds(200)) && GetTickCount64() - t0 < 5000 && slow.Status() == winrt::Windows::Foundation::AsyncStatus::Canceled);
    auto quick = Slow(std::chrono::milliseconds(1));
    CHECK(WaitOrCancel(quick, std::chrono::seconds(10)) && quick.GetResults() == 7);
    // A clean system: nothing detected, nothing changed, nothing to undo.
    bool clean = true;
    for (int i = 0; i < (int)All().size(); ++i) { if (i == memory || i == stuck) continue; auto s = Diagnose(i).status; clean &= s != Status::Issue && s != Status::Off; }   // those two read this PC
    DWORD err = 1;
    CHECK(clean && Diagnose(dns).status == Status::NoCheck);
    CHECK(ApplyRegistry(tools, &err) == 0 && err == 0 && !CanUndo(tools));
    // Blocked tools: found by name, removed, restored exactly. A 0 is not a block.
    CHECK(setNum(sys, L"DisableTaskMgr", 1) && setNum(sys, L"DisableRegistryTools", 0) && setNum(cmd, L"DisableCMD", 2) && setNum(sys, L"Other", 7));
    auto d = Diagnose(tools);
    CHECK(d.status == Status::Issue && d.found.size() == 2);
    CHECK(ApplyRegistry(tools, &err) == 2 && err == 0);
    CHECK(num(sys, L"DisableTaskMgr") == -1 && num(cmd, L"DisableCMD") == -1 && num(sys, L"DisableRegistryTools") == 0 && num(sys, L"Other") == 7);
    CHECK(Diagnose(tools).status == Status::Ok && CanUndo(tools));
    CHECK(Undo(tools).ok && num(sys, L"DisableTaskMgr") == 1 && num(cmd, L"DisableCMD") == 2 && !CanUndo(tools));
    // Applied twice with another value in between: undo goes back to the first one.
    CHECK(ApplyRegistry(tools, &err) == 2 && setNum(cmd, L"DisableCMD", 1) && ApplyRegistry(tools, &err) == 1);
    CHECK(Undo(tools).ok && num(cmd, L"DisableCMD") == 2);
    // Shell: the Windows one is accepted with or without its path; another program is replaced.
    CHECK(setStr(logon, L"Shell", L"Explorer.exe") && Diagnose(shell).status == Status::Ok);
    CHECK(setStr(logon, L"Shell", Sys::WindowsDir() + L"\\explorer.exe") && Diagnose(shell).status == Status::Ok);
    CHECK(setStr(logon, L"Shell", L"evil.exe") && Diagnose(shell).status == Status::Issue && ApplyRegistry(shell, &err) == 1 && str(logon, L"Shell") == L"explorer.exe");
    CHECK(Undo(shell).ok && str(logon, L"Shell") == L"evil.exe");
    // Page file: a size set by hand is a choice and is left alone; only having none is reported.
    CHECK(setStr(mem, L"PagingFiles", std::wstring(L"C:\\pagefile.sys 1024 2048\0D:\\pagefile.sys 0 0\0", 46), REG_MULTI_SZ) && Diagnose(page).status == Status::Ok && ApplyRegistry(page, &err) == 0);
    CHECK(setStr(mem, L"PagingFiles", L"", REG_MULTI_SZ) && Diagnose(page).status == Status::Off && ApplyRegistry(page, &err) == 1 && str(mem, L"PagingFiles") == L"?:\\pagefile.sys");
    CHECK(Undo(page).ok && str(mem, L"PagingFiles") == L"" && Diagnose(page).status == Status::Off);
    // No journal, no change.
    const wchar_t* expl = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer";
    CHECK(setNum(expl, L"NoFolderOptions", 1) && Diagnose(folders).status == Status::Issue);
    CreateDirectoryW((dir + L"\\arreglos\\folders.undo.tmp").c_str(), nullptr);   // blocks writing the journal
    CHECK(ApplyRegistry(folders, &err) == -1 && err != 0 && num(expl, L"NoFolderOptions") == 1);
    // Boot limits: read from a private copy of the boot entry's key, never from the real one.
    const std::wstring boot = L"HKLM\\" + BootKey();
    auto setBoot = [&](const wchar_t* type, uint64_t v) { return RegSetKeyValueW(HKEY_CURRENT_USER, full((boot + L"\\" + type).c_str()).c_str(), L"Element", REG_BINARY, &v, 8) == 0; };
    CHECK(BootKey().size() == wcslen(L"BCD00000000\\Objects\\") + 38 + wcslen(L"\\Elements") && setBoot(L"25000020", 1) && Diagnose(memory).status != Status::NoCheck);
    CHECK(setBoot(L"15000007", 1ull << 30) && setBoot(L"25000061", 2));
    auto lim = Diagnose(memory);
    CHECK(lim.status == Status::Issue && lim.fixable && Show(lim.note).find(L"truncatememory") != std::wstring::npos && Show(lim.note).find(L"numproc = 2") != std::wstring::npos);
    const uint64_t t1 = 0x40000000; const BYTE* tb = (const BYTE*)&t1; const std::wstring args = BootSetArgs(L"15000007", { tb, tb + 8 });
    CHECK(args.starts_with(L"/set {") && args.ends_with(L"} truncatememory 1073741824") && BootSetArgs(L"12000004", { tb, tb + 8 }).empty() && BootSetArgs(L"15000007", {}).empty());
    // A forged copy cannot reach another boot value: it is refused before bcdedit is run (and this one names none it could set).
    HANDLE fh = CreateFileW((dir + L"\\arreglos\\memory.undo").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    std::string bad = "HKLM|BCD00000000\\Objects\\{x}\\Elements\\12000004|Element|3|0000004000000000\n"; DWORD wrote = 0;
    ::WriteFile(fh, bad.data(), (DWORD)bad.size(), &wrote, nullptr); CloseHandle(fh);
    CHECK(!Undo(memory).ok && CanUndo(memory));
    // A copy that cannot be read is an error, and it is kept: neither undo nor a second fix may lose it.
    const std::wstring undo = dir + L"\\arreglos\\tools.undo";
    CHECK(ApplyRegistry(tools, &err) == 2);
    HANDLE hold = CreateFileW(undo.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(!Undo(tools).ok && num(cmd, L"DisableCMD") == -1);
    CHECK(setNum(cmd, L"DisableCMD", 1) && ApplyRegistry(tools, &err) == -1 && num(cmd, L"DisableCMD") == 1);
    CloseHandle(hold);
    CHECK(CanUndo(tools) && Undo(tools).ok && num(cmd, L"DisableCMD") == 2);
    // A copy that names anything but this fix's own values is refused whole: it is user-writable and applied elevated.
    auto forge = [&](const char* t) { HANDLE h = CreateFileW(undo.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD n = 0; ::WriteFile(h, t, (DWORD)strlen(t), &n, nullptr); CloseHandle(h); };
    forge("HKLM|Software\\Policies\\Microsoft\\Windows\\System|DisableCMD|4|01000000\nHKLM|Software\\Foreign|Value|4|01000000\n");
    CHECK(!Undo(tools).ok && num(cmd, L"DisableCMD") == 2 && num(L"HKLM\\Software\\Foreign", L"Value") == -1 && CanUndo(tools));
    forge("");
    CHECK(!Undo(tools).ok);
    DeleteFileW(undo.c_str());
    OverrideRegistry(L""); OverrideServices({});
    RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str());
    Settings::OverrideDir(box + L"\\cfg");

    // Folders are set aside, keeping only the newest copy; a folder in use stays where it is.
    std::wstring f = dir + L"\\Data", copy = f + L".leafcore";
    CreateDirectoryW(f.c_str(), nullptr); WriteFile(f + L"\\one.txt", 1);
    CHECK(SetAside(f) == 0 && !Exists(f) && Exists(copy + L"\\one.txt") && SetAside(f) == 0 && Exists(copy + L"\\one.txt"));
    CreateDirectoryW(f.c_str(), nullptr); WriteFile(f + L"\\two.txt", 1);
    HANDLE lock = CreateFileW((f + L"\\two.txt").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(SetAside(f) != 0 && Exists(f + L"\\two.txt") && Exists(copy + L"\\one.txt"));
    CloseHandle(lock);
    CHECK(SetAside(f) == 0 && Exists(copy + L"\\two.txt") && !Exists(copy + L"\\one.txt") && !Exists(copy + L"-old"));
    // Cut off half way last time: the older copy is the only one, so a failure must not lose it.
    MoveFileW(copy.c_str(), (copy + L"-old").c_str());
    CreateDirectoryW(f.c_str(), nullptr); WriteFile(f + L"\\three.txt", 1);
    lock = CreateFileW((f + L"\\three.txt").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(SetAside(f) != 0 && Exists(copy + L"\\two.txt"));
    CloseHandle(lock);
    // The folder may be a junction to another disk: what it points to is never emptied.
    std::wstring target = dir + L"\\target", g = dir + L"\\Linked";
    CreateDirectoryW(target.c_str(), nullptr); WriteFile(target + L"\\keep.txt", 1);
    for (int i = 0; i < 2; ++i) {
        Sys::Run(L"cmd.exe", L"/c mklink /J \"" + g + L"\" \"" + target + L"\"", [](auto&, bool) {});
        CHECK(Exists(g + L"\\keep.txt") && SetAside(g) == 0 && !Exists(g));
    }
    CHECK(Exists(target + L"\\keep.txt"));
    // An earlier copy is renamed, never overwritten.
    std::wstring rules = dir + L"\\rules.wfw"; WriteFile(rules, 5);
    WIN32_FIND_DATAW fd{}; HANDLE ff = INVALID_HANDLE_VALUE;
    CHECK(KeepOlder(rules) && !Exists(rules) && KeepOlder(rules) && (ff = FindFirstFileW((dir + L"\\rules-*.wfw").c_str(), &fd)) != INVALID_HANDLE_VALUE && fd.nFileSizeLow == 5);
    FindClose(ff);
}

// Every warning of Limpieza, Reparar, Arreglos, Actualizaciones and Unidades has a text and something to do.
static void TestAdvice() {
    wprintf(L"[soluciones]\n");
    using A = Advice::State;
    auto fine = [](const Advice::Info& i) { return i.help && *i.help && i.acts && ((i.acts & Advice::Link) != 0) == (i.link && *i.link && i.linkText && *i.linkText); };
    for (int s = 0; s < (int)A::Count; ++s) if (!fine(Advice::Of((A)s))) { wprintf(L"  state %d has no solution\n", s); CHECK(!"warning without a solution"); }
    for (int p = 0; p < (int)DriveTools::Problem::Count; ++p) {
        const Advice::Info i = Advice::Of((DriveTools::Problem)p);
        if (!fine(i)) { wprintf(L"  problem %d has no solution\n", p); CHECK(!"disk problem without a solution"); }
        CHECK(((i.acts & Advice::Heal) != 0) == DriveTools::Healable((DriveTools::Problem)p));   // "Sanar" only where it can do something
    }
    for (int f = 0; f < (int)Apps::FolderState::Count; ++f)
        CHECK((Apps::Help((Apps::FolderState)f) != nullptr) == (f != (int)Apps::FolderState::Ok && f != (int)Apps::FolderState::None));
    CHECK(!Advice::Of(A::Count).help && !Advice::Of(A::Count).acts);
    // What happened leads to its own solution.
    CHECK(Advice::Clean(true, ERROR_PATH_NOT_FOUND, false, false, false, true) == A::CleanMissing && Advice::Clean(true, ERROR_ACCESS_DENIED, false, false, false, false) == A::CleanDenied
        && Advice::Clean(true, ERROR_ACCESS_DENIED, false, false, false, true) == A::CleanProtected && Advice::Clean(false, 0, true, true, false, false) == A::CleanDenied
        && Advice::Clean(false, 0, true, true, false, true) == A::CleanInUse && Advice::Clean(false, 0, false, true, false, true) == A::CleanProtected && Advice::Clean(false, 0, true, true, true, false) == A::CleanFailed);
    CHECK(Advice::Repair(true, false, ERROR_FILE_NOT_FOUND) == A::RepairStart && Advice::Repair(false, false, ERROR_ELEVATION_REQUIRED) == A::RepairAdmin && Advice::Repair(true, true, 3010) == A::RepairRestart
        && Advice::Repair(true, true, 0x800F081F) == A::RepairSource && Advice::Repair(true, true, 112) == A::RepairSpace && Advice::Repair(false, true, 1) == A::RepairSfc && Advice::Repair(true, true, 1) == A::RepairDism);
    CHECK(Advice::Update(true, false, true, 1) == A::UpCancelled && Advice::Update(true, true, false, 1) == A::UpTimeout && Advice::Update(false, false, false, 2) == A::UpFailed && Advice::Update(true, false, false, 0x8A150011) == A::UpHash
        && Advice::Update(true, false, false, 0x8A150101) == A::UpInUse && Advice::Update(true, false, false, 0x8A150019) == A::UpAdmin && Advice::Update(true, false, false, 0x8A150109) == A::UpRestart && Advice::Update(true, false, false, 7) == A::UpFailed);
}

int wmain() {
    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    std::wstring box = std::wstring(tmp) + L"wt_selftest_" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(box.c_str(), nullptr);
    TestProcess();
    TestKill();
    TestCleaner(box);
    TestSettings(box);
    TestPercent();
    TestWingetParse();
    TestLang();
    TestUninstallHelpers();
    TestAppsHelpers(box);
    TestAppsFix(box);
    TestStartup();
    TestStartupFix(box);
    TestUi();
    TestSysMon();
    TestEndProcess();
    TestCpuTemp();
    TestLeafMotion();
    TestDrives();
    TestDriveTools(box);
    TestVhd(box);
    TestMemoryAndNetwork();
    TestFixes(box);
    TestAdvice();
    TestSelfUpdate(box);
    RemoveTree(box);
    wprintf(L"\n%s (%d failures)\n", g_fail ? L"SELFTEST FAILED" : L"SELFTEST PASSED", g_fail);
    return g_fail ? 1 : 0;
}
