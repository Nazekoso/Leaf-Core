// Leaf Core: window, frame loop, chrome, navigation and theme.
#include "core/Common.h"
#include "core/Gfx.h"
#include "core/Host.h"
#include "core/Settings.h"
#include "core/Sys.h"
#include "ui/Ui.h"
#include "ui/Access.h"
#include "modules/StartupEngine.h"
#include "modules/UpdaterEngine.h"
#include "modules/SystemEngine.h"
#include "modules/SelfUpdateEngine.h"
#include "modules/SelfUpdateUi.h"
#include <dwmapi.h>
#include <windowsx.h>
#include <shellapi.h>
#include <deque>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#define DWMWA_SYSTEMBACKDROP_TYPE_ 38
#define DWMWA_MICA_EFFECT_ 1029
#define DWMWA_WINDOW_CORNER_PREFERENCE_ 33

namespace {

enum class Backdrop { None, Mica21H2, Acrylic };
constexpr int kMinW = 820, kMinH = 540;   // DIPs
constexpr float kStrip = 44.f;            // caption strip without DWM glass (DIPs)
constexpr UINT_PTR kUpdateTimer = 1;      // looks for a new version of Leaf Core
constexpr UINT kUpdateEvery = 6 * 3600 * 1000;

struct App {
    HWND hwnd = nullptr;
    Gfx gfx;
    Ui ui{ gfx };
    float dpi = 96.f;
    Backdrop backdrop = Backdrop::None;
    bool darkTarget = true;
    Season season = Season::Summer, seasonFrom = Season::Summer;   // seasonFrom: palette being faded out
    bool active = true;
    int page = PageCleaner, prevPage = PageCleaner;
    std::unique_ptr<Page> pages[PageCount];
    LARGE_INTEGER qpcFreq{}, qpcLast{};
    bool needFrame = true;
    bool admin = false;
#ifdef WT_TEST_HOOKS
    bool testInput = false;
    bool testNoBackdrop = false;   // --test-no-backdrop: the Windows 10 path (solid background) on Windows 11
    float testDpi = 0;             // --test-dpi=120: render at another scale (120 = 125 %) without touching Windows settings
#endif

    // Caption buttons (DIPs) recorded each frame for hit-testing.
    RectF capMin, capMax, capClose;
    bool maxHover = false, maxDown = false, trackingNc = false, trackingClient = false;

    std::mutex qMutex;
    std::deque<std::function<void()>> queue;
} g;

float Px2Dip(int v) { return v * 96.f / g.dpi; }

void ApplyBackdrop() {
    BOOL dark = g.darkTarget;
    DwmSetWindowAttribute(g.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DWORD build = Sys::WindowsBuild();
#ifdef WT_TEST_HOOKS
    if (g.testNoBackdrop) build = 19045;   // behave as Windows 10 22H2
#endif
    if (build >= 22000) {
        int corner = 2;   // round
        DwmSetWindowAttribute(g.hwnd, DWMWA_WINDOW_CORNER_PREFERENCE_, &corner, sizeof(corner));
    }
    if (build >= 22621) {
        int type = 3;     // DWMSBT_TRANSIENTWINDOW: Acrylic
        if (SUCCEEDED(DwmSetWindowAttribute(g.hwnd, DWMWA_SYSTEMBACKDROP_TYPE_, &type, sizeof(type)))) g.backdrop = Backdrop::Acrylic;
    } else if (build >= 22000) {
        BOOL on = TRUE;   // Windows 11 21H2: only Mica is available
        if (SUCCEEDED(DwmSetWindowAttribute(g.hwnd, DWMWA_MICA_EFFECT_, &on, sizeof(on)))) g.backdrop = Backdrop::Mica21H2;
    }
    MARGINS m{ 0, 0, 1, 0 };
    if (g.backdrop != Backdrop::None) {
        RECT rc; GetClientRect(g.hwnd, &rc);
        int strip = (int)(kStrip * g.dpi / 96.f);
        m = MARGINS{ 0, 0, 0, std::max(1, (int)(rc.bottom - strip)) };   // glass from the bottom up to the caption strip
    }
    DwmExtendFrameIntoClientArea(g.hwnd, &m);
}

void SetTheme(bool dark, bool persist) {
    g.darkTarget = dark;
    ApplyBackdrop();
    if (persist) Settings::SetTheme(dark ? L"dark" : L"light");
    g.needFrame = true;
    g.ui.KeepAnimating();   // also when called mid-frame from the Ajustes page
}

void SetSeason(Season s) {
    if (s == g.season) return;
    g.seasonFrom = g.season;
    g.season = s;
    g.ui.AnimSet(MakeId("season-t"), 0.f);
    Settings::Set(L"season", SeasonKey(s));
    g.ui.KeepAnimating();   // may run mid-frame (keyboard / Narrator): make sure the cross-fade gets its next frame
}

// ---- Drawing ---------------------------------------------------------------

void DrawBackground(const RectF& w, float pageShift, float seasonT) {
    Ui& ui = g.ui;
    if (g.backdrop == Backdrop::None) ui.g.Clear(ui.pal.baseOpaque);
    else {
        ui.g.Clear(D2D1::ColorF(0, 0, 0, 0));
        ui.g.FillRect({ w.x, w.y + kStrip, w.w, w.h - kStrip }, ui.pal.base);
        ui.g.FillRect({ w.x, w.y, w.w, kStrip }, ui.pal.baseOpaque);   // no backdrop here: equivalent solid tone
        // Fade the solid strip into the Acrylic below so there is no hard seam.
        ui.g.FillRoundGradient({ w.x, w.y + kStrip, w.w, 36.f }, 0.f, ui.pal.baseOpaque, WithAlpha(ui.pal.baseOpaque, 0.f), false);
    }
    // Discreet multicolor "aurora": three soft blobs that drift slightly with the active page.
    float a = ui.pal.auroraAlpha * (g.active ? 1.f : 0.6f);
    ui.g.RadialGlow(w.x + w.w * (0.12f + 0.05f * pageShift), w.y + w.h * 0.10f, w.w * 0.42f, w.h * 0.55f, WithAlpha(ui.pal.aurora[0], a));
    ui.g.RadialGlow(w.x + w.w * (0.95f - 0.04f * pageShift), w.y + w.h * (0.35f + 0.06f * pageShift), w.w * 0.38f, w.h * 0.6f, WithAlpha(ui.pal.aurora[1], a * 0.9f));
    ui.g.RadialGlow(w.x + w.w * (0.45f + 0.08f * pageShift), w.y + w.h * 1.05f, w.w * 0.5f, w.h * 0.45f, WithAlpha(ui.pal.aurora[2], a * 0.8f));
    // Botanical shadows of the season in two corners; they cross-fade with the season palette
    // and drift a few DIPs with the page, like the aurora.
    // Light theme: the text tone tinted by the season; dark theme: a deeper shade, so they stay shadows.
    D2D1_COLOR_F onLight = LerpColor(ui.pal.text, ui.pal.accent, 0.3f), onDark = LerpColor(D2D1::ColorF(0, 0, 0), ui.pal.accent, 0.12f);
    onLight.a = 0.11f; onDark.a = 0.30f;
    D2D1_COLOR_F leaf = LerpColor(onLight, onDark, ui.dark);
    leaf.a *= g.active ? 1.f : 0.75f;
    float s = std::min(w.w, w.h), dx = 6.f * pageShift;
    auto sprays = [&](Season se, float k) {
        if (k <= 0.01f) return;
        D2D1_COLOR_F c = WithAlpha(leaf, k);
        ui.g.Foliage((int)se, 0, w.r() + dx, w.y, s * 0.78f, true, false, c, 10.f, 16.f);
        ui.g.Foliage((int)se, 1, w.x - dx, w.b(), s * 0.62f, false, true, c, 10.f, 16.f);
    };
    if (g.seasonFrom != g.season) sprays(g.seasonFrom, 1.f - seasonT);
    sprays(g.season, g.seasonFrom != g.season ? seasonT : 1.f);
}

void DrawCaption(const RectF& w) {
    Ui& ui = g.ui;
    // Logo mark + title.
    RectF logo{ 18, 13, 18, 18 };
    // One quarter per season, as in the app icon: spring top-left, summer top-right, autumn
    // bottom-right, winter bottom-left; light or dark accents following the theme.
    for (int i = 0; i < 4; ++i) {
        float qx = (i == 1 || i == 2) ? logo.w / 2 : 0, qy = i >= 2 ? logo.h / 2 : 0;
        ui.g.PushClip({ logo.x + qx, logo.y + qy, logo.w / 2, logo.h / 2 });
        ui.g.FillRound(logo, 5, LerpColor(SeasonPalette((Season)i, false).accent, SeasonPalette((Season)i, true).accent, ui.dark));
        ui.g.PopClip();
    }
    ui.g.Leaf(logo.x + 9.f, logo.y + 9.f, 13.f, 35.f, ui.pal.onAccent, Rgba(0x000000, 0.35f));
    ui.g.Text(L"Leaf Core", { 46, 0, 300, 44 }, 12.5f, WithAlpha(ui.pal.text, g.active ? 0.9f : 0.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.AccText(MakeId("cap-title"), { 46, 0, 70, 44 }, L"Leaf Core");
    if (g.admin) {
        float px = 46 + ui.g.MeasureText(L"Leaf Core", 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300) + 14;   // pill follows the title
        ui.Pill({ px, 13, ui.g.MeasureText(T(L"ADMINISTRADOR"), 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22, 20 }, T(L"ADMINISTRADOR"), ui.pal.warn);
        ui.AccText(MakeId("cap-admin"), { px, 13, 112, 20 }, T(L"Ejecutándose como administrador"));
    }

    float bw = 46, bh = 32;
    g.capClose = { w.r() - bw, 0, bw, bh };
    g.capMax = { w.r() - 2 * bw, 0, bw, bh };
    g.capMin = { w.r() - 3 * bw, 0, bw, bh };
    auto cap = [&](Id id, const RectF& r, wchar_t glyph, bool hovOverride, bool isClose, const wchar_t* name) {
        bool hov = hovOverride || ui.Hover(r);
        ui.AccAdd(id, AccRole::Button, name, r);
        bool focused = ui.Focusable(id, r);
        float h = ui.Anim(id, hov || focused ? 1.f : 0.f, 20.f);
        D2D1_COLOR_F bg = isClose ? Rgba(0xC42B1C, h) : WithAlpha(ui.pal.surfaceHi, h * 1.2f);
        ui.g.FillRect(r, bg);
        ui.g.Icon(glyph, r, 10.f, isClose ? LerpColor(ui.pal.text, Rgba(0xFFFFFF), h) : ui.pal.text);
        return (hov && ui.released) || ui.FocusActivated(id);
    };
    if (cap(MakeId("capmin"), g.capMin, Glyph::Minimize, false, false, T(L"Minimizar"))) PostMessageW(g.hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);
    bool zoomed = IsZoomed(g.hwnd);
    // Mouse clicks on maximize arrive as WM_NCLBUTTONUP (HTMAXBUTTON); this path is keyboard / Narrator.
    if (cap(MakeId("capmax"), g.capMax, zoomed ? Glyph::Restore : Glyph::Maximize, g.maxHover, false, zoomed ? T(L"Restaurar") : T(L"Maximizar")) && !ui.released)
        ShowWindow(g.hwnd, zoomed ? SW_RESTORE : SW_MAXIMIZE);
    if (cap(MakeId("capclose"), g.capClose, Glyph::Close, false, true, T(L"Cerrar"))) PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
}

void ShowPage(int p) {
    if (p == g.page || p < 0 || p >= PageCount || !g.pages[p]) return;
    if (p == PageSettings) g.prevPage = g.page;   // Ajustes returns to where it was opened from
    g.pages[g.page]->OnHide();
    g.page = p; g.pages[p]->OnShow(); g.ui.AnimSet(MakeId("pageT"), 0.f);
    g.needFrame = true; g.ui.KeepAnimating();
}

// Rail: the three sections at the top, Ajustes alone in the bottom-left corner. One selection
// highlight glides between them.
void DrawNav(const RectF& rail) {
    Ui& ui = g.ui;
    struct Item { const wchar_t* label; wchar_t glyph; } items[PageCount] = {
        { L"Limpieza", Glyph::Sparkle }, { L"Reparar", Glyph::Repair }, { L"Updater", Glyph::Update },
        { L"Monitor", Glyph::Monitor }, { L"Unidades", Glyph::Drive }, { L"Aplicaciones", Glyph::Apps }, { L"Ajustes", Glyph::Gear } };
    const float top = rail.y + 8, groupGap = 13;
    // Items shrink a little when the window is short, so Ajustes never overlaps them.
    int shown = 0; for (int i = 0; i < PageSettings; ++i) if (g.pages[i]) ++shown;
    const float ih = std::clamp((rail.h - 8 - 2 * groupGap - 84 - 12 - (shown - 1) * 6.f) / std::max(1, shown), 50.f, 64.f);
    auto itemRect = [&](int i) {
        if (i == PageSettings) return RectF{ rail.x + 10, rail.b() - 64 - 12, rail.w - 20, 64 };
        float y = top; int prevGroup = 0;
        for (int k = 0; k < i; ++k) if (g.pages[k]) y += ih + 6;
        for (int k = 0; k <= i; ++k) if (g.pages[k]) { int gr = k <= PageUpdater ? 0 : k <= PageDrives ? 1 : 2; if (gr != prevGroup) { y += groupGap; prevGroup = gr; } }
        return RectF{ rail.x + 10, y, rail.w - 20, ih };
    };
    // Thin separators between the groups (Mantenimiento | Sistema | Administración).
    for (int gr : { PageMonitor, PageApps })
        if (g.pages[gr]) { RectF r = itemRect(gr); ui.g.FillRect({ rail.x + 24, r.y - 6 - groupGap / 2, rail.w - 48, 1 }, WithAlpha(ui.pal.textFaint, 0.25f)); }
    RectF cur = itemRect(g.page);
    float selY = ui.Anim(MakeId("navsel"), cur.y, 16.f), selH = ui.Anim(MakeId("navselh"), cur.h, 16.f);
    RectF sel{ rail.x + 10, selY, rail.w - 20, selH };
    ui.g.FillRound(sel, 12, ui.pal.surfaceHi);
    ui.g.StrokeRound(sel, 12, ui.pal.stroke);
    ui.g.FillRoundGradient({ sel.x, sel.y + 18, 3, selH - 36 }, 1.5f, ui.pal.accent, ui.pal.accent2, false);
    for (int i = 0; i < PageCount; ++i) {
        if (!g.pages[i]) continue;
        RectF r = itemRect(i);
        Id id = MakeId("nav", i);
        bool hov = ui.Hover(r);
        if (hov) ui.wantHand = true;
        const wchar_t* label = T(items[i].label);
        AccNode& an = ui.AccAdd(id, i == PageSettings ? AccRole::Button : AccRole::Tab, label, r);
        an.selected = g.page == i;
        if (i == PageSettings) an.help = T(L"Apariencia, idioma y actualizaciones de Leaf Core");
        else if (g.pages[i]->Busy()) an.help = Lang::Fmt(T(L"En curso: {0}"), { T(g.pages[i]->BusyText()) });
        bool focused = ui.Focusable(id, r);
        if ((hov && ui.released) || ui.FocusActivated(id)) ShowPage(i);
        float h = ui.Lit(id, hov || focused);
        float s = ui.Anim(id + 9, g.page == i ? 1.f : 0.f, 14.f);
        if (h > 0.01f && g.page != i) ui.g.FillRound(r, 12, WithAlpha(ui.pal.surface, h));
        ui.Glow(id, r, 12, h);
        D2D1_COLOR_F ic = LerpColor(ui.pal.textDim, ui.pal.accent, s);
        // The gear turns a little on hover and when Ajustes opens.
        float spin = i == PageSettings ? 45.f * ui.Anim(id + 10, std::max(h, s), 10.f) : 0.f;
        const float k = (r.h - 50) / 14;   // 0 compact .. 1 full height
        RectF ir{ r.x, r.y + 6 + 4 * k, r.w, 26 };
        D2D1_MATRIX_3X2_F old; ui.g.dc()->GetTransform(&old);
        if (spin > 0.1f) ui.g.dc()->SetTransform(D2D1::Matrix3x2F::Rotation(spin, { ir.x + ir.w / 2, ir.y + ir.h / 2 }) * old);
        ui.g.Icon(items[i].glyph, ir, 18.f + 1.f * s, ic);
        ui.g.dc()->SetTransform(old);
        // Long translations shrink to fit the 64 DIP rail item.
        float fs = 11.f, lw = ui.g.MeasureText(label, fs, g.page == i ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL);
        if (lw > r.w - 6) fs = std::max(8.5f, fs * (r.w - 6) / lw);
        ui.g.Text(label, { r.x - 2, r.y + 32 + 6 * k, r.w + 4, 16 }, fs, LerpColor(ui.pal.textFaint, ui.pal.text, std::max(s, h * 0.6f)),
                  g.page == i ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, Align::Center);
        // Busy dot when a page has work running in the background.
        if (g.pages[i]->Busy()) {
            float pulse = 0.6f + 0.4f * sinf((float)ui.time * 4.f);
            ui.KeepAnimating();
            ui.g.FillEllipse(r.r() - 14, r.y + 12, 3.5f, 3.5f, WithAlpha(ui.pal.accent2, pulse));
        }
        if (focused) ui.FocusRing(r, 12);
    }
}

void Frame() {
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    float dt = (float)(now.QuadPart - g.qpcLast.QuadPart) / g.qpcFreq.QuadPart;
    g.qpcLast = now;
    Ui& ui = g.ui;
    ui.dt = std::clamp(dt, 0.001f, 0.05f);
    ui.time += ui.dt;
    if (!g.gfx.Begin(g.dpi)) return;
    ui.BeginFrame();
    ui.dark = ui.Anim(MakeId("theme-t"), g.darkTarget ? 1.f : 0.f, 6.f);
    float st = ui.Anim(MakeId("season-t"), 1.f, 6.f);   // season cross-fade
    Palette light = LerpPalette(SeasonPalette(g.seasonFrom, false), SeasonPalette(g.season, false), st);
    Palette dark = LerpPalette(SeasonPalette(g.seasonFrom, true), SeasonPalette(g.season, true), st);
    ui.pal = LerpPalette(light, dark, ui.dark);

    D2D1_SIZE_F sz = g.gfx.dc()->GetSize();
    RectF w{ 0, 0, sz.width, sz.height };
    float shift = ui.Anim(MakeId("aurora"), (float)g.page, 3.f);
    DrawBackground(w, shift, st);

    const float capH = 44, railW = 84;
    RectF rail{ 0, capH, railW, w.h - capH };
    RectF content{ railW, capH, w.w - railW, w.h - capH };

    // Page with fade/slide-in transition.
    float t = ui.Anim(MakeId("pageT"), 1.f, 9.f);
    ui.g.SetOpacity(t);
    ui.g.dc()->SetTransform(D2D1::Matrix3x2F::Translation(0, 14.f * (1 - t) * (1 - t)));
    // Pointer coordinates are in the untransformed space; widgets moving 14px during a
    // 200ms fade is visually fine and keeps hit-testing simple.
    // The update notice floats over the page: under it the page sees no pointer.
    const float mx = ui.mx, my = ui.my, wheel = ui.wheel;
    if (SelfUpdateUi::CardRect(ui, content).contains(mx, my)) { ui.mx = ui.my = -1; ui.wheel = 0; }
    g.pages[g.page]->Draw(ui, content);
    ui.mx = mx; ui.my = my; ui.wheel = wheel;
    ui.g.dc()->SetTransform(D2D1::Matrix3x2F::Identity());
    ui.g.SetOpacity(1.f);

    DrawNav(rail);
    DrawCaption(w);
    SelfUpdateUi::DrawCard(ui, content);
    ui.EndFrame();
    g.gfx.End();
    Access::AfterFrame();
    g.needFrame = false;
    if (!ui.wantHand) SetCursor(LoadCursorW(nullptr, IDC_ARROW));
}

// ---- Window ----------------------------------------------------------------

LRESULT HitTest(HWND hwnd, POINT sp) {
    POINT p = sp; ScreenToClient(hwnd, &p);
    RECT rc; GetClientRect(hwnd, &rc);
    float x = Px2Dip(p.x), y = Px2Dip(p.y), W = Px2Dip(rc.right), H = Px2Dip(rc.bottom);
    if (!IsZoomed(hwnd)) {
        const float b = 6;
        bool l = x < b, r = x >= W - b, t = y < b, bt = y >= H - b;
        if (t && l) return HTTOPLEFT; if (t && r) return HTTOPRIGHT;
        if (bt && l) return HTBOTTOMLEFT; if (bt && r) return HTBOTTOMRIGHT;
        if (l) return HTLEFT; if (r) return HTRIGHT; if (t) return HTTOP; if (bt) return HTBOTTOM;
    }
    if (g.capMax.contains(x, y)) return HTMAXBUTTON;   // enables Windows 11 snap layouts
    if (g.capMin.contains(x, y) || g.capClose.contains(x, y)) return HTCLIENT;
    if (y < 44 && x > 84) return HTCAPTION;
    if (y < 44 && x < 84) return HTCAPTION;
    return HTCLIENT;
}

void SetMouse(LPARAM lp) {
    g.ui.mx = Px2Dip(GET_X_LPARAM(lp));
    g.ui.my = Px2Dip(GET_Y_LPARAM(lp));
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // Messages sent from inside CreateWindowEx arrive before the renderer and pages exist.
    if (!g.hwnd) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_SYSCOMMAND:
        // Windows only plays the minimize/restore animation for windows with WS_CAPTION. Add it just
        // for the minimized period (no caption is visible then); WM_SIZE removes it once restored.

        break;
    case WM_NCCALCSIZE:
        if (wp) {
            // Remove the standard frame; when maximized, keep the client inside the monitor.
            if (IsZoomed(hwnd)) {
                auto* p = (NCCALCSIZE_PARAMS*)lp;
                UINT d = GetDpiForWindow(hwnd);
                int f = GetSystemMetricsForDpi(SM_CXFRAME, d) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, d);
                int fy = GetSystemMetricsForDpi(SM_CYFRAME, d) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, d);
                p->rgrc[0].left += f; p->rgrc[0].right -= f; p->rgrc[0].top += fy; p->rgrc[0].bottom -= fy;
            }
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        LRESULT r = HitTest(hwnd, { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        return r;
    }
    case WM_NCMOUSEMOVE: {
        bool h = wp == HTMAXBUTTON;
        if (h != g.maxHover) { g.maxHover = h; g.needFrame = true; }
        if (!g.trackingNc) { TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE | TME_NONCLIENT, hwnd, 0 }; TrackMouseEvent(&t); g.trackingNc = true; }
        g.ui.mx = g.ui.my = -1;
        break;
    }
    case WM_NCMOUSELEAVE:
        g.trackingNc = false;
        if (g.maxHover) { g.maxHover = false; g.needFrame = true; }
        break;
    case WM_NCLBUTTONDOWN:
        if (wp == HTMAXBUTTON) { g.maxDown = true; return 0; }
        break;
    case WM_NCLBUTTONUP:
        if (wp == HTMAXBUTTON && g.maxDown) { g.maxDown = false; ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE); return 0; }
        g.maxDown = false;
        break;
    case WM_MOUSEMOVE:
        SetMouse(lp);
        if (g.maxHover) g.maxHover = false;
        if (!g.trackingClient) { TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, hwnd, 0 }; TrackMouseEvent(&t); g.trackingClient = true; }
        g.needFrame = true;
        return 0;
    case WM_MOUSELEAVE:
        g.trackingClient = false;
#ifdef WT_TEST_HOOKS
        if (g.testInput) return 0;   // automated UI tests post synthetic moves while the real cursor is elsewhere
#endif
        g.ui.mx = g.ui.my = -1;
        g.needFrame = true;
        return 0;
    case WM_LBUTTONDOWN:
        SetMouse(lp); SetCapture(hwnd);
        g.ui.mouseDown = true; g.ui.pressed = true; g.needFrame = true;
        return 0;
    case WM_LBUTTONUP:
        SetMouse(lp); ReleaseCapture();
        g.ui.mouseDown = false; g.ui.released = true; g.needFrame = true;
        return 0;
    case WM_MOUSEWHEEL:
        g.ui.wheel += GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;
        g.needFrame = true;
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_TAB) { (GetKeyState(VK_SHIFT) < 0 ? g.ui.keyShiftTab : g.ui.keyTab) = true; g.needFrame = true; }
        else if (wp == VK_RETURN || wp == VK_SPACE) { g.ui.keyActivate = true; g.needFrame = true; }
        else if (wp == VK_BACK) { g.ui.keyBack = true; g.needFrame = true; }
        else if (GetKeyState(VK_CONTROL) < 0 && wp == 'V') {   // paste into the focused text box
            if (IsClipboardFormatAvailable(CF_UNICODETEXT) && OpenClipboard(hwnd)) {
                if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) if (auto* t = (const wchar_t*)GlobalLock(h)) {
                    for (const wchar_t* c = t; *c && g.ui.chars.size() < 200; ++c) g.ui.chars += (*c == L'\r' || *c == L'\n' || *c == L'\t') ? L' ' : *c;
                    GlobalUnlock(h);
                }
                CloseClipboard();
            }
            g.needFrame = true;
        }
        else if (GetKeyState(VK_CONTROL) < 0 && wp >= '1' && wp <= '9') {   // Ctrl+N: N-th section of the rail
            for (int i = 0, n = (int)(wp - '1'); i < PageSettings; ++i) if (g.pages[i] && n-- == 0) { ShowPage(i); break; }
        }
        else if (wp == VK_ESCAPE && g.pages[g.page]->OnEscape()) g.needFrame = true;   // a page dialog closes first
        else if (wp == VK_ESCAPE && g.page == PageSettings) ShowPage(g.prevPage);   // Esc leaves Ajustes
        return 0;
    case WM_CHAR:
        if (wp >= 32 && wp != 127) { g.ui.chars += (wchar_t)wp; g.needFrame = true; }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, g.ui.wantHand ? IDC_HAND : IDC_ARROW)); return TRUE; }
        break;
    case WM_ACTIVATE:
        g.active = LOWORD(wp) != WA_INACTIVE;
        g.needFrame = true;
        break;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) ApplyBackdrop();   // glass margins follow the height
        g.gfx.Resize(LOWORD(lp), HIWORD(lp));
        if (wp != SIZE_MINIMIZED) Frame();   // repaint immediately for smooth live resizing
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        // Fits a 1366x768 screen at 125 % scaling (about 1093x576 DIP of work area).
        mm->ptMinTrackSize = { (LONG)(kMinW * g.dpi / 96), (LONG)(kMinH * g.dpi / 96) };

        return 0;
    }
    case WM_DPICHANGED: {
        g.dpi = (float)HIWORD(wp);
#ifdef WT_TEST_HOOKS
        if (g.testDpi > 0) g.dpi = g.testDpi;
#endif
        RECT* r = (RECT*)lp;
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SETTINGCHANGE:
        // Follow Windows' theme live, unless the user picked one manually.
        if (lp && wcscmp((const wchar_t*)lp, L"ImmersiveColorSet") == 0 && Settings::GetTheme().empty()) SetTheme(SystemPrefersDark(), false);
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps; BeginPaint(hwnd, &ps); EndPaint(hwnd, &ps);
        Frame();
        return 0;
    }
    case WM_APP_UITASK: {
        std::deque<std::function<void()>> q;
        { std::lock_guard l(g.qMutex); q.swap(g.queue); }
        for (auto& f : q) f();
        g.needFrame = true;
        return 0;
    }
    case WM_TIMER:
        if (wp == kUpdateTimer) { SelfUpdateUi::CheckNow(false); g.needFrame = true; return 0; }
        break;
    case WM_CLOSE:
        for (auto& p : g.pages) if (p && p->Busy()) {
            std::wstring m = Lang::Fmt(T(L"Hay una operación en curso:\n\n{0}\n\nSi cierras ahora, la herramienta del sistema que se esté ejecutando seguirá trabajando en segundo plano hasta terminar. ¿Cerrar Leaf Core?"),
                                       { T(p->BusyText()) });
            if (MessageBoxW(hwnd, m.c_str(), L"Leaf Core", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return 0;
            break;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_GETOBJECT: {
        LRESULT r;
        if (Access::OnGetObject(wp, lp, r)) return r;
        break;
    }
    case WM_DESTROY:
        Access::Shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

namespace Host {
void Post(std::function<void()> fn) {
    { std::lock_guard l(g.qMutex); g.queue.push_back(std::move(fn)); }
    PostMessageW(g.hwnd, WM_APP_UITASK, 0, 0);
}
void Invalidate() { g.needFrame = true; }
void Announce(const std::wstring& text) { Access::Announce(text); }
bool IsAdmin() { return g.admin; }
bool AnyBusy() { for (auto& p : g.pages) if (p && p->Busy()) return true; return false; }
HWND Window() { return g.hwnd; }
Season CurrentSeason() { return g.season; }
void SetSeason(Season s) { ::SetSeason(s); }
int ThemeMode() { std::wstring t = Settings::GetTheme(); return t.empty() ? 0 : t == L"light" ? 1 : 2; }
void SetThemeMode(int mode) {
    Settings::SetTheme(mode == 1 ? L"light" : mode == 2 ? L"dark" : L"");
    SetTheme(mode == 0 ? SystemPrefersDark() : mode == 2, false);
}
void ShowPage(int page) { ::ShowPage(page); }
void NavigateBack() { ::ShowPage(g.prevPage); }
void RestartAsAdmin(int page) {
    std::wstring args = L"--page=" + std::to_wstring(page);
    if (Sys::RelaunchElevated(args)) PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
}
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g.admin = Sys::IsElevated();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
#ifdef WT_TEST_HOOKS
    // LC_TEST_DIR: preferences and updates in a sandbox folder instead of %LOCALAPPDATA%\LeafCore.
    { wchar_t d[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LC_TEST_DIR", d, MAX_PATH); if (n && n < MAX_PATH) Settings::OverrideDir(d); }
    // LC_TEST_STARTUP: startup entries under HKCU\Software\LeafCoreTest-<value> and <LC_TEST_DIR>\startup, never the real ones.
    { wchar_t d[64]; DWORD n = GetEnvironmentVariableW(L"LC_TEST_STARTUP", d, 64); if (n && n < 64) Startup::SetTestRoot(std::wstring(L"Software\\LeafCoreTest-") + d, Settings::Dir() + L"\\startup"); }
    // LC_TEST_APPS: the list of installed desktop applications under that same kind of key, never the real one.
    { wchar_t d[64]; DWORD n = GetEnvironmentVariableW(L"LC_TEST_APPS", d, 64); if (n && n < 64) Updater::SetTestRoot(std::wstring(L"Software\\LeafCoreTest-") + d); }
#endif
    if (int code = 0; argv && SelfUpdate::RunHelper(argc, argv, code)) { LocalFree(argv); return code; }
    std::wstring updatedFrom, shownEvent;   // set by the updater when it starts this process
    int updateFailed = 0;
    for (int i = 1; argv && i < argc; ++i) {
        if (wcsncmp(argv[i], L"--updated-from=", 15) == 0) updatedFrom = argv[i] + 15;
        else if (wcsncmp(argv[i], L"--shown=", 8) == 0) shownEvent = argv[i] + 8;
        else if (wcsncmp(argv[i], L"--update-failed=", 16) == 0) updateFailed = _wtoi(argv[i] + 16);
    }
#ifdef WT_TEST_HOOKS
    if (!shownEvent.empty() && GetEnvironmentVariableW(L"LC_TEST_BROKEN", nullptr, 0)) return 99;   // a new version that cannot start
#endif
    // Elevated helper for one "Finalizar proceso" confirmed in the Monitor: no window, exit code =
    // result. EndProcess re-checks the target itself, so the arguments are not trusted.
    for (int i = 1; argv && i < argc; ++i)
        if (wcsncmp(argv[i], L"--end-process=", 14) == 0) {
            wchar_t* end = nullptr;
            DWORD pid = wcstoul(argv[i] + 14, &end, 10);
            uint64_t created = end && *end == L':' ? _wcstoui64(end + 1, nullptr, 10) : 0;
            LocalFree(argv);
            return (int)SysMon::EndProcess(pid, created);
        }
    for (int i = 1; argv && i < argc; ++i)
        if (wcsncmp(argv[i], L"--page=", 7) == 0) g.page = std::clamp(_wtoi(argv[i] + 7), 0, PageCount - 1);   // a missing page falls back below   // used by RestartAsAdmin
#ifdef WT_TEST_HOOKS
        else if (wcscmp(argv[i], L"--test-input") == 0) g.testInput = true;
        else if (wcscmp(argv[i], L"--test-no-backdrop") == 0) g.testNoBackdrop = true;
        else if (wcsncmp(argv[i], L"--test-dpi=", 11) == 0) g.testDpi = (float)_wtoi(argv[i] + 11);
        else if (wcscmp(argv[i], L"--test-as-user") == 0) g.admin = false;   // UI preview of the non-elevated state
#endif
    LocalFree(argv);

    Lang::Load();   // before the pages: language of the first frame
    std::wstring t = Settings::GetTheme();
    g.darkTarget = t.empty() ? SystemPrefersDark() : t == L"dark";
    g.season = g.seasonFrom = SeasonFromKey(Settings::Get(L"season"));

    g.pages[PageCleaner] = MakeCleanerPage();
    g.pages[PageRepair] = MakeRepairPage();
    g.pages[PageUpdater] = MakeUpdaterPage();
    g.pages[PageMonitor] = MakeMonitorPage();
    g.pages[PageDrives] = MakeDrivesPage();
    g.pages[PageApps] = MakeAppsPage();
    g.pages[PageSettings] = MakeSettingsPage();
    if (!g.pages[g.page]) g.page = PageCleaner;

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LeafCoreWindow";
    RegisterClassExW(&wc);

    // Size the window for the monitor the cursor is on.
    POINT cur; GetCursorPos(&cur);
    HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) }; GetMonitorInfoW(mon, &mi);
    UINT mdx = 96, mdy = 96;
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (auto fn = (GetDpiForMonitorFn)GetProcAddress(LoadLibraryW(L"shcore.dll"), "GetDpiForMonitor")) fn(mon, 0, &mdx, &mdy);
    float s = mdx / 96.f;
    int W = (int)(1080 * s), H = (int)(740 * s);
    RECT wa = mi.rcWork;
    W = std::min<int>(std::max<int>(W, (int)(kMinW * s)), wa.right - wa.left);
    H = std::min<int>(std::max<int>(H, (int)(kMinH * s)), wa.bottom - wa.top);
    int X = wa.left + (wa.right - wa.left - W) / 2, Y = wa.top + (wa.bottom - wa.top - H) / 2;

    g.hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, wc.lpszClassName, L"Leaf Core",
                             // Native style keeps the system animations, Snap and Alt+Space; the caption strip stays out of
                             // the DWM glass (ApplyBackdrop) so DWM draws no caption buttons under ours.
                             WS_OVERLAPPEDWINDOW, X, Y, W, H, nullptr, nullptr, inst, nullptr);
    if (!g.hwnd) return 1;
    g.dpi = (float)GetDpiForWindow(g.hwnd);
#ifdef WT_TEST_HOOKS
    if (g.testDpi > 0) g.dpi = g.testDpi;
#endif
    Access::Init(g.hwnd, &g.ui, &g.dpi);
    ApplyBackdrop();
    if (!g.gfx.Init(g.hwnd)) {
        MessageBoxW(g.hwnd, T(L"No se pudo inicializar Direct2D/DirectComposition en este equipo."), L"Leaf Core", MB_ICONERROR);
        return 2;
    }
    QueryPerformanceFrequency(&g.qpcFreq);
    QueryPerformanceCounter(&g.qpcLast);
    g.ui.AnimSet(MakeId("pageT"), 0.f);
    SetWindowPos(g.hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    ShowWindow(g.hwnd, show);
    g.pages[g.page]->OnShow();
    Frame();
    // Tells the updater that this version works; without it the previous one comes back.
    if (HANDLE e = shownEvent.empty() ? nullptr : OpenEventW(EVENT_MODIFY_STATE, FALSE, shownEvent.c_str())) { SetEvent(e); CloseHandle(e); }
    SelfUpdateUi::Start(updatedFrom, updateFailed);
    SelfUpdateUi::CheckNow(false);
    SetTimer(g.hwnd, kUpdateTimer, kUpdateEvery, nullptr);

    // Render only while something changes or animates; otherwise block in GetMessage (0% CPU idle).
    MSG m;
    for (;;) {
        bool animate = (g.needFrame || g.ui.Animating()) && !IsIconic(g.hwnd);
        if (animate) {
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                if (m.message == WM_QUIT) return (int)m.wParam;
                TranslateMessage(&m); DispatchMessageW(&m);
            }
            Frame();   // Present(1) paces this loop to the display refresh rate
        } else {
            if (GetMessageW(&m, nullptr, 0, 0) <= 0) return (int)m.wParam;
            TranslateMessage(&m); DispatchMessageW(&m);
        }
    }
}
