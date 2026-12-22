#pragma once
#include "Common.h"
#include <map>

enum class Align { Left, Center, Right };

// Direct3D11 + Direct2D 1.1 renderer presenting a premultiplied-alpha swap chain
// through DirectComposition, so the UI composes over the window's system backdrop.
class Gfx {
public:
    bool Init(HWND hwnd);
    void Resize(UINT wPx, UINT hPx);
    bool Begin(float dpi);      // false if the device is unusable this frame
    void End();                 // presents; recreates the device if it was lost

    ID2D1DeviceContext* dc() const { return dc_.Get(); }
    ID2D1Factory1* factory() const { return d2dFactory_.Get(); }

    // Drawing helpers (all coordinates in DIPs).
    void Clear(D2D1_COLOR_F c) { dc_->Clear(c); }
    void FillRect(const RectF& r, D2D1_COLOR_F c);
    void FillRound(const RectF& r, float rad, D2D1_COLOR_F c);
    void StrokeRound(const RectF& r, float rad, D2D1_COLOR_F c, float w = 1.f);
    void FillRoundGradient(const RectF& r, float rad, D2D1_COLOR_F a, D2D1_COLOR_F b, bool horizontal = true);
    void StrokeRoundGradient(const RectF& r, float rad, D2D1_COLOR_F a, D2D1_COLOR_F b, float w);
    void FillEllipse(float cx, float cy, float rx, float ry, D2D1_COLOR_F c);
    void StrokeEllipse(float cx, float cy, float rx, float ry, D2D1_COLOR_F c, float w);
    void RadialGlow(float cx, float cy, float rx, float ry, D2D1_COLOR_F c);   // soft blob fading to transparent
    void Arc(float cx, float cy, float rad, float startDeg, float sweepDeg, D2D1_COLOR_F c, float w);
    void Line(float x0, float y0, float x1, float y1, D2D1_COLOR_F c, float w = 1.f);
    void SoftShadow(const RectF& r, float rad, D2D1_COLOR_F c, float spread = 10.f);
    // Leaf mark (Leaf Core identity): centred on (cx, cy), `len` long, tip rotated `deg` clockwise from up.
    void Leaf(float cx, float cy, float len, float deg, D2D1_COLOR_F fill, D2D1_COLOR_F vein);
    // Seasonal leaf of the Cleaner button (white, soft volume, two shadows), baked once per device.
    // The silhouette is `len` DIPs across, centred on (cx, cy); sx/sy/skew simulate the 3D turn
    // (sx < 0 shows the back), `back` darkens it as it turns over.
    struct LeafXf { float cx, cy, len, psiDeg, sx, sy, skew, alpha, back, shadowR; };
    void SeasonLeaf(int season, const LeafXf& x);
    // Botanical shadow of the window background, one theme per season (0 spring .. 3 winter),
    // two compositions (variant 0/1) growing from the corner (ox, oy) towards +x/+y, `size` DIPs;
    // flipX/flipY mirror it into the other corners. Baked once per device as two alpha masks.
    void Foliage(int season, int variant, float ox, float oy, float size, bool flipX, bool flipY, D2D1_COLOR_F c, float shadowDx, float shadowDy);
    // Small particle shapes, unit size `s`: 0 petal, 1 four-point star, 2 leaflet.
    void FillParticle(int kind, float x, float y, float s, float rotDeg, float flipX, D2D1_COLOR_F c);

    // Text
    void Text(const std::wstring& s, const RectF& r, float size, D2D1_COLOR_F c, DWRITE_FONT_WEIGHT wt = DWRITE_FONT_WEIGHT_NORMAL,
              Align a = Align::Left, bool vcenter = true, bool wrap = false);
    void Icon(wchar_t glyph, const RectF& r, float size, D2D1_COLOR_F c);
    float MeasureText(const std::wstring& s, float size, DWRITE_FONT_WEIGHT wt = DWRITE_FONT_WEIGHT_NORMAL, float maxW = 10000.f, float* outH = nullptr);

    void PushClip(const RectF& r) { dc_->PushAxisAlignedClip(r.d2d(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE); }
    void PopClip() { dc_->PopAxisAlignedClip(); }
    // Clip whose content fades to transparent over `len` at the top and bottom: 0 not at all .. 1 fully.
    void PushFade(const RectF& r, float len, float top, float bottom);
    void PopFade() { if (fading_) dc_->PopLayer(); else PopClip(); }
    void SetOpacity(float o) { opacity_ = o; }   // multiplies every color drawn
    float Opacity() const { return opacity_; }
    void SetMono(bool m) { mono_ = m; }        // monospace text (for command lines)

private:
    bool CreateDevice();
    void CreateTarget();
    IDWriteTextFormat* Format(float size, DWRITE_FONT_WEIGHT wt, bool icon, Align a, bool wrap, bool vcenter);
    ID2D1SolidColorBrush* Brush(D2D1_COLOR_F c);

    HWND hwnd_ = nullptr;
    UINT w_ = 1, h_ = 1;
    float opacity_ = 1.f;
    ComPtr<ID3D11Device> d3d_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID2D1Factory1> d2dFactory_;
    ComPtr<ID2D1PathGeometry> leaf_;   // device-independent, built once
    ComPtr<ID2D1PathGeometry> seasonGeo_[4], particleGeo_[3];   // device-independent, built once
    struct LeafArt { ComPtr<ID2D1Bitmap1> lit, back, shadowWide, shadowContact; };
    LeafArt leafArt_[4];               // device-dependent, rebuilt after device loss
    bool BakeLeaf(int season);
    struct FoliageArt { ComPtr<ID2D1Bitmap1> crisp, soft; };
    FoliageArt foliage_[4][2];         // device-dependent, baked on first use
    bool BakeFoliage(int season, int variant);
    ComPtr<ID2D1Device> d2dDevice_;
    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID2D1Bitmap1> target_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> dcompTarget_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1LinearGradientBrush> fade_;   // device-dependent, rebuilt when its stops change
    float fadeKey_[3] = {};                   // len / height, top, bottom
    bool fading_ = false;
    std::map<uint64_t, ComPtr<IDWriteTextFormat>> formats_;
    std::wstring iconFont_;
    std::wstring textFont_;
    std::wstring monoFont_;
    bool mono_ = false;
};
