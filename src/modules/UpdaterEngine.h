#pragma once
#include "../core/Common.h"

namespace Updater {

struct Package {
    std::wstring name, id, installed, available, source;
    bool valid = false;            // id is complete and well-formed: safe to target with --id --exact
    bool explicitTarget = false;   // listed under "require explicit targeting"
};

bool IsValidId(const std::wstring& id);

// Parses the table(s) printed by `winget upgrade` (any UI language: columns are located
// from the header/dash lines, measured in console cells so wide characters stay aligned).
std::vector<Package> ParseUpgradeTable(const std::vector<std::wstring>& lines);

// Hard limits: WinGet is killed (with any installer it started) when exceeded.
constexpr DWORD kScanTimeoutMs = 5 * 60 * 1000;
constexpr DWORD kUpgradeTimeoutMs = 30 * 60 * 1000;

struct ScanResult {
    bool wingetMissing = false;
    bool cancelled = false, timedOut = false;
    DWORD startError = 0;
    DWORD exitCode = 0;
    std::vector<Package> packages;
    std::wstring lastLine;         // last meaningful output line, for error reporting
};
ScanResult Scan(const std::atomic<bool>* cancel = nullptr, DWORD timeoutMs = kScanTimeoutMs);

struct UpgradeResult {
    bool started = false;
    bool cancelled = false, timedOut = false;
    DWORD startError = 0;
    DWORD exitCode = 0;
    std::wstring lastLine;
};
// Upgrades exactly one package by its exact id. Refuses invalid ids.
UpgradeResult Upgrade(const Package& p, const std::function<void(const std::wstring&)>& onLine,
                      const std::atomic<bool>* cancel = nullptr, DWORD timeoutMs = kUpgradeTimeoutMs);

std::wstring DescribeExit(DWORD code);

// ---- Installed applications (Windows "Apps & features" list, read from the Registry) ----

struct InstalledApp {
    std::wstring name, publisher, version;
    std::wstring uninstall;        // the app's own UninstallString (never the quiet one)
    HKEY root = nullptr;           // where the entry lives, to check afterwards that it is gone
    REGSAM view = 0;               // KEY_WOW64_64KEY / KEY_WOW64_32KEY
    std::wstring subkey;           // under ...\CurrentVersion\Uninstall
    bool essential = false;        // part of Windows: never offered for uninstall
    std::wstring Key() const;      // stable identity, used to remember a block when there is no WinGet id
    // Details for the Aplicaciones section (empty / 0 when Windows does not record them).
    int date = 0;                  // install date as YYYYMMDD (InstallDate, else when the entry was written)
    uint64_t size = 0;             // bytes (EstimatedSize), 0 = unknown
    std::wstring location;         // InstallLocation
    bool store = false;            // Microsoft Store / MSIX package (subkey = package full name)
};

// Visible entries only (no system components, updates or child entries), sorted by name.
// all: also the hidden ones and the repeated ones, to know which folders are taken.
std::vector<InstalledApp> ListInstalled(bool all = false);
// The key that holds the entry of `a` (its own subkey is a.subkey).
void Slot(const InstalledApp& a, HKEY& root, std::wstring& key, REGSAM& view);
// For tests: the three lists live under HKCU\<root>\HKLM64, \HKLM32 and \HKCU. Empty = the real ones.
void SetTestRoot(const std::wstring& root);
bool Testing();
bool IsEssential(const std::wstring& name, const std::wstring& publisher);
bool StillInstalled(const InstalledApp& a);

// The installed entry an update belongs to: same name (WinGet may cut long names with "…"),
// preferring the same version. -1 if none.
int MatchApp(const Package& p, const std::vector<InstalledApp>& apps);

// The command that opens the app's uninstaller with its own window: MSI entries are turned from
// "/I{code}" (change/repair) into "/X{code}" (remove), which still shows Windows Installer's dialog.
std::wstring UninstallCommand(const InstalledApp& a);
// Splits a command line into program and arguments; accepts unquoted paths with spaces.
bool SplitCommand(const std::wstring& cmd, std::wstring& file, std::wstring& args);

struct UninstallResult {
    bool started = false;
    DWORD startError = 0;
    DWORD exitCode = 0;
    bool removed = false;          // the entry is gone from the Registry afterwards
};
// True while an uninstaller started by Leaf Core is running (one at a time in the whole app).
bool UninstallRunning();
// Runs the app's uninstaller visibly (it shows its own wizard and asks for elevation itself) and
// waits for it. Never deletes files or Registry keys on its own.
UninstallResult Uninstall(const InstalledApp& a);

}
