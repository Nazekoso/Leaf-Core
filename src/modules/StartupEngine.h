#pragma once
#include "../core/Common.h"
#include "UpdaterEngine.h"
#include <vector>

// Inicio de Windows: what starts with the user's session (Run keys, Startup folders, logon tasks).
// Enabling/disabling uses the same marks as Task Manager (Explorer\StartupApproved) or the task's
// own Enabled flag. Remove() takes out one entry whose program is gone, after saving a copy that
// Restore() puts back; nothing else is ever deleted.
namespace Startup {

enum class Source {
    RunUser,        // HKCU\...\Run
    RunMachine,     // HKLM\...\Run (64-bit view)
    RunMachine32,   // HKLM\...\WOW6432Node\...\Run
    RunOnceUser,    // HKCU RunOnce (read-only: runs once and removes itself)
    RunOnceMachine, // HKLM RunOnce (read-only)
    FolderUser,     // %APPDATA%\...\Startup
    FolderCommon,   // %ProgramData%\...\Startup
    Task            // Task Scheduler, logon trigger
};

enum class Impact { NoData, Low, Medium, High };

// Is the program of an entry still there? See Locate().
enum class Presence { Present, Missing, Unknown, NoProgram };
// Why an entry is marked "Para revisar". Only Missing and NoProgram mean that it is broken.
enum class Why { None, Missing, Unknown, Temp, Unsigned, Duplicate, NoProgram, Count };
inline bool Dead(Why w) { return w == Why::Missing || w == Why::NoProgram; }

struct Entry {
    Source src = Source::RunUser;
    std::wstring name;        // value name, file name in the folder, or task path
    std::wstring command;     // as registered
    std::wstring target;      // resolved program path ("" if it could not be resolved)
    std::wstring publisher;   // certificate signer, else CompanyName from the version resource
    bool signedOk = false;    // valid Authenticode signature (embedded)
    bool exists = true;       // the target file exists
    Presence presence = Presence::Present;
    bool enabled = true;
    bool readOnly = false;    // RunOnce entries cannot be toggled
    bool needsAdmin = false;  // HKLM, common folder and tasks of other principals
    Impact impact = Impact::NoData;
    uint32_t delayMs = 0;     // boot degradation recorded by Windows for this program (max)
    const wchar_t* suspicious = nullptr;   // reason (Spanish, for T()), or nullptr
    Why why = Why::None;
    bool reviewed = false;    // the user marked this same warning as reviewed
    bool restorable = true;   // a copy can put it back exactly as it was
    bool removable = false;   // Dead(why), and Remove() can take it out
    bool security = false;    // looks like part of a security product
    bool microsoftOrDriver = false;        // ask for extra care before disabling
    std::wstring Key() const;              // stable identity: source + name
};

// Everything that starts with the session. Fills publisher, signature, impact and the suspicious
// hints (slow: signature checks; call from a worker thread with COM available or not).
std::vector<Entry> List();

// Changes the enabled state. Returns 0 or a Win32 error (ERROR_ACCESS_DENIED when admin is needed).
DWORD SetEnabled(const Entry& e, bool enable);

// Missing only when Windows answers "not found" on a fixed drive that is present, for every way it
// could read the command. Network, removable or absent drives, access denied, Store packages and
// anything ambiguous are Unknown. shared: the entry also runs for other users, whose own folders
// (%APPDATA%...) cannot be checked from here.
struct Located { Presence state = Presence::Unknown; std::wstring target; };
Located Locate(const std::wstring& command, bool shared = false);
Presence Judge(UINT driveType, DWORD err);   // err: from reading the file's attributes, 0 = it is there. Exposed for the selftest

Presence Probe(const std::wstring& path, bool folder = false);   // one file (or folder), with those same rules
bool NoCommand(const std::wstring& command);   // surely not a command: nothing, a number or an identifier that names no program

// Sets why, suspicious, reviewed and removable; call it again after switching an entry on or off.
void Flag(std::vector<Entry>& list);
inline bool Blocks(const Entry& e) { return e.why != Why::None && !e.reviewed; }   // still to be reviewed
// What Monitor offers for a warning (flags), and its explanation (Spanish, for T()). Every reason has
// both: the selftest fails for one that has not.
enum Option { TakeOut = 1, TurnOff = 2, MarkReviewed = 4, OpenFolder = 8, CheckAgain = 16 };
int Options(const Entry& e);
const wchar_t* Help(const Entry& e);
bool SetReviewed(Entry& e, bool on);      // kept in settings.ini, tied to entry + command + reason
std::wstring Where(const Entry& e);       // full key, file or task path

struct Removal {
    enum Step { Done, NotAllowed, Changed, Found, Backup, Delete } step = Done;   // where it stopped; the entry is gone only when Done
    DWORD err = 0;
    std::wstring file;                    // the copy, for Restore()
};
// Removes exactly one value, shortcut or task, and its StartupApproved mark. Checks again that it is
// the entry that was listed and that its program is still missing, and saves and reads back the copy first.
Removal Remove(const Entry& e);
struct Saved { std::wstring file, when; Entry e; };
std::vector<Saved> ListSaved();           // copies of removed entries, newest first
DWORD Restore(const std::wstring& file);  // 0 or a Win32 error (ERROR_ALREADY_EXISTS: there is a new entry in its place)

// StartupApproved value bytes (Task Manager's format). Exposed for the selftest.
bool ApprovedEnabled(const std::vector<uint8_t>& v);   // missing / short value = enabled
std::vector<uint8_t> ApprovedValue(bool enabled);
// Program path from a command line: quotes, arguments, environment variables, PATH lookup.
std::wstring ResolveTarget(const std::wstring& command);
// Path-based hint ("" when nothing looks odd). Exposed for the selftest.
const wchar_t* PathHint(const std::wstring& target, bool signedOk);

// For tests: every key under HKCU\<root> and the Startup folders under <folder>; tasks are not listed
// and only those named \LeafCoreTest... can be removed or restored. Empty = the real ones.
void SetTestRoot(const std::wstring& root, const std::wstring& folder = L"");

// The installed application (Registry entry, never essential) a startup entry belongs to, or -1:
// target under its install folder, else next to its uninstaller, else one unambiguous name match.
int MatchApp(const Entry& e, const std::vector<Updater::InstalledApp>& apps);

}
