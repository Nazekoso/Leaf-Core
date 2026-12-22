#include "../core/Host.h"
#include "../core/Sys.h"
#include "../ui/Ui.h"
#include "DriveDetail.h"

// Unidades: one card per physical disk. "Analizar" only reads; once it is done each disk gets its own
// "Sanar", which never loses data. A click on the card opens the panel of the disk (DriveDetail).
namespace {

using namespace DriveUi;

class DrivesPage : public Page {
public:
    ~DrivesPage() override { if (alive_) *alive_ = false; }
    bool Busy() const override { return s_.job.running; }
    const wchar_t* BusyText() const override { return L"Analizar o reparar unidades"; }
    bool OnEscape() override {
        if (ask_.open) { ask_.open = false; return true; }
        if (detail_.Open()) { detail_.Close(); return true; }
        return false;
    }
    void OnShow() override { StartRefresh(); }
    void OnHide() override { if (alive_) *alive_ = false; alive_.reset(); }

    void Draw(Ui& ui, const RectF& area) override {
        const bool live = !ask_.open;
        busy_ = s_.job.running;
        if (detail_.Open()) detail_.Draw(ui, area, live);
        else DrawList(ui, area, live);
        ask_.Draw(ui, area);
    }

private:
    Shared s_;
    Confirm ask_;
    Detail detail_{ s_, ask_ };
    bool loaded_ = false, loading_ = false;
    std::atomic<bool> busy_{ false };               // also read by the refresh thread
    std::shared_ptr<std::atomic<bool>> alive_;      // periodic readings while the page is shown
    float scroll_ = 0;
    Id lastFocus_ = 0;

    // ---------- data ----------
    void Refresh() {
        if (loading_ || s_.job.running) return;
        loading_ = true;
        std::thread([this] {
            auto d = Drives::List(); auto g = GuardOf(d);
            Host::Post([this, d = std::move(d), g = std::move(g)]() mutable { loading_ = false; loaded_ = true; if (!s_.job.running) s_.Apply(std::move(d), std::move(g)); });
        }).detach();
    }
    // Activity every second; temperatures and space every 30. The full reading waits while an operation
    // runs: it opens the volumes, and that would keep a tool from locking them.
    void StartRefresh() {
        if (alive_) return;
        alive_ = std::make_shared<std::atomic<bool>>(true);
        std::thread([this, alive = alive_] {
            std::map<int, Activity> last;
            for (int tick = 0; *alive; ++tick) {
                if (tick % 30 == 0 && !busy_) {
                    auto d = Drives::List(); auto g = GuardOf(d);
                    std::map<int, Activity> now;
                    for (auto& x : d) now[x.number] = last[x.number];
                    last = std::move(now);
                    if (!*alive) break;
                    Host::Post([this, alive, d = std::move(d), g = std::move(g)]() mutable { if (*alive && !s_.job.running) { s_.Apply(std::move(d), std::move(g)); loaded_ = true; } });
                }
                std::map<int, Sample> live;
                for (auto& [n, a] : last) {
                    Activity b = ReadActivity(n);
                    if (a.ok && b.ok) { Rates r = RatesBetween(a, b); live[n] = { (float)r.readMBs, (float)r.writeMBs, (float)r.busy, (float)r.latencyMs }; }
                    a = b;
                }
                if (!live.empty()) Host::Post([this, live = std::move(live)] {
                    for (auto& [n, x] : live) { auto& v = s_.live[n]; v.push_back(x); if (v.size() > 60) v.erase(v.begin()); } });
                for (int i = 0; i < 4 && *alive; ++i) Sleep(250);
            }
        }).detach();
    }

    // ---------- drawing ----------
    void DrawList(Ui& ui, const RectF& area, bool live) {
        const Job& j = s_.job;
        const bool admin = Host::IsAdmin();
        RectF a{ area.x + 36, area.y + 8, area.w - 72, area.h - 8 - 24 };
        ui.g.Text(T(L"Unidades"), { a.x, a.y, a.w - 320, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring sub = T(L"Salud, velocidad y reparación de tus discos.");
        if (j.running) sub = Show(j.now).empty() ? Show(j.title) : Show(j.now);
        ui.g.Text(sub, { a.x, a.y + 37, a.w - 320, 36 }, 13.f, j.running ? ui.pal.textDim : ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("dr-title"), { a.x, a.y, a.w - 320, 36 }, T(L"Unidades")); ui.AccHelp(sub);
        RectF btn{ a.r() - 236, a.y + 6, 236, 46 };
        if (j.running && j.canStop) {
            if (ui.Button(MakeId("dr-stop"), btn, T(L"Detener"), BtnStyle::Secondary, live && !*j.cancel, Glyph::Cancel)) *j.cancel = true;
        } else {
            if (ui.Button(MakeId("dr-go"), btn, T(L"ANALIZAR"), BtnStyle::Primary, live && admin && loaded_ && !j.running && !s_.disks.empty(), Glyph::Search)) s_.Analyse(s_.disks);
            ui.acc.back().help = T(L"Lee la salud y una muestra de los sectores de cada disco y comprueba su sistema de archivos. No borra nada.");
        }
        if (ui.IconButton(MakeId("dr-refresh"), { btn.x - 52, btn.y + 3, 40, 40 }, Glyph::Refresh, ui.pal.textDim, live && !j.running && !loading_, T(L"Actualizar"))) Refresh();
        float y = a.y + 74;
        if (!admin) {
            RectF b{ a.x, y, a.w, 58 };
            ui.Card(b, 12, 0);
            ui.g.FillRound(b, 12, WithAlpha(ui.pal.warn, 0.08f));
            ui.g.Icon(Glyph::Shield, { b.x + 14, b.y, 28, b.h }, 18.f, ui.pal.warn);
            std::wstring t1 = T(L"La salud de los discos y su mantenimiento necesitan permisos de administrador.");
            ui.g.Text(t1, { b.x + 52, b.y + 10, b.w - 300, 20 }, 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.Text(T(L"Se volverá a abrir con elevación (UAC) aquí mismo."), { b.x + 52, b.y + 30, b.w - 300, 18 }, 12.f, ui.pal.textFaint);
            ui.AccText(MakeId("dr-admin"), b, t1);
            if (ui.Button(MakeId("dr-elev"), { b.r() - 228, b.y + 12, 214, 34 }, T(L"Reiniciar como administrador"), BtnStyle::Secondary, live, Glyph::Shield)) Host::RestartAsAdmin(PageDrives);
            y += 72;
        }
        DrawDisks(ui, { a.x, y, a.w, a.b() - y }, live);
    }

    static float CardHeight(const Disk& d) { return 82 + 62 + std::max<size_t>(1, d.vols.size()) * 40.f + 38; }

    void DrawDisks(Ui& ui, const RectF& list, bool live) {
        if (!loaded_ || s_.disks.empty()) {
            std::wstring t = T(loaded_ ? L"No se encontró ninguna unidad." : L"Buscando unidades...");
            if (!loaded_) { ui.Spinner(list.x + list.w / 2, list.y + 60, 14, ui.pal.accent); ui.KeepAnimating(); }
            ui.g.Text(t, { list.x, list.y + 86, list.w, 22 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Center);
            ui.AccText(MakeId("dr-empty"), { list.x, list.y + 86, list.w, 24 }, t);
            return;
        }
        const float gap = 12;
        float content = -gap;
        for (auto& d : s_.disks) content += CardHeight(d) + gap;
        float maxScroll = std::max(0.f, content - list.h);
        if (live && ui.Hover(list)) scroll_ -= ui.wheel * 120.f;
        scroll_ = std::clamp(scroll_, 0.f, maxScroll);
        float scroll = ui.Anim(MakeId("dr-scroll"), scroll_, 16.f);
        ui.g.PushClip({ list.x - 8, list.y - 4, list.w + 16, list.h + 4 });
        ui.SetHitClip(list);
        const Id focus = ui.Focused();
        float y = list.y - scroll, focusTop = -1, focusH = 0;
        const Disk* open = nullptr;
        // "Ver detalles" goes on every card or on none: only if it fits beside the longest name and its "Sanar".
        details_ = ui.g.MeasureText(T(L"Ver detalles"), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 4;
        const float room = list.w - 78 - 12 - HealWidth(ui) - 12 - details_ - 40;
        for (auto& d : s_.disks)
            if (std::max(ui.g.MeasureText(DiskTitle(d), 16.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 4 + 12 + PillWidth(ui, T(StateText(Drives::Assess(d.kind, d.h).state))),
                         ui.g.MeasureText(DiskSub(d), 12.f) + 4) > room) { details_ = 0; break; }
        for (auto& d : s_.disks) {
            float h = CardHeight(d);
            size_t before = ui.acc.size();
            if (DrawDisk(ui, d, { list.x, y, list.w, h }, live)) open = &d;
            for (size_t n = before; n < ui.acc.size(); ++n) if (focus && ui.acc[n].id == focus) { focusTop = y - list.y + scroll; focusH = h; }
            y += h + gap;
        }
        ui.ClearHitClip();
        ui.g.PopClip();
        if (focusTop >= 0 && focus != lastFocus_) {
            if (focusTop < scroll_) scroll_ = focusTop;
            else if (focusTop + focusH > scroll_ + list.h) scroll_ = focusTop + focusH - list.h;
            scroll_ = std::clamp(scroll_, 0.f, maxScroll);
        }
        lastFocus_ = focus;
        if (maxScroll > 0) {
            float th = std::max(30.f, list.h * list.h / content);
            ui.g.FillRound({ list.r() + 10, list.y + (list.h - th) * (scroll / maxScroll), 4, th }, 2, WithAlpha(ui.pal.textFaint, 0.35f));
        }
        if (open) { const Disk d = *open; detail_.Show(ui, d); }
    }

    static float HealWidth(Ui& ui) { return std::max(112.f, ui.g.MeasureText(T(L"Sanar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 60); }
    static float PillWidth(Ui& ui, const std::wstring& t) { return ui.g.MeasureText(t, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22; }

    // Returns true when the card is clicked.
    bool DrawDisk(Ui& ui, const Disk& d, const RectF& r, bool live) {
        const Job& j = s_.job;
        DiskState& st = s_.Of(d);
        const auto as = Drives::Assess(d.kind, d.h);
        const bool active = j.running && j.disk == d.number;
        const uint64_t n = (uint64_t)d.number;
        // The button is laid out first: a click on it does not open the panel.
        std::wstring heal = T(L"Sanar");
        float bw = HealWidth(ui), right = details_ > 0 ? r.r() - 40 - details_ - 12 : r.r() - 48;
        RectF btn{ right - bw, r.y + 24, bw, 34 };
        const bool hov = live && ui.Hover(r) && !(st.analysed && btn.contains(ui.mx, ui.my));
        const Id id = MakeId("dr-card", n);
        if (hov) ui.wantHand = true;
        const D2D1_COLOR_F sc = StateColor(ui.pal, as.state);
        std::wstring health = T(StateText(as.state)), title = DiskTitle(d);
        ui.AccAdd(id, AccRole::Button, Lang::Fmt(T(L"{0}, {1}: salud {2}"), { title, T(Drives::KindText(d.kind)), health }), r, live);
        ui.AccHelp(T(L"Abre los datos y las herramientas de este disco."));
        const bool focused = ui.Focusable(id, r);
        bool clicked = live && ((hov && ui.released && press_ == d.number) || ui.FocusActivated(id));
        if (hov && ui.pressed) press_ = d.number; else if (ui.pressed && !hov && press_ == d.number) press_ = -1;
        const float speed = SystemAnimations() ? 20.f : 1e6f;   // about 150 ms, or at once
        float h = ui.Anim(id, hov || focused ? 1.f : 0.f, speed), down = ui.Anim(id + 1, hov && ui.mouseDown && press_ == d.number ? 1.f : 0.f, speed * 1.5f);
        float act = ui.Anim(MakeId("dr-act", n), active ? 1.f : 0.f, 8.f);
        ui.Card(r, 16, std::max(h * 0.6f, act * 0.5f));
        if (down > 0.01f) ui.g.FillRound(r, 16, WithAlpha(ui.pal.accent, 0.10f * down));
        const float lit = std::max(h, 0.6f * act);
        if (lit > 0.01f) ui.g.StrokeRoundGradient(r, 16, WithAlpha(ui.pal.accent, lit), WithAlpha(ui.pal.accent2, lit), 1.2f + 0.6f * h);

        float cx = r.x + 42, cy = r.y + 41;
        ui.g.FillEllipse(cx, cy, 22, 22, WithAlpha(sc, 0.14f));
        if (active) ui.Spinner(cx, cy, 23, ui.pal.accent, 2.f);
        ui.g.Icon(Glyph::Drive, { cx - 22, cy - 22, 44, 44 }, 18.f, as.state == State::Unknown ? ui.pal.textDim : sc);
        const D2D1_COLOR_F go = LerpColor(ui.pal.textDim, ui.pal.accent, h);
        if (details_ > 0) ui.g.Text(T(L"Ver detalles"), { r.r() - 40 - details_, r.y + 24, details_, 34 }, 12.5f, go, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Icon(Glyph::Forward, { r.r() - 40 + 3 * h, r.y + 24, 24, 34 }, 12.f, go);
        if (st.analysed) {
            if (ui.Button(MakeId("dr-heal", n), btn, heal, HasHealable(st) ? BtnStyle::Primary : BtnStyle::Secondary, live && !j.running && Host::IsAdmin(), Glyph::Health)) AskHeal(ui, ask_, s_, d);
            ui.acc.back().name = heal + L": " + title;
            right = btn.x - 12;
        }
        float pw = PillWidth(ui, health), tx = r.x + 78, tw = right - tx;
        float mw = std::min(ui.g.MeasureText(title, 16.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 4, tw - pw - 12);
        ui.g.Text(title, { tx, r.y + 18, mw, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.Pill({ tx + mw + 10, r.y + 19, pw, 22 }, health, sc);
        ui.g.Text(DiskSub(d), { tx, r.y + 43, tw, 18 }, 12.f, ui.pal.textFaint);

        const std::wstring na = T(L"No disponible");
        const auto& hh = d.h; const bool ssd = d.kind != Kind::Hdd;
        auto lv = s_.live.find(d.number);
        const Sample now = lv == s_.live.end() || lv->second.empty() ? Sample{} : lv->second.back();
        const std::pair<std::wstring, std::wstring> cells[4] = {
            { T(L"Temperatura"), hh.tempC < 0 ? na : std::to_wstring(hh.tempC) + L" \x00B0" L"C" },
            ssd ? std::pair<std::wstring, std::wstring>{ T(L"Vida útil estimada"), hh.lifePct < 0 ? na : std::to_wstring(hh.lifePct) + L" %" }
                : std::pair<std::wstring, std::wstring>{ T(L"Sectores reasignados"), hh.reallocated < 0 ? na : std::to_wstring(hh.reallocated) },
            { T(L"Lectura ahora"), Rate(now.read) }, { T(L"Escritura ahora"), Rate(now.write) } };
        float my = r.y + 80, cw = (r.w - 40 + 8) / 4;
        std::wstring help;
        for (int i = 0; i < 4; ++i) {
            RectF c{ r.x + 20 + i * cw, my, cw - 8, 48 };
            const bool none = cells[i].second == na;
            ui.g.FillRound(c, 10, WithAlpha(ui.pal.surfaceHi, 0.6f));
            ui.g.Text(cells[i].first, { c.x + 12, c.y + 6, c.w - 16, 16 }, 11.f, ui.pal.textFaint);
            ui.g.Text(cells[i].second, { c.x + 12, c.y + 22, c.w - 16, 22 }, none ? 12.5f : 15.f, none ? ui.pal.textFaint : ui.pal.text, none ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_SEMI_BOLD);
            help += cells[i].first + L": " + cells[i].second + L". ";
        }
        float y = my + 62;
        if (d.vols.empty()) { ui.g.Text(T(L"Sin volúmenes con letra de unidad."), { r.x + 20, y + 6, r.w - 40, 20 }, 12.5f, ui.pal.textFaint); y += 40; }
        for (auto& v : d.vols) {
            uint64_t used = v.total > v.free ? v.total - v.free : 0;
            float frac = v.total ? (float)((double)used / v.total) : 0.f;
            std::wstring letter = std::wstring(1, v.letter) + L":", name = v.label.empty() ? std::wstring(T(L"Disco local")) : v.label;
            const bool odd = v.locked || v.raw;
            std::wstring rt = odd ? std::wstring(T(v.locked ? L"Cifrada con BitLocker" : L"Windows no la reconoce")) : Lang::Fmt(T(L"{0} libres de {1}"), { FormatBytes(v.free), FormatBytes(v.total) });
            std::wstring pct = odd ? L"" : Lang::Fmt(T(L"{0} % usado"), { std::to_wstring((int)std::lround(frac * 100)) });
            ui.g.FillRound({ r.x + 20, y + 2, 34, 26 }, 8, WithAlpha(ui.pal.accent, 0.12f));
            ui.g.Text(letter, { r.x + 20, y + 2, 34, 26 }, 13.f, ui.pal.accent, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
            float rw = std::max(ui.g.MeasureText(rt, 12.f), ui.g.MeasureText(pct, 11.f)) + 4, bx = r.x + 66, bwid = r.r() - 20 - rw - 16 - bx;
            ui.g.Text(name + (v.system ? std::wstring(L"  \x00B7  ") + T(L"Windows") : L""), { bx, y - 1, bwid, 18 }, 12.5f, ui.pal.text);
            D2D1_COLOR_F bc = frac >= 0.95f ? ui.pal.err : frac >= 0.85f ? ui.pal.warn : ui.pal.accent;
            float shown = ui.Anim(MakeId("dr-bar", n * 64 + v.letter), frac, 6.f);
            ui.g.FillRound({ bx, y + 21, bwid, 6 }, 3, WithAlpha(ui.pal.text, 0.08f));
            if (shown > 0.005f) ui.g.FillRoundGradient({ bx, y + 21, std::max(6.f, bwid * shown), 6 }, 3, bc, LerpColor(bc, ui.pal.accent2, 0.35f), false);
            ui.g.Text(rt, { r.r() - 20 - rw, y - 1, rw, 18 }, 12.f, v.raw ? ui.pal.err : ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.g.Text(pct, { r.r() - 20 - rw, y + 16, rw, 16 }, 11.f, frac >= 0.85f ? bc : ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.AccText(MakeId("dr-vol", n * 64 + v.letter), { r.x + 20, y, r.w - 40, 34 }, letter + L" " + name + L", " + rt + (pct.empty() ? L"" : L", " + pct));
            y += 40;
        }
        // One line with the verdict; everything else is in the panel.
        Tone tone = Tone::Info; std::wstring line;
        if (active) line = Show(j.now).empty() ? Show(j.title) : Show(j.now);
        else if (st.analysed) line = Show(Summary(st, &tone));
        else line = T(L"Sin analizar. Haz clic para ver toda la información y las herramientas.");
        ui.g.FillRect({ r.x + 20, y, r.w - 40, 1 }, WithAlpha(ui.pal.textFaint, 0.16f));
        D2D1_COLOR_F c = active || !st.analysed ? ui.pal.textFaint : ToneColor(ui.pal, tone);
        ui.g.Icon(active || !st.analysed ? Glyph::Info : ToneGlyph(tone), { r.x + 20, y + 7, 18, 20 }, 12.f, c);
        ui.g.Text(line, { r.x + 46, y + 7, r.w - 66, 20 }, 12.5f, st.analysed && !active ? ui.pal.textDim : ui.pal.textFaint);
        ui.AccText(MakeId("dr-line", n), { r.x + 20, y + 6, r.w - 40, 22 }, line); ui.AccHelp(help);
        if (focused) ui.FocusRing(r, 16);
        if (clicked) ui.KeepAnimating();
        return clicked;
    }
    int press_ = -1;
    float details_ = 0;                             // width of "Ver detalles", 0 when it does not fit
};

}

std::unique_ptr<Page> MakeDrivesPage() { return std::make_unique<DrivesPage>(); }
