// Ajustes: appearance of Leaf Core (season and light/dark mode). Changes apply and save at once.
#include "../core/Host.h"
#include "../ui/Ui.h"

namespace {

struct SeasonInfo { const wchar_t* name; const wchar_t* desc; };
const SeasonInfo kSeasons[] = {
    { L"Primavera", L"Rosa floral y brotes verdes" },
    { L"Verano", L"Verde fresco y luz de sol" },
    { L"Otoño", L"Cobre, ámbar y tierra" },
    { L"Invierno", L"Azul hielo y escarcha" },
};
const wchar_t* kModes[] = { L"Como Windows", L"Claro", L"Oscuro" };

class SettingsPage : public Page {
public:
    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 24 };
        ui.g.Text(L"Ajustes", { a.x, a.y, a.w, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.AccText(MakeId("st-title"), { a.x, a.y, a.w, 36 }, L"Ajustes");
        ui.g.Text(L"Apariencia de Leaf Core. Los cambios se aplican y se guardan al momento.", { a.x, a.y + 37, a.w, 20 }, 13.f, ui.pal.textFaint);

        float y = a.y + 82;
        Section(ui, L"Estación", { a.x, y, a.w, 20 });
        y += 28;
        int cols = a.w >= 4 * 168 + 3 * 14 ? 4 : 2;
        float gap = 14, cw = (a.w - gap * (cols - 1)) / cols, ch = cols == 4 ? 156.f : 118.f;
        Season cur = Host::CurrentSeason();
        for (int i = 0; i < 4; ++i) {
            RectF r{ a.x + (i % cols) * (cw + gap), y + (i / cols) * (ch + gap), cw, ch };
            if (SeasonCard(ui, i, r, cur == (Season)i)) Host::SetSeason((Season)i);
        }
        y += (4 / cols) * (ch + gap) + 14;

        Section(ui, L"Modo", { a.x, y, a.w, 20 });
        y += 28;
        int mode = Host::ThemeMode();
        float mw = std::min(170.f, (a.w - 2 * 10) / 3);
        for (int i = 0; i < 3; ++i) {
            RectF r{ a.x + i * (mw + 10), y, mw, 40 };
            if (ModeChip(ui, i, r, mode == i)) Host::SetThemeMode(i);
        }
    }

private:
    static void Section(Ui& ui, const wchar_t* t, const RectF& r) {
        ui.g.Text(t, r, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.AccText(MakeId("st-sec", (int)(r.y)), r, t);
    }

    static bool SeasonCard(Ui& ui, int i, const RectF& r, bool sel) {
        Id id = MakeId("st-season", i);
        bool hov = ui.Hover(r);
        if (hov) ui.wantHand = true;
        AccNode& n = ui.AccAdd(id, AccRole::Radio, std::wstring(L"Tema ") + kSeasons[i].name, r);
        n.selected = sel;
        n.help = kSeasons[i].desc;
        bool focused = ui.Focusable(id, r);
        float h = ui.Anim(id, hov ? 1.f : 0.f, 16.f), s = ui.Anim(id + 1, sel ? 1.f : 0.f, 12.f);

        // Preview in the season's own colors, at the current light/dark blend.
        Palette p = LerpPalette(SeasonPalette((Season)i, false), SeasonPalette((Season)i, true), ui.dark);
        ui.Card(r, 14, h);
        bool tall = r.h > 130;
        RectF sw{ r.x + 12, r.y + 12, r.w - 24, tall ? 70.f : 46.f };
        ui.g.FillRoundGradient(sw, 10, p.accent, p.accent2);
        ui.g.PushClip(sw);   // keep the detail glow inside the swatch
        ui.g.RadialGlow(sw.r() - sw.w * 0.18f, sw.y + sw.h * 0.3f, sw.w * 0.35f, sw.h * 0.9f, WithAlpha(p.accent3, 0.55f));
        ui.g.PopClip();
        ui.g.Leaf(sw.x + sw.h * 0.55f, sw.y + sw.h * 0.5f, sw.h * 0.62f, 35.f, p.onAccent, WithAlpha(p.accent, 0.9f));
        for (int k = 0; k < 3; ++k)   // the three supporting tones: secondary, detail, status
            ui.g.FillEllipse(sw.r() - 14 - k * 16, sw.b() - 13, 5, 5, k == 0 ? p.accent2 : k == 1 ? p.accent3 : p.ok);
        float ty = sw.b() + 10;
        ui.g.Text(kSeasons[i].name, { r.x + 14, ty, r.w - 50, 20 }, 15.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        if (tall) ui.g.Text(kSeasons[i].desc, { r.x + 14, ty + 22, r.w - 28, 34 }, 12.f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);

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
        AccNode& n = ui.AccAdd(id, AccRole::Radio, std::wstring(L"Modo ") + kModes[i], r);
        n.selected = sel;
        if (i == 0) n.help = L"Sigue el modo claro u oscuro de Windows.";
        bool focused = ui.Focusable(id, r);
        float h = ui.Anim(id, hov ? 1.f : 0.f, 16.f), s = ui.Anim(id + 1, sel ? 1.f : 0.f, 12.f);
        ui.g.FillRound(r, 10, LerpColor(WithAlpha(ui.pal.surface, 1.f + 0.6f * h), WithAlpha(ui.pal.accent, 0.16f), s));
        ui.g.StrokeRound(r, 10, LerpColor(ui.pal.stroke, ui.pal.accent, s), 1.f + s);
        ui.g.Text(kModes[i], r, 13.f, LerpColor(ui.pal.textDim, ui.pal.text, std::max(s, h)),
                  sel ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, Align::Center, true);
        if (focused) ui.FocusRing(r, 10);
        return (hov && ui.released) || ui.FocusActivated(id);
    }
};

} // namespace

std::unique_ptr<Page> MakeSettingsPage() { return std::make_unique<SettingsPage>(); }
