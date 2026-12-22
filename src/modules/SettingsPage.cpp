// Ajustes: Apariencia (season and light/dark mode), Idioma and Actualizaciones. Every change applies
// and saves at once. "Volver" (or Esc) returns to the section Ajustes was opened from.
#include "../core/Host.h"
#include "../ui/Ui.h"
#include "SelfUpdateUi.h"

namespace {

struct SeasonInfo { const wchar_t* name; const wchar_t* desc; };
const SeasonInfo kSeasons[] = {
    { L"Primavera", L"Rosa floral" },
    { L"Verano", L"Verde y menta" },
    { L"Otoño", L"Cobre y tonos tierra" },
    { L"Invierno", L"Azul hielo" },
};
struct ModeInfo { const wchar_t* name; wchar_t glyph; };
const ModeInfo kModes[] = { { L"Como Windows", Glyph::Windows }, { L"Claro", Glyph::Sun }, { L"Oscuro", Glyph::Moon } };

constexpr wchar_t kBack = 0xE72B, kPalette = 0xE790, kGlobe = 0xE774;

class SettingsPage : public Page {
public:
    void OnShow() override { entered_ = false; }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 24 };

        // Header: back, title, one line of help.
        if (ui.IconButton(MakeId("st-back"), { a.x - 6, a.y + 2, 34, 34 }, kBack, ui.pal.text, true, T(L"Volver")))
            Host::NavigateBack();
        float tx = a.x + 38;
        ui.g.Text(T(L"Ajustes"), { tx, a.y, a.w - 38, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.AccText(MakeId("st-title"), { tx, a.y, a.w - 38, 36 }, T(L"Ajustes"));
        ui.g.Text(T(L"Los cambios se aplican y se guardan al momento."), { tx, a.y + 37, a.w - 38, 20 }, 13.f, ui.pal.textFaint);

        // Section switcher: a segmented control with a sliding highlight.
        const wchar_t* secs[3] = { T(L"Apariencia"), T(L"Idioma"), T(L"Actualizaciones") };
        const wchar_t secGlyph[3] = { kPalette, kGlobe, Glyph::Update };
        float sw0 = 0;
        for (auto* t : secs) sw0 = std::max(sw0, ui.g.MeasureText(t, 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD));
        float segW = sw0 + 58, segH = 38;
        RectF seg{ a.x, a.y + 72, 3 * segW + 8, segH + 8 };
        ui.g.FillRound(seg, 12, ui.pal.surface);
        ui.g.StrokeRound(seg, 12, ui.pal.stroke);
        float hx = ui.Anim(MakeId("st-segx"), seg.x + 4 + section_ * segW, 16.f);
        RectF hl{ hx, seg.y + 4, segW, segH };
        ui.g.FillRound(hl, 9, ui.pal.surfaceHi);
        ui.g.StrokeRound(hl, 9, WithAlpha(ui.pal.accent, 0.35f));
        for (int i = 0; i < 3; ++i) {
            RectF r{ seg.x + 4 + i * segW, seg.y + 4, segW, segH };
            Id id = MakeId("st-sec", i);
            bool hov = ui.Hover(r);
            if (hov) ui.wantHand = true;
            AccNode& n = ui.AccAdd(id, AccRole::Tab, secs[i], r);
            n.selected = section_ == i;
            bool focused = ui.Focusable(id, r);
            if (((hov && ui.released) || ui.FocusActivated(id)) && section_ != i) { section_ = i; ui.AnimSet(MakeId("st-in"), 0.f); }
            float s = ui.Anim(id, section_ == i ? 1.f : 0.f, 14.f), h = ui.Lit(id + 1, hov || focused);
            ui.Glow(id, r, 9, h);
            D2D1_COLOR_F c = LerpColor(ui.pal.textDim, ui.pal.text, std::max(s, h * 0.7f));
            float tw = ui.g.MeasureText(secs[i], 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            float x0 = r.x + (r.w - tw - 24) / 2;
            ui.g.Icon(secGlyph[i], { x0, r.y, 16, r.h }, 14.f, LerpColor(c, ui.pal.accent, s));
            ui.g.Text(secs[i], { x0 + 24, r.y, tw + 4, r.h }, 13.f, c, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            if (focused) ui.FocusRing(r, 9);
        }

        // Section content: fades and slides in from the side it comes from.
        float t = ui.Anim(MakeId("st-in"), 1.f, 9.f);
        if (!entered_) { ui.AnimSet(MakeId("st-in"), 1.f); t = 1.f; entered_ = true; }
        float o = ui.g.Opacity();
        D2D1_MATRIX_3X2_F old; ui.g.dc()->GetTransform(&old);
        ui.g.SetOpacity(o * t);
        ui.g.dc()->SetTransform(D2D1::Matrix3x2F::Translation((section_ ? 18.f : -18.f) * (1 - t) * (1 - t), 0) * old);
        RectF body{ a.x, seg.b() + 22, a.w, a.b() - seg.b() - 22 };
        if (section_ == 0) Appearance(ui, body); else if (section_ == 1) Language(ui, body); else SelfUpdateUi::DrawSettings(ui, body);
        ui.g.dc()->SetTransform(old);
        ui.g.SetOpacity(o);
    }

private:
    int section_ = 0;
    bool entered_ = false;

    static void Heading(Ui& ui, const wchar_t* t, const wchar_t* sub, const RectF& r) {
        ui.g.Text(t, { r.x, r.y, r.w, 20 }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.AccText(MakeId("st-head", (uint64_t)r.y), { r.x, r.y, r.w, 20 }, t);
        if (sub) { ui.g.Text(sub, { r.x, r.y + 21, r.w, 18 }, 12.f, ui.pal.textFaint); ui.AccHelp(sub); }
    }

    void Appearance(Ui& ui, const RectF& a) {
        float y = a.y;
        Heading(ui, T(L"Temas estacionales"), nullptr, { a.x, y, a.w, 20 });
        y += 30;
        int cols = a.w >= 4 * 150 + 3 * 14 ? 4 : 2;
        float gap = 14, cw = (a.w - gap * (cols - 1)) / cols;
        float ch = cols == 4 ? 150.f : std::clamp((a.h - 30 - 10 - 30 - 42 - gap) / 2, 96.f, 124.f);
        Season cur = Host::CurrentSeason();
        for (int i = 0; i < 4; ++i) {
            RectF r{ a.x + (i % cols) * (cw + gap), y + (i / cols) * (ch + gap), cw, ch };
            if (SeasonCard(ui, i, r, cur == (Season)i)) Host::SetSeason((Season)i);
        }
        y += (4 / cols) * (ch + gap) + 10;

        Heading(ui, T(L"Modo de apariencia"), nullptr, { a.x, y, a.w, 20 });
        y += 30;
        int mode = Host::ThemeMode();
        float mw = 0;
        for (auto& m : kModes) mw = std::max(mw, ui.g.MeasureText(T(m.name), 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 62);
        mw = std::min(mw, (a.w - 2 * 10) / 3);
        for (int i = 0; i < 3; ++i) {
            RectF r{ a.x + i * (mw + 10), y, mw, 42 };
            if (ModeChip(ui, i, r, mode == i)) Host::SetThemeMode(i);
        }
    }

    void Language(Ui& ui, const RectF& a) {
        float y = a.y;
        Heading(ui, T(L"Idioma de la aplicación"), T(L"Se aplica al momento en toda la aplicación."), { a.x, y, a.w, 40 });
        y += 50;
        int choice = Lang::Choice();
        float rowH = std::clamp((a.b() - y - 4 * 8 - 40) / 5, 40.f, 56.f);
        float w = std::min(a.w, 520.f);
        static const wchar_t* const kLangEs[] = { L"Español", L"Inglés", L"Francés", L"Alemán" };   // names in the interface language
        for (int i = -1; i < Lang::Count; ++i) {
            RectF r{ a.x, y, w, rowH };
            std::wstring name = i < 0 ? std::wstring(T(L"Como Windows")) : Lang::NativeName((Lang::Id)i);
            std::wstring sub = i < 0 ? Lang::Fmt(T(L"Ahora: {0}"), { Lang::NativeName(Lang::FromWindows()) }) : std::wstring(T(kLangEs[i]));
            if (LangRow(ui, i, r, name, sub, choice == i)) Lang::SetChoice(i);
            y += rowH + 8;
        }
        ui.g.Text(T(L"Los mensajes de SFC, DISM y WinGet los escribe Windows y se muestran en el idioma del sistema."),
                  { a.x, y + 2, w, 34 }, 12.f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
    }

    static bool SeasonCard(Ui& ui, int i, const RectF& r, bool sel) {
        Id id = MakeId("st-season", i);
        bool hov = ui.Hover(r);
        if (hov) ui.wantHand = true;
        AccNode& n = ui.AccAdd(id, AccRole::Radio, Lang::Fmt(T(L"Tema {0}"), { T(kSeasons[i].name) }), r);
        n.selected = sel;
        n.help = T(kSeasons[i].desc);
        bool focused = ui.Focusable(id, r);
        float h = ui.Lit(id, hov || focused), s = ui.Anim(id + 1, sel ? 1.f : 0.f, 12.f);

        // Preview in the season's own colors, at the current light/dark blend, with its leaf.
        Palette p = LerpPalette(SeasonPalette((Season)i, false), SeasonPalette((Season)i, true), ui.dark);
        ui.Card(r, 14, h);
        ui.Glow(id, r, 14, h);
        RectF sw{ r.x + 12, r.y + 12, r.w - 24, std::min(64.f, r.h - 58) };
        ui.g.FillRoundGradient(sw, 10, p.accent, p.accent2);
        ui.g.PushClip(sw);   // keep the detail glow inside the swatch
        ui.g.RadialGlow(sw.r() - sw.w * 0.18f, sw.y + sw.h * 0.3f, sw.w * 0.35f, sw.h * 0.9f, WithAlpha(p.accent3, 0.55f));
        ui.g.PopClip();
        Gfx::LeafXf lx{ sw.x + sw.h * 0.6f, sw.y + sw.h * 0.5f, sw.h * 0.82f, 0, 1, 1, 0, 1, 0, sw.h * 0.4f };
        ui.g.SeasonLeaf(i, lx);
        for (int k = 0; k < 3; ++k)   // the three supporting tones: secondary, detail, status
            ui.g.FillEllipse(sw.r() - 14 - k * 16, sw.b() - 13, 5, 5, k == 0 ? p.accent2 : k == 1 ? p.accent3 : p.ok);
        float ty = sw.b() + 8;
        ui.g.Text(T(kSeasons[i].name), { r.x + 14, ty, r.w - 50, 20 }, 15.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(T(kSeasons[i].desc), { r.x + 14, ty + 21, r.w - 28, 18 }, 12.f, ui.pal.textFaint);

        // Selection: season-colored edge and a check badge.
        if (s > 0.01f) {
            ui.g.StrokeRound(r, 14, WithAlpha(p.accent, s), 2.f);
            RectF b{ r.r() - 34, ty - 1, 22, 22 };
            ui.g.FillRound(b, 11, WithAlpha(p.accent, s));
            ui.g.Icon(Glyph::Check, b, 11.f, WithAlpha(p.onAccent, s));
        }
        if (focused) ui.FocusRing(r, 14);
        return (hov && ui.released) || ui.FocusActivated(id);
    }

    static bool ModeChip(Ui& ui, int i, const RectF& r, bool sel) {
        Id id = MakeId("st-mode", i);
        bool hov = ui.Hover(r);
        if (hov) ui.wantHand = true;
        const wchar_t* name = T(kModes[i].name);
        AccNode& n = ui.AccAdd(id, AccRole::Radio, Lang::Fmt(T(L"Modo {0}"), { name }), r);
        n.selected = sel;
        if (i == 0) n.help = T(L"Sigue el modo claro u oscuro de Windows.");
        bool focused = ui.Focusable(id, r);
        float h = ui.Lit(id, hov || focused), s = ui.Anim(id + 1, sel ? 1.f : 0.f, 12.f);
        ui.g.FillRound(r, 11, LerpColor(WithAlpha(ui.pal.surface, 1.f + 0.6f * h), WithAlpha(ui.pal.accent, 0.16f), s));
        ui.g.StrokeRound(r, 11, LerpColor(ui.pal.stroke, ui.pal.accent, s), 1.f + s);
        ui.Glow(id, r, 11, h);
        D2D1_COLOR_F c = LerpColor(ui.pal.textDim, ui.pal.text, std::max(s, h));
        float tw = ui.g.MeasureText(name, 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        float x0 = r.x + std::max(10.f, (r.w - tw - 26) / 2);
        ui.g.Icon(kModes[i].glyph, { x0, r.y, 16, r.h }, 14.f, LerpColor(c, ui.pal.accent, s));
        ui.g.Text(name, { x0 + 26, r.y, r.r() - x0 - 30, r.h }, 13.f, c, sel ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL);
        if (focused) ui.FocusRing(r, 11);
        return (hov && ui.released) || ui.FocusActivated(id);
    }

    static bool LangRow(Ui& ui, int i, const RectF& r, const std::wstring& name, const std::wstring& sub, bool sel) {
        Id id = MakeId("st-lang", (uint64_t)(i + 1));
        bool hov = ui.Hover(r);
        if (hov) ui.wantHand = true;
        AccNode& n = ui.AccAdd(id, AccRole::Radio, name, r);
        n.selected = sel;
        n.help = sub;
        bool focused = ui.Focusable(id, r);
        float h = ui.Lit(id, hov || focused), s = ui.Anim(id + 1, sel ? 1.f : 0.f, 12.f);
        ui.Card(r, 12, h);
        ui.Glow(id, r, 12, h);
        if (s > 0.01f) {
            ui.g.FillRoundGradient(r, 12, WithAlpha(ui.pal.accent, 0.10f * s), WithAlpha(ui.pal.accent2, 0.03f * s));
            ui.g.StrokeRound(r, 12, WithAlpha(ui.pal.accent, 0.8f * s), 1.5f);
        }
        // Radio mark.
        float cx = r.x + 24, cy = r.y + r.h / 2;
        ui.g.StrokeEllipse(cx, cy, 8, 8, LerpColor(ui.pal.textFaint, ui.pal.accent, s), 1.5f);
        if (s > 0.01f) ui.g.FillEllipse(cx, cy, 4.5f * s, 4.5f * s, ui.pal.accent);
        float tx = r.x + 46;
        if (i < 0) ui.g.Icon(Glyph::Windows, { r.r() - 40, r.y, 24, r.h }, 14.f, ui.pal.textDim);
        if (r.h >= 48) {
            ui.g.Text(name, { tx, cy - 19, r.w - 100, 20 }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.Text(sub, { tx, cy + 1, r.w - 100, 18 }, 12.f, ui.pal.textFaint);
        } else {
            float nw = ui.g.MeasureText(name, 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.Text(name, { tx, r.y, nw + 4, r.h }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.Text(sub, { tx + nw + 12, r.y, std::max(20.f, r.w - nw - 120), r.h }, 12.f, ui.pal.textFaint);
        }
        if (focused) ui.FocusRing(r, 12);
        return (hov && ui.released) || ui.FocusActivated(id);
    }
};

} // namespace

std::unique_ptr<Page> MakeSettingsPage() { return std::make_unique<SettingsPage>(); }
