#pragma once
#include "Common.h"
#include <set>

// Persistent user data in %LOCALAPPDATA%\WindowsToolkit\ (never next to the exe, never the registry).
namespace Settings {
    std::wstring Dir();                               // %LOCALAPPDATA%\WindowsToolkit (created if missing)
    std::wstring GetTheme();                          // "", "light" or "dark" ("" = follow Windows)
    void SetTheme(const std::wstring& v);

    // Case-insensitive set of excluded WinGet package IDs.
    struct CaseLess { bool operator()(const std::wstring& a, const std::wstring& b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; } };
    using IdSet = std::set<std::wstring, CaseLess>;
    IdSet LoadExclusions();
    bool SaveExclusions(const IdSet& ids);            // atomic replace; false on failure

    // For tests: redirect the storage folder.
    void OverrideDir(const std::wstring& dir);
}
