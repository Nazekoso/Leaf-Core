#pragma once
#include "Common.h"
#include <set>

// Persistent user data in %LOCALAPPDATA%\LeafCore\ (never next to the exe, never the registry).
namespace Settings {
    std::wstring Dir();                               // %LOCALAPPDATA%\LeafCore (created if missing; first time copies the Windows Toolkit files)
    // settings.ini holds one key=value per line.
    std::wstring Get(const std::wstring& key);        // "" when missing
    bool Set(const std::wstring& key, const std::wstring& value);   // keeps other keys; "" removes the key
    std::wstring GetTheme();                          // "", "light" or "dark" ("" = follow Windows)
    void SetTheme(const std::wstring& v);             // "" = follow Windows
    // Seasonal theme: "spring", "summer", "autumn" or "winter" under the key "season".

    // Case-insensitive set of excluded WinGet package IDs.
    struct CaseLess { bool operator()(const std::wstring& a, const std::wstring& b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; } };
    using IdSet = std::set<std::wstring, CaseLess>;
    IdSet LoadExclusions();
    bool SaveExclusions(const IdSet& ids);            // atomic replace; false on failure

    // For tests: redirect the storage folder.
    void OverrideDir(const std::wstring& dir);
}
