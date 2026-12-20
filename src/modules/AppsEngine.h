#pragma once
#include "UpdaterEngine.h"

// Aplicaciones section: everything Windows lists as installed (Registry entries, shared with the
// Updater, plus Microsoft Store packages), folder sizes and conservative "worth a look" hints.
namespace Apps {

using Updater::InstalledApp;

// Microsoft Store / MSIX packages of the current user (main packages only, no frameworks or
// resource packs). Read-only; packages signed by Windows itself come out as essential.
std::vector<InstalledApp> ListStoreApps();

// Total size of the files under `dir`, without following junctions or symbolic links. Refuses
// (returns false) drive roots and Windows / Program Files / ProgramData / user-profile roots, so an
// entry with a wrong InstallLocation never triggers a whole-disk walk. Stops at `maxFiles`.
bool FolderSize(const std::wstring& dir, uint64_t& bytes, const std::atomic<bool>* cancel = nullptr, uint64_t maxFiles = 400000);

// Name without version numbers, bitness or edition marks: "AIDA64 Extreme v8.50 (64-bit)" -> "aida64 extreme".
std::wstring FamilyName(const std::wstring& name);

// Why an app may deserve a look (Spanish text for T()), or nullptr. Only hints: nothing is ever
// done automatically. `all` is the full list, to find other installed versions of the same app.
const wchar_t* ReviewReason(const InstalledApp& a, const std::vector<InstalledApp>& all);

// Opens Windows Settings > Apps (where Store apps are removed with Windows' own UI).
bool OpenWindowsAppsSettings();
// Opens the folder in File Explorer.
bool OpenFolder(const std::wstring& dir);

}
