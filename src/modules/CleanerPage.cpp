#include "../core/Host.h"
#include "../core/Sys.h"
#include "../ui/Ui.h"
#include "CleanerEngine.h"

namespace {

enum class St { Idle, Waiting, Running, Done, Partial, Failed, NeedAdmin, Opened, Cancelled };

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
    std::wstring note;        // extra detail for Narrator only (e.g. space pending release)
};

// Space of files deleted while another program still had them open is only freed when that
// program closes them, so any total that includes them is marked as approximate.
std::wstring FreedText(uint64_t exact, uint64_t pending) {
    return pending ? FormatBytes(exact + pending) + L" liberados (aprox.)" : FormatBytes(exact) + L" liberados";
}

std::wstring StatsLine(const Cleaner::Stats& s, bool compact = false) {
    std::wstring t = FormatCount(s.deleted) + (s.deleted == 1 ? L" archivo" : L" archivos") + (compact ? L"" : (s.deleted == 1 ? L" eliminado" : L" eliminados"));
    if (s.bytes || s.pendingBytes) t += L"  \x00B7  " + FreedText(s.bytes, s.pendingBytes);
    return t;
}

std::wstring PendingNote(const Cleaner::Stats& s) {
    if (!s.pending) return L"";
    return FormatBytes(s.pendingBytes) + L" de " + FormatCount(s.pending) + (s.pending == 1 ? L" archivo" : L" archivos") +
           L" en uso se liberarán cuando se cierren las aplicaciones que los usan.";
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
#ifdef WT_TEST_HOOKS
        // Automated UI tests point both folders at a sandbox and leave the real recycle bin unselected.
        wchar_t test[MAX_PATH];
        if (GetEnvironmentVariableW(L"WT_TEST_TEMP_ROOT", test, MAX_PATH)) {
            sub_[0] = std::wstring(test) + L"\\u\\Temp"; sub_[1] = std::wstring(test) + L"\\w\\Temp";
            ops_[0].subtitle = sub_[0].c_str(); ops_[1].subtitle = sub_[1].c_str();
            ops_[2].selected = false;
        }
#endif
    }

    bool Busy() const override { return running_; }
    const wchar_t* BusyText() const override { return L"Limpieza de archivos temporales"; }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 28 };
        ui.g.Text(L"Limpieza", { a.x, a.y, a.w, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(L"Elimina archivos temporales y libera espacio en disco.", { a.x, a.y + 36, a.w, 20 }, 13.f, ui.pal.textFaint);

        // Two layouts: hero above a 2x2 grid when there is room, otherwise (short or narrow
        // windows such as 1366x768 at 125 %) hero on the left and the four cards in one column.
        float availTop = a.y + 66, availH = a.b() - availTop;
        const float gap = 14;
        float cwStack = (a.w - gap) / 2;
        bool stacked = cwStack >= 400 && availH >= 14 + 2 * 52 + 72 + 2 * 86 + gap;
        ui.AccText(MakeId("cl-title"), { a.x, a.y, a.w, 36 }, L"Limpieza");

        if (stacked) {
            float cardH = std::clamp((availH - (14 + 2 * 58 + 72 + gap)) / 2, 86.f, 96.f);
            float gridH = cardH * 2 + gap;
            float R = std::clamp((availH - gridH - 110) / 2.f, 52.f, 96.f);
            float blockH = 14 + 2 * R + 22 + 22 + 28 + gridH;
            float top = availTop + std::max(0.f, (availH - blockH) * 0.4f);
            float cx = a.x + a.w / 2, cy = top + 14 + R;
            DrawHero(ui, cx, cy, R);
            DrawStatus(ui, { a.x, cy + R + 22, a.w, 22 }, false);
            float gy = cy + R + 22 + 22 + 28;
            for (int i = 0; i < 4; ++i)
                DrawCardAnimated(ui, i, { a.x + (i % 2) * (cwStack + gap), gy + (i / 2) * (cardH + gap), cwStack, cardH });
        } else {
            const float g2 = 10;
            float heroW = std::clamp(a.w * 0.34f, 210.f, 300.f);
            float cardH = std::clamp((availH - 3 * g2) / 4, 78.f, 96.f);
            float gridH = 4 * cardH + 3 * g2;
            float gridTop = availTop + std::max(0.f, (availH - gridH) * 0.4f);
            float R = std::clamp(std::min(heroW / 2 - 26, (gridH - 110) / 2), 48.f, 90.f);
            float heroBlock = 14 + 2 * R + 22 + 58;
            float cx = a.x + heroW / 2, cy = gridTop + std::max(0.f, (gridH - heroBlock) / 2) + 14 + R;
            DrawHero(ui, cx, cy, R);
            DrawStatus(ui, { a.x, cy + R + 22, heroW, 58 }, true);
            float cxCards = a.x + heroW + 24, cw = a.r() - cxCards;
            for (int i = 0; i < 4; ++i)
                DrawCardAnimated(ui, i, { cxCards, gridTop + i * (cardH + g2), cw, cardH });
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
    // Leaf animation state (UI thread) and the stop request read by the worker.
    enum class End { None, Ok, Issues, Cancelled };
    std::atomic<bool> cancel_{ false };
    End end_ = End::None;
    bool endPending_ = false, motion_ = true;
    double startT_ = 0, endT_ = -100;
    bool hoverStop_ = false;

    D2D1_MATRIX_3X2_F CurrentTransform(Ui& ui) {
        // The host applies a page-transition transform; nest our own on top of it.
        if (!baseValid_) { ui.g.dc()->GetTransform(&base_); baseValid_ = true; }
        return base_;
    }

    bool AnySelected() const { for (auto& o : ops_) if (o.selected) return true; return false; }

    void DrawCardAnimated(Ui& ui, int i, const RectF& r) {
        // Staggered entrance.
        float e = ui.Anim(MakeId("cl-in", i), entered_ ? 1.f : 0.f, 9.f - i * 1.2f);
        float o = ui.g.Opacity();
        ui.g.SetOpacity(o * e);
        ui.g.dc()->SetTransform(D2D1::Matrix3x2F::Translation(0, 10 * (1 - e)) * CurrentTransform(ui));
        DrawCard(ui, i, r);
        ui.g.dc()->SetTransform(CurrentTransform(ui));
        ui.g.SetOpacity(o);
    }

    // Phase while running, summary when finished. `wrap` = narrow hero column (up to 3 lines).
    void DrawStatus(Ui& ui, const RectF& stat, bool wrap) {
        std::wstring text; D2D1_COLOR_F c = ui.pal.textDim;
        bool sum = false;
        if (running_) text = hoverStop_ && !cancel_.load() ? std::wstring(L"Pulsa la hoja para detener la limpieza") : phase_;
        else if (finished_) { text = summary_; sum = true; }
        else if (!AnySelected()) { text = L"Selecciona al menos una opción para limpiar."; c = ui.pal.warn; }
        else text = L"Pulsa la hoja para iniciar la limpieza";
        if (text.empty()) return;
        ui.AccText(MakeId("cl-status"), stat, text);
        if (!sum) {
            ui.g.Text(text, stat, 13.f, c, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, !wrap, wrap);
            return;
        }
        float t = ui.Anim(MakeId("cl-sum"), 1.f, 6.f);
        float o = ui.g.Opacity();
        ui.g.SetOpacity(o * t);
        bool stopped = end_ == End::Cancelled;
        D2D1_COLOR_F ic = !summaryOk_ ? ui.pal.warn : stopped ? ui.pal.textDim : ui.pal.ok;
        wchar_t glyph = !summaryOk_ ? Glyph::Warning : stopped ? Glyph::Info : Glyph::Check;
        float dy = 4 * (1 - t);
        float tw = ui.g.MeasureText(text, 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        if (!wrap && tw + 26 <= stat.w) {
            float x0 = stat.x + stat.w / 2 - (tw + 26) / 2;
            ui.g.Icon(glyph, { x0, stat.y, 18, stat.h }, 14.f, ic);
            ui.g.Text(text, { x0 + 26, stat.y + dy, tw + 4, stat.h }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        } else {
            ui.g.Icon(glyph, { stat.x, stat.y, stat.w, 18 }, 14.f, ic);
            ui.g.Text(text, { stat.x, stat.y + 20 + dy, stat.w, stat.h + 22 }, 13.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, false, true);
        }
        ui.g.SetOpacity(o);
    }

    // ---- Hero: the Leaf Core leaf --------------------------------------------------------
    // The button holds only a large white leaf, the same in every theme. Start: it lets go and
    // floats in a slow breeze (sums of incommensurate sines: smooth, never repeating visibly)
    // for as long as the real work runs. End: it eases back to rest; success adds one soft
    // pulse and a ripple around the button. Errors and cancellation settle without any success
    // effect; the line under the button tells which. No progress is invented.
    static float Smoother(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * t * (t * (6 * t - 15) + 10); }

    static bool SystemAnimations() {
        BOOL on = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
        return on != FALSE;
    }

    void DrawHero(Ui& ui, float cx, float cy, float R) {
        baseValid_ = false;
        Id id = MakeId("cl-hero");
        bool canStart = !running_ && AnySelected();
        bool canStop = running_ && !cancel_.load();
        bool enabled = canStart || canStop;
        float dx = ui.mx - cx, dy = ui.my - cy;
        bool hov = enabled && dx * dx + dy * dy <= R * R;
        if (hov) ui.wantHand = true;
        hoverStop_ = hov && running_;
        RectF disc{ cx - R, cy - R, 2 * R, 2 * R };
        ui.AccAdd(id, AccRole::Button, running_ ? (cancel_.load() ? L"Deteniendo limpieza" : L"Detener limpieza") : L"Iniciar limpieza", disc, enabled);
        ui.AccHelp(running_ ? L"Detiene la limpieza después del archivo actual. Lo ya eliminado no se recupera." : L"Ejecuta en orden las opciones marcadas.");
        bool focused = ui.Focusable(id, disc);
        static bool armed = false;
        if (hov && ui.pressed) armed = true;
        bool clicked = (hov && ui.released && armed) || (enabled && ui.FocusActivated(id));
        if (ui.released || !ui.mouseDown) { if (ui.released) armed = false; }
        float h = ui.Anim(id, hov ? 1.f : 0.f, 10.f);
        float p = ui.Anim(id + 1, (hov && ui.mouseDown && armed) ? 1.f : 0.f, 24.f);
        float run = ui.Anim(id + 2, running_ ? 1.f : 0.f, 4.f);
        float en = ui.Anim(id + 3, enabled || running_ ? 1.f : 0.f, 8.f);

        // Float weight: 0 at rest, 1 while floating. Eased in at the start and out at the end
        // (zero speed at both ends, so the leaf never jumps). A very short cleanup still shows
        // the leaf letting go for a moment before it settles.
        if (endPending_) { endPending_ = false; endT_ = ui.time; }
        float tRun = (float)(ui.time - startT_);
        double settleAt = std::max(endT_, startT_ + 1.6);
        float sinceSettle = (float)(ui.time - settleAt);
        float wgt = 0.f;
        if (motion_ && startT_ > 0) {
            if (running_ || sinceSettle < 0) wgt = Smoother(tRun / 1.1f);
            else wgt = Smoother(std::min(1.f, (float)(settleAt - startT_) / 1.1f)) * (1 - Smoother(sinceSettle / 1.3f));
        }
        bool ending = !running_ && end_ != End::None && sinceSettle < 2.2f;
        if (motion_ && (running_ || ending)) ui.KeepAnimating();

        float s = (1.f + 0.03f * h - 0.04f * p);
        float r = R * s;
        float o = ui.g.Opacity();

        // Glow halo and outer track; while running, a slow activity arc (activity, not progress).
        ui.g.RadialGlow(cx, cy + R * 0.12f, r * 1.75f, r * 1.6f, WithAlpha(ui.pal.accent, (0.28f + 0.2f * h) * en));
        ui.g.RadialGlow(cx + r * 0.5f, cy + r * 0.4f, r * 1.2f, r * 1.1f, WithAlpha(ui.pal.accent2, (0.18f + 0.1f * h) * en));
        ui.g.StrokeEllipse(cx, cy, r + 12, r + 12, WithAlpha(ui.pal.text, 0.07f), 2.f);
        if (run > 0.01f && motion_) {
            ui.g.SetOpacity(o * run);
            float a0 = fmodf((float)ui.time * 90.f, 360.f);
            ui.g.Arc(cx, cy, r + 12, a0, 80.f, WithAlpha(ui.pal.accent2, 0.9f), 2.5f);
            ui.g.SetOpacity(o);
        } else if (run > 0.01f) {
            ui.g.StrokeEllipse(cx, cy, r + 12, r + 12, WithAlpha(ui.pal.accent2, 0.6f * run), 2.5f);
        }
        if (ending && end_ == End::Ok && motion_) {   // success ripple, once
            float e = std::clamp((sinceSettle - 0.9f) / 1.2f, 0.f, 1.f);
            if (e > 0 && e < 1) ui.g.StrokeEllipse(cx, cy, r + 12 + 24 * Smoother(e), r + 12 + 24 * Smoother(e), WithAlpha(ui.pal.ok, 0.5f * (1 - e)), 2.f);
        }

        // Disc.
        ui.g.SetOpacity(o * (0.45f + 0.55f * en));
        RectF d{ cx - r, cy - r, 2 * r, 2 * r };
        ui.g.SoftShadow(d, r, WithAlpha(ui.pal.accent, 0.35f), 14.f);
        ui.g.FillRoundGradient(d, r, LerpColor(ui.pal.accent, ui.pal.accent3, 0.15f + 0.1f * h), ui.pal.accent2);
        ui.g.RadialGlow(cx - r * 0.18f, cy - r * 0.48f, r * 0.75f, r * 0.42f, Rgba(0xFFFFFF, 0.18f + 0.06f * h));
        ui.g.StrokeRound(d, r, Rgba(0xFFFFFF, 0.25f), 1.2f);

        // The leaf: rest pose plus the breeze, weighted.
        float t = tRun;
        float lx = (0.75f * sinf(0.83f * t) + 0.25f * sinf(1.91f * t + 1.1f)) * 0.075f;
        float ly = 0.035f + 0.030f * sinf(1.66f * t + 0.4f) + 0.012f * sinf(0.57f * t);
        float lr = 11.f * sinf(0.83f * t + 0.9f) + 4.f * sinf(2.13f * t + 0.3f);
        float pulse = 1.f;
        if (ending && end_ == End::Ok && motion_) pulse += 0.05f * sinf(3.14159f * std::clamp((sinceSettle - 0.8f) / 0.7f, 0.f, 1.f));
        float len = 1.12f * r * pulse;
        float x = cx + wgt * lx * r, y = cy + 0.03f * r + wgt * ly * r, deg = 35.f + wgt * lr;
        ui.g.Leaf(x + 0.018f * r, y + 0.03f * r, len, deg, Rgba(0x000000, 0.10f), Rgba(0x000000, 0.f));   // faint shadow
        ui.g.Leaf(x, y, len, deg, Rgba(0xFFFFFF), WithAlpha(ui.pal.accent, 0.45f));
        ui.g.SetOpacity(o);

        if (focused) ui.FocusRing(d, r);
        if (clicked && canStart) Start(ui.time);
        else if (clicked && canStop) { cancel_ = true; phase_ = L"Deteniendo la limpieza..."; Host::Announce(L"Deteniendo la limpieza"); }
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
        if (ui.Checkbox(MakeId("cl-chk", i), box, sel, !running_, &r, op.title)) op.selected = sel;
        size_t accIdx = ui.acc.size() - 1;   // help text is filled in below, once the status is known

        // Narrow cards drop the icon chip and use the compact result wording.
        const bool compact = r.w < 440;
        if (!compact) {
            RectF chip{ r.x + 56, cy - 20, 40, 40 };
            ui.g.FillRoundGradient(chip, 11, WithAlpha(ui.pal.accent, 0.20f + 0.1f * selA), WithAlpha(ui.pal.accent2, 0.14f + 0.1f * selA));
            ui.g.Icon(op.glyph, chip, 17.f, LerpColor(ui.pal.textDim, ui.pal.accent, selA));
        }
        const float tx = compact ? box.r() + 16 : r.x + 112;

        // "!" badge: fixed position, right edge, vertically centered, independent of the title length.
        const float badgeX = r.r() - 20 - 9;
        ui.InfoBadge(MakeId("cl-info", i), badgeX, cy, op.command, true, std::wstring(L"Comando original del BAT: ") + op.title);
        const float textR = badgeX - 9 - 14;   // nothing on the left may cross this

        bool needAdminAction = op.st == St::NeedAdmin || (op.needsAdmin && !Host::IsAdmin() && op.selected && op.st == St::Idle);
        std::wstring pill; D2D1_COLOR_F pc = ui.pal.textFaint;
        switch (op.st) {
        case St::Waiting: pill = L"En cola"; pc = ui.pal.textDim; break;
        case St::Running: pill = L"En curso"; pc = ui.pal.accent2; break;
        case St::Done: pill = L"Completado"; pc = ui.pal.ok; break;
        case St::Partial: pill = L"Con omisiones"; pc = ui.pal.warn; break;
        case St::Failed: pill = L"Error"; pc = ui.pal.err; break;
        case St::Opened: pill = L"Abierto"; pc = ui.pal.ok; break;
        case St::Cancelled: pill = L"Cancelado"; pc = ui.pal.textDim; break;
        default: if (op.needsAdmin && !Host::IsAdmin() && !needAdminAction) pill = L"Requiere admin"; break;
        }

        // Text lines: title + subtitle (+ result lines).
        std::wstring l3, l4; D2D1_COLOR_F c3 = ui.pal.textDim, c4 = ui.pal.warn;
        bool folder = i < 2 && !op.stats.rootUnreadable;
        if (op.st == St::Running) l3 = op.stats.deleted ? StatsLine(op.stats, compact) : std::wstring(L"Analizando contenido...");
        else if (needAdminAction) { l3 = op.st == St::NeedAdmin ? L"Omitido: requiere administrador." : L"Requiere administrador."; c3 = ui.pal.warn; }
        else if (!op.detail.empty()) {
            l3 = folder && (op.st == St::Done || op.st == St::Partial || (op.st == St::Cancelled && op.stats.deleted)) ? StatsLine(op.stats, compact) : op.detail;
            l4 = op.detail2;
            if (op.st == St::Failed) c4 = ui.pal.err;
        }

        // Status / admin action width. It sits vertically centered left of the badge when the text
        // still fits beside it; otherwise it moves up to the title row so the other lines get the
        // full width (no clipped results in narrow windows).
        const float adminBw = 178;
        float actionW = needAdminAction ? adminBw : (!pill.empty() ? ui.g.MeasureText(pill, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 20 : 0.f);
        bool iconAdmin = needAdminAction && textR - adminBw - 12 - tx < 150;
        if (iconAdmin) actionW = 32;
        float linesW = std::max({ ui.g.MeasureText(op.subtitle, 12.f), l3.empty() ? 0.f : ui.g.MeasureText(l3, 12.5f), l4.empty() ? 0.f : ui.g.MeasureText(l4, 12.f) });
        float titleW = ui.g.MeasureText(op.title, 14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        float besideR = actionW > 0 ? textR - actionW - 12 : textR;
        bool onTitleRow = actionW > 0 && (linesW > besideR - tx || titleW > besideR - tx);

        float blockH = 38.f + (l3.empty() ? 0.f : 19.f) + (l4.empty() ? 0.f : 18.f);
        float ty = cy - blockH / 2;
        float ay = onTitleRow ? ty + 10 : cy;   // vertical center of the action
        if (needAdminAction) {
            if (!iconAdmin) {
                if (ui.Button(MakeId("cl-elev", i), { textR - adminBw, ay - 15, adminBw, 30 }, L"Reiniciar como admin", BtnStyle::Secondary, !running_, Glyph::Shield))
                    Host::RestartAsAdmin(PageCleaner);
            } else if (ui.IconButton(MakeId("cl-elev", i), { textR - 32, ay - 16, 32, 32 }, Glyph::Shield, ui.pal.warn, !running_, L"Reiniciar como administrador")) {
                Host::RestartAsAdmin(PageCleaner);
            }
        } else if (!pill.empty()) {
            float t = ui.Anim(MakeId("cl-pill", i * 16 + (int)op.st), 1.f, 10.f);
            float o = ui.g.Opacity();
            ui.g.SetOpacity(o * t);
            ui.Pill({ textR - actionW, ay - 11, actionW, 22 }, pill, pc);
            ui.g.SetOpacity(o);
        }

        const float titleTw = std::max(40.f, besideR - tx), lineTw = std::max(40.f, (onTitleRow ? textR : besideR) - tx);
        ui.g.Text(op.title, { tx, ty, titleTw, 20 }, 14.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(op.subtitle, { tx, ty + 20, lineTw, 18 }, 12.f, ui.pal.textFaint);
        if (!l3.empty()) {
            float t = op.st == St::Running || needAdminAction ? 1.f : ui.Anim(MakeId("cl-res", i * 8 + (int)op.st), 1.f, 8.f);
            float o = ui.g.Opacity();
            ui.g.SetOpacity(o * t);
            ui.g.Text(l3, { tx, ty + 38, lineTw, 18 }, 12.5f, c3);
            if (!l4.empty()) ui.g.Text(l4, { tx, ty + 57, lineTw, 18 }, 12.f, c4);
            ui.g.SetOpacity(o);
        }
        if (op.st == St::Running) ui.Indeterminate({ r.x + 18, r.b() - 8, r.w - 36, 3 }, ui.pal.accent);

        std::wstring help = op.subtitle;
        if (!pill.empty()) help += L". Estado: " + pill;
        for (const std::wstring* l : { &l3, &l4, &op.note }) if (!l->empty()) help += L". " + *l;
        ui.acc[accIdx].help = help;
    }

    void Start(double now) {
        running_ = true; finished_ = false;
        cancel_ = false; end_ = End::None; startT_ = now;
        motion_ = SystemAnimations();   // "Animation effects" off in Windows: the leaf stays still
        phase_ = L"Preparando limpieza...";
        bool sel[4];
        for (int i = 0; i < 4; ++i) {
            sel[i] = ops_[i].selected;
            ops_[i].stats = {}; ops_[i].detail.clear(); ops_[i].detail2.clear(); ops_[i].note.clear();
            ops_[i].st = sel[i] ? St::Waiting : St::Idle;
        }
        std::wstring paths[2] = { sub_[0], sub_[1] };
        bool admin = Host::IsAdmin();
        std::thread([this, sel0 = sel[0], sel1 = sel[1], sel2 = sel[2], sel3 = sel[3], p0 = paths[0], p1 = paths[1], admin] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            uint64_t totalBytes = 0, totalFiles = 0, pendingBytes = 0;
            bool binCountUnknown = false;
            bool allOk = true;
            auto folder = [&](int i, const std::wstring& path, const wchar_t* phase) {
                Host::Post([this, i, phase] { ops_[i].st = St::Running; phase_ = phase; });
                Cleaner::Stats st = Cleaner::CleanFolderContents(path, cancel_, [this, i](const Cleaner::Stats& s) {
                    Host::Post([this, i, s] { ops_[i].stats = s; });
                });
                totalBytes += st.bytes; totalFiles += st.deleted; pendingBytes += st.pendingBytes;
                St res;
                std::wstring d, d2, note = PendingNote(st);
                if (st.rootUnreadable) {
                    res = St::Failed;
                    d = st.rootError == ERROR_ACCESS_DENIED ? L"Acceso denegado a la carpeta." : L"No se pudo abrir la carpeta.";
                    if (st.rootError == ERROR_PATH_NOT_FOUND || st.rootError == ERROR_FILE_NOT_FOUND) d = L"La carpeta no existe o no es una carpeta Temp válida.";
                } else {
                    res = cancel_ ? St::Cancelled : st.failed() ? St::Partial : St::Done;
                    d = StatsLine(st);
                    d2 = FailLine(st);
                    if (st.otherFailed && !st.errors.empty()) d2 += L"  (" + st.errors.front() + L")";
                }
                if (res != St::Done && res != St::Cancelled) allOk = false;
                Host::Post([this, i, st, res, d, d2, note] { ops_[i].stats = st; ops_[i].st = res; ops_[i].detail = d; ops_[i].detail2 = d2; ops_[i].note = note; });
            };
            if (sel0 && !cancel_) folder(0, p0, L"Eliminando archivos temporales del usuario...");
            if (sel1 && !cancel_) {
                if (!admin) { allOk = false; Host::Post([this] { ops_[1].st = St::NeedAdmin; }); }
                else folder(1, p1, L"Eliminando archivos temporales de Windows...");
            }
            if (sel2 && !cancel_) {
                Host::Post([this] { ops_[2].st = St::Running; phase_ = L"Vaciando la papelera de reciclaje..."; });
                Cleaner::BinResult b = Cleaner::EmptyRecycleBin();
                St res = St::Done; std::wstring d, d2;
                wchar_t hx[96];
                if (b.wasEmpty) d = L"La papelera ya estaba vacía.";
                else if (!b.countsKnown) {
                    // Windows did not report the contents: never claim it was empty, and no counts.
                    binCountUnknown = true;
                    if (SUCCEEDED(b.hr)) {
                        d = L"Papelera vaciada.";
                        swprintf_s(hx, L"Windows no informó de su contenido (0x%08X): sin recuento.", (unsigned)b.queryHr);
                        d2 = hx;
                    } else {
                        res = St::Failed; allOk = false;
                        d = L"No se pudo consultar ni vaciar la papelera.";
                        swprintf_s(hx, L"Consulta 0x%08X  \x00B7  vaciado 0x%08X", (unsigned)b.queryHr, (unsigned)b.hr);
                        d2 = hx;
                    }
                } else if (SUCCEEDED(b.hr)) {
                    d = FormatCount((uint64_t)b.items) + (b.items == 1 ? L" elemento eliminado" : L" elementos eliminados") + L"  \x00B7  " + FormatBytes((uint64_t)b.bytes) + L" liberados";
                    totalBytes += (uint64_t)b.bytes; totalFiles += (uint64_t)b.items;
                } else {
                    res = b.items ? St::Partial : St::Failed; allOk = false;
                    swprintf_s(hx, L"No se pudo vaciar por completo (0x%08X).", (unsigned)b.hr);
                    d = b.items ? FormatCount((uint64_t)b.items) + L" elementos eliminados" : L"No se eliminó ningún elemento.";
                    d2 = hx;
                    totalBytes += (uint64_t)std::max<int64_t>(0, b.bytes); totalFiles += (uint64_t)std::max<int64_t>(0, b.items);
                }
                Host::Post([this, res, d, d2] { ops_[2].st = res; ops_[2].detail = d; ops_[2].detail2 = d2; });
            }
            if (sel3 && !cancel_) {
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
            bool cancelled = cancel_.load();
            Host::Post([this, totalBytes, totalFiles, pendingBytes, binCountUnknown, allOk, cancelled] {
                for (auto& op : ops_) if (op.st == St::Waiting) { op.st = St::Cancelled; op.detail = L"No se ejecutó: limpieza detenida."; }
                running_ = false; finished_ = true; summaryOk_ = allOk;
                end_ = cancelled ? End::Cancelled : allOk ? End::Ok : End::Issues;
                endPending_ = true;
                bool approx = pendingBytes || binCountUnknown;
                uint64_t b = totalBytes + pendingBytes;
                summary_ = b ? (approx ? L"Se liberaron aprox. " : L"Se liberaron ") + FormatBytes(b) + L"  \x00B7  " + FormatCount(totalFiles) + L" elementos eliminados"
                             : (totalFiles ? FormatCount(totalFiles) + L" elementos eliminados" : (binCountUnknown ? L"Limpieza terminada" : L"No había nada que eliminar"));
                if (cancelled) summary_ = L"Limpieza detenida" + (b ? L"  \x00B7  se liberaron " + std::wstring(approx ? L"aprox. " : L"") + FormatBytes(b) : std::wstring());
                if (!allOk) summary_ += L"  \x00B7  revisa los detalles";
                Host::Announce(summary_);
            });
            CoUninitialize();
        }).detach();
    }
};

}

std::unique_ptr<Page> MakeCleanerPage() { return std::make_unique<CleanerPage>(); }
