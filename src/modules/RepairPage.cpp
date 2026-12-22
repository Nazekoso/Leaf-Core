#include "../core/Host.h"
#include "../core/Settings.h"
#include "../core/Sys.h"
#include "AdviceUi.h"
#include "FixesView.h"

namespace {

enum class St { Idle, Waiting, Running, Done, Failed };

struct Step {
    const wchar_t* title;
    const wchar_t* desc;
    const wchar_t* command;   // shown in the "!" tooltip
    const wchar_t* exe;       // in System32
    const wchar_t* args;
    const wchar_t* phase;
    wchar_t glyph;
    St st = St::Idle;
    float progress = -1;      // real percentage reported by the tool, or -1
    std::wstring line;        // latest status line from the tool
    LazyText result;          // built when shown, so it follows a language change
    Advice::State adv = Advice::State::RepairDism;   // what to do about it, when it failed
};

bool IsBarLine(const std::wstring& s) {
    // DISM's "[=====  20.0%  ]" bars and similar carry no text worth showing.
    size_t letters = 0;
    for (wchar_t c : s) if (iswalpha(c)) ++letters;
    return letters < 3;
}

std::wstring Clean(std::wstring s) {
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}

class RepairPage : public Page {
public:
    RepairPage() {
        view_ = Settings::Get(L"repairView") == L"fixes" ? 1 : 0;   // kept so a restart as administrator comes back here
        steps_[0] = { L"Comprobador de archivos del sistema", L"Examina los archivos protegidos de Windows y repara los dañados.",
                      L"sfc /scannow", L"sfc.exe", L"/scannow", L"Comprobando archivos del sistema...", Glyph::Scan };
        steps_[1] = { L"DISM \x00B7 CheckHealth", L"Comprueba si la imagen de Windows está marcada como dañada.",
                      L"DISM /Online /Cleanup-Image /CheckHealth", L"dism.exe", L"/Online /Cleanup-Image /CheckHealth", L"Comprobando Windows...", Glyph::Health };
        steps_[2] = { L"DISM \x00B7 ScanHealth", L"Analiza a fondo el almacén de componentes en busca de daños.",
                      L"DISM /Online /Cleanup-Image /ScanHealth", L"dism.exe", L"/Online /Cleanup-Image /ScanHealth", L"Analizando la imagen del sistema...", Glyph::Shield };
        steps_[3] = { L"DISM \x00B7 RestoreHealth", L"Repara la imagen del sistema (puede usar Windows Update).",
                      L"DISM /Online /Cleanup-Image /RestoreHealth", L"dism.exe", L"/Online /Cleanup-Image /RestoreHealth", L"Reparando imagen del sistema...", Glyph::Repair };
    }

    bool Busy() const override { return running_ || fixes_.Busy(); }
    const wchar_t* BusyText() const override { return fixes_.Busy() ? L"Arreglo de Windows" : L"Reparación de Windows (SFC / DISM)"; }
    void OnShow() override { fixes_.OnShow(); }
    bool OnEscape() override { return box_.Escape() || fixes_.OnEscape(); }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 24 };
        bool admin = Host::IsAdmin();
        ui.g.Text(T(L"Reparar Windows"), { a.x, a.y, a.w - 260, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.AccText(MakeId("rp-title"), { a.x, a.y, a.w - 260, 36 }, T(L"Reparar Windows"));
        // Two views: the full SFC / DISM repair and the fixes for specific problems.
        const bool live = !fixes_.Modal() && !box_.Open();
        float segW = 0;
        int pick = ui.Segmented(MakeId("rp-view"), a.x, a.y + 40, 34, { { T(L"Reparación completa"), Glyph::Repair }, { T(L"Arreglos"), Glyph::Health } }, view_, live, &segW);
        if (pick >= 0 && pick != view_) { view_ = pick; Settings::Set(L"repairView", view_ ? L"fixes" : L""); if (view_) fixes_.OnShow(); }
        RectF hint{ a.x + segW + 16, a.y + 40, a.w - segW - 16 - (view_ ? 0 : 252), 34 };
        std::wstring sub = view_ ? T(L"Elige lo que falla. Cada arreglo explica qué cambia y pide confirmación.")
                         : running_ ? Show(phase_) : std::wstring(T(L"Cuatro comprobaciones en orden, cada una espera a que termine la anterior."));
        if (hint.w > 170) ui.g.Text(sub, hint, 12.f, running_ && !view_ ? ui.pal.textDim : ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, true, true);
        if (running_ && !view_) ui.AccText(MakeId("rp-phase"), hint, Show(phase_));
        if (view_) {
            fixes_.Draw(ui, { a.x, a.y + 86, a.w, a.h - 86 }, live && !running_);
            fixes_.DrawAsk(ui, area);
            return;
        }
        RectF btn{ a.r() - 236, a.y + 6, 236, 46 };
        if (ui.Button(MakeId("rp-go"), btn, T(running_ ? L"REPARANDO..." : L"REPARAR WINDOWS"), BtnStyle::Primary, live && !running_ && admin && !fixes_.Busy(), Glyph::Repair))
            Start();

        float y = a.y + 86;
        if (!admin) {
            RectF b{ a.x, y, a.w, 58 };
            ui.Card(b, 12, 0);
            ui.g.FillRound(b, 12, WithAlpha(ui.pal.warn, 0.08f));
            ui.g.Icon(Glyph::Shield, { b.x + 14, b.y, 28, b.h }, 18.f, ui.pal.warn);
            ui.g.Text(T(L"SFC y DISM necesitan permisos de administrador."), { b.x + 52, b.y + 10, b.w - 300, 20 }, 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            std::wstring note = T(L"Leaf Core se volverá a abrir con elevación (UAC) en esta misma pantalla.");
            if (ui.g.MeasureText(note, 12.f) > b.w - 300) note = T(L"Se volverá a abrir con elevación (UAC) aquí mismo.");   // narrow window
            ui.g.Text(note, { b.x + 52, b.y + 30, b.w - 300, 18 }, 12.f, ui.pal.textFaint);
            ui.AccText(MakeId("rp-admin"), b, T(L"SFC y DISM necesitan permisos de administrador."));
            ui.AccHelp(T(L"Leaf Core se volverá a abrir con elevación (UAC) en esta misma pantalla."));
            if (ui.Button(MakeId("rp-elev"), { b.r() - 228, b.y + 12, 214, 34 }, T(L"Reiniciar como administrador"), BtnStyle::Secondary, true, Glyph::Shield))
                Host::RestartAsAdmin(PageRepair);
            y += 72;
        } else if (finished_) {
            RectF b{ a.x, y, a.w, 46 };
            float t = ui.Anim(MakeId("rp-sum"), 1.f, 6.f);
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
            D2D1_COLOR_F c = failures_ ? ui.pal.warn : ui.pal.ok;
            ui.g.FillRound(b, 12, WithAlpha(c, 0.10f));
            ui.g.StrokeRound(b, 12, WithAlpha(c, 0.3f));
            ui.g.Icon(failures_ ? Glyph::Warning : Glyph::Check, { b.x + 12, b.y, 28, b.h }, 16.f, c);
            ui.g.Text(Show(summary_), { b.x + 48, b.y, b.w - 60, b.h }, 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.AccText(MakeId("rp-sum-t"), b, Show(summary_));
            ui.g.SetOpacity(o);
            y += 60;
        }

        float avail = a.b() - y;
        float gap = 10, ch = std::clamp((avail - 3 * gap) / 4, 70.f, 94.f);   // 70 = tallest text block + margins
        // Timeline connector behind the step markers.
        float lx = a.x + 38;
        ui.g.Line(lx, y + ch / 2, lx, y + 3 * (ch + gap) + ch / 2, WithAlpha(ui.pal.text, 0.08f), 2.f);
        for (int i = 0; i < 4; ++i) {
            RectF r{ a.x, y + i * (ch + gap), a.w, ch };
            float e = ui.Anim(MakeId("rp-in", i), entered_ ? 1.f : 0.f, 9.f - i * 1.3f);
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * e);
            DrawStep(ui, i, r, lx);
            ui.g.SetOpacity(o);
        }
        entered_ = true;
        if (box_.Open()) {
            const int i = box_.item;
            if (box_.Draw(ui, area, "rp-fx", PageRepair, T(steps_[i].title), Show(steps_[i].result), steps_[i].adv, !running_ && admin && !fixes_.Busy(), 0, L"",
                          Sys::WindowsDir() + (i ? L"\\Logs\\DISM\\dism.log" : L"\\Logs\\CBS\\CBS.log")) == Advice::Retry) Start(i);
        }
    }

private:
    Step steps_[4];
    FixesView fixes_;
    AdviceBox box_;           // the step whose failure is being explained
    int view_ = 0;            // 0 full repair, 1 fixes
    bool running_ = false, finished_ = false, entered_ = false;
    int failures_ = 0;
    LazyText phase_, summary_;

    void DrawStep(Ui& ui, int i, const RectF& r, float lx) {
        Step& s = steps_[i];
        bool active = s.st == St::Running;
        float act = ui.Anim(MakeId("rp-act", i), active ? 1.f : 0.f, 8.f);
        ui.Card(r, 14, act * 0.6f);
        if (act > 0.01f) ui.g.StrokeRoundGradient(r, 14, WithAlpha(ui.pal.accent, 0.6f * act), WithAlpha(ui.pal.accent2, 0.3f * act), 1.2f);

        // Marker.
        float cy = r.y + r.h / 2, R = 18;
        D2D1_COLOR_F mc = s.st == St::Done ? ui.pal.ok : s.st == St::Failed ? ui.pal.err : ui.pal.accent;
        ui.g.FillEllipse(lx, cy, R, R, LerpColor(ui.pal.surfaceHi, WithAlpha(mc, 0.18f), s.st == St::Idle || s.st == St::Waiting ? 0.f : 1.f));
        if (active) {
            ui.g.RadialGlow(lx, cy, R * 2.2f, R * 2.2f, WithAlpha(ui.pal.accent, 0.25f));
            ui.Spinner(lx, cy, R - 1, ui.pal.accent, 2.5f);
            ui.g.Icon(s.glyph, { lx - R, cy - R, 2 * R, 2 * R }, 13.f, ui.pal.accent);
        } else if (s.st == St::Done) ui.g.Icon(Glyph::Check, { lx - R, cy - R, 2 * R, 2 * R }, 14.f, ui.pal.ok);
        else if (s.st == St::Failed) ui.g.Icon(Glyph::Error, { lx - R, cy - R, 2 * R, 2 * R }, 14.f, ui.pal.err);
        else ui.g.Text(std::to_wstring(i + 1), { lx - R, cy - R, 2 * R, 2 * R }, 14.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);

        float tx = lx + R + 22;
        float right = r.r() - 20;
        const wchar_t* title = T(s.title);
        const wchar_t* desc = T(s.desc);
        std::wstring result = Show(s.result);
        float tw = std::min(ui.g.MeasureText(title, 14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), right - tx - 180);
        float blockH = active ? 56.f : (!result.empty() ? 60.f : 42.f);
        float ty = r.y + (r.h - blockH) / 2;
        ui.g.Text(title, { tx, ty, tw + 2, 22 }, 14.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring pill; D2D1_COLOR_F pc = ui.pal.textFaint;
        switch (s.st) {
        case St::Waiting: pill = T(L"En espera"); pc = ui.pal.textDim; break;
        case St::Running: pill = s.progress >= 0 ? (std::to_wstring((int)s.progress) + L" %") : T(L"En curso"); pc = ui.pal.accent2; break;
        case St::Done: pill = T(L"Correcto"); pc = ui.pal.ok; break;
        case St::Failed: pill = T(L"Con errores"); pc = ui.pal.err; break;
        default: pill = T(L"Pendiente"); break;
        }
        // One text element per step for Narrator: "Paso N: title", status and details as help.
        ui.AccText(MakeId("rp-step", i), r, Lang::Fmt(T(L"Paso {0}: {1}"), { std::to_wstring(i + 1), title }));
        ui.AccHelp(Lang::Fmt(T(L"Estado: {0}"), { pill }) + L". " + (active ? (s.line.empty() ? std::wstring(desc) : s.line) : !result.empty() ? result : std::wstring(desc)));
        ui.InfoBadge(MakeId("rp-info", i), tx + tw + 16, ty + 11, s.command, true, Lang::Fmt(T(L"Comando original del BAT: {0}"), { title }));

        float pw = ui.g.MeasureText(pill, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22;
        if (s.st != St::Failed) ui.Pill({ right - pw, ty, pw, 22 }, pill, pc);
        else if (Dlg::Tag(ui, MakeId("rp-tag", i), { right - pw - 14, ty - 3, pw + 14, 28 }, pill, pc, pill + L": " + title, T(L"Ver qué pasa y las soluciones"), !running_ && !box_.Open())) box_.Show(ui, "rp-fx", i);

        RectF line2{ tx, ty + 24, right - tx, 18 };
        if (active) {
            ui.g.Text(s.line.empty() ? std::wstring(desc) : s.line, line2, 12.5f, ui.pal.textDim);
            RectF bar{ tx, ty + 48, right - tx, 4 };
            if (s.progress >= 0) {
                float shown = ui.Anim(MakeId("rp-prog", i), s.progress / 100.f, 5.f);   // eases between real values
                ui.ProgressBar(bar, shown, ui.pal.accent);
            } else ui.Indeterminate(bar, ui.pal.accent);
        } else if (!result.empty()) {
            ui.g.Text(result, { line2.x, line2.y, line2.w, 36 }, 12.5f, s.st == St::Failed ? ui.pal.err : ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        } else {
            ui.g.Text(desc, line2, 12.5f, ui.pal.textFaint);
        }
    }

    // only: repeats that step alone; the results of the others stay.
    void Start(int only = -1) {
        if (running_ || fixes_.Busy() || !Host::IsAdmin()) return;
        running_ = true; finished_ = false; failures_ = 0;
        for (int i = 0; i < 4; ++i) if (auto& s = steps_[i]; only < 0 || i == only) { s.st = St::Waiting; s.progress = -1; s.line.clear(); s.result = nullptr; }
        std::wstring sys = Sys::WindowsDir() + L"\\System32\\";
        std::thread([this, sys, only] {
            for (int i = 0; i < 4; ++i) {
                if (only >= 0 && i != only) continue;
                const Step& def = steps_[i];   // immutable fields only
                std::wstring exe = sys + def.exe, args = def.args;
                const wchar_t* phase = def.phase;
                Host::Post([this, i, phase] { steps_[i].st = St::Running; phase_ = Lazy(phase); });
                std::wstring lastText;
                uint64_t lastPost = 0;
                auto run = [&](const std::function<void(const std::wstring&, bool)>& line) {
#ifdef WT_TEST_HOOKS
                    // UI tests: WT_TEST_REPAIR_DRYRUN="0,1,3010,-2" gives the exit code of each step (-n: could not start,
                    // error n) and nothing of Windows runs. A step that is repeated succeeds.
                    wchar_t dry[64];
                    if (GetEnvironmentVariableW(L"WT_TEST_REPAIR_DRYRUN", dry, 64)) {
                        line(L"50 %", true); Sleep(400);
                        const wchar_t* p = dry; for (int k = 0; p && k < i; ++k) if ((p = wcschr(p, L',')) != nullptr) ++p;
                        const long long c = only >= 0 || !p ? 0 : wcstoll(p, nullptr, 0);
                        Sys::ProcResult x; x.started = c >= 0; x.startError = c < 0 ? (DWORD)-c : 0; x.exitCode = c > 0 ? (DWORD)c : 0;
                        return x;
                    }
#endif
                    return Sys::Run(exe, args, line);
                };
                auto r = run([&](const std::wstring& raw, bool) {
                    std::wstring l = Clean(raw);
                    if (l.empty()) return;
                    float pct = Sys::ParsePercent(l);
                    if (!IsBarLine(l)) lastText = l;
                    uint64_t now = GetTickCount64();
                    if (now - lastPost < 80 && pct < 0) return;   // throttle UI updates
                    lastPost = now;
                    std::wstring show = IsBarLine(l) ? std::wstring() : l;
                    Host::Post([this, i, pct, show] {
                        if (pct >= 0) steps_[i].progress = pct;
                        if (!show.empty()) steps_[i].line = show;
                    });
                });
                LazyText result;
                bool ok;
                if (!r.started) {
                    ok = false;
                    result = [e = r.startError] { return Lang::Fmt(T(L"No se pudo iniciar (error {0})."), { std::to_wstring(e) }); };
                } else {
                    ok = r.exitCode == 0;
                    wchar_t code[32]; swprintf_s(code, ok ? L"0" : L"%lu (0x%08X)", r.exitCode, r.exitCode);
                    // The tool's own last line is in the Windows language: it is shown as it came.
                    result = [c = std::wstring(code), last = lastText] {
                        std::wstring t = Lang::Fmt(T(L"Código de salida {0}"), { c });
                        if (!last.empty()) t += L"  \x00B7  " + last;
                        return t;
                    };
                }
                const Advice::State adv = Advice::Repair(i > 0, r.started, r.started ? r.exitCode : r.startError);
                // Safe continuation: a failed step is reported, then the next one still runs.
                Host::Post([this, i, ok, result, adv] { steps_[i].st = ok ? St::Done : St::Failed; steps_[i].result = result; steps_[i].adv = adv; steps_[i].progress = -1; });
            }
            Host::Post([this] {
                int failures = 0; for (auto& s : steps_) failures += s.st == St::Failed;
                running_ = false; finished_ = true; failures_ = failures;
                summary_ = failures ? LazyText([failures] { return Lang::Fmt(T(L"Reparación terminada con errores: {0} de 4 operaciones correctas. Revisa los detalles."), { std::to_wstring(4 - failures) }); })
                                    : Lazy(L"Reparación terminada: las 4 operaciones finalizaron correctamente.");
                phase_ = nullptr;
                Host::Announce(Show(summary_));
            });
        }).detach();
    }
};

}

std::unique_ptr<Page> MakeRepairPage() { return std::make_unique<RepairPage>(); }
