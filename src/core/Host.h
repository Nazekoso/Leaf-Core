#pragma once
#include "Common.h"
#include "Theme.h"

// Services the window offers to pages and background workers.
namespace Host {
    // Queue a closure to run on the UI thread (safe from any thread) and repaint.
    void Post(std::function<void()> fn);
    void Invalidate();                 // request a repaint (UI thread)
    void Announce(const std::wstring& text);   // status message read aloud by Narrator
    bool IsAdmin();
    bool AnyBusy();                    // some page has an operation running
    // Restart elevated on the given page; the current instance closes if UAC is accepted.
    void RestartAsAdmin(int page);
    HWND Window();
    // Appearance (Ajustes page). Both are saved in settings.ini at once.
    Season CurrentSeason();
    void SetSeason(Season s);
    int ThemeMode();                   // 0 follow Windows, 1 light, 2 dark
    void SetThemeMode(int mode);
    void ShowPage(int page);           // another section, as if chosen in the rail
    void NavigateBack();               // leaves Ajustes for the section it was opened from
}

// Rail order: Mantenimiento (Cleaner, Repair, Updater), Sistema (Monitor, Unidades), Administración (Aplicaciones);
// Ajustes sits alone at the bottom.
enum PageId { PageCleaner = 0, PageRepair, PageUpdater, PageMonitor, PageDrives, PageApps, PageSettings, PageCount };

class Ui;
struct RectF;
class Page {
public:
    virtual ~Page() = default;
    virtual void Draw(Ui& ui, const RectF& area) = 0;
    virtual void OnShow() {}
    virtual void OnHide() {}                          // another page is shown
    virtual bool Busy() const { return false; }      // an operation is running
    virtual const wchar_t* BusyText() const { return L""; }
    virtual bool OnEscape() { return false; }        // true if the page used Esc (e.g. closed a dialog)
};

std::unique_ptr<Page> MakeCleanerPage();
std::unique_ptr<Page> MakeRepairPage();
std::unique_ptr<Page> MakeUpdaterPage();
std::unique_ptr<Page> MakeSettingsPage();
std::unique_ptr<Page> MakeAppsPage();
// Goes to Aplicaciones with the solutions for one app (InstalledApp::Key()) whose uninstaller could not be opened.
void ShowAppSolutions(const std::wstring& key);
std::unique_ptr<Page> MakeMonitorPage();
std::unique_ptr<Page> MakeDrivesPage();
