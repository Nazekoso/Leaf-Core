#pragma once
#include "Common.h"

// Services the window offers to pages and background workers.
namespace Host {
    // Queue a closure to run on the UI thread (safe from any thread) and repaint.
    void Post(std::function<void()> fn);
    void Invalidate();                 // request a repaint (UI thread)
    void Announce(const std::wstring& text);   // status message read aloud by Narrator
    bool IsAdmin();
    // Restart elevated on the given page; the current instance closes if UAC is accepted.
    void RestartAsAdmin(int page);
    HWND Window();
}

enum PageId { PageCleaner = 0, PageRepair = 1, PageUpdater = 2, PageCount };

class Ui;
struct RectF;
class Page {
public:
    virtual ~Page() = default;
    virtual void Draw(Ui& ui, const RectF& area) = 0;
    virtual void OnShow() {}
    virtual bool Busy() const { return false; }      // an operation is running
    virtual const wchar_t* BusyText() const { return L""; }
};

std::unique_ptr<Page> MakeCleanerPage();
std::unique_ptr<Page> MakeRepairPage();
std::unique_ptr<Page> MakeUpdaterPage();
