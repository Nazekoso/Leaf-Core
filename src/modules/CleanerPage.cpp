#include "../core/Host.h"
#include "../core/Sys.h"
#include "../ui/Ui.h"
#include "CleanerEngine.h"

namespace {

enum class St { Idle, Waiting, Running, Done, Partial, Failed, NeedAdmin, Opened };

struct Op {
    const wchar_t* title;
    const wchar_t* subtitle;
    wchar_t glyph;
    const wchar_t* command;   // original BAT line(s), shown only in the "!" tooltip
    bool selected;
    bool needsAdmin;
    St st = St::Idle;
    Cleaner::Stats stats;
    std::wstring detail, detail2;
};

std::wstring StatsLine(const Cleaner::Stats& s) {
    std::wstring t = FormatCount(s.deleted) + (s.deleted == 1 ? L" archivo eliminado" : L" archivos eliminados");
    if (s.bytes) t += L"  \x00B7  " + FormatBytes(s.bytes) + L" liberados";
    return t;
}

std::wstring FailLine(const Cleaner::Stats& s) {
    std::wstring t;
    auto add = [&](uint64_t n, const wchar_t* one, const wchar_t* many) {
        if (!n) return;
        if (!t.empty()) t += L"  \x00B7  ";
        t += FormatCount(n) + (n == 1 ? one : many);
    };
    add(s.inUse, L" en uso", L" en uso");
    add(s.denied, L" sin permiso", L" sin permiso");
    add(s.otherFailed, L" con error", L" con error");
    if (!t.empty()) t = L"No se pudieron eliminar: " + t;
    return t;
}

class CleanerPage : public Page {
public:
    CleanerPage() {
        std::wstring ut = Cleaner::UserTempPath(), wt = Cleaner::WindowsTempPath();
        sub_[0] = ut; sub_[1] = wt;
        ops_[0] = { L"Temporales del usuario", sub_[0].c_str(), Glyph::Folder,
            L"del C:\\Users\\%username%\\AppData\\Local\\Temp /f /s /q\nrd C:\\Users\\%username%\\AppData\\Local\\Temp /s /q", true, false };
        ops_[1] = { L"Temporales de Windows", sub_[1].c_str(), Glyph::Windows,
            L"del c:\\Windows\\Temp /f /s /q\nrd c:\\Windows\\Temp /s /q", true, true };
        ops_[2] = { L"Papelera de reciclaje", L"Todas las unidades, sin confirmación", Glyph::Delete,
            L"PowerShell.exe -NoProfile -Command Clear-RecycleBin -Confirm:$false", true, false };
        ops_[3] = { L"Liberador de espacio (Cleanmgr)", L"Se abre al terminar las demás limpiezas", Glyph::Gear,
            L"PowerShell.exe -NoProfile -Command Cleanmgr", false, false };
        // Automated UI tests point both folders at a sandbox and leave the real recycle bin unselected.
        wchar_t test[MAX_PATH];
        if (GetEnvironmentVariableW(L"WT_TEST_TEMP_ROOT", test, MAX_PATH)) {
            sub_[0] = std::wstring(test) + L"\\u\\Temp"; sub_[1] = std::wstring(test) + L"\\w\\Temp";
            ops_[0].subtitle = sub_[0].c_str(); ops_[1].subtitle = sub_[1].c_str();
            ops_[2].selected = false;
        }
    }

    bool Busy() const override { return running_; }
    const wchar_t* BusyText() const override { return L"Limpieza de archivos temporales"; }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 28 };
        ui.g.Text(L"Limpieza", { a.x, a.y, a.w, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(L"Elimina archivos temporales y libera espacio en disco.", { a.x, a.y + 36, a.w, 20 }, 13.f, ui.pal.textFaint);

        const float cardH = 96, gap = 14;
        float gridH = cardH * 2 + gap;
        // Hero + status + grid form one block, centered (slightly high) in the free space.
        float availTop = a.y + 66, availH = a.b() - availTop;
        float R = std::clamp((availH - gridH - 110) / 2.f, 58.f, 96.f);
        float blockH = 14 + 2 * R + 22 + 22 + 28 + gridH;
        float top = availTop + std::max(0.f, (availH - blockH) * 0.4f);
        float cx = a.x + a.w / 2, cy = top + 14 + R;
        DrawHero(ui, cx, cy, R);

        // Status / summary line under the hero.
        RectF stat{ a.x, cy + R + 22, a.w, 22 };
        if (running_) {
            ui.g.Text(phase_, stat, 13.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Center);
        } else if (finished_) {
            float t = ui.Anim(MakeId("cl-sum"), 1.f, 6.f);
            float o = ui.g.Opacity();
            ui.g.SetOpacity(o * t);
            std::wstring s = summary_;
            float tw = ui.g.MeasureText(s, 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            float x0 = cx - (tw + 26) / 2;
            ui.g.Icon(summaryOk_ ? Glyph::Check : Glyph::Warning, { x0, stat.y, 18, stat.h }, 14.f, summaryOk_ ? ui.pal.ok : ui.pal.warn);
            ui.g.Text(s, { x0 + 26, stat.y + 4 * (1 - t), tw + 4, stat.h }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.SetOpacity(o);
        } else if (!AnySelected()) {
            ui.g.Text(L"Selecciona al menos una opción para limpiar.", stat, 13.f, ui.pal.warn, DWRITE_FONT_WEIGHT_NORMAL, Align::Center);
        }

        // Option cards, 2 x 2.
        float gy = stat.b() + 28;
        float cw = (a.w - gap) / 2;
        for (int i = 0; i < 4; ++i) {
            RectF r{ a.x + (i % 2) * (cw + gap), gy + (i / 2) * (cardH + gap), cw, cardH };
            // Staggered entrance.
            float e = ui.Anim(MakeId("cl-in", i), entered_ ? 1.f : 0.f, 9.f - i * 1.2f);
            float o = ui.g.Opacity();
            ui.g.SetOpacity(o * e);
            ui.g.dc()->SetTransform(D2D1::Matrix3x2F::Translation(0, 10 * (1 - e)) * CurrentTransform(ui));
            DrawCard(ui, i, r);
            ui.g.dc()->SetTransform(CurrentTransform(ui));
            ui.g.SetOpacity(o);
        }
        entered_ = true;
    }

private:
    Op ops_[4];
    std::wstring sub_[2];
    bool running_ = false, finished_ = false, entered_ = false, summaryOk_ = true;
    std::wstring phase_, summary_;
    D2D1_MATRIX_3X2_F base_ = D2D1::Matrix3x2F::Identity();
    bool baseValid_ = false;

    D2D1_MATRIX_3X2_F CurrentTransform(Ui& ui) {
        // The host applies a page-transition transform; nest our own on top of it.
        if (!baseValid_) { ui.g.dc()->GetTransform(&base_); baseValid_ = true; }
        return base_;
    }

    bool AnySelected() const { for (auto& o : ops_) if (o.selected) return true; return false; }

    void DrawHero(Ui& ui, float cx, float cy, float R) {
        baseValid_ = false;
        Id id = MakeId("cl-hero");
        bool enabled = !running_ && AnySelected();
        float dx = ui.mx - cx, dy = ui.my - cy;
        bool hov = enabled && dx * dx + dy * dy <= R * R;
        if (hov) ui.wantHand = true;
        bool focused = ui.Focusable(id);
        static bool armed = false;
        if (hov && ui.pressed) armed = true;
        bool clicked = (hov && ui.released && armed) || (enabled && ui.FocusActivated(id));
        if (ui.released || !ui.mouseDown) { if (ui.released) armed = false; }
        float h = ui.Anim(id, hov ? 1.f : 0.f, 10.f);
        float p = ui.Anim(id + 1, (hov && ui.mouseDown && armed) ? 1.f : 0.f, 24.f);
        float run = ui.Anim(id + 2, running_ ? 1.f : 0.f, 6.f);
        float en = ui.Anim(id + 3, enabled || running_ ? 1.f : 0.f, 8.f);
        float breathe = 0.5f + 0.5f * sinf((float)ui.time * 2.2f);
        if (running_) ui.KeepAnimating();

        float s = (1.f + 0.035f * h - 0.04f * p) * (1.f - 0.04f * run);
        float r = R * s;
        float o = ui.g.Opacity();

        // Glow halo (stronger on hover, breathing while running).
        ui.g.RadialGlow(cx, cy + R * 0.12f, r * 1.75f, r * 1.6f, WithAlpha(ui.pal.accent, (0.28f + 0.22f * h + 0.2f * run * breathe) * en));
        ui.g.RadialGlow(cx + r * 0.5f, cy + r * 0.4f, r * 1.2f, r * 1.1f, WithAlpha(ui.pal.accent2, (0.18f + 0.12f * h) * en));

        // Outer track ring + activity arc.
        ui.g.StrokeEllipse(cx, cy, r + 12, r + 12, WithAlpha(ui.pal.text, 0.07f), 2.f);
        if (run > 0.01f) {
            ui.g.SetOpacity(o * run);
            float start = fmodf((float)ui.time * 220.f, 360.f);
            float sweep = 70.f + 90.f * breathe;
            ui.g.Arc(cx, cy, r + 12, start, sweep, ui.pal.accent2, 3.f);
            ui.g.Arc(cx, cy, r + 12, start + 180.f, sweep * 0.6f, ui.pal.accent, 3.f);
            ui.g.SetOpacity(o);
        }

        // Disc.
        ui.g.SetOpacity(o * (0.45f + 0.55f * en));
        RectF d{ cx - r, cy - r, 2 * r, 2 * r };
        ui.g.SoftShadow(d, r, WithAlpha(ui.pal.accent, 0.35f), 14.f);
        D2D1_COLOR_F c1 = LerpColor(ui.pal.accent, ui.pal.accent3, 0.15f + 0.1f * h);
        D2D1_COLOR_F c2 = LerpColor(ui.pal.accent2, ui.pal.accent, 0.25f * run);
        ui.g.FillRoundGradient(d, r, c1, c2);
        ui.g.RadialGlow(cx - r * 0.18f, cy - r * 0.48f, r * 0.75f, r * 0.42f, Rgba(0xFFFFFF, 0.22f + 0.08f * h));
        ui.g.StrokeRound(d, r, Rgba(0xFFFFFF, 0.25f), 1.2f);

        D2D1_COLOR_F fg = Rgba(0xFFFFFF);
        float ts = std::clamp(R / 88.f, 0.75f, 1.1f);
        if (running_) {
            ui.Spinner(cx, cy - 18 * ts, 13 * ts, fg, 2.5f);
            ui.g.Text(L"LIMPIANDO", { cx - r, cy + 6 * ts, 2 * r, 22 * ts }, 15.f * ts, fg, DWRITE_FONT_WEIGHT_BOLD, Align::Center);
        } else {
            ui.g.Icon(Glyph::Sparkle, { cx - 20, cy - 40 * ts, 40, 30 * ts }, 24.f * ts, fg);
            ui.g.Text(L"INICIAR", { cx - r, cy - 4 * ts, 2 * r, 22 * ts }, 16.f * ts, fg, DWRITE_FONT_WEIGHT_BOLD, Align::Center);
            ui.g.Text(L"LIMPIEZA", { cx - r, cy + 17 * ts, 2 * r, 22 * ts }, 16.f * ts, fg, DWRITE_FONT_WEIGHT_BOLD, Align::Center);
        }
        ui.g.SetOpacity(o);
        if (focused) ui.FocusRing(d, r);
        if (clicked && enabled) Start();
    }

    void DrawCard(Ui& ui, int i, const RectF& r) {
        Op& op = ops_[i];
        Id id = MakeId("cl-card", i);
        bool hov = ui.Hover(r);
        float h = ui.Anim(id, hov ? 1.f : 0.f, 14.f);
        float selA = ui.Anim(id + 1, op.selected ? 1.f : 0.f, 12.f);
        ui.Card(r, 14, h);
        // Selected cards get a faint accent wash and edge.
        if (selA > 0.01f) {
            ui.g.FillRoundGradient(r, 14, WithAlpha(ui.pal.accent, 0.07f * selA), WithAlpha(ui.pal.accent2, 0.02f * selA));
            ui.g.StrokeRoundGradient(r, 14, WithAlpha(ui.pal.accent, 0.45f * selA), WithAlpha(ui.pal.accent2, 0.15f * selA), 1.f);
        }

        // Layout: [checkbox] [icon chip] [text block, vertically centered] ... [status/action] [!]
        const float cy = r.y + r.h / 2;
        RectF box{ r.x + 20, cy - 10, 20, 20 };
        bool sel = op.selected;
        if (ui.Checkbox(MakeId("cl-chk", i), box, sel, !running_, &r)) op.selected = sel;

        RectF chip{ r.x + 56, cy - 20, 40, 40 };
        ui.g.FillRoundGradient(chip, 11, WithAlpha(ui.pal.accent, 0.20f + 0.1f * selA), WithAlpha(ui.pal.accent2, 0.14f + 0.1f * selA));
        ui.g.Icon(op.glyph, chip, 17.f, LerpColor(ui.pal.textDim, ui.pal.accent, selA));

        // "!" badge: fixed position, right edge, vertically centered, independent of the title length.
        const float badgeX = r.r() - 20 - 9;
        ui.InfoBadge(MakeId("cl-info", i), badgeX, cy, op.command, true);
        float rightLimit = badgeX - 9 - 14;   // nothing on the left may cross this

        // Status pill or admin action, to the left of the badge.
        bool needAdminAction = op.st == St::NeedAdmin || (op.needsAdmin && !Host::IsAdmin() && op.selected && op.st == St::Idle);
        std::wstring pill; D2D1_COLOR_F pc = ui.pal.textFaint;
        switch (op.st) {
        case St::Waiting: pill = L"En cola"; pc = ui.pal.textDim; break;
        case St::Running: pill = L"En curso"; pc = ui.pal.accent2; break;
        case St::Done: pill = L"Completado"; pc = ui.pal.ok; break;
        case St::Partial: pill = L"Con omisiones"; pc = ui.pal.warn; break;
        case St::Failed: pill = L"Error"; pc = ui.pal.err; break;
        case St::Opened: pill = L"Abierto"; pc = ui.pal.ok; break;
        default: if (op.needsAdmin && !Host::IsAdmin() && !needAdminAction) pill = L"Requiere admin"; break;
        }
        if (needAdminAction) {
            const float bw = 178;
            if (ui.Button(MakeId("cl-elev", i), { rightLimit - bw, cy - 15, bw, 30 }, L"Reiniciar como admin", BtnStyle::Secondary, !running_, Glyph::Shield))
                Host::RestartAsAdmin(PageCleaner);
            rightLimit -= bw + 12;
        } else if (!pill.empty()) {
            float pw = ui.g.MeasureText(pill, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 20;
            float t = ui.Anim(MakeId("cl-pill", i * 16 + (int)op.st), 1.f, 10.f);
            float o = ui.g.Opacity();
            ui.g.SetOpacity(o * t);
            ui.Pill({ rightLimit - pw, cy - 11, pw, 22 }, pill, pc);
            ui.g.SetOpacity(o);
            rightLimit -= pw + 12;
        }

        // Text block: title + subtitle (+ result lines), centered as a whole, left-aligned.
        std::wstring l3, l4; D2D1_COLOR_F c3 = ui.pal.textDim, c4 = ui.pal.warn;
        if (op.st == St::Running) l3 = op.stats.deleted ? StatsLine(op.stats) : std::wstring(L"Analizando contenido...");
        else if (needAdminAction) { l3 = op.st == St::NeedAdmin ? L"Omitido: requiere administrador." : L"Requiere administrador."; c3 = ui.pal.warn; }
        else if (!op.detail.empty()) { l3 = op.detail; l4 = op.detail2; if (op.st == St::Failed) c4 = ui.pal.err; }
        const float tx = chip.r() + 16, tw = std::max(40.f, rightLimit - tx);
        float blockH = 38.f + (l3.empty() ? 0.f : 19.f) + (l4.empty() ? 0.f : 18.f);
        float ty = cy - blockH / 2;
        ui.g.Text(op.title, { tx, ty, tw, 20 }, 14.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(op.subtitle, { tx, ty + 20, tw, 18 }, 12.f, ui.pal.textFaint);
        if (!l3.empty()) {
            float t = op.st == St::Running || needAdminAction ? 1.f : ui.Anim(MakeId("cl-res", i * 8 + (int)op.st), 1.f, 8.f);
            float o = ui.g.Opacity();
            ui.g.SetOpacity(o * t);
            ui.g.Text(l3, { tx, ty + 38, tw, 18 }, 12.5f, c3);
            if (!l4.empty()) ui.g.Text(l4, { tx, ty + 57, tw, 18 }, 12.f, c4);
            ui.g.SetOpacity(o);
        }
        if (op.st == St::Running) ui.Indeterminate({ r.x + 18, r.b() - 8, r.w - 36, 3 }, ui.pal.accent);
    }

    void Start() {
        running_ = true; finished_ = false;
        phase_ = L"Preparando limpieza...";
        bool sel[4];
        for (int i = 0; i < 4; ++i) {
            sel[i] = ops_[i].selected;
            ops_[i].stats = {}; ops_[i].detail.clear(); ops_[i].detail2.clear();
            ops_[i].st = sel[i] ? St::Waiting : St::Idle;
        }
        std::wstring paths[2] = { sub_[0], sub_[1] };
        bool admin = Host::IsAdmin();
        std::thread([this, sel0 = sel[0], sel1 = sel[1], sel2 = sel[2], sel3 = sel[3], p0 = paths[0], p1 = paths[1], admin] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            std::atomic<bool> cancel{ false };
            uint64_t totalBytes = 0, totalFiles = 0;
            bool allOk = true;
            auto folder = [&](int i, const std::wstring& path, const wchar_t* phase) {
                Host::Post([this, i, phase] { ops_[i].st = St::Running; phase_ = phase; });
                Cleaner::Stats st = Cleaner::CleanFolderContents(path, cancel, [this, i](const Cleaner::Stats& s) {
                    Host::Post([this, i, s] { ops_[i].stats = s; });
                });
                totalBytes += st.bytes; totalFiles += st.deleted;
                St res;
                std::wstring d, d2;
                if (st.rootUnreadable) {
                    res = St::Failed;
                    d = st.rootError == ERROR_ACCESS_DENIED ? L"Acceso denegado a la carpeta." : L"No se pudo abrir la carpeta.";
                    if (st.rootError == ERROR_PATH_NOT_FOUND || st.rootError == ERROR_FILE_NOT_FOUND) d = L"La carpeta no existe o no es una carpeta Temp válida.";
                } else {
                    res = st.failed() ? St::Partial : St::Done;
                    d = StatsLine(st);
                    d2 = FailLine(st);
                    if (st.otherFailed && !st.errors.empty()) d2 += L"  (" + st.errors.front() + L")";
                }
                if (res != St::Done) allOk = false;
                Host::Post([this, i, st, res, d, d2] { ops_[i].stats = st; ops_[i].st = res; ops_[i].detail = d; ops_[i].detail2 = d2; });
            };
            if (sel0) folder(0, p0, L"Eliminando archivos temporales del usuario...");
            if (sel1) {
                if (!admin) { allOk = false; Host::Post([this] { ops_[1].st = St::NeedAdmin; }); }
                else folder(1, p1, L"Eliminando archivos temporales de Windows...");
            }
            if (sel2) {
                Host::Post([this] { ops_[2].st = St::Running; phase_ = L"Vaciando la papelera de reciclaje..."; });
                Cleaner::BinResult b = Cleaner::EmptyRecycleBin();
                St res = St::Done; std::wstring d, d2;
                if (b.wasEmpty) d = L"La papelera ya estaba vacía.";
                else if (SUCCEEDED(b.hr)) {
                    d = FormatCount((uint64_t)b.items) + (b.items == 1 ? L" elemento eliminado" : L" elementos eliminados") + L"  \x00B7  " + FormatBytes((uint64_t)b.bytes) + L" liberados";
                    totalBytes += (uint64_t)b.bytes; totalFiles += (uint64_t)b.items;
                } else {
                    res = b.items ? St::Partial : St::Failed; allOk = false;
                    wchar_t hx[48]; swprintf_s(hx, L"No se pudo vaciar por completo (0x%08X).", (unsigned)b.hr);
                    d = b.items ? FormatCount((uint64_t)b.items) + L" elementos eliminados" : L"No se eliminó ningún elemento.";
                    d2 = hx;
                    totalBytes += (uint64_t)std::max<int64_t>(0, b.bytes); totalFiles += (uint64_t)std::max<int64_t>(0, b.items);
                }
                Host::Post([this, res, d, d2] { ops_[2].st = res; ops_[2].detail = d; ops_[2].detail2 = d2; });
            }
            if (sel3) {
                Host::Post([this] { ops_[3].st = St::Running; phase_ = L"Abriendo el Liberador de espacio..."; });
                DWORD err = 0;
                bool ok = Cleaner::LaunchCleanmgr(&err);
                if (!ok) allOk = false;
                Host::Post([this, ok, err] {
                    ops_[3].st = ok ? St::Opened : St::Failed;
                    ops_[3].detail = ok ? L"Cleanmgr se ha abierto en su propia ventana." : L"No se pudo abrir Cleanmgr.";
                    if (!ok) { wchar_t b[40]; swprintf_s(b, L"Código de error %lu", err); ops_[3].detail2 = b; }
                });
            }
            Host::Post([this, totalBytes, totalFiles, allOk] {
                running_ = false; finished_ = true; summaryOk_ = allOk;
                summary_ = totalBytes ? L"Se liberaron " + FormatBytes(totalBytes) + L"  \x00B7  " + FormatCount(totalFiles) + L" elementos eliminados"
                                      : (totalFiles ? FormatCount(totalFiles) + L" elementos eliminados" : L"No había nada que eliminar");
                if (!allOk) summary_ += L"  \x00B7  revisa los detalles";
            });
            CoUninitialize();
        }).detach();
    }
};

}

std::unique_ptr<Page> MakeCleanerPage() { return std::make_unique<CleanerPage>(); }
