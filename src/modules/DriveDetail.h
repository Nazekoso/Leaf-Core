#pragma once
#include "DriveToolsEngine.h"
#include "../core/Host.h"
#include "../ui/Ui.h"
#include <map>
#include <optional>

// Unidades, shared by the list (DrivesPage) and the panel of one disk (DriveDetail).
namespace DriveUi {

using Drives::Disk;
using Drives::Volume;
using Drives::Kind;
using Drives::State;
using namespace DriveTools;

enum class Tone { Ok, Info, Warn, Err };
struct Line { Tone tone; LazyText text; };

// What is known about a disk beyond the periodic reading. Kept while the app is open.
struct DiskState {
    bool analysed = false;
    Report rep;
    std::vector<Line> log;            // what the last operation did
    std::optional<Surface> surface;
    std::vector<std::wstring> files;  // files on the unreadable places
    bool filesUnknown = false;
    std::optional<Capacity> cap;
    std::optional<Speed> speed;
};

struct Sample { float read = 0, write = 0, busy = 0, latency = 0; };

// One operation at a time for the whole section.
struct Job {
    bool running = false, canStop = false;
    int disk = -1;
    LazyText title, now;
    float frac = -1;                  // -1: no real percentage
    std::shared_ptr<Cancel> cancel;
};
struct Ctx {
    const Cancel* cancel;
    std::function<void(LazyText, float)> say;
    bool Stopped() const { return *cancel; }
};

struct Shared {
    std::vector<Disk> disks;
    std::map<int, Protect> guard;                         // by disk number
    std::map<int, std::vector<Sample>> live;              // one per second, the last minute
    std::map<std::wstring, DiskState> states;             // by Key()
    Job job;

    static std::wstring Text(const LazyText& t) { return t ? t() : std::wstring(); }
    static std::wstring Key(const Disk& d) { return d.model + L"|" + d.serial + L"|" + std::to_wstring(d.size) + (d.serial.empty() ? L"|" + std::to_wstring(d.number) : L""); }
    DiskState& Of(const Disk& d) { return states[Key(d)]; }
    Protect Guard(const Disk& d) const { auto i = guard.find(d.number); return i == guard.end() ? Protect::Unknown : i->second; }
    // `work` runs on a thread and returns what to do with its result on the UI thread; the disks are read again in between.
    void Start(int disk, bool canStop, LazyText title, std::function<std::function<void()>(Ctx&)> work);
    void Analyse(const std::vector<Disk>& which);
    void Heal(const Disk& d);
    void Apply(std::vector<Disk> d, std::map<int, Protect> g) { disks = std::move(d); guard = std::move(g); }
};
std::map<int, Protect> GuardOf(const std::vector<Disk>& d);

const wchar_t* StateText(State s);
D2D1_COLOR_F StateColor(const Palette& p, State s);
std::wstring DiskTitle(const Disk& d);
std::wstring DiskSub(const Disk& d);
std::wstring ErrorText(DWORD e);
std::wstring Rate(double mbs);        // "12,3 MB/s"
// Names what is wrong in one line, or that nothing is.
LazyText Summary(const DiskState& s, Tone* tone);
bool HasHealable(const DiskState& s);
D2D1_COLOR_F ToneColor(const Palette& p, Tone t);
wchar_t ToneGlyph(Tone t);

// Confirmation. Simple asks once. Careful adds a second step with a box to tick; Erase, a word to type.
struct Confirm {
    enum Level { Simple, Careful, Erase };
    bool open = false;
    Level level = Simple;
    int step = 0;
    wchar_t glyph = Glyph::Repair;
    std::wstring title, sub, yes;
    std::vector<std::wstring> body;
    std::function<void()> go;
    void Show(Ui& ui, Level l, wchar_t g, std::wstring t, std::wstring s, std::vector<std::wstring> b, std::wstring y, std::function<void()> f);
    void Draw(Ui& ui, const RectF& page);
private:
    bool tick_ = false;
    std::wstring word_;
};
void AskHeal(Ui& ui, Confirm& c, Shared& s, const Disk& d);

class Detail {
public:
    explicit Detail(Shared& s, Confirm& c) : s_(s), ask_(c) {}
    bool Open() const { return !key_.empty(); }
    void Show(Ui& ui, const Disk& d);
    void Close() { key_.clear(); }
    void Draw(Ui& ui, const RectF& area, bool live);
private:
    Shared& s_;
    Confirm& ask_;
    std::wstring key_;
    int tab_ = 0;
    wchar_t vol_ = 0;
    float scroll_[5] = {}, height_[5] = {};
    Id lastFocus_ = 0;

    float Banner(Ui& ui, const Disk& d, float x, float y, float w, bool live);
    float Todo(Ui& ui, const Disk& d, float x, float y, float w, bool live);
    float Overview(Ui& ui, const Disk& d, RectF a, bool live);
    float Health(Ui& ui, const Disk& d, RectF a);
    float SpeedTab(Ui& ui, const Disk& d, RectF a, bool live);
    float SurfaceTab(Ui& ui, const Disk& d, RectF a, bool live);
    float Tools(Ui& ui, const Disk& d, RectF a, bool live);
    void Chart(Ui& ui, const Disk& d, const RectF& r);

    void RunSurface(const Disk& d, bool full);
    void RunSpeed(const Disk& d);
    void RunCheck(const Disk& d, const Volume& v, bool surface);
    void RunOptimize(const Disk& d, const Volume& v);
    void RunSectors(const Disk& d);
    void RunProbe(const Disk& d);
    void RunRenew(const Disk& d, RenewMode m, uint64_t real);
};

}
