#pragma once
#include "../core/Common.h"

// Leaf Core's own updates, from the GitHub Releases of LC_REPO. No UI here.
//   Check -> Download (SHA-256 and version verified) -> StartInstall -> the app closes.
// A copy of this exe (`--apply-update`) then waits for the app to exit, replaces the exe in one
// atomic rename, starts the new version and, if it does not show its window, puts the old one back.
namespace SelfUpdate {
    struct Version { int n[3] = {}; std::vector<std::wstring> pre; };   // semver without build metadata
    bool Parse(std::wstring s, Version& v);      // accepts a leading "v"
    int Compare(const Version& a, const Version& b);   // <0, 0, >0 (a beta sorts before its stable version)

    std::wstring Current();                      // LC_VERSION
    std::wstring Repo();                         // LC_REPO
    bool IsBeta(const std::wstring& version);

    struct Release { std::wstring version, notes, url, sha256; uint64_t size = 0; };
    // Values travel as the exit code of the updater and in --update-failed=N: append only.
    enum class Result { Ok = 0, Network, RateLimit, BadData, BadHash, Disk, Denied, Declined, InUse, NotStarted, Busy, Cancelled };

    // Newest release newer than `current` with a complete, verifiable LeafCore.exe. Stable versions are
    // only offered stable releases. False when there is none; throws nothing, `bad` marks invalid JSON.
    bool PickRelease(const std::string& json, const std::wstring& current, Release& out, bool& bad);
    std::wstring PlainNotes(const std::wstring& markdown, size_t maxLines);   // summary for the card

    // Blocking calls for a worker thread.
    Result Check(Release& out, bool& found);
    Result Download(const Release& r, const std::function<void(float)>& progress, const std::atomic<bool>& cancel, std::wstring& file);

    // One update at a time across every Leaf Core window. INVALID_HANDLE_VALUE when another one holds it.
    HANDLE Lock();

    // Launches the updater for a verified file. The app must release the lock and close afterwards;
    // `process` lets it notice an updater that gave up.
    Result StartInstall(const std::wstring& file, const std::wstring& sha256, HANDLE& process);

    std::wstring PreviousVersion();              // version kept by the last update, "" if none
    Result PreparePrevious(std::wstring& file, std::wstring& sha256);   // stages it for StartInstall
    void CleanUp();                              // removes leftovers of finished updates

    std::wstring Sha256(const std::wstring& file);          // lower-case hex, "" on error
    std::wstring FileVersion(const std::wstring& file);     // ProductVersion text of an exe
    // Copies src next to dst, checks the hash of that copy and renames it over dst: dst is always complete.
    Result SwapExe(const std::wstring& src, const std::wstring& dst, const std::wstring& sha256);

    // Helper processes started with this exe: returns true (and the exit code) if argv is one of them.
    bool RunHelper(int argc, wchar_t** argv, int& exitCode);
}
