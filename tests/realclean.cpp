// Authorized real test: cleans the CONTENTS of the user and Windows Temp folders with the app's engine.
// Never touches the recycle bin, never forces deletion of locked files.
#include "../src/core/Common.h"
#include "../src/modules/CleanerEngine.h"
#include <cstdio>

int wmain() {
    std::atomic<bool> cancel{ false };
    const std::wstring roots[2] = { Cleaner::UserTempPath(), Cleaner::WindowsTempPath() };
    int rc = 0;
    for (auto& root : roots) {
        DWORD t0 = GetTickCount();
        Cleaner::Stats s = Cleaner::CleanFolderContents(root, cancel);
        bool kept = Cleaner::IsSafeTempRoot(root);
        wprintf(L"%s\n  deleted=%llu bytes=%llu dirsRemoved=%llu inUse=%llu denied=%llu other=%llu rootUnreadable=%d rootErr=%lu rootKept=%d ms=%lu\n",
                root.c_str(), s.deleted, s.bytes, s.dirsRemoved, s.inUse, s.denied, s.otherFailed, s.rootUnreadable, s.rootError, kept, GetTickCount() - t0);
        for (auto& e : s.errors) wprintf(L"  error: %s\n", e.c_str());
        if (!kept) rc = 1;
    }
    return rc;
}
