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

struct ScanResult {
    bool wingetMissing = false;
    DWORD startError = 0;
    DWORD exitCode = 0;
    std::vector<Package> packages;
    std::wstring lastLine;         // last meaningful output line, for error reporting
};
ScanResult Scan(const std::atomic<bool>* cancel = nullptr);

struct UpgradeResult {
    bool started = false;
    DWORD startError = 0;
    DWORD exitCode = 0;
    std::wstring lastLine;
};
// Upgrades exactly one package by its exact id. Refuses invalid ids.
UpgradeResult Upgrade(const Package& p, const std::function<void(const std::wstring&)>& onLine);

std::wstring DescribeExit(DWORD code);

}
