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
    D2D1_COLOR_F accent;      // primary (violet-blue)
    D2D1_COLOR_F accent2;     // secondary (cyan)
    D2D1_COLOR_F accent3;     // tertiary (pink)
    D2D1_COLOR_F onAccent;
    D2D1_COLOR_F ok, warn, err;
    D2D1_COLOR_F shadow;
    D2D1_COLOR_F aurora[3];
    float auroraAlpha;
};

inline Palette DarkPalette() {
    Palette p{};
    p.base = Rgba(0x12131A, 0.62f);
    p.baseOpaque = Rgba(0x15161E);
    p.surface = Rgba(0xFFFFFF, 0.055f);
    p.surfaceHi = Rgba(0xFFFFFF, 0.09f);
    p.stroke = Rgba(0xFFFFFF, 0.09f);
    p.text = Rgba(0xF4F5FA);
    p.textDim = Rgba(0xC2C5D3);
    p.textFaint = Rgba(0x8A8EA3);
    p.accent = Rgba(0x7C6CFF);
    p.accent2 = Rgba(0x37C8F0);
    p.accent3 = Rgba(0xF266B8);
    p.onAccent = Rgba(0xFFFFFF);
    p.ok = Rgba(0x4ADE9A);
    p.warn = Rgba(0xF5B84B);
    p.err = Rgba(0xFF6B7A);
    p.shadow = Rgba(0x000000, 0.35f);
    p.aurora[0] = Rgba(0x6A4CFF); p.aurora[1] = Rgba(0x00B4E6); p.aurora[2] = Rgba(0xE0429A);
    p.auroraAlpha = 0.20f;
    return p;
}

inline Palette LightPalette() {
    Palette p{};
    p.base = Rgba(0xF6F7FB, 0.58f);
    p.baseOpaque = Rgba(0xF1F2F8);
    p.surface = Rgba(0xFFFFFF, 0.62f);
    p.surfaceHi = Rgba(0xFFFFFF, 0.85f);
    p.stroke = Rgba(0x1B1E2E, 0.08f);
    p.text = Rgba(0x15172A);
    p.textDim = Rgba(0x3F4358);
    p.textFaint = Rgba(0x767B92);
    p.accent = Rgba(0x5B4BF0);
    p.accent2 = Rgba(0x0BA5D6);
    p.accent3 = Rgba(0xDB3E97);
    p.onAccent = Rgba(0xFFFFFF);
    p.ok = Rgba(0x13985A);
    p.warn = Rgba(0xB97A06);
    p.err = Rgba(0xD63249);
    p.shadow = Rgba(0x1B1E3C, 0.12f);
    p.aurora[0] = Rgba(0x8A73FF); p.aurora[1] = Rgba(0x3CCBF4); p.aurora[2] = Rgba(0xFF7CC4);
    p.auroraAlpha = 0.26f;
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
