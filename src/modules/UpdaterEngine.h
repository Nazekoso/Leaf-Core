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

}
