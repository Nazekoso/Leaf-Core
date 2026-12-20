#include "../core/Host.h"
#include "../core/Sys.h"
#include "../ui/Ui.h"
#include "DrivesEngine.h"

// Unidades: one card per physical disk (health, temperature, volumes and space) and a single
// "Sanar unidades" button that diagnoses, repairs (only with consent), optimises and verifies.
namespace {

using Drives::Disk;
using Drives::Volume;
using Drives::Kind;
using Drives::State;

enum class Tone { Ok, Info, Warn, Err };
struct Res { int disk; Tone tone; LazyText text; };

// One operation result for volume `v`: the pattern's {0} is "C:", {1} is `extra`.
LazyText VolText(const wchar_t* es, wchar_t letter, const std::wstring& extra = L"") {
    return [es, letter, extra] { return Lang::Fmt(T(es), { std::wstring(1, letter) + L":", extra }); };
}

struct Tally { int analysed = 0, found = 0, fixed = 0, ops = 0, attention = 0, reboot = 0; };
struct RepairItem { int disk; Volume v; bool offline; };   // offline: needs a full offline repair

bool Checkable(const Volume& v) { return v.fs == L"NTFS" || v.fs == L"ReFS"; }

const wchar_t* PhaseName(int p) {   // i18n-table
    static const wchar_t* k[4] = { L"Diagnóstico", L"Reparación", L"Optimización", L"Verificación" };
    return k[std::clamp(p, 0, 3)];   // end-table
}

class DrivesPage : public Page {
public:
    ~DrivesPage() override { if (alive_) *alive_ = false; }
    bool Busy() const override { return running_ || !repairs_.empty(); }
    const wchar_t* BusyText() const override { return L"Sanar unidades"; }
    bool OnEscape() override {
        if (repairs_.empty()) return false;
        auto r = std::move(repairs_); repairs_.clear(); RunPhases(std::move(r), false);   // Esc = skip the repairs
        return true;
    }
    void OnShow() override { StartRefresh(); }
    void OnHide() override { if (alive_) *alive_ = false; alive_.reset(); }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        const bool live = repairs_.empty();
        const bool admin = Host::IsAdmin();
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 24 };
        ui.g.Text(T(L"Unidades"), { a.x, a.y, a.w - 320, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring sub = running_ ? Show(curText_) : std::wstring(T(L"Salud, espacio y mantenimiento de tus discos."));
        ui.g.Text(sub, { a.x, a.y + 37, a.w - 320, 36 }, 13.f, running_ ? ui.pal.textDim : ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("dr-title"), { a.x, a.y, a.w - 320, 36 }, T(L"Unidades"));
        RectF btn{ a.r() - 236, a.y + 6, 236, 46 };
        if (ui.Button(MakeId("dr-go"), btn, T(running_ ? L"SANANDO..." : L"SANAR UNIDADES"), BtnStyle::Primary, live && admin && loaded_ && !running_, Glyph::Health))
            StartHeal();
        ui.acc.back().help = T(L"Diagnostica, repara con tu permiso, optimiza y verifica todas las unidades compatibles.");
        if (ui.IconButton(MakeId("dr-refresh"), { btn.x - 52, btn.y + 3, 40, 40 }, Glyph::Refresh, ui.pal.textDim, live && !running_ && !loading_, T(L"Actualizar")))
            Refresh();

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
            if (ui.Button(MakeId("dr-elev"), { b.r() - 228, b.y + 12, 214, 34 }, T(L"Reiniciar como administrador"), BtnStyle::Secondary, true, Glyph::Shield))
                Host::RestartAsAdmin(PageDrives);
            y += 72;
        } else if (running_) {
            y += DrawProgress(ui, { a.x, y, a.w, 96 }) + 14;
        } else if (finished_) {
            y += DrawSummary(ui, { a.x, y, a.w, 112 }, live) + 14;
        }
        DrawDisks(ui, { a.x, y, a.w, a.b() - y }, live);
        if (!repairs_.empty()) DrawRepairAsk(ui, area);
    }

private:
    std::vector<Disk> disks_;
    bool loaded_ = false, loading_ = false, finished_ = false;
    std::atomic<bool> running_{ false };   // also read by the refresh thread
    std::shared_ptr<std::atomic<bool>> alive_;      // periodic refresh while the page is shown
    std::shared_ptr<std::atomic<bool>> cancel_;
    int phase_ = 0, curDisk_ = -1;
    LazyText curText_;
    std::vector<Res> results_;
    Tally tally_;
    std::vector<RepairItem> repairs_;               // waiting for the user's answer
    float scroll_ = 0;
    int seq_ = 0;

    // ---------- data ----------
    void Apply(std::vector<Disk> d) { disks_ = std::move(d); loaded_ = true; }

    void Refresh() {
        if (loading_ || running_) return;
        loading_ = true;
        std::thread([this] {
            auto d = Drives::List();
            Host::Post([this, d = std::move(d)]() mutable { loading_ = false; if (!running_) Apply(std::move(d)); });
        }).detach();
    }
    // Every 30 s while Unidades is on screen (temperatures, space).
    void StartRefresh() {
        if (alive_) return;
        alive_ = std::make_shared<std::atomic<bool>>(true);
        std::thread([this, alive = alive_] {
            while (*alive) {
                if (!running_) {
                    auto d = Drives::List();
                    if (!*alive) break;
                    Host::Post([this, alive, d = std::move(d)]() mutable { if (*alive && !running_) Apply(std::move(d)); });
                }
                for (int i = 0; i < 120 && *alive; ++i) Sleep(250);
            }
        }).detach();
    }

    // ---------- Sanar unidades ----------
    void Post(std::function<void()> fn) { Host::Post(std::move(fn)); }
    void Result(int disk, Tone t, LazyText text) { Post([this, disk, t, text] { results_.push_back({ disk, t, text }); }); }
    void Now(int phase, int disk, LazyText text) { Post([this, phase, disk, text] { phase_ = phase; curDisk_ = disk; curText_ = text; }); }

    void StartHeal() {
        if (running_ || !Host::IsAdmin()) return;
        running_ = true; finished_ = false; results_.clear(); tally_ = {}; phase_ = 0; curDisk_ = -1; ++seq_;
        cancel_ = std::make_shared<std::atomic<bool>>(false);
        curText_ = Lazy(L"Leyendo el estado de las unidades...");
        std::thread([this, cancel = cancel_] {
            Tally t;
            std::vector<RepairItem> repairs;
            auto disks = Drives::List();
            Post([this, disks] { Apply(disks); });
            for (auto& d : disks) {
                if (*cancel) break;
                ++t.analysed;
                Now(0, d.number, [m = d.model] { return Lang::Fmt(T(L"Leyendo la salud de {0}"), { m }); });
                auto as = Drives::Assess(d.kind, d.h);
                if (as.state == State::Watch || as.state == State::Bad) {
                    ++t.found; ++t.attention;
                    Result(d.number, as.state == State::Bad ? Tone::Err : Tone::Warn,
                           Lazy(as.state == State::Bad ? L"Salud: la unidad muestra señales de fallo. Haz una copia de seguridad cuanto antes." : L"Salud: hay indicadores que conviene vigilar."));
                } else if (as.state == State::Good) Result(d.number, Tone::Ok, Lazy(L"Salud: correcta."));
                for (auto& v : d.vols) {
                    if (*cancel) break;
                    if (v.dirty == 1) { ++t.found; ++t.reboot; Result(d.number, Tone::Info, VolText(L"{0} Windows ya tiene programada su comprobación al reiniciar.", v.letter)); }
                    if (!Checkable(v)) { Result(d.number, Tone::Info, VolText(L"{0} sistema de archivos {1}: no admite la comprobación en línea.", v.letter, v.fs.empty() ? L"?" : v.fs)); continue; }
                    Now(0, d.number, VolText(L"Comprobando el sistema de archivos de {0}", v.letter));
                    auto r = Drives::Scan(v);
                    if (!r.ok) {
                        if (r.error == 43001) { Result(d.number, Tone::Info, VolText(L"{0} sistema de archivos {1}: no admite la comprobación en línea.", v.letter, v.fs)); continue; }
                        ++t.attention;
                        Result(d.number, Tone::Err, VolText(L"{0} no se pudo comprobar (error {1}).", v.letter, std::to_wstring(r.error)));
                        continue;
                    }
                    ++t.ops;
                    int s = r.status;
                    if (Drives::ScanClean(s)) Result(d.number, Tone::Ok, VolText(L"{0} sistema de archivos sin errores.", v.letter));
                    else if (s == 5) { ++t.found; ++t.fixed; Result(d.number, Tone::Ok, VolText(L"{0} se encontraron errores y Windows los corrigió sin desmontar la unidad.", v.letter)); }
                    else if (Drives::NeedsRepair(s)) {
                        ++t.found;
                        repairs.push_back({ d.number, v, s == 13 });
                        Result(d.number, Tone::Warn, VolText(s == 13 ? L"{0} hay errores que necesitan una reparación sin conexión." : L"{0} hay errores que necesitan una reparación breve.", v.letter));
                    } else if (s == 9) Result(d.number, Tone::Info, VolText(L"{0} ya había otra comprobación en curso.", v.letter));
                    else { ++t.attention; Result(d.number, Tone::Warn, VolText(L"{0} la comprobación no pudo completarse; vuelve a intentarlo más tarde.", v.letter)); }
                }
            }
            Post([this, t, repairs = std::move(repairs), cancel]() mutable {
                tally_ = t;
                if (*cancel) { Finish(); return; }
                if (repairs.empty()) RunPhases({}, false);
                else { repairs_ = std::move(repairs); curText_ = Lazy(L"Esperando tu confirmación para reparar..."); phase_ = 1; Host::Announce(T(L"Hay unidades que necesitan reparación. Confirma cómo continuar.")); }
            });
        }).detach();
    }

    // Phases 2-4 on a worker; `repair` = the user accepted the repairs in `items`.
    void RunPhases(std::vector<RepairItem> items, bool repair) {
        Tally t = tally_;
        auto disks = disks_;
        std::thread([this, t, disks, items = std::move(items), repair, cancel = cancel_]() mutable {
            std::vector<wchar_t> recheck;
            // Phase 2: repair, only what the scan logged and only with consent.
            for (auto& it : items) {
                if (*cancel) break;
                if (!repair) { ++t.attention; Result(it.disk, Tone::Warn, VolText(L"{0} reparación omitida: los errores siguen ahí.", it.v.letter)); continue; }
                if (it.v.system || it.offline) {
                    Now(1, it.disk, VolText(L"Programando la reparación de {0} para el próximo reinicio", it.v.letter));
                    DWORD e = Drives::ScheduleBootCheck(it.v);
                    if (e == 0) { ++t.ops; ++t.reboot; Result(it.disk, Tone::Info, VolText(L"{0} se reparará en el próximo reinicio de Windows.", it.v.letter)); }
                    else { ++t.attention; Result(it.disk, Tone::Err, VolText(L"{0} no se pudo programar la reparación (error {1}).", it.v.letter, std::to_wstring(e))); }
                    continue;
                }
                Now(1, it.disk, VolText(L"Reparando {0} (inaccesible unos segundos)", it.v.letter));
                auto r = Drives::SpotFix(it.v);
                if (r.ok && (r.status == 0 || r.status == 1 || r.status == 2)) {
                    ++t.ops; ++t.fixed; recheck.push_back(it.v.letter);
                    Result(it.disk, Tone::Ok, VolText(L"{0} errores reparados.", it.v.letter));
                } else if (Drives::ScheduleBootCheck(it.v) == 0) {
                    ++t.reboot; Result(it.disk, Tone::Info, VolText(L"{0} no se pudo reparar ahora; se reparará en el próximo reinicio.", it.v.letter));
                } else { ++t.attention; Result(it.disk, Tone::Err, VolText(L"{0} no se pudo reparar (error {1}).", it.v.letter, std::to_wstring(r.ok ? (DWORD)r.status : r.error))); }
            }
            // Phase 3: ReTrim on SSDs, defragment HDDs only when Windows recommends it.
            for (auto& d : disks) {
                if (*cancel) break;
                auto as = Drives::Assess(d.kind, d.h);
                for (auto& v : d.vols) {
                    if (*cancel) break;
                    if (d.usb || d.kind == Kind::Unknown) { Result(d.number, Tone::Info, VolText(L"{0} optimización omitida: tipo de unidad no compatible.", v.letter)); continue; }
                    if (as.state == State::Bad) { Result(d.number, Tone::Warn, VolText(L"{0} optimización omitida para no forzar una unidad con señales de fallo.", v.letter)); continue; }
                    if (d.kind == Kind::Hdd) {
                        Now(2, d.number, VolText(L"Analizando la fragmentación de {0}", v.letter));
                        int rec = Drives::DefragRecommended(v);
                        if (rec == 0) { ++t.ops; Result(d.number, Tone::Ok, VolText(L"{0} no necesita desfragmentarse.", v.letter)); continue; }
                        if (rec < 0) { Result(d.number, Tone::Info, VolText(L"{0} no se pudo analizar la fragmentación.", v.letter)); continue; }
                        Now(2, d.number, VolText(L"Desfragmentando {0} (puede tardar)", v.letter));
                        DWORD e = Drives::Defrag(v, cancel.get());
                        if (e == 0) { ++t.ops; Result(d.number, Tone::Ok, VolText(L"{0} desfragmentada.", v.letter)); }
                        else if (e != ERROR_CANCELLED) { ++t.attention; Result(d.number, Tone::Err, VolText(L"{0} no se pudo desfragmentar (código {1}).", v.letter, std::to_wstring(e))); }
                    } else {
                        int days = Drives::DaysSinceOptimized(v);
                        if (days >= 0 && days < 7) {
                            Result(d.number, Tone::Ok, VolText(days == 0 ? L"{0} ya optimizada hoy: no hace falta TRIM." : L"{0} ya optimizada hace {1} días: no hace falta TRIM.", v.letter, std::to_wstring(days)));
                            continue;
                        }
                        Now(2, d.number, VolText(L"Enviando TRIM a {0}", v.letter));
                        DWORD e = Drives::ReTrim(v, cancel.get());
                        if (e == 0) { ++t.ops; Result(d.number, Tone::Ok, VolText(L"{0} TRIM completado.", v.letter)); }
                        else if (e != ERROR_CANCELLED) { ++t.attention; Result(d.number, Tone::Err, VolText(L"{0} no se pudo completar el TRIM (código {1}).", v.letter, std::to_wstring(e))); }
                    }
                }
            }
            // Phase 4: read everything again and re-check what was repaired now.
            if (!*cancel) {
                Now(3, -1, Lazy(L"Comprobando el resultado..."));
                auto fresh = Drives::List();
                Post([this, fresh] { Apply(fresh); });
                for (auto& d : fresh) for (auto& v : d.vols)
                    if (std::find(recheck.begin(), recheck.end(), v.letter) != recheck.end()) {
                        Now(3, d.number, VolText(L"Comprobando de nuevo {0}", v.letter));
                        auto r = Drives::Scan(v);
                        if (r.ok && Drives::ScanClean(r.status)) { ++t.ops; Result(d.number, Tone::Ok, VolText(L"{0} verificada: ya no hay errores.", v.letter)); }
                        else { ++t.attention; Result(d.number, Tone::Warn, VolText(L"{0} siguen quedando errores tras la reparación.", v.letter)); }
                    }
            }
            Post([this, t] { tally_ = t; Finish(); });
        }).detach();
    }

    void Finish() {
        running_ = false; finished_ = true; curDisk_ = -1; curText_ = nullptr;
        bool cancelled = cancel_ && *cancel_;
        Host::Announce(cancelled ? std::wstring(T(L"Sanado detenido.")) : SummaryTitle());
    }
    std::wstring SummaryTitle() const {
        if (cancel_ && *cancel_) return T(L"Sanado detenido: las operaciones ya hechas se mantienen.");
        if (tally_.attention == 1) return T(L"Sanado terminado: 1 punto requiere tu atención.");
        if (tally_.attention) return Lang::Fmt(T(L"Sanado terminado: {0} puntos requieren tu atención."), { std::to_wstring(tally_.attention) });
        if (tally_.reboot) return T(L"Sanado terminado: queda trabajo pendiente del próximo reinicio.");
        return T(L"Sanado terminado: todas las unidades están en buen estado.");
    }

    // ---------- drawing ----------
    float DrawProgress(Ui& ui, const RectF& b) {
        ui.Card(b, 14, 0.3f);
        ui.g.StrokeRoundGradient(b, 14, WithAlpha(ui.pal.accent, 0.5f), WithAlpha(ui.pal.accent2, 0.3f), 1.2f);
        ui.Spinner(b.x + 32, b.y + 30, 13, ui.pal.accent, 2.5f);
        std::wstring head = Lang::Fmt(T(L"Fase {0} de 4: {1}"), { std::to_wstring(phase_ + 1), T(PhaseName(phase_)) });
        ui.g.Text(head, { b.x + 58, b.y + 12, b.w - 200, 22 }, 14.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring now = Show(curText_);
        ui.g.Text(now, { b.x + 58, b.y + 34, b.w - 200, 18 }, 12.5f, ui.pal.textDim);
        ui.AccText(MakeId("dr-prog"), b, head);
        ui.AccHelp(now);
        // The four phases as steps: done, current, waiting.
        float x = b.x + 58;
        for (int i = 0; i < 4; ++i) {
            std::wstring l = T(PhaseName(i));
            float w = ui.g.MeasureText(l, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22;
            D2D1_COLOR_F c = i < phase_ ? ui.pal.ok : i == phase_ ? ui.pal.accent2 : ui.pal.textFaint;
            ui.Pill({ x, b.y + 58, w, 22 }, l, c);
            x += w + 8;
        }
        if (ui.Button(MakeId("dr-stop"), { b.r() - 130, b.y + 24, 112, 34 }, T(L"Detener"), BtnStyle::Secondary, cancel_ && !*cancel_ && repairs_.empty(), Glyph::Cancel)) {
            *cancel_ = true; curText_ = Lazy(L"Deteniendo al terminar la operación en curso...");
        }
        ui.acc.back().help = T(L"Termina la operación en curso y no empieza ninguna más.");
        ui.Indeterminate({ b.x + 16, b.b() - 8, b.w - 32, 3 }, ui.pal.accent);
        return b.h;
    }

    float DrawSummary(Ui& ui, const RectF& b, bool live) {
        bool cancelled = cancel_ && *cancel_;
        D2D1_COLOR_F c = tally_.attention || cancelled ? ui.pal.warn : ui.pal.ok;
        float t = ui.Anim(MakeId("dr-sum", seq_), 1.f, 6.f);
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        ui.g.FillRound(b, 14, WithAlpha(c, 0.08f));
        ui.g.StrokeRound(b, 14, WithAlpha(c, 0.3f));
        ui.g.Icon(tally_.attention || cancelled ? Glyph::Warning : Glyph::Check, { b.x + 14, b.y + 10, 28, 26 }, 16.f, c);
        std::wstring title = SummaryTitle();
        ui.g.Text(title, { b.x + 48, b.y + 12, b.w - 100, 22 }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        struct Stat { int n; const wchar_t* label; bool warn; } st[6] = {   // i18n-table
            { tally_.analysed, L"Unidades analizadas", false }, { tally_.found, L"Problemas encontrados", false },
            { tally_.fixed, L"Problemas corregidos", false }, { tally_.ops, L"Operaciones completadas", false },
            { tally_.attention, L"Requieren atención", true }, { tally_.reboot, L"Pendientes de reinicio", true } };   // end-table
        float cw = (b.w - 32) / 6, y = b.y + 46;
        std::wstring help;
        for (int i = 0; i < 6; ++i) {
            RectF cell{ b.x + 16 + i * cw, y, cw - 8, 52 };
            ui.g.FillRound(cell, 10, WithAlpha(ui.pal.surface, 0.7f));
            D2D1_COLOR_F nc = st[i].warn && st[i].n ? ui.pal.warn : ui.pal.text;
            ui.g.Text(std::to_wstring(st[i].n), { cell.x, cell.y + 4, cell.w, 26 }, 20.f, nc, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
            std::wstring l = T(st[i].label);
            float fs = 11.f, lw = ui.g.MeasureText(l, fs);
            if (lw > cell.w - 8) fs = std::max(9.f, fs * (cell.w - 8) / lw);
            ui.g.Text(l, { cell.x + 2, cell.y + 30, cell.w - 4, 18 }, fs, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Center);
            help += l + L": " + std::to_wstring(st[i].n) + (i < 5 ? L". " : L".");
        }
        ui.AccText(MakeId("dr-sum-t"), b, title);
        ui.AccHelp(help);
        if (ui.IconButton(MakeId("dr-sum-x"), { b.r() - 40, b.y + 8, 30, 30 }, Glyph::Close, ui.pal.textDim, live, T(L"Cerrar aviso"))) { finished_ = false; results_.clear(); }
        ui.g.SetOpacity(o);
        return b.h;
    }

    static std::wstring Na() { return T(L"No disponible"); }

    float CardHeight(const Disk& d, size_t reasons, size_t results) const {
        return 20 + 52 + 14 + 48 + 14 + std::max<size_t>(1, d.vols.size()) * 40.f + (reasons + results ? 8 : 0) + (reasons + results) * 20.f + 16;
    }

    void DrawDisks(Ui& ui, const RectF& list, bool live) {
        if (!loaded_) {
            ui.Spinner(list.x + list.w / 2, list.y + 60, 14, ui.pal.accent);
            ui.g.Text(T(L"Buscando unidades..."), { list.x, list.y + 86, list.w, 22 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Center);
            ui.KeepAnimating();
            return;
        }
        if (disks_.empty()) {
            std::wstring t = T(L"No se encontró ninguna unidad.");
            ui.g.Text(t, { list.x, list.y + 40, list.w, 24 }, 15.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
            ui.AccText(MakeId("dr-empty"), { list.x, list.y + 40, list.w, 24 }, t);
            return;
        }
        std::vector<float> hs;
        std::vector<Drives::Assessment> as;
        float content = 0, gap = 12;
        for (auto& d : disks_) {
            as.push_back(Drives::Assess(d.kind, d.h));
            size_t nres = 0; for (auto& r : results_) if (r.disk == d.number) ++nres;
            hs.push_back(CardHeight(d, as.back().reasons.size(), nres));
            content += hs.back() + gap;
        }
        float maxScroll = std::max(0.f, content - gap - list.h);
        if (live && ui.Hover(list)) scroll_ -= ui.wheel * 120.f;
        scroll_ = std::clamp(scroll_, 0.f, maxScroll);
        float scroll = ui.Anim(MakeId("dr-scroll"), scroll_, 16.f);
        ui.g.PushClip({ list.x - 8, list.y, list.w + 16, list.h });
        ui.SetHitClip(list);
        Id focusBefore = ui.Focused();
        float y = list.y - scroll, focusTop = -1, focusH = 0;
        for (size_t i = 0; i < disks_.size(); ++i) {
            RectF r{ list.x, y, list.w, hs[i] };
            size_t before = ui.acc.size();
            if (r.b() >= list.y - 4 && r.y <= list.b() + 4) DrawDisk(ui, disks_[i], as[i], r, i);
            else { AccNode& n = ui.AccAdd(MakeId("dr-disk", i), AccRole::Text, DiskName(disks_[i], as[i]), r); n.offscreen = true; }
            for (size_t n = before; n < ui.acc.size(); ++n) if (ui.acc[n].id == focusBefore) { focusTop = y - list.y + scroll; focusH = hs[i]; }
            y += hs[i] + gap;
        }
        ui.ClearHitClip();
        ui.g.PopClip();
        if (focusTop >= 0) {
            if (focusTop < scroll_) scroll_ = focusTop;
            else if (focusTop + focusH > scroll_ + list.h) scroll_ = focusTop + focusH - list.h;
            scroll_ = std::clamp(scroll_, 0.f, maxScroll);
        }
        if (maxScroll > 0) {
            float th = std::max(30.f, list.h * list.h / content);
            ui.g.FillRound({ list.r() + 10, list.y + (list.h - th) * (scroll / maxScroll), 4, th }, 2, WithAlpha(ui.pal.textFaint, 0.35f));
        }
    }

    static const wchar_t* StateText(State s) {   // i18n-table
        switch (s) {
        case State::Good: return L"Buena";
        case State::Watch: return L"Vigilar";
        case State::Bad: return L"Requiere atención";
        default: return L"Sin datos de salud";   // end-table
        }
    }
    D2D1_COLOR_F StateColor(Ui& ui, State s) const {
        return s == State::Good ? ui.pal.ok : s == State::Watch ? ui.pal.warn : s == State::Bad ? ui.pal.err : ui.pal.textFaint;
    }
    std::wstring DiskName(const Disk& d, const Drives::Assessment& a) const {
        return Lang::Fmt(T(L"{0}, {1}: salud {2}"), { d.model.empty() ? std::wstring(T(L"Unidad")) : d.model, T(Drives::KindText(d.kind)), T(StateText(a.state)) });
    }

    void DrawDisk(Ui& ui, const Disk& d, const Drives::Assessment& as, const RectF& r, size_t idx) {
        bool active = running_ && curDisk_ == d.number;
        float act = ui.Anim(MakeId("dr-act", d.number), active ? 1.f : 0.f, 8.f);
        ui.Card(r, 16, act * 0.5f);
        if (act > 0.01f) ui.g.StrokeRoundGradient(r, 16, WithAlpha(ui.pal.accent, 0.6f * act), WithAlpha(ui.pal.accent2, 0.3f * act), 1.2f);
        D2D1_COLOR_F sc = StateColor(ui, as.state);
        // Header: drive icon, model, type and size, health pill.
        float cx = r.x + 40, cy = r.y + 20 + 26;
        ui.g.FillEllipse(cx, cy, 22, 22, WithAlpha(sc, 0.14f));
        if (active) ui.Spinner(cx, cy, 23, ui.pal.accent, 2.f);
        ui.g.Icon(Glyph::Drive, { cx - 22, cy - 22, 44, 44 }, 18.f, as.state == State::Unknown ? ui.pal.textDim : sc);
        std::wstring health = T(StateText(as.state));
        float pw = ui.g.MeasureText(health, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22;
        float tx = r.x + 76, tw = r.r() - 20 - pw - 12 - tx;
        std::wstring model = d.model.empty() ? std::wstring(T(L"Unidad")) : d.model;
        ui.g.Text(model, { tx, r.y + 22, tw, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring sub;
        if (!d.vendor.empty()) sub += d.vendor + L"  \x00B7  ";
        sub += std::wstring(T(Drives::KindText(d.kind))) + L"  \x00B7  " + FormatBytes(d.size) + L"  \x00B7  " + Lang::Fmt(T(L"Disco {0}"), { std::to_wstring(d.number) });
        if (d.usb) sub += L"  \x00B7  USB";
        ui.g.Text(sub, { tx, r.y + 46, tw, 18 }, 12.f, ui.pal.textFaint);
        ui.Pill({ r.r() - 20 - pw, r.y + 24, pw, 22 }, health, sc);

        // Metrics: four cells, "No disponible" when the drive does not report the value.
        const Drives::Health& h = d.h;
        bool ssd = d.kind != Kind::Hdd;
        auto num = [](int64_t v) { return v < 0 ? Na() : std::to_wstring(v); };
        struct Cell { std::wstring label, value; } cells[4] = {
            { T(L"Temperatura"), h.tempC < 0 ? Na() : std::to_wstring(h.tempC) + L" \x00B0" L"C" },
            ssd ? Cell{ T(L"Vida útil estimada"), h.lifePct < 0 ? Na() : std::to_wstring(h.lifePct) + L" %" }
                : Cell{ T(L"Sectores reasignados"), num(h.reallocated) },
            { T(L"Horas de uso"), h.powerOnHours < 0 ? Na() : std::to_wstring(h.powerOnHours) + L" h" },
            ssd ? Cell{ T(L"Datos escritos"), h.writtenTB < 0 ? Na() : FormatBytes((uint64_t)(h.writtenTB * 1e12)) }
                : Cell{ T(L"Sectores pendientes"), num(h.pending < 0 && h.uncorrectable < 0 ? -1 : std::max<int64_t>(0, h.pending) + std::max<int64_t>(0, h.uncorrectable)) } };
        float my = r.y + 86, mw = (r.w - 40) / 4;
        std::wstring help;
        for (int i = 0; i < 4; ++i) {
            RectF c{ r.x + 20 + i * mw, my, mw - 8, 48 };
            ui.g.FillRound(c, 10, WithAlpha(ui.pal.surfaceHi, 0.6f));
            bool na = cells[i].value == Na();
            ui.g.Text(cells[i].label, { c.x + 12, c.y + 6, c.w - 16, 16 }, 11.f, ui.pal.textFaint);
            ui.g.Text(cells[i].value, { c.x + 12, c.y + 22, c.w - 16, 22 }, na ? 12.5f : 15.f, na ? ui.pal.textFaint : ui.pal.text, na ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_SEMI_BOLD);
            help += cells[i].label + L": " + cells[i].value + L". ";
        }
        for (auto* reason : as.reasons) help += std::wstring(T(reason)) + L" ";
        ui.AccText(MakeId("dr-disk", idx), { r.x, r.y, r.w, 80 }, DiskName(d, as));
        ui.AccHelp(help);

        // Volumes with their storage bars.
        float y = my + 48 + 14;
        if (d.vols.empty()) {
            ui.g.Text(T(L"Sin volúmenes con letra de unidad."), { r.x + 20, y + 8, r.w - 40, 20 }, 12.5f, ui.pal.textFaint);
            y += 40;
        }
        for (auto& v : d.vols) {
            uint64_t used = v.total > v.free ? v.total - v.free : 0;
            float frac = v.total ? (float)((double)used / v.total) : 0.f;
            std::wstring letter = std::wstring(1, v.letter) + L":";
            std::wstring name = v.label.empty() ? std::wstring(T(L"Disco local")) : v.label;
            std::wstring right = Lang::Fmt(T(L"{0} libres de {1}"), { FormatBytes(v.free), FormatBytes(v.total) });
            std::wstring pct = Lang::Fmt(T(L"{0} % usado"), { std::to_wstring((int)std::lround(frac * 100)) });
            ui.g.FillRound({ r.x + 20, y + 4, 34, 26 }, 8, WithAlpha(ui.pal.accent, 0.12f));
            ui.g.Text(letter, { r.x + 20, y + 4, 34, 26 }, 13.f, ui.pal.accent, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
            float rw = std::max(ui.g.MeasureText(right, 12.f), ui.g.MeasureText(pct, 11.f)) + 4;
            float nx = r.x + 66, bx = nx, bw = r.r() - 20 - rw - 16 - bx;
            std::wstring nm = name + (v.system ? std::wstring(L"  \x00B7  ") + T(L"Windows") : L"");
            ui.g.Text(nm, { nx, y + 1, bw, 18 }, 12.5f, ui.pal.text);
            D2D1_COLOR_F bc = frac >= 0.95f ? ui.pal.err : frac >= 0.85f ? ui.pal.warn : ui.pal.accent;
            float shown = ui.Anim(MakeId("dr-bar", (uint64_t)d.number * 64 + v.letter), frac, 6.f);
            ui.g.FillRound({ bx, y + 23, bw, 6 }, 3, WithAlpha(ui.pal.text, 0.08f));
            if (shown > 0.005f) ui.g.FillRoundGradient({ bx, y + 23, std::max(6.f, bw * shown), 6 }, 3, bc, LerpColor(bc, ui.pal.accent2, 0.35f), false);
            ui.g.Text(right, { r.r() - 20 - rw, y + 1, rw, 18 }, 12.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.g.Text(pct, { r.r() - 20 - rw, y + 18, rw, 16 }, 11.f, frac >= 0.85f ? bc : ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
            ui.AccText(MakeId("dr-vol", (uint64_t)d.number * 64 + v.letter), { r.x + 20, y, r.w - 40, 34 }, letter + L" " + name + L", " + right + L", " + pct);
            y += 40;
        }
        // Health reasons, then this run's results for the disk.
        if (!as.reasons.empty() || std::any_of(results_.begin(), results_.end(), [&](const Res& x) { return x.disk == d.number; })) {
            ui.g.FillRect({ r.x + 20, y + 2, r.w - 40, 1 }, WithAlpha(ui.pal.textFaint, 0.2f));
            y += 8;
        }
        auto line = [&](wchar_t icon, D2D1_COLOR_F c, const std::wstring& text, Id id) {
            ui.g.Icon(icon, { r.x + 20, y, 18, 20 }, 11.5f, c);
            ui.g.Text(text, { r.x + 44, y, r.w - 64, 20 }, 12.f, ui.pal.textDim);
            ui.AccText(id, { r.x + 20, y, r.w - 40, 20 }, text);
            y += 20;
        };
        for (size_t k = 0; k < as.reasons.size(); ++k)
            line(Glyph::Warning, as.state == State::Bad ? ui.pal.err : ui.pal.warn, T(as.reasons[k]), MakeId("dr-why", (uint64_t)d.number * 64 + k));
        size_t k = 0;
        for (auto& x : results_) {
            if (x.disk != d.number) continue;
            wchar_t ic = x.tone == Tone::Ok ? Glyph::Check : x.tone == Tone::Info ? Glyph::Info : x.tone == Tone::Warn ? Glyph::Warning : Glyph::Error;
            D2D1_COLOR_F c = x.tone == Tone::Ok ? ui.pal.ok : x.tone == Tone::Info ? ui.pal.accent2 : x.tone == Tone::Warn ? ui.pal.warn : ui.pal.err;
            line(ic, c, Show(x.text), MakeId("dr-res", (uint64_t)d.number * 256 + k++));
        }
    }

    // Asks before anything that takes a volume offline; Windows' own volume is only scheduled.
    void DrawRepairAsk(Ui& ui, const RectF& area) {
        float t = ui.Anim(MakeId("dr-ask-in"), 1.f, 12.f);
        ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        std::wstring now, later;
        bool risky = false;
        for (auto& it : repairs_) {
            std::wstring& list = it.v.system || it.offline ? later : now;
            list += (list.empty() ? L"" : L", ") + std::wstring(1, it.v.letter);   // the pattern adds the colon
            for (auto& d : disks_) if (d.number == it.disk && Drives::Assess(d.kind, d.h).state == State::Bad) risky = true;
        }
        std::vector<std::wstring> body;
        if (!now.empty()) body.push_back(Lang::Fmt(T(L"{0}: se repara ahora. Durante unos segundos no se podrá usar; cierra los archivos abiertos en esa unidad."), { now }));
        if (!later.empty()) body.push_back(Lang::Fmt(T(L"{0}: se reparará en el próximo reinicio. Leaf Core no reiniciará el equipo."), { later }));
        if (risky) body.push_back(T(L"Una de estas unidades muestra señales de fallo: haz una copia de seguridad antes de reparar."));
        body.push_back(T(L"No se borra ni se formatea nada."));
        float cw = std::min(560.f, area.w - 48), bodyH = 0;
        for (auto& s : body) bodyH += (ui.g.MeasureText(s, 13.f) > cw - 48 ? 38.f : 20.f) + 6;
        float chh = 84 + bodyH + 76;
        RectF c{ area.x + (area.w - cw) / 2, area.y + (area.h - chh) / 2 + 12 * (1 - t), cw, chh };
        ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 24.f);
        D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
        ui.g.FillRound(c, 16, solid);
        ui.g.FillRound(c, 16, ui.pal.surfaceHi);
        ui.g.StrokeRound(c, 16, ui.pal.stroke);
        ui.g.FillEllipse(c.x + 44, c.y + 46, 20, 20, WithAlpha(ui.pal.warn, 0.16f));
        ui.g.Icon(Glyph::Repair, { c.x + 24, c.y + 26, 40, 40 }, 15.f, ui.pal.warn);
        std::wstring title = T(L"¿Reparar las unidades con errores?");
        std::wstring sub = T(L"El análisis encontró errores en el sistema de archivos.");
        ui.g.Text(title, { c.x + 78, c.y + 22, c.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(sub, { c.x + 78, c.y + 48, c.w - 100, 18 }, 12.5f, ui.pal.textFaint);
        float y = c.y + 84;
        std::wstring all;
        for (auto& s : body) {
            float hh = ui.g.MeasureText(s, 13.f) > cw - 48 ? 38.f : 20.f;
            ui.g.Text(s, { c.x + 24, y, c.w - 48, hh }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
            y += hh + 6; all += s + L" ";
        }
        ui.AccText(MakeId("dr-ask-t"), c, title);
        ui.AccHelp(sub + L" " + all);
        std::wstring yesL = T(L"Reparar"), noL = T(L"Omitir");
        float bw = std::max(ui.g.MeasureText(yesL, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(noL, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
        RectF yes{ c.r() - 24 - bw, c.b() - 60, bw, 38 }, no{ yes.x - 10 - bw, yes.y, bw, 38 };
        if (ui.Button(MakeId("dr-ask-no"), no, noL, BtnStyle::Secondary, true, 0)) { auto r = std::move(repairs_); repairs_.clear(); RunPhases(std::move(r), false); }
        else if (ui.Button(MakeId("dr-ask-yes"), yes, yesL, BtnStyle::Primary, true, Glyph::Repair)) { auto r = std::move(repairs_); repairs_.clear(); RunPhases(std::move(r), true); }
        ui.g.SetOpacity(o);
    }
};

}

std::unique_ptr<Page> MakeDrivesPage() { return std::make_unique<DrivesPage>(); }
