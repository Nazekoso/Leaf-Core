#pragma once
#include "Common.h"

namespace Sys {
    DWORD WindowsBuild();                       // real build number (RtlGetVersion)
    bool IsElevated();
    // Relaunches this exe elevated with the given arguments. Returns false if the user declined UAC.
    bool RelaunchElevated(const std::wstring& args);
    std::wstring KnownFolder(const GUID& id);
    std::wstring WindowsDir();

    struct ProcResult {
        bool started = false;
        DWORD startError = 0;   // GetLastError() when the process could not start
        DWORD exitCode = 0;
        bool cancelled = false;
        bool timedOut = false;  // killed after `timeoutMs` elapsed
    };
    // Last "NN%" / "NN.N%" value in a line (sfc, DISM progress), or -1 if none in 0..100.
    float ParsePercent(const std::wstring& line);

    // Runs a console program with no window, feeding each output line to onLine.
    // `overwrite` is true for lines ended by a bare '\r' (in-place progress updates).
    // Handles UTF-16 (sfc), UTF-8 (winget) and OEM code page (DISM) output.
    // The process and everything it starts run in a job object: on cancel or timeout
    // (0 = none) the whole tree is terminated, so a hung installer cannot be left behind.
    ProcResult Run(const std::wstring& exe, const std::wstring& args,
                   const std::function<void(const std::wstring& line, bool overwrite)>& onLine,
                   const std::atomic<bool>* cancel = nullptr, DWORD timeoutMs = 0);
}
