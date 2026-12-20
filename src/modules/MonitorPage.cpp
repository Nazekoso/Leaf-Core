#include "../core/Host.h"
#include "../ui/Ui.h"
#include "StartupEngine.h"
#include "SystemEngine.h"
#include <deque>
#include <shellapi.h>
#include <thread>

// Monitor: two independent views. "Monitor del sistema" samples CPU, memory, GPU, disks and
// processes once per second, only while it is on screen. "Inicio de Windows" lists what starts
// with the session and enables/disables it the way Task Manager does (never deleting anything).
namespace {

using Startup::Entry;

enum class View { System, Startup };
enum class PSort { Name, Cpu, Mem, Io, Gpu };
constexpr size_t kHistory = 60;   // seconds of history in the charts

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
    bool Busy() const override { return toggling_ || ending_; }
    const wchar_t* BusyText() const override { return ending_ ? L"Finalización de un proceso" : L"Cambio en el inicio de Windows"; }
    bool OnEscape() override {
        if (endAsk_.pid) { endAsk_ = {}; return true; }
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
        const bool live = confirm_ < 0 && !endAsk_.pid;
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
            if (ui.IconButton(MakeId("mo-refresh"), { a.r() - 40, a.y + 6, 40, 40 }, Glyph::Refresh, ui.pal.textDim, live && !loading_ && !toggling_, T(L"Actualizar lista")))
                Load();
            DrawStartup(ui, b, live);
        } else DrawSystem(ui, b, live);
        if (confirm_ >= 0) DrawConfirm(ui, area);
        if (endAsk_.pid) DrawEndConfirm(ui, area);
    }

private:
    View view_ = View::System;
    bool shown_ = false;
    // System view: latest sample and history, written on the UI thread only.
    std::shared_ptr<std::atomic<bool>> sampling_;
    SysMon::Sample cur_;
    std::vector<double> prevCores_;
    float ease_ = 1;                  // 0 -> 1 over ~0.4 s after each sample, then the page goes idle
    bool haveSample_ = false;
    int sampleSeq_ = 0, easedSeq_ = 0;
    std::deque<float> hCpu_, hMem_, hGpu_, hDisk_;
    PSort psort_ = PSort::Cpu;
    bool pdesc_ = true;
    float pscroll_ = 0;

    std::vector<Entry> items_;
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
    struct EndAsk { DWORD pid = 0; uint64_t created = 0, mem = 0; std::wstring name, path; } endAsk_;   // process awaiting confirmation
    bool ending_ = false;
    Id tipId_ = 0;                    // Impact bubble of the hovered row, drawn above the list
    RectF tipAnchor_{};
    std::wstring tipText_;
    bool tipShow_ = false;

    void Info(LazyText s, bool warn) { info_ = std::move(s); infoWarn_ = warn; ++infoSeq_; Host::Announce(Show(info_)); }

    std::wstring Subtitle() const {
        if (view_ == View::System) {
            if (!haveSample_) return T(L"Leyendo los datos del sistema...");
            return Lang::Fmt(T(L"{0} procesos  \x00B7  se actualiza cada segundo mientras esta vista está abierta"), { std::to_wstring(cur_.procs.size()) });
        }
        if (loading_ && items_.empty()) return T(L"Leyendo los programas de inicio...");
        int on = 0, sus = 0;
        for (auto& e : items_) { if (e.enabled) ++on; if (e.suspicious) ++sus; }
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
            Host::Post([this, gen, list = std::move(list)]() mutable {
                if (gen != gen_) return;
                items_ = std::move(list);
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
            if (filter_ == SFilter::Suspicious && !e.suspicious) continue;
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
        prevCores_ = cur_.cores;
        cur_ = std::move(s);
        haveSample_ = true;
        ++sampleSeq_;
        auto push = [](std::deque<float>& d, float v) { d.push_back(v); while (d.size() > kHistory) d.pop_front(); };
        double maxDisk = 0; for (auto& d : cur_.disks) maxDisk = std::max(maxDisk, d.active);
        push(hCpu_, (float)cur_.cpu);
        push(hMem_, cur_.memTotal ? (float)(100.0 * cur_.memUsed / cur_.memTotal) : 0.f);
        push(hGpu_, (float)std::max(0.0, cur_.gpu));
        push(hDisk_, (float)maxDisk);
    }

    // Chart of the last minute; the newest value eases in instead of jumping.
    void Spark(Ui& ui, const RectF& r, const std::deque<float>& h, D2D1_COLOR_F c) {
        ui.g.FillRound(r, 8, WithAlpha(ui.pal.textFaint, 0.06f));
        for (int i = 1; i < 4; ++i) ui.g.Line(r.x + 4, r.y + r.h * i / 4, r.r() - 4, r.y + r.h * i / 4, WithAlpha(ui.pal.textFaint, 0.10f));
        if (h.size() < 2) return;
        float step = (r.w - 8) / (kHistory - 1);
        float last = h[h.size() - 2] + (h.back() - h[h.size() - 2]) * ease_;
        auto Y = [&](float v) { return r.b() - 4 - std::clamp(v, 0.f, 100.f) / 100.f * (r.h - 8); };
        float x0 = r.r() - 4 - (h.size() - 1) * step;
        for (size_t i = 1; i < h.size(); ++i) {
            float a = h[i - 1], b = i + 1 == h.size() ? last : h[i];
            float xa = x0 + (i - 1) * step, xb = x0 + i * step;
            for (float x = xa; x < xb; x += 2) {   // soft fill under the line
                float v = a + (b - a) * (x - xa) / (xb - xa);
                ui.g.FillRect({ x, Y(v), std::min(2.f, xb - x), r.b() - 4 - Y(v) }, WithAlpha(c, 0.10f));
            }
            ui.g.Line(xa, Y(a), xb, Y(b), c, 1.8f);
        }
    }

    void Metric(Ui& ui, const RectF& c, const wchar_t* title, const std::wstring& big, const std::wstring& l1, const std::wstring& l2,
                const std::deque<float>& h, D2D1_COLOR_F col, const char* key) {
        ui.Card(c, 14, 0);
        ui.g.Text(T(title), { c.x + 16, c.y + 12, c.w - 32, 20 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(big, { c.x + 16, c.y + 32, c.w - 32, 34 }, 24.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(l1, { c.x + 16, c.y + 66, c.w - 32, 18 }, 12.f, ui.pal.textFaint);
        ui.g.Text(l2, { c.x + 16, c.y + 84, c.w - 32, 18 }, 12.f, ui.pal.textFaint);
        if (c.h >= 160) Spark(ui, { c.x + 12, c.y + 108, c.w - 24, c.h - 120 }, h, col);   // short windows: figures only
        ui.AccText(MakeId(key, 1), c, std::wstring(T(title)) + L": " + big);
        ui.AccHelp(l1 + L". " + l2);
    }

    void DrawSystem(Ui& ui, const RectF& a, bool live) {
        if (!haveSample_) {
            ui.Spinner(a.x + 12, a.y + 80, 8, ui.pal.accent, 2.f);
            ui.g.Text(T(L"Leyendo los datos del sistema..."), { a.x + 30, a.y + 68, 400, 24 }, 13.f, ui.pal.textDim);
            ui.KeepAnimating();
            return;
        }
        const SysMon::Sample& s = cur_;
        // One normalised ease per sample (values in % would take a second to settle and keep
        // the window redrawing all the time).
        if (easedSeq_ != sampleSeq_) { easedSeq_ = sampleSeq_; ui.AnimSet(MakeId("mo-ease"), 0.f); }
        ease_ = ui.Anim(MakeId("mo-ease"), 1.f, 40.f);   // ~150 ms: few frames per sample
        float top = a.y + 66;
        bool wide = a.w >= 900;
        int cols = wide ? 4 : 2;
        float gap = 12, cw = (a.w - gap * (cols - 1)) / cols;
        // Cards give up their charts before the process list disappears.
        int rowsN = 4 / cols;
        float chh = std::clamp((a.b() - top - 190 - gap * rowsN) / rowsN, 112.f, wide ? 196.f : 170.f);
        auto cell = [&](int i) { return RectF{ a.x + (i % cols) * (cw + gap), top + (i / cols) * (chh + gap), cw, chh }; };

        std::wstring na = T(L"No disponible");
        RectF c0 = cell(0);
        Metric(ui, c0, L"CPU", Pct(s.cpu), Lang::Fmt(T(L"{0} procesadores lógicos"), { std::to_wstring(s.cores.size()) }),
               Lang::Fmt(T(L"Temperatura: {0}"), { s.cpuTemp >= 0 ? std::to_wstring((int)std::lround(s.cpuTemp)) + L" \x00B0" L"C" : na }), hCpu_, ui.pal.accent, "mo-cpu");
        ui.AccHelp(T(s.cpuTemp >= 0 ? L"Temperatura del procesador (Tctl/Tdie), leída del sensor con el controlador PawnIO."
                                    : L"Para leer la temperatura de la CPU hace falta el controlador PawnIO, instalado aparte, y permisos de administrador. Compatible con procesadores AMD Ryzen."));
        // Per-core bars along the top right of the CPU card.
        if (!s.cores.empty()) {
            float bw = std::min(6.f, (c0.w * 0.42f) / s.cores.size() - 2), bx = c0.r() - 16 - s.cores.size() * (bw + 2);
            for (size_t i = 0; i < s.cores.size(); ++i) {
                float from = i < prevCores_.size() ? (float)prevCores_[i] : (float)s.cores[i];
                float v = from + ((float)s.cores[i] - from) * ease_;
                RectF br{ bx + i * (bw + 2), c0.y + 16, bw, 40 };
                ui.g.FillRound(br, 2, WithAlpha(ui.pal.textFaint, 0.12f));
                ui.g.FillRound({ br.x, br.b() - br.h * v / 100.f, bw, br.h * v / 100.f }, 2, WithAlpha(ui.pal.accent, 0.75f));
            }
        }
        Metric(ui, cell(1), L"Memoria", Pct(s.memTotal ? 100.0 * s.memUsed / s.memTotal : 0),
               Lang::Fmt(T(L"{0} de {1} en uso"), { FormatBytes(s.memUsed), FormatBytes(s.memTotal) }),
               Lang::Fmt(T(L"Confirmada: {0} de {1}"), { FormatBytes(s.commitUsed), FormatBytes(s.commitLimit) }), hMem_, ui.pal.accent2, "mo-mem");
        std::wstring temp = s.gpuTemp >= 0 ? std::to_wstring(s.gpuTemp) + L" \x00B0" L"C" : na;
        Metric(ui, cell(2), L"GPU", s.gpu >= 0 ? Pct(s.gpu) : na,
               s.gpuMemTotal ? Lang::Fmt(T(L"Memoria de vídeo: {0} de {1}"), { FormatBytes(s.gpuMemUsed), FormatBytes(s.gpuMemTotal) }) : s.gpuName,
               Lang::Fmt(T(L"Temperatura: {0}"), { temp }), hGpu_, ui.pal.accent3, "mo-gpu");
        if (!s.gpuName.empty()) ui.AccHelp(s.gpuName);
        double rd = 0, wr = 0, act = 0; for (auto& d : s.disks) { rd += d.readBps; wr += d.writeBps; act = std::max(act, d.active); }
        Metric(ui, cell(3), L"Disco", Pct(act), Lang::Fmt(T(L"Lectura: {0}"), { Rate(rd) }), Lang::Fmt(T(L"Escritura: {0}"), { Rate(wr) }),
               hDisk_, ui.pal.ok, "mo-disk");
        if (!s.disks.empty()) {
            std::wstring per;
            for (auto& d : s.disks) per += Lang::Fmt(T(L"Disco {0}: {1} activo"), { d.name, Pct(d.active) }) + L". ";
            ui.AccHelp(per);
        }
        float py = top + (cols == 4 ? 1 : 2) * (chh + gap) + 2;
        if (InfoBar(ui, { a.x, py, a.w, 40 }, live)) py += 48;
        DrawProcs(ui, { a.x, py, a.w, a.b() - py }, live);
    }

    void DrawProcs(Ui& ui, const RectF& r, bool live) {
        if (r.h < 80) return;
        const SysMon::Sample& s = cur_;
        std::vector<const SysMon::Proc*> ps;
        for (auto& p : s.procs) ps.push_back(&p);
        auto key = [&](const SysMon::Proc* p) { switch (psort_) { case PSort::Cpu: return p->cpu; case PSort::Mem: return (double)p->mem;
                                                case PSort::Io: return p->ioBps; case PSort::Gpu: return p->gpu; default: return 0.0; } };
        std::stable_sort(ps.begin(), ps.end(), [&](auto* x, auto* y) {
            if (psort_ == PSort::Name) { int c = _wcsicmp(x->name.c_str(), y->name.c_str()); return pdesc_ ? c > 0 : c < 0; }
            double a = key(x), b = key(y);
            if (a != b) return pdesc_ ? a > b : a < b;
            return _wcsicmp(x->name.c_str(), y->name.c_str()) < 0;
        });
        // Header: click to sort, again to reverse.
        const float colW = std::min(120.f, r.w * 0.13f), endW = 40;   // last column: "Finalizar"
        const float rr = r.r() - endW;
        float xs[5] = { r.x + 14, rr - 14 - 4 * colW, rr - 14 - 3 * colW, rr - 14 - 2 * colW, rr - 14 - colW };
        const wchar_t* heads[5] = { L"Proceso", L"CPU", L"Memoria", L"E/S", L"GPU" };
        for (int i = 0; i < 5; ++i) {
            RectF hr{ xs[i], r.y, i == 0 ? xs[1] - xs[0] - 8 : colW - 8, 28 };
            std::wstring label = T(heads[i]);
            if ((int)psort_ == i) label += pdesc_ ? L" \x2193" : L" \x2191";
            Id id = MakeId("mo-ph", i);
            bool hov = ui.Hover(hr);
            if (hov) ui.wantHand = true;
            AccNode& n = ui.AccAdd(id, AccRole::Button, Lang::Fmt(T(L"Ordenar procesos por {0}"), { T(heads[i]) }), hr, true);
            (void)n;
            bool focused = ui.Focusable(id, hr);
            if ((hov && ui.released) || ui.FocusActivated(id)) {
                if ((int)psort_ == i) pdesc_ = !pdesc_; else { psort_ = (PSort)i; pdesc_ = i != 0; }
                pscroll_ = 0; ui.KeepAnimating();
            }
            ui.g.Text(label, hr, 12.f, (int)psort_ == i ? ui.pal.text : ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, i == 0 ? Align::Left : Align::Right);
            if (focused) ui.FocusRing(hr, 6);
        }
        if (s.procs.empty()) return;
        ui.AccHelp(T(L"E/S incluye lecturas y escrituras de disco, red y dispositivos. Memoria es la memoria privada del proceso."));
        RectF list{ r.x, r.y + 32, r.w, r.h - 32 };
        const float rh = 30;
        float maxScroll = std::max(0.f, ps.size() * rh - list.h);
        if (ui.Hover(list)) pscroll_ -= ui.wheel * 90.f;
        pscroll_ = std::clamp(pscroll_, 0.f, maxScroll);
        float scroll = ui.Anim(MakeId("mo-pscroll"), pscroll_, 16.f);
        ui.g.PushClip(list);
        ui.SetHitClip(list);
        tipShow_ = false;
        size_t first = (size_t)std::max(0.f, scroll / rh), last = std::min(ps.size(), first + (size_t)(list.h / rh) + 2);
        for (size_t i = first; i < last; ++i) {
            const SysMon::Proc& p = *ps[i];
            float y = list.y + i * rh - scroll;
            if (i % 2 == 0) ui.g.FillRound({ list.x, y, list.w, rh }, 6, WithAlpha(ui.pal.textFaint, 0.05f));
            ui.g.Text(p.name, { xs[0], y, xs[1] - xs[0] - 8, rh }, 12.5f, ui.pal.text);
            auto hot = [&](double v, double warn) { return v >= warn ? ui.pal.warn : ui.pal.textDim; };
            ui.g.Text(Pct(p.cpu), { xs[1], y, colW - 8, rh }, 12.f, hot(p.cpu, 25), DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.g.Text(FormatBytes(p.mem), { xs[2], y, colW - 8, rh }, 12.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.g.Text(p.ioBps >= 1 ? Rate(p.ioBps) : L"0", { xs[3], y, colW - 8, rh }, 12.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.g.Text(p.gpu >= 0 ? Pct(p.gpu) : L"\x2014", { xs[4], y, colW - 8, rh }, 12.f, hot(p.gpu, 25), DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            // End task: always a manual action with confirmation; refused for Windows' own processes.
            const wchar_t* block = SysMon::EndBlockReason(p);
            RectF eb{ list.r() - endW + 6, y + 2, rh - 4, rh - 4 };
            Id eid = MakeId("mo-end", (uint64_t)p.pid * 1000003u + p.created);
            if (ui.IconButton(eid, eb, Glyph::Close, block ? WithAlpha(ui.pal.textFaint, 0.5f) : ui.pal.textDim, live && !ending_ && !block, Lang::Fmt(T(L"Finalizar {0}"), { p.name })))
                AskEnd(ui, p);
            if (block) ui.AccHelp(T(block));
            if (block && live && ui.Hover(eb)) { tipId_ = MakeId("mo-end-tip", (uint64_t)p.pid * 1000003u + p.created); tipAnchor_ = eb; tipText_ = T(block); tipShow_ = true; }
        }
        // Rows out of view still offer the action to the keyboard and Narrator (nothing drawn).
        for (size_t i = 0; i < ps.size(); ++i) {
            if (i >= first && i < last) continue;
            const SysMon::Proc& p = *ps[i];
            const wchar_t* block = SysMon::EndBlockReason(p);
            Id eid = MakeId("mo-end", (uint64_t)p.pid * 1000003u + p.created);
            bool en = live && !ending_ && !block;
            AccNode& n = ui.AccAdd(eid, AccRole::Button, Lang::Fmt(T(L"Finalizar {0}"), { p.name }), { list.r() - endW + 6, list.y + i * rh - scroll, rh - 4, rh - 4 }, en);
            n.offscreen = true;
            if (block) n.help = T(block);
            ui.Focusable(eid, n.rect);
            if (en && ui.FocusActivated(eid)) AskEnd(ui, p);
        }
        ui.ClearHitClip();
        ui.g.PopClip();
        if (tipId_) ui.SideTip(tipId_, tipAnchor_, tipText_, tipShow_);
        // Narrator: the ten busiest processes of the current order.
        for (size_t i = 0; i < std::min<size_t>(10, ps.size()); ++i) {
            const SysMon::Proc& p = *ps[i];
            ui.AccText(MakeId("mo-proc", i), { list.x, list.y + i * rh - scroll, list.w, rh },
                       Lang::Fmt(T(L"{0}: CPU {1}, memoria {2}"), { p.name, Pct(p.cpu), FormatBytes(p.mem) }));
        }
        if (maxScroll > 0) {
            float th = std::max(30.f, list.h * list.h / (ps.size() * rh));
            ui.g.FillRound({ list.r() + 10, list.y + (list.h - th) * (scroll / maxScroll), 4, th }, 2, WithAlpha(ui.pal.textFaint, 0.35f));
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
        ui.g.PushClip({ list.x - 8, list.y, list.w + 16, list.h });
        ui.SetHitClip(list);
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
        ui.ClearHitClip();
        ui.g.PopClip();
        if (focusRow >= 0) {
            float top = focusRow * (rh + gap);
            if (top < scrollTarget_) scrollTarget_ = top;
            else if (top + rh > scrollTarget_ + list.h) scrollTarget_ = top + rh - list.h;
            scrollTarget_ = std::clamp(scrollTarget_, 0.f, maxScroll);
        }
        if (maxScroll > 0) {
            float th = std::max(30.f, list.h * list.h / content);
            ui.g.FillRound({ list.r() + 10, list.y + (list.h - th) * (scroll / maxScroll), 4, th }, 2, WithAlpha(ui.pal.textFaint, 0.35f));
        }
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
        ui.g.Text(info, { b.x + 42, b.y, b.w - 90, b.h }, 13.f, ui.pal.text);
        ui.AccText(MakeId("mo-info-t"), b, info);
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
        bool hov = ui.Hover(r);
        bool busyRow = toggling_ && busyKey_ == e.Key();
        float h = ui.Anim(id, hov ? 1.f : 0.f, 14.f);
        ui.Card(r, 12, h * 0.8f);
        float off = ui.Anim(id + 3, e.enabled ? 0.f : 1.f, 10.f);
        if (e.suspicious) ui.g.FillRound(r, 12, WithAlpha(ui.pal.warn, 0.05f));
        std::wstring name = Display(e);
        ui.AccText(id + 1, { r.x, r.y, r.w * 0.4f, r.h }, name);
        ui.AccHelp(Details(e));

        // Actions: Ubicación, then the on/off switch (it always shows the real state).
        float wLoc = ui.g.MeasureText(T(L"Ubicación"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
        const float swW = 46, swH = 26;
        bool labels = r.w - (wLoc + swW + 16) - 14 >= 500;
        float actW = (labels ? wLoc : 34.f) + 16 + swW;
        float ax0 = r.r() - 14 - actW, by = r.y + r.h / 2 - (labels ? 16.f : 17.f);
        bool canTog = !e.readOnly && live && !toggling_;
        std::wstring locName = Lang::Fmt(T(L"Abrir la ubicación de {0}"), { name });
        bool cLoc;
        if (labels) {
            cLoc = ui.Button(id + 10, { ax0, by, wLoc, 32 }, T(L"Ubicación"), BtnStyle::Secondary, e.exists && live, Glyph::OpenFolder);
            ui.acc.back().name = locName;
        } else cLoc = ui.IconButton(id + 10, { ax0, by, 34, 34 }, Glyph::OpenFolder, ui.pal.textDim, e.exists && live, locName);
        bool cTog = ui.Switch(id + 13, { r.r() - 14 - swW, r.y + (r.h - swH) / 2, swW, swH }, e.enabled, canTog,
                              Lang::Fmt(T(L"Iniciar {0} con Windows"), { name }));
        ui.AccHelp(T(e.enabled ? L"Activado: se abre al iniciar sesión." : L"Desactivado: no se abre al iniciar sesión."));
        if (e.readOnly) ui.AccHelp(T(L"Las entradas de una sola vez se ejecutan en el próximo inicio y se borran solas: no se pueden desactivar."));
        if (cLoc) {
            std::wstring args = L"/select,\"" + e.target + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        }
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
        ui.g.Text(line2, { tx, r.y + 35, nameW, 18 }, 12.f, ui.pal.textFaint);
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
        else if (e.suspicious) { tag = T(L"Para revisar"); tc = ui.pal.warn; }
        else if (e.enabled) { tag = T(L"Activado"); tc = ui.pal.ok; }
        else { tag = T(L"Desactivado"); tc = ui.pal.textFaint; }
        float pw = std::min(tagW, ui.g.MeasureText(tag, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22);
        RectF pr{ xTag + tagW - pw, r.y + r.h / 2 - 11, pw, 22 };
        ui.Pill(pr, tag, tc);
        if (hov && ui.Hover(pr) && e.suspicious) ui.Tooltip(id + 7, pr, T(e.suspicious), false, true);
        if (hov && ui.Hover({ tx, r.y, nameW, r.h })) ui.Tooltip(id + 8, { tx, r.y + 10, nameW, 46 }, e.command, true, true);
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
                Refilter();
                if (enable) Info([n] { return Lang::Fmt(T(L"{0} se abrirá al iniciar Windows."), { n }); }, false);
                else Info([n] { return Lang::Fmt(T(L"{0} ya no se abrirá al iniciar Windows."), { n }); }, false);
            });
        }).detach();
    }
};

}

std::unique_ptr<Page> MakeMonitorPage() { return std::make_unique<MonitorPage>(); }
