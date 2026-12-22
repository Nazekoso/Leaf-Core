#include "../core/Host.h"
#include "../core/Sys.h"
#include "AdviceUi.h"
#include "CleanerEngine.h"
#include "LeafMotion.h"

namespace {

// Partial = finished, some entries skipped (locked, no permission): not an error.
// Errors = finished, but real failures happened. Failed = nothing could be done.
enum class St { Idle, Waiting, Running, Done, Partial, Errors, Failed, NeedAdmin, Opened, Cancelled };

struct Op {
    const wchar_t* title;
    const wchar_t* subtitle;
    wchar_t glyph;
    const wchar_t* command;   // original BAT line(s), shown only in the "!" tooltip
    bool selected;
    bool needsAdmin;
    St st = St::Idle;
    Cleaner::Stats stats;
    LazyText detail, detail2; // built when shown, so they follow a language change
    Advice::State adv = Advice::State::CleanFailed;   // what to do about it, when st is a warning
    LazyText note;            // extra detail for Narrator only (e.g. space pending release)
};

// Space of files deleted while another program still had them open is only freed when that
// program closes them, so any total that includes them is marked as approximate.
std::wstring FreedText(uint64_t exact, uint64_t pending) {
    return pending ? Lang::Fmt(T(L"{0} liberados (aprox.)"), { FormatBytes(exact + pending) }) : Lang::Fmt(T(L"{0} liberados"), { FormatBytes(exact) });
}

std::wstring StatsLine(const Cleaner::Stats& s, bool compact = false) {
    std::wstring t = FormatCount(s.deleted) + T(s.deleted == 1 ? L" archivo" : L" archivos") + (compact ? L"" : T(s.deleted == 1 ? L" eliminado" : L" eliminados"));
    if (s.bytes || s.pendingBytes) t += L"  \x00B7  " + FreedText(s.bytes, s.pendingBytes);
    return t;
}

std::wstring PendingNote(const Cleaner::Stats& s) {
    if (!s.pending) return L"";
    return Lang::Fmt(T(s.pending == 1 ? L"{0} de 1 archivo en uso se liberarán cuando se cierre la aplicación que lo usa."
                                      : L"{0} de {1} archivos en uso se liberarán cuando se cierren las aplicaciones que los usan."),
                     { FormatBytes(s.pendingBytes), FormatCount(s.pending) });
}

std::wstring FailLine(const Cleaner::Stats& s) {
    std::wstring t;
    auto add = [&](uint64_t n, const wchar_t* what) {
        if (!n) return;
        if (!t.empty()) t += L"  \x00B7  ";
        t += Lang::Fmt(what, { FormatCount(n) });
    };
    add(s.inUse, T(L"{0} en uso"));
    add(s.denied, T(L"{0} sin permiso"));
    add(s.otherFailed, T(L"{0} con error"));
    if (!t.empty()) t = Lang::Fmt(T(L"No se pudieron eliminar: {0}"), { t });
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
    bool OnEscape() override { return box_.Escape(); }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 28 };
        ui.g.Text(T(L"Limpieza"), { a.x, a.y, a.w, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(T(L"Elimina archivos temporales y libera espacio en disco."), { a.x, a.y + 36, a.w, 20 }, 13.f, ui.pal.textFaint);

        // Two layouts: hero above a 2x2 grid when there is room, otherwise (short or narrow
        // windows such as 1366x768 at 125 %) hero on the left and the four cards in one column.
        float availTop = a.y + 66, availH = a.b() - availTop;
        const float gap = 14;
        float cwStack = (a.w - gap) / 2;
        bool stacked = cwStack >= 400 && availH >= 14 + 2 * 52 + 72 + 2 * 86 + gap;
        ui.AccText(MakeId("cl-title"), { a.x, a.y, a.w, 36 }, T(L"Limpieza"));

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
        if (box_.Open()) {
            const int i = box_.item; const Op& op = ops_[i];
            std::wstring d1 = Show(op.detail), d2 = Show(op.detail2);
            const bool partial = op.st == St::Partial || op.st == St::Errors;   // what stayed first, then what was cleaned
            if (box_.Draw(ui, area, "cl-fx", PageCleaner, T(op.title), partial ? d2 + L"\n" + d1 : d1 + L"\n" + d2, op.adv, !running_, 0,
                          i < 2 ? sub_[i] : i == 2 ? std::wstring(L"shell:RecycleBinFolder") : std::wstring()) == Advice::Retry) { Start(i); ui.KeepAnimating(); }
        }
    }

private:
    Op ops_[4];
    std::wstring sub_[2];
    bool running_ = false, finished_ = false, entered_ = false, summaryOk_ = true;
    LazyText phase_, summary_;
    D2D1_MATRIX_3X2_F base_ = D2D1::Matrix3x2F::Identity();
    bool baseValid_ = false;
    // Leaf animation state (UI thread) and the stop request read by the worker.
    enum class End { None, Ok, Issues, Cancelled };
    std::atomic<bool> cancel_{ false };
    End end_ = End::None;
    RectF elevR_[4]{};   // "Reiniciar como admin" inside each card: a click there is not for the card
    bool startPending_ = false, endPending_ = false, motion_ = true;
    LeafMotion::Run leaf_;
    bool hoverStop_ = false;
    std::function<void()> final_;   // result held back until the leaf has had its minimum run
    double finalAt_ = 0;
    AdviceBox box_;                 // the card whose warning is being explained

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
        if (running_) text = hoverStop_ && !cancel_.load() ? std::wstring(T(L"Pulsa la hoja para detener la limpieza")) : Show(phase_);
        else if (finished_) { text = Show(summary_); sum = true; }
        else if (!AnySelected()) { text = T(L"Selecciona al menos una opción para limpiar."); c = ui.pal.warn; }
        else text = T(L"Pulsa la hoja para iniciar la limpieza");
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

    // ---- Hero: the seasonal leaf ----------------------------------------------------------
    // The button holds only a white leaf whose silhouette belongs to the season. Its motion is the
    // approved prototype (LeafMotion.h): it lifts, lets go and glides in place, turning in 3D, for
    // as long as the real work runs; success turns it over once and a fresh leaf forms; errors and
    // cancellation settle it back to rest without any success effect. Seasonal particles appear
    // only while it moves. No progress is invented.
    static float Smoother(float t) { return LeafMotion::Smoother(t); }

    void DrawAmbient(Ui& ui, float cx, float cy, float R, float k) {
        enum K { Petal, Blossom, Pollen, Firefly, Star, Glint, Leaflet, Ember, Dust, Snow, Spark, Frost };
        static const K kinds[4][8] = {
            { Petal, Petal, Blossom, Pollen, Pollen, Petal, Blossom, Pollen },
            { Firefly, Star, Glint, Firefly, Glint, Star, Firefly, Glint },
            { Leaflet, Ember, Dust, Leaflet, Ember, Dust, Ember, Leaflet },
            { Snow, Spark, Frost, Snow, Frost, Spark, Snow, Frost } };
        static const uint32_t colors[4] = { 0xFFC9DB, 0xB8FFD9, 0xFFC27A, 0xCFEFFF };
        int si = (int)Host::CurrentSeason();
        float c = leaf_.Clock();
        auto wrap = [](float v) { return fmodf(fmodf(v + 1, 2.f) + 2, 2.f) - 1; };
        auto peak = [](float v, int n) { v = std::max(0.f, v); float r = v; for (int i = 1; i < n; ++i) r *= v; return r; };
        ID2D1DeviceContext* dc = ui.g.dc();
        D2D1_MATRIX_3X2_F old; dc->GetTransform(&old);
        for (int n = 0; n < LeafMotion::kParticles; ++n) {
            const LeafMotion::Particle& q = leaf_.Particles()[n];
            K kind = kinds[si][q.i % 8];
            float w = c * q.sp + q.ph, x = q.x, y = q.y, al = 0.45f, rot = 0, flip = 1;
            switch (kind) {
            case Petal: x += 0.12f * sinf(w * 0.5f); y = wrap(q.y + c * 0.07f * q.sp); rot = q.ph + c * 0.6f; flip = cosf(w * 0.8f); al = 0.5f; break;
            case Blossom: x += 0.08f * sinf(w * 0.4f); y = wrap(q.y + c * 0.045f * q.sp); rot = q.ph + c * 0.35f; al = 0.55f; break;
            case Pollen: x += 0.05f * sinf(w * 1.3f); y = wrap(q.y - c * 0.035f * q.sp); al = 0.35f + 0.3f * peak(sinf(w), 2); break;
            case Firefly: x += 0.10f * sinf(w * 0.45f); y += 0.08f * sinf(w * 0.7f + 1); al = 0.15f + 0.6f * peak(sinf(w * 0.9f), 4); break;
            case Star: al = peak(sinf(w * 0.8f), 3) * 0.8f; rot = c * 0.4f + q.ph; break;
            case Glint: al = peak(sinf(w * 0.9f), 3) * 0.5f; break;
            case Leaflet: x += 0.14f * sinf(w * 0.45f); y = wrap(q.y + c * 0.06f * q.sp); rot = q.ph + 0.8f * sinf(w * 0.6f); flip = cosf(w * 0.9f); al = 0.55f; break;
            case Ember: x += 0.06f * sinf(w * 0.7f); y = wrap(q.y - c * 0.06f * q.sp); al = 0.3f + 0.25f * sinf(w * 2.1f); break;
            case Dust: x += 0.03f * sinf(w); y = wrap(q.y + c * 0.02f * q.sp); al = 0.3f; break;
            case Snow: x += 0.07f * sinf(w * 0.5f); y = wrap(q.y + c * 0.05f * q.sp); rot = q.ph + c * 0.25f; al = 0.65f; break;
            case Spark: al = peak(sinf(w * 0.9f), 3) * 0.75f; break;
            case Frost: al = 0.25f + 0.35f * peak(sinf(w * 0.7f), 2); break;
            }
            float edge = 1 - Smoother((hypotf(x, y) - 0.72f) / 0.25f);
            float alpha = std::min(1.f, al * 1.5f) * k * edge;
            if (alpha < 0.01f) continue;
            float px = cx + x * R, py = cy + y * R, sz = R * 0.032f * q.sz, deg = rot * 57.2958f;
            float fl = (flip < 0 ? -1.f : 1.f) * std::max(0.15f, fabsf(flip));
            D2D1_COLOR_F col = Rgba(colors[si], alpha), white = Rgba(0xFFFFFF, alpha);
            switch (kind) {
            case Petal: ui.g.FillParticle(0, px, py, sz, deg, fl, col); break;
            case Star: ui.g.FillParticle(1, px, py, sz, deg, 1, col); break;
            case Leaflet: ui.g.FillParticle(2, px, py, sz, deg, fl, col); break;
            case Blossom:
                for (int j = 0; j < 5; ++j) {
                    dc->SetTransform(D2D1::Matrix3x2F::Rotation(deg + 72.f * (j + 1), { px, py }) * old);
                    ui.g.FillEllipse(px, py - sz * 0.8f, sz * 0.5f, sz * 0.75f, col);
                }
                dc->SetTransform(old);
                ui.g.FillEllipse(px, py, sz * 0.35f, sz * 0.35f, white);
                break;
            case Pollen: case Frost: ui.g.FillEllipse(px, py, sz * 0.45f, sz * 0.45f, col); break;
            case Dust: ui.g.FillEllipse(px, py, sz * 0.35f, sz * 0.35f, col); break;
            case Firefly: ui.g.RadialGlow(px, py, sz * 2.6f, sz * 2.6f, col); ui.g.FillEllipse(px, py, sz * 0.4f, sz * 0.4f, white); break;
            case Glint: case Ember: ui.g.RadialGlow(px, py, sz * 2.4f, sz * 2.4f, col); break;
            case Snow: {
                float lw = std::max(1.f, sz * 0.28f);
                for (int j = 0; j < 6; ++j) {
                    float a = rot + j * 3.14159265f / 3, ca = cosf(a), sa = sinf(a);
                    ui.g.Line(px, py, px + ca * sz * 1.7f, py + sa * sz * 1.7f, col, lw);
                    float bx = px + ca * sz, by = py + sa * sz;
                    ui.g.Line(bx, by, bx + cosf(a + 0.7f) * sz * 0.55f, by + sinf(a + 0.7f) * sz * 0.55f, col, lw);
                    ui.g.Line(bx, by, bx + cosf(a - 0.7f) * sz * 0.55f, by + sinf(a - 0.7f) * sz * 0.55f, col, lw);
                }
                break;
            }
            case Spark: {
                float lw = std::max(1.f, sz * 0.35f);
                ui.g.Line(px - sz * 1.8f, py, px + sz * 1.8f, py, col, lw);
                ui.g.Line(px, py - sz * 1.8f, px, py + sz * 1.8f, col, lw);
                break;
            }
            }
        }
        dc->SetTransform(old);
    }

    void DrawHero(Ui& ui, float cx, float cy, float R) {
        baseValid_ = false;
        Id id = MakeId("cl-hero");
        bool canStart = !running_ && !box_.Open() && AnySelected();
        bool canStop = running_ && !cancel_.load() && !final_ && !endPending_;
        bool enabled = canStart || canStop;
        float dx = ui.mx - cx, dy = ui.my - cy;
        bool hov = enabled && dx * dx + dy * dy <= R * R;
        if (hov) ui.wantHand = true;
        hoverStop_ = hov && running_;
        RectF disc{ cx - R, cy - R, 2 * R, 2 * R };
        ui.AccAdd(id, AccRole::Button, T(running_ ? (cancel_.load() ? L"Deteniendo limpieza" : L"Detener limpieza") : L"Iniciar limpieza"), disc, enabled);
        ui.AccHelp(T(running_ ? L"Detiene la limpieza después del archivo actual. Lo ya eliminado no se recupera." : L"Ejecuta en orden las opciones marcadas."));
        bool focused = ui.Focusable(id, disc);
        static bool armed = false;
        if (hov && ui.pressed) armed = true;
        bool clicked = (hov && ui.released && armed) || (enabled && ui.FocusActivated(id));
        if (ui.released || !ui.mouseDown) { if (ui.released) armed = false; }
        float h = ui.Lit(id, enabled && (hov || focused));
        float p = ui.Anim(id + 1, (hov && ui.mouseDown && armed) ? 1.f : 0.f, 24.f);
        float run = ui.Anim(id + 2, running_ ? 1.f : 0.f, 4.f);
        float en = ui.Anim(id + 3, enabled || running_ ? 1.f : 0.f, 8.f);

        // Real states drive the motion: start when the work starts, finish when it reports.
        if (startPending_) { startPending_ = false; leaf_ = LeafMotion::Run(ui.time, (uint32_t)GetTickCount() ^ (uint32_t)(uintptr_t)this); }
        if (endPending_) {
            endPending_ = false;
            leaf_.Finish(end_ == End::Ok ? LeafMotion::End::Ok : end_ == End::Cancelled ? LeafMotion::End::Cancel : LeafMotion::End::Error, ui.time);
            finalAt_ = motion_ ? leaf_.EndTime() : ui.time;
        }
        if (final_ && ui.time >= finalAt_) { auto f = std::move(final_); final_ = nullptr; f(); }
        LeafMotion::Pose pose = motion_ ? leaf_.Step(ui.time) : LeafMotion::Pose{};
        bool busy = motion_ && leaf_.Busy(ui.time);
        float sinceEnd = (float)(ui.time - leaf_.EndTime());
        bool okPulse = motion_ && leaf_.Kind() == LeafMotion::End::Ok && sinceEnd > 0.75f && sinceEnd < 2.05f;
        bool errPulse = motion_ && leaf_.Kind() == LeafMotion::End::Error && sinceEnd > 0.f && sinceEnd < 1.6f;
        if (busy || okPulse || errPulse) ui.KeepAnimating();

        float s = (1.f + 0.025f * h - 0.04f * p);
        float r = R * s;
        float o = ui.g.Opacity();

        // Glow halo and outer track. Reduced motion: a steady ring marks the work instead.
        ui.g.RadialGlow(cx, cy + R * 0.12f, r * 1.75f, r * 1.6f, WithAlpha(ui.pal.accent, (0.28f + 0.2f * h) * en));
        ui.g.RadialGlow(cx + r * 0.5f, cy + r * 0.4f, r * 1.2f, r * 1.1f, WithAlpha(ui.pal.accent2, (0.18f + 0.1f * h) * en));
        ui.g.StrokeEllipse(cx, cy, r + 12, r + 12, WithAlpha(ui.pal.text, 0.07f), 2.f);
        if (run > 0.01f && !motion_) ui.g.StrokeEllipse(cx, cy, r + 12, r + 12, WithAlpha(ui.pal.accent2, 0.6f * run), 2.5f);
        if (errPulse) {   // error ring, once, in the error color
            float e = std::clamp(sinceEnd / 1.6f, 0.f, 1.f);
            float rr = r + 12 + 14 * Smoother(e);
            ui.g.StrokeEllipse(cx, cy, rr, rr, WithAlpha(ui.pal.err, 0.6f * (1 - e)), 2.5f);
        }
        if (okPulse) {   // success ring, once
            float e = std::clamp((sinceEnd - 0.75f) / 1.3f, 0.f, 1.f);
            float rr = r + 12 + 26 * Smoother(e);
            ui.g.StrokeEllipse(cx, cy, rr, rr, WithAlpha(ui.pal.ok, 0.55f * (1 - e)), 2.f);
        }

        // Disc.
        ui.g.SetOpacity(o * (0.45f + 0.55f * en));
        RectF d{ cx - r, cy - r, 2 * r, 2 * r };
        ui.g.SoftShadow(d, r, WithAlpha(ui.pal.accent, 0.35f), 14.f);
        ui.g.FillRoundGradient(d, r, LerpColor(ui.pal.accent, ui.pal.accent3, 0.15f + 0.1f * h), ui.pal.accent2);
        ui.g.RadialGlow(cx - r * 0.18f, cy - r * 0.48f, r * 0.75f, r * 0.42f, Rgba(0xFFFFFF, 0.18f + 0.06f * h));
        ui.g.StrokeRound(d, r, Rgba(0xFFFFFF, 0.25f), 1.2f);
        ui.Glow(id, d, r, h);

        // Seasonal particles behind the leaf, then the leaf: one transform for the simulated 3D turn.
        if (motion_ && leaf_.Active()) {
            float k = leaf_.AmbientWeight(ui.time);
            if (k > 0.01f) DrawAmbient(ui, cx, cy, r, k);
        }
        const float deg = 3.14159265f / 180.f;
        float cr = cosf(pose.roll * deg), cp = cosf(pose.pitch * deg);
        Gfx::LeafXf x{};
        x.cx = cx; x.cy = cy; x.len = 1.16f * r * pose.s; x.psiDeg = pose.psi;
        x.sx = (cr < 0 ? -1.f : 1.f) * std::max(0.10f, fabsf(cr));
        x.sy = 0.90f + 0.10f * cp;
        x.skew = 0.10f * sinf(pose.roll * deg) * sinf(pose.pitch * deg);
        x.alpha = pose.a;
        x.back = std::clamp((0.15f - cr) / 1.15f, 0.f, 1.f) * 0.45f;
        x.shadowR = r;
        ui.g.SeasonLeaf((int)Host::CurrentSeason(), x);
        ui.g.SetOpacity(o);

        if (focused) ui.FocusRing(d, r);
        if (clicked && canStart) { Start(); ui.KeepAnimating(); }
        else if (clicked && canStop) { cancel_ = true; phase_ = Lazy(L"Deteniendo la limpieza..."); Host::Announce(T(L"Deteniendo la limpieza")); }
    }

    void DrawCard(Ui& ui, int i, const RectF& r) {
        Op& op = ops_[i];
        Id id = MakeId("cl-card", i);
        bool hov = !box_.Open() && ui.Hover(r);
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
        const wchar_t* title = T(op.title);
        const wchar_t* subtitle = T(op.subtitle);
        if (ui.Checkbox(MakeId("cl-chk", i), box, sel, !running_ && !box_.Open(), elevR_[i].contains(ui.mx, ui.my) ? nullptr : &r, title, 14)) op.selected = sel;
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
        ui.InfoBadge(MakeId("cl-info", i), badgeX, cy, op.command, true, Lang::Fmt(T(L"Comando original del BAT: {0}"), { title }));
        const float textR = badgeX - 9 - 14;   // nothing on the left may cross this

        bool needAdminAction = op.st == St::NeedAdmin || (op.needsAdmin && !Host::IsAdmin() && op.selected && op.st == St::Idle);
        std::wstring pill; D2D1_COLOR_F pc = ui.pal.textFaint;
        switch (op.st) {
        case St::Waiting: pill = T(L"En cola"); pc = ui.pal.textDim; break;
        case St::Running: pill = T(L"En curso"); pc = ui.pal.accent2; break;
        case St::Done: pill = T(L"Completado"); pc = ui.pal.ok; break;
        case St::Partial: pill = T(L"Con omisiones"); pc = ui.pal.warn; break;
        case St::Errors: pill = T(L"Con errores"); pc = ui.pal.err; break;
        case St::Failed: pill = T(L"Error"); pc = ui.pal.err; break;
        case St::Opened: pill = T(L"Abierto"); pc = ui.pal.ok; break;
        case St::Cancelled: pill = T(L"Cancelado"); pc = ui.pal.textDim; break;
        default: if (op.needsAdmin && !Host::IsAdmin() && !needAdminAction) pill = T(L"Requiere admin"); break;
        }
        const bool warns = op.st == St::Partial || op.st == St::Errors || op.st == St::Failed;   // its tag opens the solution

        // Text lines: title + subtitle (+ result lines).
        std::wstring l3, l4; D2D1_COLOR_F c3 = ui.pal.textDim, c4 = ui.pal.warn;
        bool folder = i < 2 && !op.stats.rootUnreadable;
        if (op.st == St::Running) l3 = op.stats.deleted ? StatsLine(op.stats, compact) : std::wstring(T(L"Analizando contenido..."));
        else if (needAdminAction) { l3 = T(op.st == St::NeedAdmin ? L"Omitido: requiere administrador." : L"Requiere administrador."); c3 = ui.pal.warn; }
        else if (op.detail) {
            l3 = folder && (op.st == St::Done || op.st == St::Partial || op.st == St::Errors || (op.st == St::Cancelled && op.stats.deleted)) ? StatsLine(op.stats, compact) : Show(op.detail);
            l4 = Show(op.detail2);
            if (op.st == St::Failed) c4 = ui.pal.err;
        }

        // Status / admin action width. It sits vertically centered left of the badge when the text
        // still fits beside it; otherwise it moves up to the title row so the other lines get the
        // full width (no clipped results in narrow windows).
        const float adminBw = 178;
        float actionW = needAdminAction ? adminBw : (!pill.empty() ? ui.g.MeasureText(pill, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + (warns ? 38 : 20) : 0.f);
        bool iconAdmin = needAdminAction && textR - adminBw - 12 - tx < 150;
        if (iconAdmin) actionW = 32;
        float linesW = std::max({ ui.g.MeasureText(subtitle, 12.f), l3.empty() ? 0.f : ui.g.MeasureText(l3, 12.5f), l4.empty() ? 0.f : ui.g.MeasureText(l4, 12.f) });
        float titleW = ui.g.MeasureText(title, 14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        float besideR = actionW > 0 ? textR - actionW - 12 : textR;
        bool onTitleRow = actionW > 0 && (linesW > besideR - tx || titleW > besideR - tx);

        float blockH = 38.f + (l3.empty() ? 0.f : 19.f) + (l4.empty() ? 0.f : 18.f);
        float ty = cy - blockH / 2;
        float ay = onTitleRow ? ty + 10 : cy;   // vertical center of the action
        elevR_[i] = !needAdminAction ? (warns ? RectF{ textR - actionW, ay - 14, actionW, 28 } : RectF{}) : iconAdmin ? RectF{ textR - 32, ay - 16, 32, 32 } : RectF{ textR - adminBw, ay - 15, adminBw, 30 };
        if (needAdminAction) {
            if (!iconAdmin) {
                if (ui.Button(MakeId("cl-elev", i), elevR_[i], T(L"Reiniciar como admin"), BtnStyle::Secondary, !running_ && !box_.Open(), Glyph::Shield))
                    Host::RestartAsAdmin(PageCleaner);
            } else if (ui.IconButton(MakeId("cl-elev", i), elevR_[i], Glyph::Shield, ui.pal.warn, !running_ && !box_.Open(), T(L"Reiniciar como administrador"))) {
                Host::RestartAsAdmin(PageCleaner);
            }
        } else if (!pill.empty()) {
            float t = ui.Anim(MakeId("cl-pill", i * 16 + (int)op.st), 1.f, 10.f);
            float o = ui.g.Opacity();
            ui.g.SetOpacity(o * t);
            if (!warns) ui.Pill({ textR - actionW, ay - 11, actionW, 22 }, pill, pc);
            else if (Dlg::Tag(ui, MakeId("cl-tag", i), elevR_[i], pill, pc, pill + L": " + title, T(L"Ver qué pasa y las soluciones"), !running_ && !box_.Open())) box_.Show(ui, "cl-fx", i);
            ui.g.SetOpacity(o);
        }

        const float titleTw = std::max(40.f, besideR - tx), lineTw = std::max(40.f, (onTitleRow ? textR : besideR) - tx);
        ui.g.Text(title, { tx, ty, titleTw, 20 }, 14.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(subtitle, { tx, ty + 20, lineTw, 18 }, 12.f, ui.pal.textFaint);
        if (!l3.empty()) {
            float t = op.st == St::Running || needAdminAction ? 1.f : ui.Anim(MakeId("cl-res", i * 8 + (int)op.st), 1.f, 8.f);
            float o = ui.g.Opacity();
            ui.g.SetOpacity(o * t);
            ui.g.Text(l3, { tx, ty + 38, lineTw, 18 }, 12.5f, c3);
            if (!l4.empty()) ui.g.Text(l4, { tx, ty + 57, lineTw, 18 }, 12.f, c4);
            ui.g.SetOpacity(o);
        }
        if (op.st == St::Running) ui.Indeterminate({ r.x + 18, r.b() - 8, r.w - 36, 3 }, ui.pal.accent);

        std::wstring help = subtitle, note = Show(op.note);
        if (!pill.empty()) help += L". " + Lang::Fmt(T(L"Estado: {0}"), { pill });
        for (const std::wstring* l : { &l3, &l4, &note }) if (!l->empty()) help += L". " + *l;
        ui.acc[accIdx].help = help;
    }

    // only: repeats that option alone, whatever is ticked; the results of the others stay.
    void Start(int only = -1) {
        running_ = true; finished_ = false;
        cancel_ = false; end_ = End::None; startPending_ = true;
        motion_ = SystemAnimations();   // "Animation effects" off in Windows: the leaf stays still
        phase_ = Lazy(L"Preparando limpieza...");
        bool sel[4];
        for (int i = 0; i < 4; ++i) {
            sel[i] = only < 0 ? ops_[i].selected : i == only;
            if (only >= 0 && i != only) continue;
            ops_[i].stats = {}; ops_[i].detail = nullptr; ops_[i].detail2 = nullptr; ops_[i].note = nullptr;
            ops_[i].st = sel[i] ? St::Waiting : St::Idle;
        }
        std::wstring paths[2] = { sub_[0], sub_[1] };
        bool admin = Host::IsAdmin();
        std::thread([this, sel0 = sel[0], sel1 = sel[1], sel2 = sel[2], sel3 = sel[3], p0 = paths[0], p1 = paths[1], admin] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            uint64_t totalBytes = 0, totalFiles = 0, pendingBytes = 0;
            bool binCountUnknown = false;
            int errors = 0, worked = 0; bool omissions = false;   // real failures vs. skipped entries
            auto folder = [&](int i, const std::wstring& path, const wchar_t* phase) {
                Host::Post([this, i, phase] { ops_[i].st = St::Running; phase_ = Lazy(phase); });
                Cleaner::Stats st = Cleaner::CleanFolderContents(path, cancel_, [this, i](const Cleaner::Stats& s) {
                    Host::Post([this, i, s] { ops_[i].stats = s; });
                });
                totalBytes += st.bytes; totalFiles += st.deleted; pendingBytes += st.pendingBytes;
                St res;
                LazyText d, d2, note = [st] { return PendingNote(st); };
                if (st.rootUnreadable) {
                    res = St::Failed;
                    d = Lazy(st.rootError == ERROR_ACCESS_DENIED ? L"Acceso denegado a la carpeta." : L"No se pudo abrir la carpeta.");
                    if (st.rootError == ERROR_PATH_NOT_FOUND || st.rootError == ERROR_FILE_NOT_FOUND) d = Lazy(L"La carpeta no existe o no es una carpeta Temp válida.");
                } else {
                    res = cancel_ ? St::Cancelled : st.otherFailed ? St::Errors : st.failed() ? St::Partial : St::Done;
                    d = [st] { return StatsLine(st); };
                    d2 = [st] {   // the system error text comes from Windows, in its own language
                        std::wstring t = FailLine(st);
                        if (st.otherFailed && !st.errors.empty()) t += L"  (" + st.errors.front() + L")";
                        return t;
                    };
                }
                if (res == St::Failed || res == St::Errors) ++errors;
                if (res != St::Failed) ++worked;
                if (st.inUse || st.denied) omissions = true;
                Advice::State adv = Advice::Clean(st.rootUnreadable, st.rootError, st.inUse != 0, st.denied != 0, st.otherFailed != 0, admin);
                Host::Post([this, i, st, res, d, d2, note, adv] { ops_[i].adv = adv; ops_[i].stats = st; ops_[i].st = res; ops_[i].detail = d; ops_[i].detail2 = d2; ops_[i].note = note; });
            };
            if (sel0 && !cancel_) folder(0, p0, L"Eliminando archivos temporales del usuario...");
            if (sel1 && !cancel_) {
                if (!admin) { omissions = true; Host::Post([this] { ops_[1].st = St::NeedAdmin; }); }
                else folder(1, p1, L"Eliminando archivos temporales de Windows...");
            }
            if (sel2 && !cancel_) {
                Host::Post([this] { ops_[2].st = St::Running; phase_ = Lazy(L"Vaciando la papelera de reciclaje..."); });
                Cleaner::BinResult b = Cleaner::EmptyRecycleBin();
                St res = St::Done; LazyText d, d2;
                auto hex = [](HRESULT h) { wchar_t x[16]; swprintf_s(x, L"0x%08X", (unsigned)h); return std::wstring(x); };
                if (b.wasEmpty) d = Lazy(L"La papelera ya estaba vacía.");
                else if (!b.countsKnown) {
                    // Windows did not report the contents: never claim it was empty, and no counts.
                    binCountUnknown = true;
                    if (SUCCEEDED(b.hr)) {
                        d = Lazy(L"Papelera vaciada.");
                        d2 = [q = hex(b.queryHr)] { return Lang::Fmt(T(L"Windows no informó de su contenido ({0}): sin recuento."), { q }); };
                    } else {
                        res = St::Failed;
                        d = Lazy(L"No se pudo consultar ni vaciar la papelera.");
                        d2 = [q = hex(b.queryHr), e = hex(b.hr)] { return Lang::Fmt(T(L"Consulta {0}  \x00B7  vaciado {1}"), { q, e }); };
                    }
                } else if (SUCCEEDED(b.hr)) {
                    d = [items = (uint64_t)b.items, bytes = (uint64_t)b.bytes] {
                        return FormatCount(items) + T(items == 1 ? L" elemento eliminado" : L" elementos eliminados") + L"  \x00B7  " + Lang::Fmt(T(L"{0} liberados"), { FormatBytes(bytes) });
                    };
                    totalBytes += (uint64_t)b.bytes; totalFiles += (uint64_t)b.items;
                } else {
                    res = b.items ? St::Errors : St::Failed;
                    d = b.items ? LazyText([items = (uint64_t)b.items] { return FormatCount(items) + T(L" elementos eliminados"); }) : Lazy(L"No se eliminó ningún elemento.");
                    d2 = [e = hex(b.hr)] { return Lang::Fmt(T(L"No se pudo vaciar por completo ({0})."), { e }); };
                    totalBytes += (uint64_t)std::max<int64_t>(0, b.bytes); totalFiles += (uint64_t)std::max<int64_t>(0, b.items);
                }
                if (res == St::Failed || res == St::Errors) ++errors;
                if (res != St::Failed) ++worked;
                Host::Post([this, res, d, d2] { ops_[2].adv = Advice::State::CleanBin; ops_[2].st = res; ops_[2].detail = d; ops_[2].detail2 = d2; });
            }
            if (sel3 && !cancel_) {
                Host::Post([this] { ops_[3].st = St::Running; phase_ = Lazy(L"Abriendo el Liberador de espacio..."); });
                DWORD err = 0;
                bool ok = Cleaner::LaunchCleanmgr(&err);
                if (!ok) ++errors; else ++worked;
                Host::Post([this, ok, err] {
                    ops_[3].adv = Advice::State::CleanMgr;
                    ops_[3].st = ok ? St::Opened : St::Failed;
                    ops_[3].detail = Lazy(ok ? L"Cleanmgr se ha abierto en su propia ventana." : L"No se pudo abrir Cleanmgr.");
                    if (!ok) ops_[3].detail2 = [err] { return Lang::Fmt(T(L"Código de error {0}"), { std::to_wstring(err) }); };
                });
            }
            bool cancelled = cancel_.load();
            Host::Post([this, totalBytes, totalFiles, pendingBytes, binCountUnknown, errors, worked, omissions, cancelled] {
                for (auto& op : ops_) if (op.st == St::Waiting) { op.st = St::Cancelled; op.detail = Lazy(L"No se ejecutó: limpieza detenida."); }
                // Completed (with or without omissions) -> success; partly or wholly failed -> error.
                end_ = cancelled ? End::Cancelled : errors ? End::Issues : End::Ok;
                endPending_ = true;
                phase_ = Lazy(L"Finalizando limpieza...");
                final_ = [this, totalBytes, totalFiles, pendingBytes, binCountUnknown, errors, worked, omissions, cancelled] {
                running_ = false; finished_ = true; summaryOk_ = errors == 0;
                bool allFailed = errors && !worked;
                bool approx = pendingBytes || binCountUnknown;
                uint64_t b = totalBytes + pendingBytes;
                summary_ = [=] {
                    std::wstring t;
                    if (cancelled) t = std::wstring(T(L"Limpieza detenida")) + (b ? L"  \x00B7  " + Lang::Fmt(T(approx ? L"se liberaron aprox. {0}" : L"se liberaron {0}"), { FormatBytes(b) }) : std::wstring());
                    else if (b) t = Lang::Fmt(T(approx ? L"Se liberaron aprox. {0}" : L"Se liberaron {0}"), { FormatBytes(b) }) + L"  \x00B7  " + FormatCount(totalFiles) + T(L" elementos eliminados");
                    else if (allFailed) t = T(L"No se pudo completar la limpieza");
                    else t = totalFiles ? FormatCount(totalFiles) + T(L" elementos eliminados") : std::wstring(T(binCountUnknown ? L"Limpieza terminada" : L"No había nada que eliminar"));
                    if (errors) t += std::wstring(L"  \x00B7  ") + T(L"revisa los detalles");
                    else if (omissions && !cancelled) t += std::wstring(L"  \x00B7  ") + T(L"con omisiones");
                    return t;
                };
                Host::Announce(Show(summary_));
                };
            });
            CoUninitialize();
        }).detach();
    }
};

}

std::unique_ptr<Page> MakeCleanerPage() { return std::make_unique<CleanerPage>(); }
