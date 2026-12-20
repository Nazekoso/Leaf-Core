#pragma once
#include "../core/Common.h"
#include "UpdaterEngine.h"
#include <vector>

// Inicio de Windows: what starts with the user's session (Run keys, Startup folders, logon tasks).
// Enabling/disabling uses the same marks as Task Manager (Explorer\StartupApproved) or the task's
// own Enabled flag: no entry, file or key is ever deleted.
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

struct Entry {
    Source src = Source::RunUser;
    std::wstring name;        // value name, file name in the folder, or task path
    std::wstring command;     // as registered
    std::wstring target;      // resolved program path ("" if it could not be resolved)
    std::wstring publisher;   // certificate signer, else CompanyName from the version resource
    bool signedOk = false;    // valid Authenticode signature (embedded)
    bool exists = true;       // the target file exists
    bool enabled = true;
    bool readOnly = false;    // RunOnce entries cannot be toggled
    bool needsAdmin = false;  // HKLM, common folder and tasks of other principals
    Impact impact = Impact::NoData;
    uint32_t delayMs = 0;     // boot degradation recorded by Windows for this program (max)
    const wchar_t* suspicious = nullptr;   // reason (Spanish, for T()), or nullptr
    bool microsoftOrDriver = false;        // ask for extra care before disabling
    std::wstring Key() const;              // stable identity: source + name
};

// Everything that starts with the session. Fills publisher, signature, impact and the suspicious
// hints (slow: signature checks; call from a worker thread with COM available or not).
std::vector<Entry> List();

// Changes the enabled state. Returns 0 or a Win32 error (ERROR_ACCESS_DENIED when admin is needed).
DWORD SetEnabled(const Entry& e, bool enable);

// StartupApproved value bytes (Task Manager's format). Exposed for the selftest.
bool ApprovedEnabled(const std::vector<uint8_t>& v);   // missing / short value = enabled
std::vector<uint8_t> ApprovedValue(bool enabled);
// Program path from a command line: quotes, arguments, environment variables, PATH lookup.
std::wstring ResolveTarget(const std::wstring& command);
// Path-based hint ("" when nothing looks odd). Exposed for the selftest.
const wchar_t* PathHint(const std::wstring& target, bool signedOk);

// For the selftest: redirect the StartupApproved writes under HKCU\<root> (empty = real keys).
void SetTestRoot(const std::wstring& root);

// The installed application (Registry entry, never essential) a startup entry belongs to, or -1:
// target under its install folder, else next to its uninstaller, else one unambiguous name match.
int MatchApp(const Entry& e, const std::vector<Updater::InstalledApp>& apps);

}
