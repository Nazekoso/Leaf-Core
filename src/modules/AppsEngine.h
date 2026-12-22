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

// Why an app is marked "Para revisar". Only hints: nothing is ever done automatically.
enum class Why {
    None,
    NoUninstaller,   // its uninstaller is gone for sure
    NoFolder,        // the folder where it was installed is gone for sure
    Unknown,         // its uninstaller cannot be checked, or could not be opened
    Promo,           // comes preinstalled with other things
    OtherVersion,    // another entry of the same app
    Count
};
struct Review {
    Why why = Why::None;
    const wchar_t* text = nullptr;        // the reason (Spanish, for T()), or nullptr
    bool reviewed = false;                // the user marked this same warning as reviewed
    bool removable = false;               // Remove() can take the entry out of the list
    bool driver = false;                  // looks like a driver: its entry is never taken out
    bool security = false;                // looks like part of a security product
    std::wstring other;                   // NoUninstaller: another uninstaller of this same app that is there
    std::vector<InstalledApp> versions;   // OtherVersion: the other ones
    bool shared = false;                  // OtherVersion: same folder or uninstaller, so removing one removes both
    bool leftover = false;                // OtherVersion: this is the old entry of an app updated in place
    std::string stamp;                    // the whole entry as it was read, for Remove()
};
// `all` is the full list, to find other installed versions of the same app. failed: its uninstaller
// could not be opened a moment ago.
Review Inspect(const InstalledApp& a, const std::vector<InstalledApp>& all, bool failed = false);
// What the page offers for a warning (flags), and its explanation (Spanish, for T()). Every reason has
// both: the selftest fails for one that has not.
enum Option { TakeOut = 1, UseOther = 2, RunUninstaller = 4, MarkReviewed = 8, CheckAgain = 16, DeviceManager = 32 };
int Options(const InstalledApp& a, const Review& r);
const wchar_t* Help(Why w, const Review& r);
inline bool Blocks(const Review& r) { return r.why != Why::None && !r.reviewed; }   // still to be reviewed
bool SetReviewed(const InstalledApp& a, Review& r, bool on);   // kept in settings.ini, tied to the entry and the reason
std::wstring Where(const InstalledApp& a);                     // the full key

struct Removal {
    enum Step { Done, NotAllowed, Changed, Found, Backup, Delete } step = Done;   // where it stopped; the entry is gone only when Done
    DWORD err = 0;
    std::wstring file;                    // the copy, for Restore()
};
// Takes exactly one entry out of the installed list: its own key and nothing else. Reads it again
// first (it must be the one that was shown, and still be removable) and saves and reads back a copy
// of the whole key.
Removal Remove(const InstalledApp& a, const std::string& stamp);
struct Saved { std::wstring file, when; InstalledApp a; };
std::vector<Saved> ListSaved();           // copies of removed entries, newest first
DWORD Restore(const std::wstring& file);  // 0 or a Win32 error (ERROR_ALREADY_EXISTS: there is a new entry in its place)

// May the install folder of `a` go to the Recycle Bin? Only a plain folder of this app alone.
enum class FolderState { Ok, None, Unknown, Link, Protected, Shared, InUse, NoBin, TooBig, Count };
struct FolderCheck { FolderState state = FolderState::None; uint64_t bytes = 0; std::wstring who; };   // who: the app that shares it, or the program that uses it
FolderCheck CheckFolder(const InstalledApp& a, const std::atomic<bool>* cancel = nullptr);
const wchar_t* Help(FolderState s);              // why it cannot be moved (Spanish, for T(), {0} = who), nullptr when it can or there is none
bool ProtectedFolder(const std::wstring& dir);   // Windows', the user's, a drive or a library of apps. Exposed for the selftest
bool FitsInBin(uint64_t used, uint64_t bytes, uint64_t capacity);   // without pushing anything out. Exposed for the selftest
// Checks again and moves it to the Recycle Bin, never deleting it. binned: where it is now.
FolderCheck RecycleFolder(const InstalledApp& a, DWORD& err, std::wstring* binned = nullptr);

// Opens Windows Settings > Apps (where Store apps are removed with Windows' own UI).
bool OpenWindowsAppsSettings();
// Opens the folder in File Explorer.
bool OpenFolder(const std::wstring& dir);

}
