#pragma once
#include "../core/Common.h"

namespace Cleaner {

struct Stats {
    uint64_t deleted = 0;        // files (and links) removed
    uint64_t bytes = 0;          // size of deleted files whose space is freed now
    uint64_t pending = 0;        // deleted while another program still had them open:
    uint64_t pendingBytes = 0;   // their space is only freed when that program closes them
    uint64_t dirsRemoved = 0;
    uint64_t inUse = 0;          // locked by another process
    uint64_t denied = 0;         // insufficient permissions
    uint64_t otherFailed = 0;
    std::vector<std::wstring> errors;   // first few relevant messages
    bool rootUnreadable = false;
    DWORD rootError = 0;
    uint64_t failed() const { return inUse + denied + otherFailed; }
};

// True if `root` is an existing real directory (not a link) named "Temp".
bool IsSafeTempRoot(const std::wstring& root);

// Deletes everything inside `root` but never `root` itself. Never follows junctions or
// symlinks (they are unlinked, their targets are untouched). Locked or protected entries
// are skipped and counted; the walk always continues. `tick` is called periodically.
Stats CleanFolderContents(const std::wstring& root, const std::atomic<bool>& cancel,
                          const std::function<void(const Stats&)>& tick = nullptr);

std::wstring UserTempPath();     // %LocalAppData%\Temp
std::wstring WindowsTempPath();  // %WINDIR%\Temp

struct BinResult {
    HRESULT hr = S_OK;           // result of emptying
    HRESULT queryHr = S_OK;      // result of asking Windows for the bin contents (before)
    int64_t items = 0, bytes = 0;
    bool wasEmpty = false;       // only when Windows answered and reported 0 items
    bool countsKnown = true;     // false when the query failed: items/bytes are unknown
};
BinResult EmptyRecycleBin();     // all drives, no confirmation, no UI

bool LaunchCleanmgr(DWORD* err);

}
