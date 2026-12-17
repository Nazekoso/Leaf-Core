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
    };
    // Last "NN%" / "NN.N%" value in a line (sfc, DISM progress), or -1 if none in 0..100.
    float ParsePercent(const std::wstring& line);

    // Runs a console program with no window, feeding each output line to onLine.
    // `overwrite` is true for lines ended by a bare '\r' (in-place progress updates).
    // Handles UTF-16 (sfc), UTF-8 (winget) and OEM code page (DISM) output.
    ProcResult Run(const std::wstring& exe, const std::wstring& args,
                   const std::function<void(const std::wstring& line, bool overwrite)>& onLine,
                   const std::atomic<bool>* cancel = nullptr);
}
