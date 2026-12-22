#pragma once
#include "../core/Common.h"
#include "../core/Lang.h"
#include <atomic>
#include <chrono>
#include <vector>

// Arreglos: one-click repairs for common Windows problems (Reparar > Arreglos). Each one is
// self-contained, asks first (the view does), and only uses Windows' own tools and APIs.
//  - Registry changes are journalled before they are made, so they can be undone.
//  - Folders are set aside under another name, never deleted.
//  - Diagnose() only reads.
namespace Fixes {

enum Flag : unsigned {
    NeedsAdmin = 1,
    NeedsRestart = 2,       // takes effect after restarting Windows
    RestartsShell = 4,      // closes and reopens the taskbar and the folder windows
    NeedsSignOut = 8,
    OffersRestorePoint = 16
};

enum class Group { Shell, Network, Update, System, Count };

struct Info {
    const char* id;
    Group group;
    unsigned flags;
    wchar_t glyph;
    const wchar_t* command;                       // technical description, shown as it is
    const wchar_t* title;                         // Spanish, for T()
    const wchar_t* desc;                          // symptom it solves
    const wchar_t* effect;                        // what will change, for the confirmation
};
const std::vector<Info>& All();
int Find(const char* id);                         // index in All(), -1 if unknown
const wchar_t* GroupName(Group g);

enum class Status {
    NoCheck,      // nothing to read beforehand: the user decides by the symptom
    Ok,
    Off,          // a setting differs from the Windows default; it may be on purpose
    Issue,        // blocked or broken
    Unavailable,  // the service it needs is disabled: shown, not offered
    Absent        // this Windows does not have the component: not shown at all
};
struct Diagnosis {
    Status status = Status::NoCheck;
    std::vector<const wchar_t*> found;            // Spanish, for T()
    LazyText note;                                // what was read, shown instead of the description
    std::wstring tech;                            // extra technical details
    bool fixable = true;                          // false: `note` says why; Apply refuses
};
Diagnosis Diagnose(int fix);                      // only reads, and quickly

struct Outcome {
    bool ok = false;
    bool warn = false;        // done, with something to read in `text`
    LazyText text;
};
// Worker thread. `step` receives what is being done now.
Outcome Apply(int fix, const std::function<void(LazyText)>& step);
bool CanUndo(int fix);
Outcome Undo(int fix);

enum class RestorePoint { Created, Recent, Off, Failed };
// Recent: Windows keeps at most one automatic point per day and already had one.
RestorePoint CreateRestorePoint();
bool SystemProtectionOn();

// ---- Exposed for the selftest ----
// Redirects every registry access to HKCU\<root>\HKLM|HKCU\... ("" = the real registry).
void OverrideRegistry(const std::wstring& root);
int ApplyRegistry(int fix, DWORD* err);           // journals and applies; values changed, -1 on error
enum class Svc { Ready, Disabled, Missing };
void OverrideServices(std::function<Svc(const wchar_t*)> f);   // {} = the real services
bool NoneMatch(std::initializer_list<std::wstring> patterns);  // true only if it is certain that no file matches
std::wstring BootKey();                                        // registry key with the elements of the current boot entry
std::wstring BootSetArgs(const std::wstring& type, const std::vector<BYTE>& data);   // bcdedit arguments that put a value back
// Waits for a WinRT operation; past the limit it is cancelled, not waited for, and the result is false.
template <class Op> bool WaitOrCancel(const Op& op, std::chrono::milliseconds limit) {
    if (op.wait_for(limit) != decltype(op.Status())::Started) return true;
    op.Cancel();
    return false;
}
// Renames `dir` to `dir`.leafcore, replacing an older copy. 0 or the error.
DWORD SetAside(const std::wstring& dir);
// Renames `file` with the date in its name so a new copy can take its place. True if there was none.
bool KeepOlder(const std::wstring& file);

}
