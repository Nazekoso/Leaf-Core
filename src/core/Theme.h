#pragma once
#include "Common.h"

// One palette per theme; the UI lerps between them so theme switches animate.
struct Palette {
    D2D1_COLOR_F base;        // window tint over the backdrop
    D2D1_COLOR_F baseOpaque;  // used when no system backdrop is available (Windows 10)
    D2D1_COLOR_F surface;     // cards
    D2D1_COLOR_F surfaceHi;   // hovered cards / controls
    D2D1_COLOR_F stroke;      // hairline borders
    D2D1_COLOR_F text;
    D2D1_COLOR_F textDim;
    D2D1_COLOR_F textFaint;
    D2D1_COLOR_F accent;      // principal color of the season
    D2D1_COLOR_F accent2;     // secondary: gradient partner, activity, progress
    D2D1_COLOR_F accent3;     // detail accent
    D2D1_COLOR_F onAccent;
    D2D1_COLOR_F leaf, leafEdge, leafVein, leafDetail;   // the Leaf Core leaf: body, outer tone, vein, seasonal detail
    D2D1_COLOR_F ok, warn, err;
    D2D1_COLOR_F shadow;
    D2D1_COLOR_F aurora[3];
    float auroraAlpha;
};

// Leaf Core seasons. Each one is a full palette in light and dark: principal (accent), secondary
// (accent2: gradient partner, activity and progress), detail accent (accent3), tinted surfaces,
// strokes and text, and status colors tuned to stay distinct from the theme hues.
enum class Season { Spring = 0, Summer, Autumn, Winter, Count };

inline const wchar_t* SeasonKey(Season s) {
    static const wchar_t* k[] = { L"spring", L"summer", L"autumn", L"winter" };
    return k[(int)s];
}
inline Season SeasonFromKey(const std::wstring& k) {
    for (int i = 0; i < (int)Season::Count; ++i) if (k == SeasonKey((Season)i)) return (Season)i;
    return Season::Summer;   // default: the green of the Leaf Core identity
}

struct SeasonSpec {   // hex colors; alpha values are shared by the light/dark structure below
    uint32_t base, baseOpaque, surfaceTint, stroke, text, textDim, textFaint, accent, accent2, accent3, ok, warn, err, shadow, aurora[3];
    float auroraAlpha;
};

inline Palette MakePalette(const SeasonSpec& c, bool dark) {
    Palette p{};
    p.base = Rgba(c.base, dark ? 0.62f : 0.58f);
    p.baseOpaque = Rgba(c.baseOpaque);
    p.surface = Rgba(c.surfaceTint, dark ? 0.055f : 0.62f);
    p.surfaceHi = Rgba(c.surfaceTint, dark ? 0.095f : 0.86f);
    p.stroke = Rgba(c.stroke, dark ? 0.10f : 0.09f);
    p.text = Rgba(c.text); p.textDim = Rgba(c.textDim); p.textFaint = Rgba(c.textFaint);
    p.accent = Rgba(c.accent); p.accent2 = Rgba(c.accent2); p.accent3 = Rgba(c.accent3);
    p.onAccent = Rgba(0xFFFFFF);
    p.ok = Rgba(c.ok); p.warn = Rgba(c.warn); p.err = Rgba(c.err);
    p.shadow = Rgba(c.shadow, dark ? 0.35f : 0.12f);
    for (int i = 0; i < 3; ++i) p.aurora[i] = Rgba(c.aurora[i]);
    p.auroraAlpha = c.auroraAlpha;
    return p;
}

inline Palette SeasonPalette(Season s, bool dark) {
    static const SeasonSpec spec[4][2] = {
        // Spring: floral pink, blossom secondary, fresh-leaf green detail.
        { { 0xFBF5F7, 0xFAF1F4, 0xFFFFFF, 0x3A1626, 0x2A1520, 0x5A3A49, 0x7A5B68, 0xC63E7E, 0xE0709E, 0x3E9B5C, 0x0F7F4E, 0x935F00, 0xC9303F, 0x3C1B2A, { 0xFF9CC2, 0xFFC9DB, 0xA8E0B4 }, 0.30f },
          { 0x1D1519, 0x201719, 0xFFF0F5, 0xFFD9E6, 0xFFF4F7, 0xE3C9D3, 0xA88D98, 0xE0609A, 0xF5A3C0, 0x7FCB8E, 0x5FD69A, 0xF2B65A, 0xFF6B6B, 0x000000, { 0xE8508F, 0xF7A8C6, 0x6FBF85 }, 0.20f } },
        // Summer: fresh green, mint secondary, sunny yellow detail.
        { { 0xF4FAF6, 0xEFF7F2, 0xFFFFFF, 0x0F2E1D, 0x10261A, 0x34503F, 0x5A7365, 0x15885A, 0x23A98A, 0xC28F00, 0x0B7A5B, 0x955900, 0xD03248, 0x12301F, { 0x4CD891, 0x8DEBC6, 0xFFD866 }, 0.28f },
          { 0x111A15, 0x131C17, 0xEFFFF6, 0xD6FFE6, 0xF2FBF5, 0xC2D6CA, 0x869C8F, 0x1F9E62, 0x3DD9A0, 0xF2C94C, 0x58E0A8, 0xF5B84B, 0xFF6B7A, 0x000000, { 0x22C47A, 0x5FE0B0, 0xE8C34F }, 0.20f } },
        // Autumn: copper, amber secondary, olive (late leaf) detail, earth-toned surfaces.
        { { 0xFAF5EF, 0xF6EFE7, 0xFFFDF9, 0x3A2414, 0x2B1A0F, 0x5A4230, 0x77604E, 0xA9532A, 0xC98236, 0x6F7A2C, 0x267A43, 0x8A5D00, 0xC0322B, 0x3A2414, { 0xE08A55, 0xF2BE7A, 0xB88A63 }, 0.28f },
          { 0x1B1511, 0x1E1813, 0xFFF5EB, 0xFFE2C8, 0xFAF3EC, 0xD9C8B8, 0xA08D7C, 0xC26A3A, 0xE0A15A, 0xA8B05A, 0x7CCB8A, 0xF5C542, 0xFF6B6B, 0x000000, { 0xC0652E, 0xE3A04E, 0x8A5A36 }, 0.22f } },
        // Winter: ice blue, glacier cyan secondary, frost lavender detail.
        { { 0xF3F7FC, 0xEEF3FA, 0xFFFFFF, 0x132238, 0x0F1B2D, 0x37475E, 0x5C6A7F, 0x1F5FD1, 0x1C9CD0, 0x6A7BE0, 0x0F7F4E, 0x976300, 0xC42B41, 0x13223C, { 0x6E9CFF, 0x7FD6F7, 0xC3CCFF }, 0.28f },
          { 0x10151D, 0x121822, 0xEAF4FF, 0xD8ECFF, 0xF2F7FD, 0xC3D1E0, 0x8796A8, 0x3D7BF0, 0x7CD3F5, 0xB7C7FF, 0x4ADE9A, 0xF5B84B, 0xFF6B7A, 0x000000, { 0x2F6FE8, 0x69C9F2, 0x9AAAF5 }, 0.20f } },
    };
    Palette p = MakePalette(spec[(int)s][dark ? 1 : 0], dark);
    // The leaf keeps its own seasonal colors (drawn over the accent disc with a light rim).
    static const uint32_t leaf[4][4] = {
        { 0xA6DC84, 0x6FB85A, 0xF4FFEA, 0xFFB7D0 },   // spring: light green, blossom detail
        { 0x8FE05A, 0x4FA83A, 0xF4FFE8, 0xFFE27A },   // summer: vivid lime green (reads against the green disc), sun detail
        { 0x7E3F1C, 0x5A2A12, 0xFFD08A, 0xE08A3C },   // autumn: deep copper-brown with an amber vein (reads against the copper disc)
        { 0xBFE6FA, 0x7FC3EA, 0xFFFFFF, 0xFFFFFF },   // winter: ice blue, frost detail
    };
    p.leaf = Rgba(leaf[(int)s][0]); p.leafEdge = Rgba(leaf[(int)s][1]); p.leafVein = Rgba(leaf[(int)s][2]); p.leafDetail = Rgba(leaf[(int)s][3]);
    return p;
}

inline Palette LerpPalette(const Palette& a, const Palette& b, float t) {
    Palette p{};
    const D2D1_COLOR_F* pa = &a.base; const D2D1_COLOR_F* pb = &b.base; D2D1_COLOR_F* pp = &p.base;
    constexpr int n = (offsetof(Palette, auroraAlpha)) / sizeof(D2D1_COLOR_F);
    for (int i = 0; i < n; ++i) pp[i] = LerpColor(pa[i], pb[i], t);
    p.auroraAlpha = Lerp(a.auroraAlpha, b.auroraAlpha, t);
    return p;
}

// Reads (never writes) the user's Windows app theme.
inline bool SystemPrefersDark() {
    DWORD v = 1, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v == 0;
    return false;
}
