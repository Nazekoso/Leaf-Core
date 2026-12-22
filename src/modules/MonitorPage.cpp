#include "../core/Host.h"
#include "../ui/Ui.h"
#include "AppsEngine.h"
#include "StartupEngine.h"
#include "SystemEngine.h"
#include <shellapi.h>
#include <thread>

// Monitor: two independent views. "Monitor del sistema" samples CPU, memory, GPU, disks and
// processes once per second, only while it is on screen. "Inicio de Windows" lists what starts
// with the session, enables/disables it the way Task Manager does, and takes out the entries whose
// program is gone, always with a copy to put them back.
namespace {

using Startup::Entry;

enum class View { System, Startup };
enum class PSort { Name, Cpu, Mem, Io, Gpu };

std::wstring Rate(double bps) { return FormatBytes((uint64_t)std::max(0.0, bps)) + L"/s"; }
std::wstring Pct(double v) { wchar_t b[16]; swprintf_s(b, v < 10 ? L"%.1f %%" : L"%.0f %%", v); std::wstring r = b; if (Lang::Current() != Lang::En) for (auto& c : r) if (c == L'.') c = L','; return r; }
enum class SFilter { All, Enabled, Disabled, Suspicious };

const wchar_t* SourceText(Startup::Source s) {
    switch (s) {
    case Startup::Source::RunUser: return L"Registro (usuario)";
    case Startup::Source::RunMachine: case Startup::Source::RunMachine32: return L"Registro (todos los usuarios)";
    case Startup::Source::RunOnceUser: case Startup::Source::RunOnceMachine: return L"Registro (una sola vez)";
    case Startup::Source::FolderUser: return L"Carpeta Inicio (usuario)";
    case Startup::Source::FolderCommon: return L"Carpeta Inicio (todos los usuarios)";
    case Startup::Source::Task: return L"Tarea programada";
    }
    return L"";
}
const wchar_t* ImpactText(Startup::Impact i) {
    switch (i) { case Startup::Impact::High: return L"Alto"; case Startup::Impact::Medium: return L"Medio"; case Startup::Impact::Low: return L"Bajo"; default: return L"Sin datos"; }
}

class MonitorPage : public Page {
public:
    bool Busy() const override { return toggling_ || ending_ || uninstalling_; }
    const wchar_t* BusyText() const override { return ending_ ? L"Finalización de un proceso" : uninstalling_ ? L"Desinstalación de una aplicación" : L"Cambio en el inicio de Windows"; }
    bool OnEscape() override {
        if (endAsk_.pid) { endAsk_ = {}; return true; }
        if (!removeAsk_.empty()) { removeAsk_.clear(); return true; }
        if (fix_ >= 0) { fix_ = -1; return true; }
        if (savedOpen_) { savedOpen_ = false; return true; }
        if (unAsk_ >= 0) { unAsk_ = -1; return true; }
        if (confirm_ < 0) return false; confirm_ = -1; return true;
    }
    void OnShow() override {
        shown_ = true;
        if (view_ == View::System) StartSampling();
        else if (!loaded_ && !loading_) Load();
    }
    void OnHide() override { shown_ = false; StopSampling(); }
    ~MonitorPage() override { StopSampling(); }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        const bool live = confirm_ < 0 && !endAsk_.pid && unAsk_ < 0 && fix_ < 0 && removeAsk_.empty() && !savedOpen_;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 24 };
        ui.g.Text(T(L"Monitor"), { a.x, a.y, a.w - 80, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring sub = Subtitle();
        ui.g.Text(sub, { a.x, a.y + 36, a.w - 80, 20 }, 13.f, ui.pal.textFaint);
        ui.AccText(MakeId("mo-title"), { a.x, a.y, a.w - 80, 36 }, T(L"Monitor"));
        ui.AccText(MakeId("mo-sub"), { a.x, a.y + 36, a.w - 80, 20 }, sub);
        std::vector<Ui::SegItem> views = { { T(L"Monitor del sistema"), Glyph::Monitor }, { T(L"Inicio de Windows"), Glyph::Power } };
        int v = ui.Segmented(MakeId("mo-view"), a.x, a.y + 70, 36, views, (int)view_, live);
        if (v >= 0 && v != (int)view_) {
            view_ = (View)v; info_ = nullptr;
            if (view_ == View::System) StartSampling(); else { StopSampling(); if (!loaded_ && !loading_) Load(); }
        }
        RectF b{ a.x, a.y + 50, a.w, a.h - 50 };   // content under the view selector
        if (view_ == View::Startup) {
            if (ui.IconButton(MakeId("mo-refresh"), { a.r() - 40, a.y + 6, 40, 40 }, Glyph::Refresh, ui.pal.textDim, live && !loading_ && !toggling_ && !uninstalling_, T(L"Actualizar lista")))
                Load();
            std::wstring l = Lang::Fmt(T(L"Entradas eliminadas ({0})"), { std::to_wstring(saved_.size()) });
            float lw = ui.g.MeasureText(l, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50, room = a.r() - 48 - lw;
            const bool wide = room > a.x + 16 + std::max(ui.g.MeasureText(sub, 13.f), ui.g.MeasureText(T(L"Monitor"), 26.f, DWRITE_FONT_WEIGHT_SEMI_BOLD));
            if (wide ? ui.Button(MakeId("mo-saved"), { room, a.y + 8, lw, 36 }, l, BtnStyle::Secondary, live && !toggling_, kUndoGlyph)
                     : ui.IconButton(MakeId("mo-saved"), { a.r() - 88, a.y + 6, 40, 40 }, kUndoGlyph, ui.pal.textDim, live && !toggling_, l)) {
                savedOpen_ = true; savedScroll_ = 0; saved_ = Startup::ListSaved();
                ui.AnimSet(MakeId("mo-sv-in"), 0.f); ui.SetFocus(MakeId("mo-sv-close"), true);
            }
            DrawStartup(ui, b, live);
        } else DrawSystem(ui, b, live);
        if (confirm_ >= 0) DrawConfirm(ui, area);
        if (endAsk_.pid) DrawEndConfirm(ui, area);
        if (unAsk_ >= 0) DrawUninstallConfirm(ui, area);
        if (!removeAsk_.empty()) DrawRemoveConfirm(ui, area);
        else if (fix_ >= 0) DrawFix(ui, area);
        if (savedOpen_) DrawSaved(ui, area);
    }

private:
    View view_ = View::System;
    bool shown_ = false;
    // System view: latest sample, written on the UI thread only.
    std::shared_ptr<std::atomic<bool>> sampling_;
    SysMon::Sample cur_;
    bool haveSample_ = false;
    PSort psort_ = PSort::Cpu;
    bool pdesc_ = true;
    float pscroll_ = 0;
    std::wstring pquery_;
    DWORD selPid_ = 0;                // selected process (pid + creation time) and its image path
    uint64_t selCreated_ = 0;
    std::wstring selPath_;

    std::vector<Entry> items_;
    std::vector<Updater::InstalledApp> apps_;   // installed applications, to offer their uninstaller
    std::vector<int> appOf_;                    // per item: index in apps_ or -1
    int unAsk_ = -1;                            // item whose uninstall awaits confirmation
    bool uninstalling_ = false;
    std::vector<size_t> rows_;
    std::wstring query_;
    SFilter filter_ = SFilter::All;
    bool loaded_ = false, loading_ = false, toggling_ = false;
    int gen_ = 0;
    LazyText info_;
    bool infoWarn_ = false;
    int infoSeq_ = 0;
    float scrollTarget_ = 0;
    int listSeq_ = 0;
    int confirm_ = -1;
    std::wstring busyKey_;
    static constexpr wchar_t kUndoGlyph = 0xE7A7;
    int fix_ = -1;                              // item whose warning is explained, with what can be done
    std::vector<Entry> removeAsk_;              // dead entries whose removal awaits confirmation
    std::vector<Startup::Saved> saved_;         // copies of the removed ones
    bool savedOpen_ = false;
    float fixScroll_ = 0, removeScroll_ = 0, savedScroll_ = 0;
    std::vector<std::wstring> undo_;            // copies of the last removal, for the undo button of its notice
    struct EndAsk { DWORD pid = 0; uint64_t created = 0, mem = 0; std::wstring name, path; } endAsk_;   // process awaiting confirmation
    bool ending_ = false;
    Id tipId_ = 0;                    // Impact bubble of the hovered row, drawn above the list
    RectF tipAnchor_{};
    std::wstring tipText_;
    bool tipShow_ = false;

    void Info(LazyText s, bool warn) { info_ = std::move(s); infoWarn_ = warn; ++infoSeq_; undo_.clear(); Host::Announce(Show(info_)); }

    std::wstring Subtitle() const {
        if (view_ == View::System) {
            if (!haveSample_) return T(L"Leyendo los datos del sistema...");
            return Lang::Fmt(T(L"{0} procesos  \x00B7  se actualiza cada segundo mientras esta vista está abierta"), { std::to_wstring(cur_.procs.size()) });
        }
        if (loading_ && items_.empty()) return T(L"Leyendo los programas de inicio...");
        int on = 0, sus = 0;
        for (auto& e : items_) { if (e.enabled) ++on; if (Startup::Blocks(e)) ++sus; }
        std::wstring s = Lang::Fmt(T(L"{0} programas de inicio  \x00B7  {1} activados"), { std::to_wstring(items_.size()), std::to_wstring(on) });
        if (sus) s += L"  \x00B7  " + Lang::Fmt(T(L"{0} para revisar"), { std::to_wstring(sus) });
        return s;
    }

    static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
    static std::wstring Display(const Entry& e) {
        if (e.src == Startup::Source::Task) { size_t p = e.name.find_last_of(L'\\'); return p == std::wstring::npos ? e.name : e.name.substr(p + 1); }
        if (e.src == Startup::Source::FolderUser || e.src == Startup::Source::FolderCommon) {
            std::wstring n = e.name; size_t p = n.find_last_of(L'.'); if (p != std::wstring::npos && p > 0) n.resize(p); return n;
        }
        return e.name;
    }

    void Load() {
        loading_ = true; info_ = nullptr;
        int gen = ++gen_;
        std::thread([this, gen] {
            std::vector<Entry> list = Startup::List();
            std::vector<Startup::Saved> saved = Startup::ListSaved();
            std::vector<Updater::InstalledApp> apps = Updater::ListInstalled(), store = Apps::ListStoreApps();
            apps.insert(apps.end(), store.begin(), store.end());
            std::vector<int> of; for (auto& e : list) of.push_back(Startup::MatchApp(e, apps));
            Host::Post([this, gen, saved = std::move(saved), list = std::move(list), apps = std::move(apps), of = std::move(of)]() mutable {
                if (gen != gen_) return;
                items_ = std::move(list); apps_ = std::move(apps); appOf_ = std::move(of); saved_ = std::move(saved); unAsk_ = fix_ = -1; removeAsk_.clear();
                loading_ = false; loaded_ = true; confirm_ = -1;
                Refilter();
                Host::Announce(Subtitle());
            });
        }).detach();
    }

    void Refilter() {
        rows_.clear();
        std::wstring q = Lower(query_);
        while (!q.empty() && q.back() == L' ') q.pop_back();
        for (size_t i = 0; i < items_.size(); ++i) {
            const Entry& e = items_[i];
            if (filter_ == SFilter::Enabled && !e.enabled) continue;
            if (filter_ == SFilter::Disabled && e.enabled) continue;
            if (filter_ == SFilter::Suspicious && !Startup::Blocks(e)) continue;
            if (!q.empty() && Lower(Display(e)).find(q) == std::wstring::npos && Lower(e.publisher).find(q) == std::wstring::npos
                && Lower(e.command).find(q) == std::wstring::npos) continue;
            rows_.push_back(i);
        }
        std::stable_sort(rows_.begin(), rows_.end(), [&](size_t x, size_t y) { return _wcsicmp(Display(items_[x]).c_str(), Display(items_[y]).c_str()) < 0; });
        ++listSeq_;
        scrollTarget_ = 0;
    }

    void StartSampling() {
        if (sampling_ || !shown_) return;
        auto run = std::make_shared<std::atomic<bool>>(true);
        sampling_ = run;
        std::thread([this, run] {
            SysMon::Sampler sm;   // PDH query lives on this thread
            HANDLE wait = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            bool first = true;
            while (*run) {
                SysMon::Sample s = sm.Take();
                if (!*run) break;
                if (!first) Host::Post([this, run, s = std::move(s)]() mutable { if (*run) Push(std::move(s)); });
                WaitForSingleObject(wait, first ? 250 : 1000);   // first reading only primes the rates
                first = false;
            }
            CloseHandle(wait);
        }).detach();
    }
    void StopSampling() { if (sampling_) { *sampling_ = false; sampling_.reset(); } }

    void Push(SysMon::Sample s) {
        cur_ = std::move(s);
        haveSample_ = true;
        if (selPid_ && !Selected()) { selPid_ = 0; selPath_.clear(); }   // the selected process has exited
    }

    const SysMon::Proc* Selected() const {
        for (auto& p : cur_.procs) if (p.pid == selPid_ && p.created == selCreated_) return &p;
        return nullptr;
    }
    void Select(const SysMon::Proc& p) { selPid_ = p.pid; selCreated_ = p.created; selPath_ = ImagePath(p.pid); }

    struct GaugeSpec { const char* key; const wchar_t* title; double pct; bool has; std::wstring l1, l2, help; D2D1_COLOR_F col; };
    static constexpr float kRad = 30, kRing = 7;
    static float GaugeNeed(Ui& ui, const GaugeSpec& g) {
        float t = std::max({ ui.g.MeasureText(T(g.title), 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(g.l1, 12.f), ui.g.MeasureText(g.l2, 12.f) });
        return 8 + 2 * kRad + 18 + t + 8;
    }
    // compact: small ring, title and (when it fits in every gauge) the first line; details move to a tooltip.
    static float GaugeTextW(Ui& ui, const GaugeSpec& g, bool compact, bool showL1) {
        return compact ? std::max(ui.g.MeasureText(T(g.title), 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD), showL1 ? ui.g.MeasureText(g.l1, 12.f) : 0.f)
                       : std::max({ ui.g.MeasureText(T(g.title), 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(g.l1, 12.f), ui.g.MeasureText(g.l2, 12.f) });
    }
    // textW: widest text of all gauges, so every ring sits at the same place in its cell.
    void Gauge(Ui& ui, const RectF& c, const GaugeSpec& g, bool compact, bool showL1, float textW) {
        const float rad = compact ? 20.f : kRad, ring = compact ? 5.f : kRing, gap = compact ? 12.f : 18.f;
        // Ring and text form one group, centred in its cell.
        float ox = std::max(8.f, (c.w - (2 * rad + gap + textW + 4)) / 2);
        float cx = c.x + ox + rad, cy = c.y + c.h / 2;
        float v = ui.Anim(MakeId(g.key, 2), g.has ? (float)std::clamp(g.pct, 0.0, 100.0) : 0.f, 40.f);   // settles in ~150 ms so the page idles between samples
        ui.g.StrokeEllipse(cx, cy, rad, rad, WithAlpha(ui.pal.textFaint, 0.18f), ring);
        ui.g.Arc(cx, cy, rad, -90.f, v * 3.6f, g.col, ring);
        std::wstring big = g.has ? Pct(g.pct) : L"\x2014";
        ui.g.Text(big, { cx - rad, cy - 11, 2 * rad, 22 }, compact ? 10.5f : 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        float tx = cx + rad + gap, tw = c.r() - tx - 8;
        ui.AccText(MakeId(g.key, 1), c, std::wstring(T(g.title)) + L": " + big);
        ui.AccHelp(g.l1 + L". " + g.l2 + (g.help.empty() ? L"" : L". " + g.help));
        if (compact) {
            bool l1 = showL1;
            ui.g.Text(T(g.title), { tx, cy - (l1 ? 20.f : 10.f), tw, 20 }, 13.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            if (l1) ui.g.Text(g.l1, { tx, cy + 1, tw, 18 }, 12.f, ui.pal.textDim);
            if (ui.Hover(c)) ui.ShowTip(MakeId(g.key, 3), c, g.l1 + L"  \x00B7  " + g.l2);
            return;
        }
        ui.g.Text(T(g.title), { tx, cy - 31, tw, 20 }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(g.l1, { tx, cy - 8, tw, 18 }, 12.f, ui.pal.textDim);
        ui.g.Text(g.l2, { tx, cy + 11, tw, 18 }, 12.f, ui.pal.textDim);
    }

    void DrawSystem(Ui& ui, const RectF& a, bool live) {
        if (!haveSample_) {
            ui.Spinner(a.x + 12, a.y + 80, 8, ui.pal.accent, 2.f);
            ui.g.Text(T(L"Leyendo los datos del sistema..."), { a.x + 30, a.y + 68, 400, 24 }, 13.f, ui.pal.textDim);
            ui.KeepAnimating();
            return;
        }
        const SysMon::Sample& s = cur_;
        std::wstring na = T(L"No disponible");
        auto deg = [&](double t) { return t >= 0 ? std::to_wstring((int)std::lround(t)) + L" \x00B0" L"C" : na; };
        double rd = 0, wr = 0, act = 0; for (auto& d : s.disks) { rd += d.readBps; wr += d.writeBps; act = std::max(act, d.active); }
        std::wstring perDisk; for (auto& d : s.disks) perDisk += Lang::Fmt(T(L"Disco {0}: {1} activo"), { d.name, Pct(d.active) }) + L". ";
        GaugeSpec gs[4] = {
            { "mo-cpu", L"CPU", s.cpu, true, Lang::Fmt(T(L"{0} procesadores lógicos"), { std::to_wstring(s.cores.size()) }),
              Lang::Fmt(T(L"Temperatura: {0}"), { deg(s.cpuTemp) }),
              T(s.cpuTemp >= 0 ? L"Temperatura del procesador (Tctl/Tdie), leída del sensor con el controlador PawnIO."
                               : L"Para leer la temperatura de la CPU hace falta el controlador PawnIO, instalado aparte, y permisos de administrador. Compatible con procesadores AMD Ryzen."),
              ui.pal.accent },
            { "mo-mem", L"Memoria", s.memTotal ? 100.0 * s.memUsed / s.memTotal : 0, s.memTotal != 0,
              Lang::Fmt(T(L"{0} de {1}"), { FormatBytes(s.memUsed), FormatBytes(s.memTotal) }),
              Lang::Fmt(T(L"Libre: {0}"), { FormatBytes(s.memTotal > s.memUsed ? s.memTotal - s.memUsed : 0) }),
              Lang::Fmt(T(L"Confirmada: {0} de {1}"), { FormatBytes(s.commitUsed), FormatBytes(s.commitLimit) }), ui.pal.accent2 },
            { "mo-gpu", L"GPU", s.gpu, s.gpu >= 0,
              s.gpuMemTotal ? Lang::Fmt(T(L"Vídeo: {0} de {1}"), { FormatBytes(s.gpuMemUsed), FormatBytes(s.gpuMemTotal) }) : s.gpuName,
              Lang::Fmt(T(L"Temperatura: {0}"), { s.gpuTemp >= 0 ? std::to_wstring(s.gpuTemp) + L" \x00B0" L"C" : na }),
              s.gpuName, ui.pal.accent3 },
            { "mo-disk", L"Disco", act, true, Lang::Fmt(T(L"Lectura: {0}"), { Rate(rd) }), Lang::Fmt(T(L"Escritura: {0}"), { Rate(wr) }), perDisk, ui.pal.ok },
        };
        // Four gauges in a row when every label fits, otherwise two by two.
        float need = 0; for (auto& g : gs) need = std::max(need, GaugeNeed(ui, g));
        // Two by two only while the process list keeps room for a few rows; else a compact strip.
        float top = a.y + 66;
        const float minProcs = 36.f + 60 + 12 + 32 + 4 * 30;   // search, action bar, header and four rows
        bool four = need * 4 + 20 <= a.w, compact = !four && a.b() - (top + 2 * 92 + 16 + 14) < minProcs;
        int cols = four || compact ? 4 : 2;
        const float cellH = compact ? 56.f : 92.f;
        float cw = (a.w - 20) / cols;
        bool showL1 = true; for (auto& g : gs) showL1 = showL1 && ui.g.MeasureText(g.l1, 12.f) <= cw - 68;   // text width of a compact gauge
        float textW = 0; for (auto& g : gs) textW = std::max(textW, GaugeTextW(ui, g, compact, showL1));
        RectF card{ a.x, top, a.w, (4 / cols) * cellH + 16 };
        ui.Card(card, 14, 0);
        for (int i = 0; i < 4; ++i) {
            RectF c{ a.x + 10 + (i % cols) * cw, top + 8 + (i / cols) * cellH, cw, cellH };
            if (i % cols) ui.g.Line(c.x, c.y + 18, c.x, c.b() - 18, WithAlpha(ui.pal.textFaint, 0.16f));
            Gauge(ui, c, gs[i], compact, showL1, textW);
        }
        float py = card.b() + 14;
        if (InfoBar(ui, { a.x, py, a.w, 40 }, live)) py += 48;
        DrawProcs(ui, { a.x, py, a.w, a.b() - py }, live);
    }

    void DrawProcs(Ui& ui, const RectF& r, bool live) {
        const float bh = 36, barH = 60;
        if (r.h < bh + barH + 80) return;
        const SysMon::Sample& s = cur_;
        if (ui.TextBox(MakeId("mo-psearch"), { r.x, r.y, std::min(340.f, r.w), bh }, pquery_, T(L"Buscar por nombre o PID"), T(L"Buscar procesos"), live)) pscroll_ = 0;
        std::wstring q = Lower(pquery_);
        while (!q.empty() && q.back() == L' ') q.pop_back();
        std::vector<const SysMon::Proc*> ps;
        for (auto& p : s.procs)
            if (q.empty() || Lower(p.name).find(q) != std::wstring::npos || std::to_wstring(p.pid) == q) ps.push_back(&p);
        auto key = [&](const SysMon::Proc* p) { switch (psort_) { case PSort::Cpu: return p->cpu; case PSort::Mem: return (double)p->mem;
                                                case PSort::Io: return p->ioBps; case PSort::Gpu: return p->gpu; default: return 0.0; } };
        std::stable_sort(ps.begin(), ps.end(), [&](auto* x, auto* y) {
            if (psort_ == PSort::Name) { int c = _wcsicmp(x->name.c_str(), y->name.c_str()); return pdesc_ ? c > 0 : c < 0; }
            double a = key(x), b = key(y);
            if (a != b) return pdesc_ ? a > b : a < b;
            return _wcsicmp(x->name.c_str(), y->name.c_str()) < 0;
        });
        DrawActionBar(ui, { r.x, r.b() - barH, r.w, barH }, live);
        RectF body{ r.x, r.y + bh + 12, r.w, r.b() - barH - 10 - (r.y + bh + 12) };
        // Header: click to sort, again to reverse.
        const float colW = std::min(120.f, body.w * 0.13f), rr = body.r() - 8;
        float xs[5] = { body.x + 14, rr - 14 - 4 * colW, rr - 14 - 3 * colW, rr - 14 - 2 * colW, rr - 14 - colW };
        const wchar_t* heads[5] = { L"Proceso", L"CPU", L"Memoria", L"E/S", L"GPU" };
        for (int i = 0; i < 5; ++i) {
            RectF hr{ xs[i], body.y, i == 0 ? xs[1] - xs[0] - 8 : colW - 8, 28 };
            std::wstring label = T(heads[i]);
            if ((int)psort_ == i) label += pdesc_ ? L" \x2193" : L" \x2191";
            Id id = MakeId("mo-ph", i);
            bool hov = ui.Hover(hr);
            if (hov) ui.wantHand = true;
            ui.AccAdd(id, AccRole::Button, Lang::Fmt(T(L"Ordenar procesos por {0}"), { T(heads[i]) }), hr, true);
            bool focused = ui.Focusable(id, hr);
            if ((hov && ui.released) || ui.FocusActivated(id)) {
                if ((int)psort_ == i) pdesc_ = !pdesc_; else { psort_ = (PSort)i; pdesc_ = i != 0; }
                pscroll_ = 0; ui.KeepAnimating();
            }
            ui.Glow(id, { hr.x - 6, hr.y, hr.w + 12, hr.h }, 6, ui.Lit(id, hov || focused), nullptr, true);
            ui.g.Text(label, hr, 12.f, (int)psort_ == i ? ui.pal.text : ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, i == 0 ? Align::Left : Align::Right);
            if (focused) ui.FocusRing(hr, 6);
        }
        RectF list{ body.x, body.y + 32, body.w, body.h - 32 };
        if (ps.empty()) {
            if (!s.procs.empty()) ui.g.Text(T(L"Ningún proceso coincide"), { list.x, list.y + 30, list.w, 24 }, 14.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
            return;
        }
        ui.AccHelp(T(L"E/S incluye lecturas y escrituras de disco, red y dispositivos. Memoria es la memoria privada del proceso."));
        const float rh = 30;
        float maxScroll = std::max(0.f, ps.size() * rh - list.h);
        if (ui.Hover(list)) pscroll_ -= ui.wheel * 90.f;
        pscroll_ = std::clamp(pscroll_, 0.f, maxScroll);
        float scroll = ui.Anim(MakeId("mo-pscroll"), pscroll_, 16.f);
        ui.BeginList(list, scroll, maxScroll, 0);   // the header sits right above: fade below it
        size_t first = (size_t)std::max(0.f, scroll / rh), last = std::min(ps.size(), first + (size_t)(list.h / rh) + 2);
        // Every row is a choice for the keyboard and Narrator; only the visible ones are drawn.
        for (size_t i = 0; i < ps.size(); ++i) {
            const SysMon::Proc& p = *ps[i];
            float y = list.y + i * rh - scroll;
            RectF row{ list.x, y, list.w, rh };
            bool vis = i >= first && i < last, sel = p.pid == selPid_ && p.created == selCreated_;
            Id rid = MakeId("mo-row", (uint64_t)p.pid * 1000003u + p.created);
            const wchar_t* block = SysMon::EndBlockReason(p);
            AccNode& n = ui.AccAdd(rid, AccRole::Radio, Lang::Fmt(T(L"{0}: CPU {1}, memoria {2}"), { p.name, Pct(p.cpu), FormatBytes(p.mem) }), row, live);
            n.selected = sel; n.offscreen = !vis;
            if (block) n.help = T(block);
            bool focused = ui.Focusable(rid, row);
            if (focused) pscroll_ = Ui::Reveal(pscroll_, i * rh, rh, list.h, maxScroll);   // keyboard focus brings the row into view
            bool hov = vis && live && ui.Hover(row);
            if (hov) ui.wantHand = true;
            if (live && ((hov && ui.released) || ui.FocusActivated(rid))) Select(p);
            if (!vis) continue;
            if (sel) { ui.g.FillRound(row, 7, WithAlpha(ui.pal.accent, 0.14f)); ui.g.StrokeRound(row, 7, WithAlpha(ui.pal.accent, 0.55f)); }
            else if (i % 2 == 0) ui.g.FillRound(row, 7, WithAlpha(ui.pal.textFaint, 0.05f));
            ui.Glow(rid, row, 7, ui.Lit(rid, hov || focused), nullptr, true);
            ui.g.Text(p.name, { xs[0], y, xs[1] - xs[0] - 8, rh }, 12.5f, ui.pal.text, sel ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL);
            auto hot = [&](double v, double warn) { return v >= warn ? ui.pal.warn : ui.pal.textDim; };
            ui.g.Text(Pct(p.cpu), { xs[1], y, colW - 8, rh }, 12.f, hot(p.cpu, 25), DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.g.Text(FormatBytes(p.mem), { xs[2], y, colW - 8, rh }, 12.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.g.Text(p.ioBps >= 1 ? Rate(p.ioBps) : L"0", { xs[3], y, colW - 8, rh }, 12.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.g.Text(p.gpu >= 0 ? Pct(p.gpu) : L"\x2014", { xs[4], y, colW - 8, rh }, 12.f, hot(p.gpu, 25), DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            if (focused) ui.FocusRing(row, 7);
        }
        ui.EndList();
    }

    // Selected process: details plus its two actions. "Finalizar tarea" is always shown.
    void DrawActionBar(Ui& ui, const RectF& b, bool live) {
        const SysMon::Proc* p = Selected();
        const wchar_t* block = p ? SysMon::EndBlockReason(*p) : nullptr;
        ui.Card(b, 12, 0);
        float wEnd = ui.g.MeasureText(T(L"Finalizar tarea"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 56;
        float wLoc = ui.g.MeasureText(T(L"Abrir ubicación"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 56;
        RectF be{ b.r() - 12 - wEnd, b.y + (b.h - 38) / 2, wEnd, 38 }, bl{ be.x - 10 - wLoc, be.y, wLoc, 38 };
        if (ui.Button(MakeId("mo-sel-loc"), bl, T(L"Abrir ubicación"), BtnStyle::Secondary, live && p && !selPath_.empty(), Glyph::OpenFolder)) {
            std::wstring args = L"/select,\"" + selPath_ + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        }
        if (p) ui.acc.back().name = Lang::Fmt(T(L"Abrir la ubicación de {0}"), { p->name });
        if (ui.Button(MakeId("mo-sel-end"), be, T(L"Finalizar tarea"), BtnStyle::Danger, live && p && !block && !ending_, Glyph::Close) && p) AskEnd(ui, *p);
        if (p) ui.acc.back().name = Lang::Fmt(T(L"Finalizar {0}"), { p->name });
        if (block) ui.AccHelp(T(block));
        float tx = b.x + 18, tw = bl.x - 14 - tx;
        if (!p) {
            std::wstring hint = T(L"Selecciona un proceso de la lista.");
            ui.g.Text(hint, { tx, b.y, tw, b.h }, 13.f, ui.pal.textDim);
            ui.AccText(MakeId("mo-sel-t"), { tx, b.y, tw, b.h }, hint);
            return;
        }
        std::wstring l1 = p->name + L"  \x00B7  PID " + std::to_wstring(p->pid) + L"  \x00B7  " + FormatBytes(p->mem);
        ui.g.Text(l1, { tx, b.y + 9, tw, 20 }, 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.AccText(MakeId("mo-sel-t"), { tx, b.y, tw, b.h }, l1);
        if (block) {
            ui.g.Icon(Glyph::Warning, { tx, b.y + 30, 16, 20 }, 12.f, ui.pal.warn);
            ui.g.Text(T(block), { tx + 20, b.y + 30, tw - 20, 20 }, 12.f, ui.pal.warn);
            ui.AccHelp(T(block));
        } else {
            std::wstring path = selPath_.empty() ? std::wstring(T(L"Ubicación no disponible")) : selPath_;
            ui.g.Text(path, { tx, b.y + 30, tw, 20 }, 12.f, ui.pal.textDim);
            ui.AccHelp(path);
            if (ui.Hover({ tx, b.y + 30, tw, 20 }) && ui.g.MeasureText(path, 12.f) > tw) ui.ShowTip(MakeId("mo-sel-tip"), { tx, b.y + 28, tw, 24 }, path);
        }
    }

    void DrawStartup(Ui& ui, const RectF& a, bool live) {
        const float ty = a.y + 70, bh = 36;
        std::vector<Ui::SegItem> filters = { { T(L"Todos"), 0 }, { T(L"Activados"), 0 }, { T(L"Desactivados"), 0 }, { T(L"Para revisar"), 0 } };
        float fw = ui.SegmentedWidth(filters);
        float sw = std::clamp(a.w - fw - 12, 200.f, 340.f);
        bool oneRow = sw + 12 + fw <= a.w;
        if (!oneRow) sw = std::min(340.f, a.w);
        if (ui.TextBox(MakeId("mo-search"), { a.x, ty, sw, bh }, query_, T(L"Buscar por nombre, fabricante o comando"), T(L"Buscar programas de inicio"), live)) Refilter();
        int f = ui.Segmented(MakeId("mo-filter"), oneRow ? a.r() - fw : a.x, oneRow ? ty : ty + bh + 8, bh, filters, (int)filter_, live);
        if (f >= 0 && f != (int)filter_) { filter_ = (SFilter)f; Refilter(); }

        float listTop = (oneRow ? ty : ty + bh + 8) + bh + 14;
        if (InfoBar(ui, { a.x, listTop, a.w, 40 }, live)) listTop += 50;
        std::vector<Entry> dead;   // several programs gone: all of them in one go
        for (auto& e : items_) if (e.removable && !e.reviewed && (!e.needsAdmin || Host::IsAdmin())) dead.push_back(e);
        if (dead.size() > 1) {
            RectF b{ a.x, listTop, a.w, 44 };
            ui.g.FillRound(b, 10, WithAlpha(ui.pal.warn, 0.10f));
            ui.g.StrokeRound(b, 10, WithAlpha(ui.pal.warn, 0.30f));
            ui.g.Icon(Glyph::Warning, { b.x + 10, b.y, 26, b.h }, 14.f, ui.pal.warn);
            std::wstring l = T(L"Eliminar todas"), s = Lang::Fmt(T(L"{0} entradas abren programas que ya no existen."), { std::to_wstring(dead.size()) });
            float w = ui.g.MeasureText(l, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
            ui.g.Text(s, { b.x + 42, b.y, b.w - 42 - w - 18, b.h }, 13.f, ui.pal.text);
            ui.AccText(MakeId("mo-dead-t"), b, s);
            if (ui.Button(MakeId("mo-dead"), { b.r() - w - 6, b.y + 6, w, 32 }, l, BtnStyle::Danger, live && !toggling_, Glyph::Delete)) AskRemove(ui, dead);
            listTop += 54;
        }
        RectF list{ a.x, listTop, a.w, a.b() - listTop };
        if (loading_ && items_.empty()) {
            ui.Spinner(list.x + 12, list.y + 14, 8, ui.pal.accent, 2.f);
            ui.g.Text(T(L"Leyendo los programas de inicio..."), { list.x + 30, list.y + 2, 400, 24 }, 13.f, ui.pal.textDim);
            ui.KeepAnimating();
            return;
        }
        if (rows_.empty()) {
            std::wstring title = T(items_.empty() ? L"Ningún programa se inicia con Windows" : L"Ningún programa coincide");
            ui.g.Text(title, { list.x, list.y + 40, list.w, 24 }, 15.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
            ui.AccText(MakeId("mo-empty"), { list.x, list.y + 40, list.w, 24 }, title);
            return;
        }
        const float rh = 66, gap = 8;
        float content = rows_.size() * (rh + gap), maxScroll = std::max(0.f, content - list.h);
        if (live && ui.Hover(list)) scrollTarget_ -= ui.wheel * 120.f;
        scrollTarget_ = std::clamp(scrollTarget_, 0.f, maxScroll);
        float scroll = ui.Anim(MakeId("mo-scroll"), scrollTarget_, 16.f);
        ui.BeginList(list, scroll, maxScroll);
        Id focusBefore = ui.Focused();
        float focusRow = -1;
        tipShow_ = false;
        for (size_t k = 0; k < rows_.size(); ++k) {
            float y = list.y + k * (rh + gap) - scroll;
            float e = ui.Anim(MakeId("mo-row-in", (uint64_t)listSeq_ * 65536 + k), 1.f, std::max(4.f, 12.f - k * 0.6f));
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * e);
            size_t before = ui.acc.size();
            DrawRow(ui, rows_[k], { list.x + 16 * (1 - e), y, list.w, rh }, live);
            for (size_t n = before; n < ui.acc.size(); ++n) if (ui.acc[n].id == focusBefore) focusRow = (float)k;
            ui.g.SetOpacity(o);
        }
        ui.EndList();
        if (focusRow >= 0) scrollTarget_ = Ui::Reveal(scrollTarget_, focusRow * (rh + gap), rh, list.h, maxScroll);
        if (tipId_) ui.SideTip(tipId_, tipAnchor_, tipText_, tipShow_ && live);
    }

    // Result of the last action (startup change or process end); true when shown.
    bool InfoBar(Ui& ui, const RectF& b, bool live) {
        std::wstring info = Show(info_);
        if (info.empty()) return false;
        float t = ui.Anim(MakeId("mo-info", infoSeq_), 1.f, 8.f);
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        D2D1_COLOR_F c = infoWarn_ ? ui.pal.warn : ui.pal.ok;
        ui.g.FillRound(b, 10, WithAlpha(c, 0.10f));
        ui.g.StrokeRound(b, 10, WithAlpha(c, 0.30f));
        ui.g.Icon(infoWarn_ ? Glyph::Warning : Glyph::Check, { b.x + 10, b.y, 26, b.h }, 14.f, c);
        std::wstring ul = T(L"Deshacer eliminación");
        const float uw = undo_.empty() ? 0.f : ui.g.MeasureText(ul, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
        ui.g.Text(info, { b.x + 42, b.y, b.w - 90 - uw, b.h }, 13.f, ui.pal.text);
        if (ui.g.MeasureText(info, 13.f) > b.w - 90 - uw && ui.Hover({ b.x, b.y, b.w - 48 - uw, b.h })) ui.ShowTip(MakeId("mo-info-tip"), b, info);
        ui.AccText(MakeId("mo-info-t"), b, info);
        if (uw > 0 && ui.Button(MakeId("mo-undo"), { b.r() - 44 - uw, b.y + 4, uw, 32 }, ul, BtnStyle::Secondary, live && !toggling_, kUndoGlyph)) PutBack(undo_);
        if (ui.IconButton(MakeId("mo-info-x"), { b.r() - 36, b.y + 6, 28, 28 }, Glyph::Close, ui.pal.textDim, live, T(L"Cerrar aviso"))) info_ = nullptr;
        ui.g.SetOpacity(o);
        return true;
    }

    std::wstring Details(const Entry& e) const {
        std::wstring d = Lang::Fmt(T(L"Origen: {0}."), { T(SourceText(e.src)) });
        if (!e.publisher.empty()) d += L" " + Lang::Fmt(T(L"Fabricante {0}."), { e.publisher });
        d += std::wstring(L" ") + T(e.signedOk ? L"Firmado digitalmente." : L"Sin firma digital.");
        d += L" " + Lang::Fmt(T(L"Impacto en el arranque: {0}."), { T(ImpactText(e.impact)) });
        d += L" " + Lang::Fmt(T(L"Comando: {0}"), { e.command });
        if (e.suspicious) d += L" " + Lang::Fmt(T(L"Para revisar: {0}"), { T(e.suspicious) });
        return d;
    }

    void DrawRow(Ui& ui, size_t idx, const RectF& r, bool live) {
        Entry& e = items_[idx];
        Id id = MakeId(e.Key(), 0x1A17);
        bool hov = live && ui.Hover(r);
        bool busyRow = toggling_ && busyKey_ == e.Key();
        float h = ui.Anim(id, hov ? 1.f : 0.f, 14.f);
        ui.Card(r, 12, h * 0.8f);
        float off = ui.Anim(id + 3, e.enabled ? 0.f : 1.f, 10.f);
        if (Startup::Blocks(e)) ui.g.FillRound(r, 12, WithAlpha(ui.pal.warn, 0.05f));
        std::wstring name = Display(e);
        ui.AccText(id + 1, { r.x, r.y, r.w * 0.4f, r.h }, name);
        ui.AccHelp(Details(e));

        // Actions: Ubicación, Desinstalar, then the on/off switch (it always shows the real state).
        float wLoc = ui.g.MeasureText(T(L"Ubicación"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
        float wUn = ui.g.MeasureText(T(L"Desinstalar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
        const float swW = 46, swH = 26;
        bool labels = r.w - (wLoc + 8 + wUn + swW + 16) - 14 >= 500;
        float actW = (labels ? wLoc + 8 + wUn : 34.f + 8 + 34.f) + 16 + swW;
        float ax0 = r.r() - 14 - actW, by = r.y + r.h / 2 - (labels ? 16.f : 17.f);
        bool canTog = !e.readOnly && live && !toggling_;
        std::wstring locName = Lang::Fmt(T(L"Abrir la ubicación de {0}"), { name });
        bool cLoc;
        if (labels) {
            cLoc = ui.Button(id + 10, { ax0, by, wLoc, 32 }, T(L"Ubicación"), BtnStyle::Secondary, e.exists && live, Glyph::OpenFolder);
            ui.acc.back().name = locName;
        } else cLoc = ui.IconButton(id + 10, { ax0, by, 34, 34 }, Glyph::OpenFolder, ui.pal.textDim, e.exists && live, locName);
        int app = idx < appOf_.size() ? appOf_[idx] : -1;
        bool canUn = app >= 0 && live && !toggling_ && !uninstalling_ && !Updater::UninstallRunning();
        float ux = ax0 + (labels ? wLoc : 34.f) + 8;
        std::wstring unName = Lang::Fmt(T(L"Desinstalar {0}"), { app >= 0 ? apps_[app].name : name });
        bool cUn;
        if (labels) {
            cUn = ui.Button(id + 11, { ux, by, wUn, 32 }, T(L"Desinstalar"), Startup::Blocks(e) ? BtnStyle::Danger : BtnStyle::Secondary, canUn, Glyph::Delete);
            ui.acc.back().name = unName;
        } else cUn = ui.IconButton(id + 11, { ux, by, 34, 34 }, Glyph::Delete, Startup::Blocks(e) ? ui.pal.err : ui.pal.textDim, canUn, unName);
        ui.AccHelp(app >= 0 ? Lang::Fmt(T(apps_[app].store ? L"Abrir Configuración para desinstalar {0}" : L"Abre el desinstalador de {0}, con su propio asistente."), { apps_[app].name })
                            : std::wstring(T(L"No hay una aplicación instalada con desinstalador para este programa.")));
        if (app < 0 && ui.Hover({ ux, by, labels ? wUn : 34.f, 34 })) ui.ShowTip(id + 12, { ux, by, labels ? wUn : 34.f, 34 }, T(L"No hay una aplicación instalada con desinstalador para este programa."));
        if (cUn) { unAsk_ = (int)idx; ui.AnimSet(MakeId("mo-un-in"), 0.f); ui.SetFocus(MakeId("mo-un-no"), true); }
        bool cTog = ui.Switch(id + 13, { r.r() - 14 - swW, r.y + (r.h - swH) / 2, swW, swH }, e.enabled, canTog,
                              Lang::Fmt(T(L"Iniciar {0} con Windows"), { name }));
        ui.AccHelp(T(e.enabled ? L"Activado: se abre al iniciar sesión." : L"Desactivado: no se abre al iniciar sesión."));
        if (e.readOnly) ui.AccHelp(T(L"Las entradas de una sola vez se ejecutan en el próximo inicio y se borran solas: no se pueden desactivar."));
        if (cLoc) Reveal(e.target);
        if (cTog) {
            if (e.enabled) { confirm_ = (int)idx; ui.AnimSet(MakeId("mo-cf-in"), 0.f); ui.SetFocus(MakeId("mo-cf-no"), true); }
            else Toggle(idx, true);   // turning back on restores Windows' default: no confirmation needed
        }

        // Icon, name, publisher and source.
        float cx = r.x + 30, cy = r.y + r.h / 2;
        D2D1_COLOR_F tint = LerpColor(ui.pal.accent, ui.pal.textFaint, off);
        ui.g.FillEllipse(cx, cy, 17, 17, WithAlpha(tint, 0.16f));
        ui.g.Icon(e.src == Startup::Source::Task ? Glyph::Refresh : Glyph::Power, { cx - 17, cy - 17, 34, 34 }, 13.f, tint);
        float tagW = 112, impW = 92;
        float xTag = ax0 - 10 - tagW, xImp = xTag - 10 - impW;
        float tx = r.x + 58, nameW = std::max(60.f, xImp - 10 - tx);
        ui.g.Text(name, { tx, r.y + 13, nameW, 20 }, 14.f, LerpColor(ui.pal.text, ui.pal.textDim, off * 0.6f), DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring line2 = (e.publisher.empty() ? std::wstring(T(L"Fabricante desconocido")) : e.publisher) + L"  \x00B7  " + T(SourceText(e.src));
        if (Startup::Blocks(e)) line2 = T(e.suspicious);
        ui.g.Text(line2, { tx, r.y + 35, nameW, 18 }, 12.f, Startup::Blocks(e) ? ui.pal.warn : ui.pal.textFaint);
        // Impact (Windows' own boot measurements when it has any).
        D2D1_COLOR_F ic = e.impact == Startup::Impact::High ? ui.pal.err : e.impact == Startup::Impact::Medium ? ui.pal.warn : ui.pal.textDim;
        ui.g.Text(T(ImpactText(e.impact)), { xImp, r.y + 13, impW, 20 }, 12.5f, ic, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(T(L"Impacto"), { xImp, r.y + 35, impW, 18 }, 11.f, ui.pal.textFaint);
        if (hov && e.delayMs && ui.Hover({ xImp, r.y, impW, r.h })) {   // drawn after the list, outside its clip
            tipId_ = id + 6; tipAnchor_ = { xImp - 6, r.y + 8, std::min(impW, ui.g.MeasureText(T(L"Impacto"), 11.f) + 30), r.h - 16 }; tipShow_ = true;
            tipText_ = Lang::Fmt(T(L"Windows midió un retraso de hasta {0} ms en el arranque por este programa."), { std::to_wstring(e.delayMs) });
        }

        std::wstring tag; D2D1_COLOR_F tc = ui.pal.textFaint;
        if (busyRow) { tag = T(L"Aplicando"); tc = ui.pal.accent2; }
        else if (e.suspicious) { tag = T(e.reviewed ? L"Revisado" : e.why == Startup::Why::Missing ? L"Solucionar" : L"Revisar"); tc = e.reviewed ? ui.pal.textDim : ui.pal.warn; }
        else if (e.enabled) { tag = T(L"Activado"); tc = ui.pal.ok; }
        else { tag = T(L"Desactivado"); tc = ui.pal.textFaint; }
        const bool opens = e.suspicious && !busyRow;   // the tag is the way to the explanation and its options
        float tw = ui.g.MeasureText(tag, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), pw = std::min(tagW, tw + (opens ? 36.f : 22.f)), ph = opens ? 28.f : 22.f;
        RectF pr{ xTag + tagW - pw, r.y + (r.h - ph) / 2, pw, ph };
        if (opens) {
            const Id fid = id + 20;
            bool over = live && ui.Hover(pr);
            if (over) ui.wantHand = true;
            ui.AccAdd(fid, AccRole::Button, Lang::Fmt(T(L"Opciones para {0}"), { name }), pr, live && !toggling_);
            ui.AccHelp(T(e.suspicious));
            bool focused = ui.Focusable(fid, pr);
            float lit = ui.Lit(fid, over || focused);
            ui.g.FillRound(pr, ph / 2, WithAlpha(tc, 0.15f + 0.08f * lit));
            ui.Glow(fid, pr, ph / 2, std::max(lit, 0.3f), &tc);
            ui.g.Text(tag, { pr.x + 12, pr.y, pr.w - 30, ph }, 11.5f, tc, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.Icon(Glyph::Forward, { pr.r() - 21, pr.y, 12, ph }, 8.f, tc);
            if (focused) ui.FocusRing(pr, ph / 2);
            if (over) ui.ShowTip(id + 7, pr, T(e.suspicious));
            if (live && !toggling_ && ((over && ui.released) || ui.FocusActivated(fid))) {
                fix_ = (int)idx; fixScroll_ = 0; ui.KeepAnimating();
                ui.AnimSet(MakeId("mo-fx-in"), 0.f); ui.SetFocus(MakeId("mo-fx-no"), true);
            }
        } else ui.Pill(pr, tag, tc);
        if (hov && ui.Hover({ tx, r.y, nameW, r.h })) ui.ShowTip(id + 8, { tx, r.y + 10, nameW, 46 }, e.command);
    }

    void DrawConfirm(Ui& ui, const RectF& area) {
        if (confirm_ >= (int)items_.size() || items_[confirm_].readOnly || !items_[confirm_].enabled) { confirm_ = -1; return; }
        const Entry& e = items_[confirm_];
        float t = ui.Anim(MakeId("mo-cf-in"), 1.f, 12.f);
        ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        float cw = std::min(500.f, area.w - 48), chh = e.microsoftOrDriver ? 262.f : 220.f;
        RectF c{ area.x + (area.w - cw) / 2, area.y + (area.h - chh) / 2 + 12 * (1 - t), cw, chh };
        ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 24.f);
        D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
        ui.g.FillRound(c, 16, solid);
        ui.g.FillRound(c, 16, ui.pal.surfaceHi);
        ui.g.StrokeRound(c, 16, ui.pal.stroke);
        ui.g.FillEllipse(c.x + 44, c.y + 46, 20, 20, WithAlpha(ui.pal.warn, 0.14f));
        ui.g.Icon(Glyph::Power, { c.x + 24, c.y + 26, 40, 40 }, 17.f, ui.pal.warn);
        std::wstring title = Lang::Fmt(T(L"¿Desactivar {0} al iniciar Windows?"), { Display(e) });
        std::wstring sub = (e.publisher.empty() ? std::wstring(T(L"Fabricante desconocido")) : e.publisher) + L"  \x00B7  " + T(SourceText(e.src));
        ui.g.Text(title, { c.x + 78, c.y + 22, c.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(sub, { c.x + 78, c.y + 48, c.w - 100, 18 }, 12.5f, ui.pal.textFaint);
        std::wstring body = T(L"El programa dejará de abrirse al iniciar sesión. No se borra nada: puedes volver a activarlo aquí o en el Administrador de tareas.");
        if (e.microsoftOrDriver) body += std::wstring(L"\n\n") + T(L"Atención: es de Microsoft o de un fabricante de controladores o seguridad. Desactivarlo puede afectar al sonido, el panel táctil, la protección u otras funciones.");
        ui.g.Text(body, { c.x + 24, c.y + 84, c.w - 48, chh - 84 - 70 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("mo-cf-t"), c, title);
        ui.AccHelp(sub + L". " + body);
        float bw = std::max(ui.g.MeasureText(T(L"Cancelar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(T(L"Desactivar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
        RectF yes{ c.r() - 24 - bw, c.b() - 60, bw, 38 }, no{ yes.x - 10 - bw, yes.y, bw, 38 };
        if (ui.Button(MakeId("mo-cf-no"), no, T(L"Cancelar"), BtnStyle::Secondary, true, 0)) confirm_ = -1;
        else if (ui.Button(MakeId("mo-cf-yes"), yes, T(L"Desactivar"), BtnStyle::Danger, true, Glyph::Power)) { size_t i = (size_t)confirm_; confirm_ = -1; Toggle(i, false); }
        ui.g.SetOpacity(o);
    }

    // Scrim and card of a dialog, with its icon and titles. Everything drawn until the caller restores
    // the opacity `o` fades in with it.
    RectF Dialog(Ui& ui, const RectF& area, Id in, float w, float h, wchar_t icon, D2D1_COLOR_F c, const std::wstring& title, const std::wstring& sub, float& o) {
        float t = ui.Anim(in, 1.f, 12.f);
        ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
        o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        RectF r{ area.x + (area.w - w) / 2, area.y + (area.h - h) / 2 + 12 * (1 - t), w, h };
        ui.g.SoftShadow(r, 16, Rgba(0x000000, 0.35f), 24.f);
        D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
        ui.g.FillRound(r, 16, solid);
        ui.g.FillRound(r, 16, ui.pal.surfaceHi);
        ui.g.StrokeRound(r, 16, ui.pal.stroke);
        ui.g.FillEllipse(r.x + 44, r.y + 46, 20, 20, WithAlpha(c, 0.14f));
        ui.g.Icon(icon, { r.x + 24, r.y + 26, 40, 40 }, 16.f, c);
        ui.g.Text(title, { r.x + 78, r.y + 22, r.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(sub, { r.x + 78, r.y + 48, r.w - 100, 18 }, 12.5f, ui.pal.textFaint);
        return r;
    }
    static float Wheel(Ui& ui, Id id, const RectF& list, float& target, float maxScroll) {
        if (ui.Hover(list)) target -= ui.wheel * 90.f;
        target = std::clamp(target, 0.f, maxScroll);
        return ui.Anim(id, target, 16.f);
    }

    static const wchar_t* WhyHelp(const Entry& e) {
        switch (e.why) {
        case Startup::Why::Missing: return e.removable ? T(L"Windows intenta abrirlo en cada inicio y no lo encuentra. Puedes eliminar la entrada: solo se borra este registro del inicio, y Leaf Core guarda antes una copia para restaurarlo.")
                                                       : T(L"Windows no lo encuentra. Leaf Core no elimina esta entrada porque es de Windows o porque no podría restaurarla completa. Puedes desactivarla.");
        case Startup::Why::Unknown: return T(L"Está en una unidad de red, extraíble o desconectada, Windows impide leerlo o el comando no deja claro qué archivo abre. Puede que funcione bien, así que Leaf Core no ofrece eliminarlo.");
        case Startup::Why::Temp: return T(L"Los programas instalados no suelen iniciarse desde ahí. No significa que sea dañino: abre su ubicación y, si no lo reconoces, desactívalo.");
        case Startup::Why::Unsigned: return T(L"Muchos programas legítimos no están firmados. Si lo reconoces, márcalo como revisado. Si no, abre su ubicación y desactívalo.");
        case Startup::Why::Duplicate: return T(L"Con una entrada basta: desactiva la que sobre. Si las dos hacen falta, márcala como revisada.");
        default: return L"";
        }
    }

    // What the warning of an entry means, where the entry lives and what can be done about it.
    void DrawFix(Ui& ui, const RectF& area) {
        if (fix_ >= (int)items_.size() || !items_[fix_].suspicious) { fix_ = -1; return; }
        Entry& e = items_[fix_];
        const bool elevate = e.needsAdmin && !Host::IsAdmin(), remove = e.removable;
        const float cw = std::min(660.f, area.w - 32), w = cw - 48;
        struct Line { std::wstring label, text; D2D1_COLOR_F c; bool mono; float h; };
        std::vector<Line> ls;
        auto add = [&](std::wstring label, std::wstring text, D2D1_COLOR_F c, bool mono) {
            float h = 0; ui.g.SetMono(mono); ui.g.MeasureText(text, mono ? 11.5f : 13.f, DWRITE_FONT_WEIGHT_NORMAL, w, &h); ui.g.SetMono(false);
            ls.push_back({ label, text, c, mono, std::ceil(h) + 2 });
        };
        add(L"", T(e.suspicious), ui.pal.warn, false);
        add(L"", WhyHelp(e), ui.pal.textDim, false);
        if (e.why == Startup::Why::Duplicate) {
            std::wstring names;
            for (auto& x : items_) if (&x != &e && x.enabled && Lower(x.target) == Lower(e.target)) names += (names.empty() ? L"" : L", ") + Display(x) + L" (" + T(SourceText(x.src)) + L")";
            add(T(L"También lo inicia"), names, ui.pal.textDim, false);
        }
        add(T(L"Comando"), e.command, ui.pal.textDim, true);
        add(T(L"Dónde está la entrada"), Startup::Where(e), ui.pal.textDim, true);
        if (e.security) add(L"", T(L"Atención: parece de un programa de seguridad. Comprueba que ya no lo usas antes de cambiar nada."), ui.pal.warn, false);
        if (elevate) add(L"", T(L"Esta entrada es de todo el equipo: para cambiarla, Leaf Core tiene que abrirse como administrador."), ui.pal.warn, false);
        float body = 0; for (auto& l : ls) body += (l.label.empty() ? 0.f : 18.f) + l.h + 10;

        enum { Close, Elevate, Remove, Open, Review, Disable };
        struct Act { int what; std::wstring label; BtnStyle st; wchar_t icon; const char* id; float w; };
        std::vector<Act> acts{ { Close, T(remove ? L"Cancelar" : L"Cerrar"), BtnStyle::Secondary, 0, "mo-fx-no", 0 } };
        if (e.exists) acts.push_back({ Open, T(L"Abrir ubicación"), BtnStyle::Secondary, Glyph::OpenFolder, "mo-fx-open", 0 });
        if (!remove) acts.push_back({ Review, T(e.reviewed ? L"Quitar la marca" : L"Marcar como revisado"), BtnStyle::Secondary, Glyph::Check, "mo-fx-mark", 0 });
        if (elevate) acts.push_back({ Elevate, T(L"Reiniciar como administrador"), BtnStyle::Primary, Glyph::Shield, "mo-fx-elev", 0 });
        else if (remove) acts.push_back({ Remove, T(L"Eliminar entrada"), BtnStyle::Danger, Glyph::Delete, "mo-fx-del", 0 });
        else if (e.enabled && !e.readOnly) acts.push_back({ Disable, T(L"Desactivar"), BtnStyle::Danger, Glyph::Power, "mo-fx-off", 0 });
        float all = -10; for (auto& a : acts) { a.w = ui.g.MeasureText(a.label, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + (a.icon ? 50 : 44); all += a.w + 10; }
        const size_t firstRow = all <= w ? 0 : acts.size() / 2;   // too wide: two rows
        const float foot = firstRow ? 106.f : 62.f;
        const float ch = std::min(84 + body + foot + 8, area.h - 16);
        float o;
        std::wstring title = Display(e), sub = (e.publisher.empty() ? std::wstring(T(L"Fabricante desconocido")) : e.publisher) + L"  \x00B7  " + T(SourceText(e.src));
        RectF c = Dialog(ui, area, MakeId("mo-fx-in"), cw, ch, remove ? Glyph::Delete : Glyph::Warning, ui.pal.warn, title, sub, o);
        RectF list{ c.x + 24, c.y + 84, w, ch - 84 - foot };
        const float maxScroll = std::max(0.f, body - list.h), sy = Wheel(ui, MakeId("mo-fx-scroll"), list, fixScroll_, maxScroll);
        std::wstring said = sub;
        ui.BeginList(list, sy, maxScroll, 0);
        float y = list.y - sy;
        for (size_t i = 0; i < ls.size(); ++i) {
            auto& l = ls[i];
            if (!l.label.empty()) { ui.g.Text(l.label, { list.x, y, w, 16 }, 11.5f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_SEMI_BOLD); y += 18; }
            ui.g.SetMono(l.mono);
            ui.g.Text(l.text, { list.x, y, w + 2, l.h + 2 }, l.mono ? 11.5f : 13.f, l.c, i ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Left, false, true);
            ui.g.SetMono(false);
            y += l.h + 10;
            said += L". " + (l.label.empty() ? L"" : l.label + L": ") + l.text;
        }
        ui.EndList();
        ui.AccText(MakeId("mo-fx-t"), c, title);
        ui.AccHelp(said);
        int hit = -1;
        auto row = [&](size_t from, size_t to, float by) {
            float x = c.r() - 24; for (size_t i = from; i < to; ++i) x -= acts[i].w + (i > from ? 10 : 0);
            for (size_t i = from; i < to; ++i) { if (ui.Button(MakeId(acts[i].id), { x, by, acts[i].w, 38 }, acts[i].label, acts[i].st, !toggling_, acts[i].icon)) hit = acts[i].what; x += acts[i].w + 10; }
        };
        if (firstRow) row(0, firstRow, c.b() - 100);
        row(firstRow, acts.size(), c.b() - 56);
        ui.g.SetOpacity(o);
        const size_t i = (size_t)fix_;
        switch (hit) {
        case Close: fix_ = -1; break;
        case Elevate: Host::RestartAsAdmin(PageMonitor); break;
        case Remove: { std::vector<Entry> one{ e }; fix_ = -1; AskRemove(ui, one); break; }
        case Open: Reveal(e.target); break;
        case Review:
            fix_ = -1;
            if (std::wstring n = Display(e); !Startup::SetReviewed(e, !e.reviewed)) Info(Lazy(L"No se pudo guardar la preferencia."), true);
            else if (e.reviewed) Info([n] { return Lang::Fmt(T(L"{0} queda como revisado. Volverá a avisar si cambia su comando."), { n }); }, false);
            else Info([n] { return Lang::Fmt(T(L"{0} vuelve a estar para revisar."), { n }); }, false);
            Refilter();
            break;
        case Disable: fix_ = -1; Toggle(i, false); break;   // explained here already
        }
    }

    static void Reveal(const std::wstring& file) {
        std::wstring args = L"/select,\"" + file + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    }

    void AskRemove(Ui& ui, const std::vector<Entry>& list) {
        removeAsk_ = list; removeScroll_ = 0;
        ui.AnimSet(MakeId("mo-rm-in"), 0.f); ui.SetFocus(MakeId("mo-rm-no"), true); ui.KeepAnimating();
    }

    void DrawRemoveConfirm(Ui& ui, const RectF& area) {
        const float cw = std::min(580.f, area.w - 32), w = cw - 48, rh = 46;
        const size_t n = removeAsk_.size();
        std::wstring title = n == 1 ? Lang::Fmt(T(L"¿Eliminar {0} del inicio de Windows?"), { Display(removeAsk_[0]) }) : Lang::Fmt(T(L"¿Eliminar {0} entradas del inicio de Windows?"), { std::to_wstring(n) });
        std::wstring sub = T(L"El programa que abren ya no existe."), body = T(L"Se borra solo la entrada del inicio: ningún archivo ni ninguna otra clave. Leaf Core guarda antes una copia, y podrás restaurarla en «Entradas eliminadas».");
        if (n == 1) sub = T(removeAsk_[0].suspicious);
        for (auto& e : removeAsk_) if (e.security) { body += L"\n\n" + (n > 1 ? Display(e) + L". " : std::wstring()) + T(L"Atención: parece de un programa de seguridad. Comprueba que ya no lo usas antes de cambiar nada."); break; }
        float bh = 0; ui.g.MeasureText(body, 13.f, DWRITE_FONT_WEIGHT_NORMAL, w, &bh); bh = std::ceil(bh) + 4;
        const float want = n * rh, ch = std::min({ 84 + bh + 10 + want + 74, 84 + bh + 10 + 5.5f * rh + 74, area.h - 16 });
        float o;
        RectF c = Dialog(ui, area, MakeId("mo-rm-in"), cw, ch, Glyph::Delete, ui.pal.err, title, sub, o);
        ui.g.Text(body, { c.x + 24, c.y + 84, w + 2, bh }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        RectF list{ c.x + 24, c.y + 84 + bh + 10, w, ch - 84 - bh - 10 - 74 };
        const float maxScroll = std::max(0.f, want - list.h), sy = Wheel(ui, MakeId("mo-rm-scroll"), list, removeScroll_, maxScroll);
        std::wstring said = sub + L". " + body;
        ui.BeginList(list, sy, maxScroll, 0);
        for (size_t i = 0; i < n; ++i) {
            const Entry& e = removeAsk_[i]; float y = list.y + i * rh - sy;
            std::wstring where = std::wstring(T(SourceText(e.src))) + L"  \x00B7  " + e.command;
            if (i) ui.g.Line(list.x, y, list.r(), y, WithAlpha(ui.pal.textFaint, 0.16f));
            ui.g.Text(Display(e), { list.x, y + 5, w, 18 }, 13.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.Text(where, { list.x, y + 23, w, 18 }, 12.f, ui.pal.textFaint);
            if (ui.Hover({ list.x, y, w, rh }) && ui.g.MeasureText(where, 12.f) > w) ui.ShowTip(MakeId("mo-rm-tip", i), { list.x, y, w, rh }, e.command);
            said += L". " + Display(e) + L": " + where;
        }
        ui.EndList();
        ui.AccText(MakeId("mo-rm-t"), c, title);
        ui.AccHelp(said);
        std::wstring yesL = T(L"Eliminar");
        float bw = std::max(ui.g.MeasureText(T(L"Cancelar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(yesL, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
        RectF yes{ c.r() - 24 - bw, c.b() - 56, bw, 38 }, no{ yes.x - 10 - bw, yes.y, bw, 38 };
        if (ui.Button(MakeId("mo-rm-no"), no, T(L"Cancelar"), BtnStyle::Secondary, true, 0)) removeAsk_.clear();
        else if (ui.Button(MakeId("mo-rm-yes"), yes, yesL, BtnStyle::Danger, true, Glyph::Delete)) { std::vector<Entry> l = std::move(removeAsk_); removeAsk_.clear(); Remove(std::move(l)); }
        ui.g.SetOpacity(o);
    }

    void DrawSaved(Ui& ui, const RectF& area) {
        const float cw = std::min(620.f, area.w - 32), w = cw - 48, rh = 58;
        const size_t n = saved_.size();
        const float want = std::max<size_t>(1, n) * rh, ch = std::min({ 84 + want + 74, 84 + 5.5f * rh + 74, area.h - 16 });
        std::wstring title = T(L"Entradas eliminadas"), sub = T(L"Copias guardadas por Leaf Core: restaurar una la deja como estaba.");
        float o;
        RectF c = Dialog(ui, area, MakeId("mo-sv-in"), cw, ch, kUndoGlyph, ui.pal.accent, title, sub, o);
        ui.AccText(MakeId("mo-sv-t"), c, title);
        ui.AccHelp(sub);
        RectF list{ c.x + 24, c.y + 84, w, ch - 84 - 74 };
        const float maxScroll = std::max(0.f, want - list.h), sy = Wheel(ui, MakeId("mo-sv-scroll"), list, savedScroll_, maxScroll);
        std::wstring l = T(L"Restaurar entrada"), again;
        const float bw = ui.g.MeasureText(l, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
        ui.BeginList(list, sy, maxScroll, 0);
        if (!n) {
            std::wstring s = T(L"No has eliminado ninguna entrada.");
            ui.g.Text(s, list, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Center);
            ui.AccText(MakeId("mo-sv-none"), list, s);
        }
        const Id focus = ui.Focused();
        for (size_t i = 0; i < n; ++i) {
            const auto& s = saved_[i]; float y = list.y + i * rh - sy;
            const bool can = !s.e.needsAdmin || Host::IsAdmin();
            if (i) ui.g.Line(list.x, y, list.r(), y, WithAlpha(ui.pal.textFaint, 0.16f));
            std::wstring where = s.when + L"  \x00B7  " + T(SourceText(s.e.src)) + L"  \x00B7  " + s.e.command;
            const float tw = w - bw - 16;
            ui.g.Text(Display(s.e), { list.x, y + 10, tw, 20 }, 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.Text(where, { list.x, y + 30, tw, 18 }, 12.f, ui.pal.textFaint);
            ui.AccText(MakeId("mo-sv-row", i), { list.x, y, tw, rh }, Display(s.e));
            ui.AccHelp(where);
            if (ui.Hover({ list.x, y, tw, rh }) && ui.g.MeasureText(where, 12.f) > tw) ui.ShowTip(MakeId("mo-sv-tip", i), { list.x, y, tw, rh }, s.e.command);
            const Id bid = MakeId("mo-sv-go", i); RectF br{ list.r() - bw - 8, y + 12, bw, 34 };
            if (ui.Button(bid, br, l, BtnStyle::Secondary, can && !toggling_, kUndoGlyph)) again = s.file;
            ui.acc.back().name = Lang::Fmt(T(L"Restaurar {0}"), { Display(s.e) });
            if (!can) {
                ui.AccHelp(T(L"Hace falta abrir Leaf Core como administrador."));
                if (ui.Hover(br)) ui.ShowTip(MakeId("mo-sv-adm", i), br, T(L"Hace falta abrir Leaf Core como administrador."));
            }
            if (focus == bid) savedScroll_ = Ui::Reveal(savedScroll_, i * rh, rh, list.h, maxScroll);
        }
        ui.EndList();
        float zw = ui.g.MeasureText(T(L"Cerrar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 52;
        if (ui.Button(MakeId("mo-sv-close"), { c.r() - 24 - zw, c.b() - 56, zw, 38 }, T(L"Cerrar"), BtnStyle::Secondary)) savedOpen_ = false;
        ui.g.SetOpacity(o);
        if (!again.empty()) { savedOpen_ = false; PutBack({ again }); }
    }

    static std::wstring Failed(const std::wstring& n, const Startup::Removal& r) {
        const std::wstring err = std::to_wstring(r.err);
        switch (r.step) {
        case Startup::Removal::NotAllowed: return Lang::Fmt(T(L"No se eliminó {0}: Leaf Core no podría restaurar esta entrada completa."), { n });
        case Startup::Removal::Changed: return Lang::Fmt(T(L"No se eliminó {0}: la entrada ha cambiado desde que se leyó. Pulsa Actualizar lista."), { n });
        case Startup::Removal::Found: return Lang::Fmt(T(L"No se eliminó {0}: ahora el programa existe o no se puede comprobar."), { n });
        case Startup::Removal::Backup: return Lang::Fmt(T(L"No se eliminó {0}: no se pudo guardar la copia (error {1})."), { n, err });
        default: return Lang::Fmt(T(L"No se pudo eliminar {0} (error {1})."), { n, err });
        }
    }

    void Remove(std::vector<Entry> list) {
        if (toggling_ || list.empty()) return;
        toggling_ = true; busyKey_ = list[0].Key(); info_ = nullptr;
        std::thread([this, list = std::move(list)] {
            std::vector<Startup::Removal> rs;
            for (auto& e : list) rs.push_back(Startup::Remove(e));
            Host::Post([this, list, rs] {
                toggling_ = false; busyKey_.clear();
                std::vector<std::wstring> files; std::wstring first; size_t done = 0, bad = rs.size();
                for (size_t i = 0; i < rs.size(); ++i) {
                    if (rs[i].step != Startup::Removal::Done) { if (bad == rs.size()) bad = i; continue; }
                    if (!done++) first = Display(list[i]);
                    if (!rs[i].file.empty()) files.push_back(rs[i].file);
                    for (size_t k = 0; k < items_.size(); ++k) if (items_[k].Key() == list[i].Key()) { items_.erase(items_.begin() + k); if (k < appOf_.size()) appOf_.erase(appOf_.begin() + k); break; }
                }
                Startup::Flag(items_);
                saved_ = Startup::ListSaved();
                Refilter();
                LazyText ok = [first, done] { return done == 1 ? Lang::Fmt(T(L"{0} ya no está en el inicio de Windows."), { first }) : Lang::Fmt(T(L"{0} entradas eliminadas del inicio de Windows."), { std::to_wstring(done) }); };
                if (bad == rs.size()) Info(ok, false);
                else Info([ok, done, n = Display(list[bad]), r = rs[bad]] { return (done ? Show(ok) + L" " : std::wstring()) + Failed(n, r); }, true);
                undo_ = files;
            });
        }).detach();
    }

    void PutBack(std::vector<std::wstring> files) {
        if (toggling_ || files.empty()) return;
        toggling_ = true; info_ = nullptr; undo_.clear();
        std::thread([this, files] {
            std::vector<Startup::Saved> all = Startup::ListSaved();
            size_t done = 0; DWORD err = 0; std::wstring bad, last;
            for (auto& f : files) {
                std::wstring n; for (auto& s : all) if (s.file == f) n = Display(s.e);
                if (DWORD r = Startup::Restore(f)) { if (!err) { err = r; bad = n; } } else { ++done; last = n; }
            }
            Host::Post([this, done, err, bad, last] {
                toggling_ = false;
                LazyText m = [done, err, bad, last] {
                    std::wstring s = done == 1 ? Lang::Fmt(T(L"{0} vuelve a estar en el inicio de Windows, como antes."), { last }) : done ? Lang::Fmt(T(L"{0} entradas restauradas."), { std::to_wstring(done) }) : L"";
                    if (!err) return s;
                    return (s.empty() ? s : s + L" ") + (err == ERROR_ALREADY_EXISTS ? Lang::Fmt(T(L"No se restauró {0}: ya hay otra entrada con ese nombre."), { bad })
                                                                                     : Lang::Fmt(T(L"No se pudo restaurar {0} (error {1})."), { bad, std::to_wstring(err) }));
                };
                Load();
                Info(m, err != 0);
            });
        }).detach();
    }

    void AskEnd(Ui& ui, const SysMon::Proc& p) {
        endAsk_ = { p.pid, p.created, p.mem, p.name, ImagePath(p.pid) };
        ui.AnimSet(MakeId("mo-end-in"), 0.f); ui.SetFocus(MakeId("mo-end-no"), true);
    }

    static std::wstring ImagePath(DWORD pid) {
        std::wstring r;
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t b[MAX_PATH * 2]; DWORD n = ARRAYSIZE(b);
            if (QueryFullProcessImageNameW(h, 0, b, &n)) r.assign(b, n);
            CloseHandle(h);
        }
        return r;
    }

    void DrawEndConfirm(Ui& ui, const RectF& area) {
        const EndAsk& e = endAsk_;
        float t = ui.Anim(MakeId("mo-end-in"), 1.f, 12.f);
        ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        float cw = std::min(520.f, area.w - 48), chh = 250;
        RectF c{ area.x + (area.w - cw) / 2, area.y + (area.h - chh) / 2 + 12 * (1 - t), cw, chh };
        ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 24.f);
        D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
        ui.g.FillRound(c, 16, solid);
        ui.g.FillRound(c, 16, ui.pal.surfaceHi);
        ui.g.StrokeRound(c, 16, ui.pal.stroke);
        ui.g.FillEllipse(c.x + 44, c.y + 46, 20, 20, WithAlpha(ui.pal.err, 0.14f));
        ui.g.Icon(Glyph::Close, { c.x + 24, c.y + 26, 40, 40 }, 15.f, ui.pal.err);
        std::wstring title = Lang::Fmt(T(L"¿Finalizar {0}?"), { e.name });
        std::wstring sub = Lang::Fmt(T(L"PID {0}  \x00B7  {1} de memoria"), { std::to_wstring(e.pid), FormatBytes(e.mem) });
        std::wstring path = e.path.empty() ? std::wstring(T(L"Ubicación no disponible")) : e.path;
        ui.g.Text(title, { c.x + 78, c.y + 22, c.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(sub, { c.x + 78, c.y + 48, c.w - 100, 18 }, 12.5f, ui.pal.textFaint);
        ui.g.SetMono(true);
        ui.g.Text(path, { c.x + 24, c.y + 84, c.w - 48, 34 }, 11.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.g.SetMono(false);
        std::wstring body = T(L"El programa se cerrará de inmediato, sin guardar: se perderá el trabajo no guardado en él.");
        ui.g.Text(body, { c.x + 24, c.y + 124, c.w - 48, 50 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("mo-end-t"), c, title);
        ui.AccHelp(sub + L". " + path + L". " + body);
        float bw = std::max(ui.g.MeasureText(T(L"Cancelar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(T(L"Finalizar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
        RectF yes{ c.r() - 24 - bw, c.b() - 60, bw, 38 }, no{ yes.x - 10 - bw, yes.y, bw, 38 };
        if (ui.Button(MakeId("mo-end-no"), no, T(L"Cancelar"), BtnStyle::Secondary, true, 0)) endAsk_ = {};
        else if (ui.Button(MakeId("mo-end-yes"), yes, T(L"Finalizar"), BtnStyle::Danger, true, Glyph::Close)) { EndAsk x = endAsk_; endAsk_ = {}; End(x); }
        ui.g.SetOpacity(o);
    }

    // Runs EndProcess; if Windows denies it and Leaf Core is not elevated, asks for elevation for
    // this one operation (a hidden copy of Leaf Core that only ends that process and exits).
    void End(EndAsk x) {
        if (ending_) return;
        ending_ = true; info_ = nullptr;
        std::thread([this, x] {
            DWORD r = SysMon::EndProcess(x.pid, x.created);
            bool elevated = false;
            if (r == ERROR_ACCESS_DENIED && !Host::IsAdmin()) {
                wchar_t self[MAX_PATH * 2]; DWORD n = GetModuleFileNameW(nullptr, self, ARRAYSIZE(self));
                std::wstring args = L"--end-process=" + std::to_wstring(x.pid) + L":" + std::to_wstring(x.created);
                SHELLEXECUTEINFOW sei{ sizeof(sei) };
                sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
                sei.lpVerb = L"runas"; sei.lpFile = self; sei.lpParameters = args.c_str(); sei.nShow = SW_HIDE;
                if (n && n < ARRAYSIZE(self) && ShellExecuteExW(&sei) && sei.hProcess) {
                    elevated = true;
                    DWORD code = ERROR_TIMEOUT;
                    if (WaitForSingleObject(sei.hProcess, 15000) == WAIT_OBJECT_0) GetExitCodeProcess(sei.hProcess, &code);
                    CloseHandle(sei.hProcess);
                    r = code;
                } else if (GetLastError() == ERROR_CANCELLED) r = ERROR_CANCELLED;
            }
            Host::Post([this, x, r, elevated] {
                ending_ = false;
                std::wstring n = x.name;
                if (r == 0) {
                    std::erase_if(cur_.procs, [&](const SysMon::Proc& p) { return p.pid == x.pid; });
                    Info([n] { return Lang::Fmt(T(L"{0} se ha finalizado."), { n }); }, false);
                } else if (r == ERROR_NOT_FOUND) Info([n] { return Lang::Fmt(T(L"{0} ya se había cerrado."), { n }); }, false);
                else if (r == ERROR_CANCELLED) Info([n] { return Lang::Fmt(T(L"No se finalizó {0}: no se concedieron permisos de administrador."), { n }); }, true);
                else if (r == ERROR_PROCESS_IS_PROTECTED) Info([n] { return Lang::Fmt(T(L"Windows protege {0}: no se puede finalizar."), { n }); }, true);
                else if (r == ERROR_ACCESS_DENIED) Info([n, elevated] { return Lang::Fmt(T(elevated ? L"Windows denegó el acceso a {0}, incluso como administrador." : L"Windows denegó el acceso a {0}."), { n }); }, true);
                else Info([n, r] { return Lang::Fmt(T(L"No se pudo finalizar {0} (error {1})."), { n, std::to_wstring(r) }); }, true);
            });
        }).detach();
    }

    void DrawUninstallConfirm(Ui& ui, const RectF& area) {
        int app = unAsk_ < (int)appOf_.size() ? appOf_[unAsk_] : -1;
        if (app < 0) { unAsk_ = -1; return; }
        const Updater::InstalledApp& a = apps_[app];
        float t = ui.Anim(MakeId("mo-un-in"), 1.f, 12.f);
        ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        float cw = std::min(500.f, area.w - 48), chh = 250;
        RectF c{ area.x + (area.w - cw) / 2, area.y + (area.h - chh) / 2 + 12 * (1 - t), cw, chh };
        ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 24.f);
        D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
        ui.g.FillRound(c, 16, solid);
        ui.g.FillRound(c, 16, ui.pal.surfaceHi);
        ui.g.StrokeRound(c, 16, ui.pal.stroke);
        ui.g.FillEllipse(c.x + 44, c.y + 46, 20, 20, WithAlpha(ui.pal.err, 0.14f));
        ui.g.Icon(Glyph::Delete, { c.x + 24, c.y + 26, 40, 40 }, 17.f, ui.pal.err);
        std::wstring title = Lang::Fmt(T(L"¿Desinstalar {0}?"), { a.name });
        std::wstring sub = a.publisher.empty() ? a.version : a.version.empty() ? a.publisher : a.publisher + L"  \x00B7  " + a.version;
        ui.g.Text(title, { c.x + 78, c.y + 22, c.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(sub, { c.x + 78, c.y + 48, c.w - 100, 18 }, 12.5f, ui.pal.textFaint);
        std::wstring body = Lang::Fmt(T(L"Se inicia con Windows como «{0}»."), { Display(items_[unAsk_]) }) + L" " +
            T(a.store ? L"Es una aplicación de Microsoft Store. Se abrirá Configuración de Windows > Aplicaciones: búscala allí y pulsa Desinstalar. Leaf Core no la elimina por su cuenta."
                      : L"Se abrirá el desinstalador de la aplicación con su propio asistente. Sigue sus pasos para terminar. Leaf Core no borra archivos ni claves del Registro por su cuenta.");
        ui.g.Text(body, { c.x + 24, c.y + 84, c.w - 48, 90 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("mo-un-t"), c, title);
        ui.AccHelp(sub + L". " + body);
        const wchar_t* yesL = T(a.store ? L"Abrir Configuración" : L"Desinstalar");
        float bw = std::max(ui.g.MeasureText(T(L"Cancelar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(yesL, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
        RectF yes{ c.r() - 24 - bw, c.b() - 60, bw, 38 }, no{ yes.x - 10 - bw, yes.y, bw, 38 };
        if (ui.Button(MakeId("mo-un-no"), no, T(L"Cancelar"), BtnStyle::Secondary, true, 0)) unAsk_ = -1;
        else if (ui.Button(MakeId("mo-un-yes"), yes, yesL, a.store ? BtnStyle::Primary : BtnStyle::Danger, true, a.store ? Glyph::Gear : Glyph::Delete)) { Updater::InstalledApp x = a; unAsk_ = -1; Uninstall(x); }
        ui.g.SetOpacity(o);
    }

    // Same flow as Aplicaciones: the app's own uninstaller, visible, then the list is read again.
    void Uninstall(Updater::InstalledApp app) {
        if (app.store) {
            if (!Apps::OpenWindowsAppsSettings()) Info(Lazy(L"No se pudo abrir Configuración de Windows."), true);
            else Info([n = app.name] { return Lang::Fmt(T(L"Configuración abierta: busca {0} y pulsa Desinstalar. Después pulsa Actualizar lista."), { n }); }, false);
            return;
        }
        if (uninstalling_ || Updater::UninstallRunning()) { Info(Lazy(L"Ya hay un desinstalador abierto. Termina ese primero."), true); return; }
        uninstalling_ = true; info_ = nullptr;
        Host::Announce(Lang::Fmt(T(L"Abriendo el desinstalador de {0}"), { app.name }));
        std::thread([this, app] {
            Updater::UninstallResult r = Updater::Uninstall(app);
            Host::Post([this, r, app] {
                uninstalling_ = false;
                std::wstring n = app.name;
                if (r.removed) Info([n] { return Lang::Fmt(T(L"{0} se ha desinstalado."), { n }); }, false);
                else if (!r.started && r.startError == ERROR_BUSY) Info(Lazy(L"Ya hay un desinstalador abierto. Termina ese primero."), true);
                else if (!r.started) Info([n, e = r.startError] { return Lang::Fmt(T(L"No se pudo abrir el desinstalador de {0} (error {1})."), { n, std::to_wstring(e) }); }, true);
                else if (r.exitCode == 1602 || r.exitCode == ERROR_CANCELLED) Info([n] { return Lang::Fmt(T(L"Desinstalación de {0} cancelada: la aplicación sigue instalada."), { n }); }, true);
                else if (r.exitCode) Info([n, c = r.exitCode] { return Lang::Fmt(T(L"El desinstalador de {0} terminó con el código {1}: la aplicación sigue instalada."), { n, std::to_wstring(c) }); }, true);
                else Info([n] { return Lang::Fmt(T(L"{0} sigue instalada. Si el desinstalador sigue abierto, termina sus pasos y pulsa Actualizar lista."), { n }); }, true);
                LazyText keep = info_; bool warn = infoWarn_;
                Load();
                info_ = keep; infoWarn_ = warn;
            });
        }).detach();
    }

    void Toggle(size_t i, bool enable) {
        if (i >= items_.size() || toggling_ || items_[i].readOnly) return;
        Entry e = items_[i];
        if (e.needsAdmin && !Host::IsAdmin()) {
            Info(Lazy(L"Este cambio necesita permisos de administrador. Reinicia Leaf Core como administrador desde Limpieza o Reparar."), true);
            return;
        }
        toggling_ = true; busyKey_ = e.Key(); info_ = nullptr;
        std::thread([this, e, enable] {
            DWORD err = Startup::SetEnabled(e, enable);
            Host::Post([this, e, enable, err] {
                toggling_ = false; busyKey_.clear();
                std::wstring n = Display(e);
                if (err) { Info([n, err] { return Lang::Fmt(T(L"No se pudo cambiar {0} (error {1}). No se ha modificado nada."), { n, std::to_wstring(err) }); }, true); return; }
                for (auto& x : items_) if (x.Key() == e.Key()) x.enabled = enable;
                Startup::Flag(items_);
                Refilter();
                if (enable) Info([n] { return Lang::Fmt(T(L"{0} se abrirá al iniciar Windows."), { n }); }, false);
                else Info([n] { return Lang::Fmt(T(L"{0} ya no se abrirá al iniciar Windows."), { n }); }, false);
            });
        }).detach();
    }
};

}

std::unique_ptr<Page> MakeMonitorPage() { return std::make_unique<MonitorPage>(); }
