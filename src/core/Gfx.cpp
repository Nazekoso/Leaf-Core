#include "Gfx.h"
#include "LeafShapes.h"
#include <d2d1effects.h>
#include <cstdlib>

namespace {
bool FontExists(IDWriteFactory* f, const wchar_t* name) {
    ComPtr<IDWriteFontCollection> col;
    if (FAILED(f->GetSystemFontCollection(&col))) return false;
    UINT32 idx = 0; BOOL exists = FALSE;
    col->FindFamilyName(name, &idx, &exists);
    return exists != FALSE;
}
}

bool Gfx::Init(HWND hwnd) {
    hwnd_ = hwnd;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)dwrite_.GetAddressOf()))) return false;
    // Windows 11 ships "Segoe Fluent Icons" and "Segoe UI Variable"; Windows 10 has "Segoe MDL2 Assets" and "Segoe UI".
    iconFont_ = FontExists(dwrite_.Get(), L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    textFont_ = FontExists(dwrite_.Get(), L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    monoFont_ = FontExists(dwrite_.Get(), L"Cascadia Mono") ? L"Cascadia Mono" : L"Consolas";
    D2D1_FACTORY_OPTIONS fo{};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fo, (void**)d2dFactory_.GetAddressOf()))) return false;
    RECT rc; GetClientRect(hwnd, &rc);
    w_ = std::max<UINT>(1, rc.right); h_ = std::max<UINT>(1, rc.bottom);
    return CreateDevice();
}

bool Gfx::CreateDevice() {
    for (auto& la : leafArt_) la = {};
    for (auto& fs : foliage_) for (auto& f : fs) f = {};
    target_.Reset(); dc_.Reset(); d2dDevice_.Reset(); swap_.Reset(); visual_.Reset(); dcompTarget_.Reset(); dcomp_.Reset(); d3d_.Reset(); brush_.Reset(); fade_.Reset();
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &d3d_, nullptr, nullptr);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &d3d_, nullptr, nullptr);
    if (FAILED(hr)) return false;
    ComPtr<IDXGIDevice> dxgiDev; d3d_.As(&dxgiDev);
    ComPtr<IDXGIFactory2> dxgiFactory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&dxgiFactory)))) return false;

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = w_; sd.Height = h_;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(dxgiFactory->CreateSwapChainForComposition(d3d_.Get(), &sd, nullptr, &swap_))) return false;

    if (FAILED(d2dFactory_->CreateDevice(dxgiDev.Get(), &d2dDevice_))) return false;
    if (FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc_))) return false;
    dc_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);   // ClearType needs an opaque target

    if (FAILED(DCompositionCreateDevice(dxgiDev.Get(), IID_PPV_ARGS(&dcomp_)))) return false;
    if (FAILED(dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_))) return false;
    if (FAILED(dcomp_->CreateVisual(&visual_))) return false;
    visual_->SetContent(swap_.Get());
    dcompTarget_->SetRoot(visual_.Get());
    CreateTarget();
    dcomp_->Commit();
    return true;
}

void Gfx::CreateTarget() {
    ComPtr<IDXGISurface> surf;
    if (FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&surf)))) return;
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    dc_->CreateBitmapFromDxgiSurface(surf.Get(), &bp, &target_);
    dc_->SetTarget(target_.Get());
}

void Gfx::Resize(UINT w, UINT h) {
    w = std::max<UINT>(1, w); h = std::max<UINT>(1, h);
    if (w == w_ && h == h_) return;
    w_ = w; h_ = h;
    if (!swap_) return;
    dc_->SetTarget(nullptr);
    target_.Reset();
    if (FAILED(swap_->ResizeBuffers(0, w_, h_, DXGI_FORMAT_UNKNOWN, 0))) { CreateDevice(); return; }
    CreateTarget();
}

bool Gfx::Begin(float dpi) {
    if (!dc_ || !target_) { if (!CreateDevice()) return false; }
    dc_->SetDpi(dpi, dpi);
    dc_->BeginDraw();
    dc_->SetTransform(D2D1::Matrix3x2F::Identity());
    opacity_ = 1.f;
    return true;
}

void Gfx::End() {
    HRESULT hr = dc_->EndDraw();
    if (SUCCEEDED(hr)) hr = swap_->Present(1, 0);
    if (hr == D2DERR_RECREATE_TARGET || hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        formats_.clear();
        CreateDevice();
    }
}

ID2D1SolidColorBrush* Gfx::Brush(D2D1_COLOR_F c) {
    c.a *= opacity_;
    if (!brush_) dc_->CreateSolidColorBrush(c, &brush_);
    else brush_->SetColor(c);
    return brush_.Get();
}

void Gfx::FillRect(const RectF& r, D2D1_COLOR_F c) { dc_->FillRectangle(r.d2d(), Brush(c)); }
void Gfx::FillRound(const RectF& r, float rad, D2D1_COLOR_F c) { dc_->FillRoundedRectangle(D2D1::RoundedRect(r.d2d(), rad, rad), Brush(c)); }
void Gfx::StrokeRound(const RectF& r, float rad, D2D1_COLOR_F c, float w) {
    RectF q = r.inset(w / 2);
    dc_->DrawRoundedRectangle(D2D1::RoundedRect(q.d2d(), rad, rad), Brush(c), w);
}
void Gfx::FillEllipse(float cx, float cy, float rx, float ry, D2D1_COLOR_F c) { dc_->FillEllipse(D2D1::Ellipse({ cx, cy }, rx, ry), Brush(c)); }
void Gfx::StrokeEllipse(float cx, float cy, float rx, float ry, D2D1_COLOR_F c, float w) { dc_->DrawEllipse(D2D1::Ellipse({ cx, cy }, rx, ry), Brush(c), w); }
void Gfx::Line(float x0, float y0, float x1, float y1, D2D1_COLOR_F c, float w) { dc_->DrawLine({ x0, y0 }, { x1, y1 }, Brush(c), w); }

void Gfx::FillRoundGradient(const RectF& r, float rad, D2D1_COLOR_F a, D2D1_COLOR_F b, bool horizontal) {
    a.a *= opacity_; b.a *= opacity_;
    D2D1_GRADIENT_STOP st[2] = { { 0.f, a }, { 1.f, b } };
    ComPtr<ID2D1GradientStopCollection> col;
    if (FAILED(dc_->CreateGradientStopCollection(st, 2, &col))) return;
    ComPtr<ID2D1LinearGradientBrush> br;
    D2D1_POINT_2F p0{ r.x, r.y }, p1 = horizontal ? D2D1_POINT_2F{ r.r(), r.b() } : D2D1_POINT_2F{ r.x, r.b() };
    if (FAILED(dc_->CreateLinearGradientBrush({ p0, p1 }, col.Get(), &br))) return;
    dc_->FillRoundedRectangle(D2D1::RoundedRect(r.d2d(), rad, rad), br.Get());
}

void Gfx::StrokeRoundGradient(const RectF& r, float rad, D2D1_COLOR_F a, D2D1_COLOR_F b, float w) {
    a.a *= opacity_; b.a *= opacity_;
    D2D1_GRADIENT_STOP st[2] = { { 0.f, a }, { 1.f, b } };
    ComPtr<ID2D1GradientStopCollection> col;
    if (FAILED(dc_->CreateGradientStopCollection(st, 2, &col))) return;
    ComPtr<ID2D1LinearGradientBrush> br;
    if (FAILED(dc_->CreateLinearGradientBrush({ { r.x, r.y }, { r.x, r.b() } }, col.Get(), &br))) return;
    RectF q = r.inset(w / 2);
    dc_->DrawRoundedRectangle(D2D1::RoundedRect(q.d2d(), rad, rad), br.Get(), w);
}

void Gfx::PushFade(const RectF& r, float len, float top, float bottom) {
    const float k = std::min(0.5f, len / std::max(1.f, r.h)), key[3] = { k, top, bottom };
    fading_ = top > 0 || bottom > 0;
    if (fading_ && (!fade_ || memcmp(key, fadeKey_, sizeof(key)) != 0)) {
        D2D1_GRADIENT_STOP st[10];
        for (int i = 0; i < 5; ++i) {   // smoothstep: no visible line where the fade ends
            const float t = i / 4.f, s = 1 - t * t * (3 - 2 * t);
            st[i] = { t * k, D2D1::ColorF(0, 0, 0, 1 - top * s) };
            st[9 - i] = { 1 - t * k, D2D1::ColorF(0, 0, 0, 1 - bottom * s) };
        }
        ComPtr<ID2D1GradientStopCollection> col;
        fade_.Reset();
        if (SUCCEEDED(dc_->CreateGradientStopCollection(st, 10, &col))) dc_->CreateLinearGradientBrush({ {}, {} }, col.Get(), &fade_);
        memcpy(fadeKey_, key, sizeof(key));
    }
    if (!fading_ || !fade_) { fading_ = false; PushClip(r); return; }
    fade_->SetStartPoint({ 0, r.y }); fade_->SetEndPoint({ 0, r.b() });
    dc_->PushLayer(D2D1::LayerParameters1(r.d2d(), nullptr, D2D1_ANTIALIAS_MODE_ALIASED, D2D1::IdentityMatrix(), 1.f, fade_.Get()), nullptr);
}

void Gfx::RadialGlow(float cx, float cy, float rx, float ry, D2D1_COLOR_F c) {
    c.a *= opacity_;
    D2D1_COLOR_F mid = c; mid.a *= 0.45f;
    D2D1_COLOR_F end = c; end.a = 0;
    D2D1_GRADIENT_STOP st[3] = { { 0.f, c }, { 0.5f, mid }, { 1.f, end } };
    ComPtr<ID2D1GradientStopCollection> col;
    if (FAILED(dc_->CreateGradientStopCollection(st, 3, &col))) return;
    ComPtr<ID2D1RadialGradientBrush> br;
    if (FAILED(dc_->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({ cx, cy }, { 0, 0 }, rx, ry), col.Get(), &br))) return;
    dc_->FillEllipse(D2D1::Ellipse({ cx, cy }, rx, ry), br.Get());
}

void Gfx::Leaf(float cx, float cy, float len, float deg, D2D1_COLOR_F fill, D2D1_COLOR_F vein) {
    if (!leaf_) {   // unit leaf: tip at (0,-0.5), base at (0,0.42), slightly asymmetric for a natural look
        ComPtr<ID2D1GeometrySink> s;
        if (FAILED(d2dFactory_->CreatePathGeometry(&leaf_)) || FAILED(leaf_->Open(&s))) { leaf_.Reset(); return; }
        s->BeginFigure({ 0.f, -0.5f }, D2D1_FIGURE_BEGIN_FILLED);
        s->AddBezier(D2D1::BezierSegment({ 0.30f, -0.34f }, { 0.36f, 0.12f }, { 0.f, 0.42f }));
        s->AddBezier(D2D1::BezierSegment({ -0.34f, 0.14f }, { -0.27f, -0.30f }, { 0.f, -0.5f }));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(s->Close())) { leaf_.Reset(); return; }
    }
    D2D1_MATRIX_3X2_F old; dc_->GetTransform(&old);
    dc_->SetTransform(D2D1::Matrix3x2F::Scale(len, len) * D2D1::Matrix3x2F::Rotation(deg) * D2D1::Matrix3x2F::Translation(cx, cy) * old);
    dc_->FillGeometry(leaf_.Get(), Brush(fill));
    float w = std::max(0.035f, 1.1f / len);   // vein and stem stay about 1px wide at small sizes
    dc_->DrawLine({ 0.f, -0.36f }, { 0.f, 0.42f }, Brush(vein), w);
    dc_->DrawLine({ 0.f, 0.40f }, { 0.04f, 0.52f }, Brush(fill), w * 1.6f);
    dc_->SetTransform(old);
}

void Gfx::SoftShadow(const RectF& r, float rad, D2D1_COLOR_F c, float spread) {
    // Cheap layered shadow: a few expanding translucent rounded rects, offset downward.
    const int steps = 5;
    for (int i = steps; i >= 1; --i) {
        float t = (float)i / steps;
        RectF q{ r.x - spread * t * 0.6f, r.y - spread * t * 0.3f + spread * 0.35f, r.w + spread * t * 1.2f, r.h + spread * t * 1.1f };
        FillRound(q, rad + spread * t, WithAlpha(c, (1.f - t) * 0.35f + 0.05f));
    }
}

void Gfx::Arc(float cx, float cy, float rad, float startDeg, float sweepDeg, D2D1_COLOR_F c, float w) {
    if (sweepDeg <= 0.1f) return;
    sweepDeg = std::min(sweepDeg, 359.9f);
    const float k = 3.14159265f / 180.f;
    D2D1_POINT_2F p0{ cx + rad * cosf(startDeg * k), cy + rad * sinf(startDeg * k) };
    D2D1_POINT_2F p1{ cx + rad * cosf((startDeg + sweepDeg) * k), cy + rad * sinf((startDeg + sweepDeg) * k) };
    ComPtr<ID2D1PathGeometry> g;
    if (FAILED(d2dFactory_->CreatePathGeometry(&g))) return;
    ComPtr<ID2D1GeometrySink> s;
    g->Open(&s);
    s->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    s->AddArc(D2D1::ArcSegment(p1, { rad, rad }, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, sweepDeg > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    s->EndFigure(D2D1_FIGURE_END_OPEN);
    s->Close();
    ComPtr<ID2D1StrokeStyle> ss;
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND);
    d2dFactory_->CreateStrokeStyle(sp, nullptr, 0, &ss);
    dc_->DrawGeometry(g.Get(), Brush(c), w, ss.Get());
}

IDWriteTextFormat* Gfx::Format(float size, DWRITE_FONT_WEIGHT wt, bool icon, Align a, bool wrap, bool vcenter) {
    uint64_t key = ((uint64_t)(size * 4) << 24) | ((uint64_t)wt << 8) | (icon << 6) | ((int)a << 3) | (wrap << 1) | (uint64_t)vcenter | ((uint64_t)(mono_ && !icon) << 62);
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second.Get();
    ComPtr<IDWriteTextFormat> f;
    dwrite_->CreateTextFormat(icon ? iconFont_.c_str() : (mono_ ? monoFont_.c_str() : textFont_.c_str()), nullptr, wt, DWRITE_FONT_STYLE_NORMAL,
                              DWRITE_FONT_STRETCH_NORMAL, size, L"es-es", &f);
    if (!f) return nullptr;
    f->SetTextAlignment(a == Align::Left ? DWRITE_TEXT_ALIGNMENT_LEADING : a == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING);
    f->SetParagraphAlignment(vcenter ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    f->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (!wrap) {
        DWRITE_TRIMMING tr{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        ComPtr<IDWriteInlineObject> ell;
        dwrite_->CreateEllipsisTrimmingSign(f.Get(), &ell);
        f->SetTrimming(&tr, ell.Get());
    }
    formats_[key] = f;
    return f.Get();
}

void Gfx::Text(const std::wstring& s, const RectF& r, float size, D2D1_COLOR_F c, DWRITE_FONT_WEIGHT wt, Align a, bool vcenter, bool wrap) {
    if (s.empty()) return;
    IDWriteTextFormat* f = Format(size, wt, false, a, wrap, vcenter);
    if (f) dc_->DrawTextW(s.c_str(), (UINT32)s.size(), f, r.d2d(), Brush(c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Gfx::Icon(wchar_t glyph, const RectF& r, float size, D2D1_COLOR_F c) {
    IDWriteTextFormat* f = Format(size, DWRITE_FONT_WEIGHT_NORMAL, true, Align::Center, false, true);
    if (f) dc_->DrawTextW(&glyph, 1, f, r.d2d(), Brush(c));
}

float Gfx::MeasureText(const std::wstring& s, float size, DWRITE_FONT_WEIGHT wt, float maxW, float* outH) {
    IDWriteTextFormat* f = Format(size, wt, false, Align::Left, maxW < 9999.f, false);
    ComPtr<IDWriteTextLayout> l;
    if (!f || FAILED(dwrite_->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, maxW, 10000.f, &l))) return 0;
    DWRITE_TEXT_METRICS m{};
    l->GetMetrics(&m);
    if (outH) *outH = m.height;
    return m.widthIncludingTrailingWhitespace;
}

// ---- Seasonal leaf art ---------------------------------------------------------------------
namespace {
constexpr float kArt = 512.f, kArtScale = kArt * 0.78f;   // bitmap size; unit box -> pixels (margin for the shadow blur)

// Parses the M/C/Z path data of LeafShapes.h. Holes are separate figures (alternate fill).
bool BuildPath(ID2D1Factory1* f, const char* d, ComPtr<ID2D1PathGeometry>& out) {
    ComPtr<ID2D1PathGeometry> g; ComPtr<ID2D1GeometrySink> s;
    if (FAILED(f->CreatePathGeometry(&g)) || FAILED(g->Open(&s))) return false;
    s->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
    bool open = false; char cmd = 0;
    auto num = [&](const char*& p) { char* e; float v = strtof(p, &e); p = e; while (*p == ' ' || *p == ',') ++p; return v; };
    for (const char* p = d; *p;) {
        if (*p == 'M' || *p == 'C' || *p == 'Z') { cmd = *p++; while (*p == ' ') ++p; }
        if (cmd == 'Z') { if (open) s->EndFigure(D2D1_FIGURE_END_CLOSED); open = false; cmd = 0; continue; }
        if (cmd == 'M') { float x = num(p), y = num(p); if (open) s->EndFigure(D2D1_FIGURE_END_CLOSED); s->BeginFigure({ x, y }, D2D1_FIGURE_BEGIN_FILLED); open = true; }
        else if (cmd == 'C') { float v[6]; for (float& q : v) q = num(p); s->AddBezier(D2D1::BezierSegment({ v[0], v[1] }, { v[2], v[3] }, { v[4], v[5] })); }
        else return false;   // unexpected data
    }
    if (open) s->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(s->Close())) return false;
    out = g;
    return true;
}
}

bool Gfx::BakeLeaf(int i) {
    if (!seasonGeo_[i] && !BuildPath(d2dFactory_.Get(), kLeafShapes[i], seasonGeo_[i])) return false;
    ComPtr<ID2D1DeviceContext> b;   // separate context, so baking never disturbs the frame being drawn
    if (FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &b))) return false;
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    const D2D1_SIZE_U sz{ (UINT32)kArt, (UINT32)kArt };
    ComPtr<ID2D1Bitmap1> mask, inv; LeafArt a;
    for (ID2D1Bitmap1** bm : { mask.ReleaseAndGetAddressOf(), inv.ReleaseAndGetAddressOf(), a.lit.ReleaseAndGetAddressOf(), a.back.ReleaseAndGetAddressOf(),
                               a.shadowWide.ReleaseAndGetAddressOf(), a.shadowContact.ReleaseAndGetAddressOf() })
        if (FAILED(b->CreateBitmap(sz, nullptr, 0, bp, bm))) return false;
    ID2D1Geometry* geo = seasonGeo_[i].Get();
    const D2D1_MATRIX_3X2_F unit = D2D1::Matrix3x2F::Scale(kArtScale, kArtScale) * D2D1::Matrix3x2F::Translation(kArt / 2, kArt / 2);
    ComPtr<ID2D1SolidColorBrush> br; b->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &br);
    auto fillShape = [&](ID2D1Bitmap1* t, D2D1_COLOR_F clear, D2D1_COLOR_F fill, bool copy) {
        b->SetTarget(t); b->BeginDraw(); b->Clear(clear); b->SetTransform(unit);
        if (copy) b->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
        br->SetColor(fill); b->FillGeometry(geo, br.Get());
        b->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER); b->SetTransform(D2D1::Matrix3x2F::Identity());
        return SUCCEEDED(b->EndDraw());
    };
    if (!fillShape(mask.Get(), D2D1::ColorF(0, 0, 0, 0), D2D1::ColorF(1, 1, 1, 1), false)) return false;
    // Outside of the leaf in the rim tone (premultiplied, 35 %), with the leaf cut out.
    const float ra = 0.35f;
    if (!fillShape(inv.Get(), D2D1::ColorF(60 / 255.f * ra, 80 / 255.f * ra, 95 / 255.f * ra, ra), D2D1::ColorF(0, 0, 0, 0), true)) return false;
    if (!fillShape(a.back.Get(), D2D1::ColorF(0, 0, 0, 0), D2D1::ColorF(120 / 255.f, 138 / 255.f, 152 / 255.f, 1), false)) return false;

    // Lit face: white, light from the upper left, a soft darker curl along the edge.
    b->SetTarget(a.lit.Get()); b->BeginDraw(); b->Clear(D2D1::ColorF(0, 0, 0, 0));
    b->SetTransform(unit); br->SetColor(D2D1::ColorF(1, 1, 1, 1)); b->FillGeometry(geo, br.Get());
    b->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), geo), nullptr);
    D2D1_GRADIENT_STOP st[3] = { { 0.f, D2D1::ColorF(1, 1, 1, 0) }, { 0.55f, D2D1::ColorF(120 / 255.f, 140 / 255.f, 155 / 255.f, 0.06f) }, { 1.f, D2D1::ColorF(90 / 255.f, 110 / 255.f, 125 / 255.f, 0.20f) } };
    ComPtr<ID2D1GradientStopCollection> col; ComPtr<ID2D1LinearGradientBrush> lg;
    b->CreateGradientStopCollection(st, 3, &col);
    if (col) b->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ -0.45f, -0.45f }, { 0.45f, 0.45f }), col.Get(), &lg);
    if (lg) b->FillRectangle({ -0.6f, -0.6f, 0.6f, 0.6f }, lg.Get());
    b->SetTransform(D2D1::Matrix3x2F::Identity());
    ComPtr<ID2D1Effect> blur;
    if (SUCCEEDED(b->CreateEffect(CLSID_D2D1GaussianBlur, &blur))) {
        blur->SetInput(0, inv.Get());
        blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, 5.f / 576.f * kArtScale);
        b->DrawImage(blur.Get());
    }
    b->PopLayer();
    if (FAILED(b->EndDraw())) return false;

    // Two shadows of the silhouette: wide and soft, and a tight contact one.
    auto shadow = [&](ID2D1Bitmap1* t, float sigma) {
        ComPtr<ID2D1Effect> sh;
        if (FAILED(b->CreateEffect(CLSID_D2D1Shadow, &sh))) return false;
        sh->SetInput(0, mask.Get());
        sh->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, sigma);
        sh->SetValue(D2D1_SHADOW_PROP_COLOR, D2D1::Vector4F(0, 0, 0, 1));
        b->SetTarget(t); b->BeginDraw(); b->Clear(D2D1::ColorF(0, 0, 0, 0)); b->DrawImage(sh.Get());
        return SUCCEEDED(b->EndDraw());
    };
    if (!shadow(a.shadowWide.Get(), 0.05f / 1.16f * kArtScale) || !shadow(a.shadowContact.Get(), 0.01f / 1.16f * kArtScale)) return false;
    b->SetTarget(nullptr);
    leafArt_[i] = a;
    return true;
}

void Gfx::SeasonLeaf(int i, const LeafXf& x) {
    i = std::clamp(i, 0, 3);
    if (x.alpha <= 0.003f || (!leafArt_[i].lit && !BakeLeaf(i))) return;
    const LeafArt& a = leafArt_[i];
    D2D1_MATRIX_3X2_F old; dc_->GetTransform(&old);
    float k = x.len / kArtScale;
    D2D1_MATRIX_3X2_F local = D2D1::Matrix3x2F::Translation(-kArt / 2, -kArt / 2) * D2D1::Matrix3x2F::Scale(k * x.sx, k * x.sy) *
                              D2D1::Matrix3x2F(1, 0, x.skew, 1, 0, 0) * D2D1::Matrix3x2F::Rotation(x.psiDeg);
    const D2D1_RECT_F src{ 0, 0, kArt, kArt };
    auto draw = [&](ID2D1Bitmap1* bm, float ox, float oy, float op) {
        if (op <= 0.003f) return;
        dc_->SetTransform(local * D2D1::Matrix3x2F::Translation(x.cx + ox, x.cy + oy) * old);
        dc_->DrawBitmap(bm, &src, op * opacity_, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &src);
    };
    // Shadows sit in screen space (light from the upper left), like the prototype.
    draw(a.shadowWide.Get(), x.shadowR * 0.03f, x.shadowR * 0.06f, 0.28f * x.alpha);
    draw(a.shadowContact.Get(), x.shadowR * 0.008f, x.shadowR * 0.018f, 0.20f * x.alpha);
    draw(a.lit.Get(), 0, 0, x.alpha);
    draw(a.back.Get(), 0, 0, x.back * x.alpha);
    dc_->SetTransform(old);
}

void Gfx::FillParticle(int kind, float x, float y, float s, float rotDeg, float flipX, D2D1_COLOR_F c) {
    kind = std::clamp(kind, 0, 2);
    if (!particleGeo_[kind]) {
        static const char* const d[3] = {
            "M0 1.2C1.4 0.6 1.1 -1.1 0.25 -1.2C0.2 -1.0 0.05 -0.8 0 -0.75C-0.05 -0.8 -0.2 -1.0 -0.25 -1.2C-1.1 -1.1 -1.4 0.6 0 1.2Z",   // petal with a notch
            "M2 0C0.5 0.15 0.3 0.3 0.15 0.5C0 2 0 2 -0.15 0.5C-0.3 0.3 -0.5 0.15 -2 0C-0.5 -0.15 -0.3 -0.3 -0.15 -0.5C0 -2 0 -2 0.15 -0.5C0.3 -0.3 0.5 -0.15 2 0Z",   // four-point star
            "M0 -1.6C1.1 -0.7 0.9 0.9 0 1.4C-0.9 0.9 -1.1 -0.7 0 -1.6Z" };   // leaflet
        if (!BuildPath(d2dFactory_.Get(), d[kind], particleGeo_[kind])) return;
    }
    D2D1_MATRIX_3X2_F old; dc_->GetTransform(&old);
    dc_->SetTransform(D2D1::Matrix3x2F::Scale(s * flipX, s) * D2D1::Matrix3x2F::Rotation(rotDeg) * D2D1::Matrix3x2F::Translation(x, y) * old);
    dc_->FillGeometry(particleGeo_[kind].Get(), Brush(c));
    dc_->SetTransform(old);
}

// ---- Background foliage ----------------------------------------------------
// Procedural branches inspired by Sergio's references (soft grey sprays in a corner), drawn as
// translucent white into a mask: overlapping leaves add up like layered shadows.
namespace {
constexpr float kFol = 640.f;   // mask size in pixels; compositions grow from (0, 0)
struct Rng { uint32_t s; float f() { s = s * 1664525u + 1013904223u; return (s >> 8) / 16777216.f; } float r(float a, float b) { return a + (b - a) * f(); } };
struct Bez {
    D2D1_POINT_2F p[4];
    D2D1_POINT_2F At(float t) const { float u = 1 - t; float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
        return { a * p[0].x + b * p[1].x + c * p[2].x + d * p[3].x, a * p[0].y + b * p[1].y + c * p[2].y + d * p[3].y }; }
    float Angle(float t) const { D2D1_POINT_2F a = At(std::max(0.f, t - 0.01f)), b = At(std::min(1.f, t + 0.01f)); return std::atan2(b.y - a.y, b.x - a.x) * 57.29578f; }
};
// Stem from `o` heading `deg` (0 = +x, clockwise), `len` long, bending `bend` degrees along the way.
Bez Stem(D2D1_POINT_2F o, float deg, float len, float bend) {
    auto dir = [](float d, float l) { float r = d / 57.29578f; return D2D1_POINT_2F{ std::cos(r) * l, std::sin(r) * l }; };
    D2D1_POINT_2F a = dir(deg, len * 0.36f), b = dir(deg + bend * 0.6f, len * 0.36f), c = dir(deg + bend, len * 0.33f);
    D2D1_POINT_2F p1{ o.x + a.x, o.y + a.y }, p2{ p1.x + b.x, p1.y + b.y };
    return { o, p1, p2, { p2.x + c.x, p2.y + c.y } };
}
// Leaf of length 1 along +x from its base, half-width w; `round` > 0.5 gives an ovate blade.
ComPtr<ID2D1PathGeometry> Blade(ID2D1Factory1* f, float w, float round) {
    ComPtr<ID2D1PathGeometry> g; ComPtr<ID2D1GeometrySink> k;
    if (FAILED(f->CreatePathGeometry(&g)) || FAILED(g->Open(&k))) return nullptr;
    k->BeginFigure({ 0, 0 }, D2D1_FIGURE_BEGIN_FILLED);
    k->AddBezier({ { 0.18f, -w * (0.6f + round) }, { 0.62f, -w * 1.05f }, { 1, 0 } });
    k->AddBezier({ { 0.66f, w * 0.85f }, { 0.2f, w * (0.5f + round) }, { 0, 0 } });
    k->EndFigure(D2D1_FIGURE_END_CLOSED); k->Close();
    return g;
}
}

bool Gfx::BakeFoliage(int season, int variant) {
    ComPtr<ID2D1DeviceContext> b;
    if (FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &b))) return false;
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    ComPtr<ID2D1Bitmap1> mask; FoliageArt a;
    for (ID2D1Bitmap1** bm : { mask.ReleaseAndGetAddressOf(), a.crisp.ReleaseAndGetAddressOf(), a.soft.ReleaseAndGetAddressOf() })
        if (FAILED(b->CreateBitmap({ (UINT32)kFol, (UINT32)kFol }, nullptr, 0, bp, bm))) return false;
    ID2D1Factory1* f = d2dFactory_.Get();
    ComPtr<ID2D1SolidColorBrush> br; b->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &br);
    ComPtr<ID2D1StrokeStyle> round;
    f->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND), nullptr, 0, &round);
    if (!br || !round) return false;
    Rng rng{ 977u * (uint32_t)(season + 1) + 131u * (uint32_t)variant };
    const float S = kFol;

    b->SetTarget(mask.Get()); b->BeginDraw(); b->Clear(D2D1::ColorF(0, 0, 0, 0));
    auto stem = [&](const Bez& z, float w, float alpha) {
        ComPtr<ID2D1PathGeometry> g; ComPtr<ID2D1GeometrySink> k;
        if (FAILED(f->CreatePathGeometry(&g)) || FAILED(g->Open(&k))) return;
        k->BeginFigure(z.p[0], D2D1_FIGURE_BEGIN_HOLLOW); k->AddBezier({ z.p[1], z.p[2], z.p[3] }); k->EndFigure(D2D1_FIGURE_END_OPEN); k->Close();
        br->SetColor(D2D1::ColorF(1, 1, 1, alpha)); b->DrawGeometry(g.Get(), br.Get(), w, round.Get());
    };
    auto blade = [&](ID2D1Geometry* g, D2D1_POINT_2F at, float deg, float len, float wScale, float alpha) {
        b->SetTransform(D2D1::Matrix3x2F::Scale(len, len * wScale) * D2D1::Matrix3x2F::Rotation(deg) * D2D1::Matrix3x2F::Translation(at.x, at.y));
        br->SetColor(D2D1::ColorF(1, 1, 1, alpha)); b->FillGeometry(g, br.Get());
        b->SetTransform(D2D1::Matrix3x2F::Identity());
    };
    // Main stems fan out from just outside the corner; variant 1 is sparser and turns the other way.
    const float fan0 = variant ? 18.f : 8.f, fan1 = variant ? 72.f : 80.f;
    switch (season) {
    case 0: {   // spring: ovate leaves, thin twigs ending in buds
        auto g = Blade(f, 0.34f, 0.55f);
        for (int i = 0; i < 3; ++i) {
            Bez z = Stem({ -S * 0.03f, -S * 0.03f }, fan0 + (fan1 - fan0) * (i + rng.r(0.1f, 0.4f)) / 3.f, S * rng.r(0.62f, 0.86f), rng.r(-22.f, 22.f));
            stem(z, S * 0.006f, 0.55f);
            for (float t = 0.16f; t < 0.96f; t += rng.r(0.09f, 0.13f)) {
                float side = (int)(t * 40) % 2 ? 1.f : -1.f, len = S * rng.r(0.08f, 0.13f) * (1.15f - t * 0.45f);
                blade(g.Get(), z.At(t), z.Angle(t) + side * rng.r(35.f, 60.f), len, 1.f, rng.r(0.42f, 0.62f));
            }
            for (int k = 0; k < 2; ++k) {   // bud twig
                float t = rng.r(0.35f, 0.8f); D2D1_POINT_2F o = z.At(t);
                Bez tw = Stem(o, z.Angle(t) + (k ? 1 : -1) * rng.r(30.f, 50.f), S * rng.r(0.09f, 0.14f), rng.r(-15.f, 15.f));
                stem(tw, S * 0.0028f, 0.6f);
                D2D1_POINT_2F e = tw.At(1.f); br->SetColor(D2D1::ColorF(1, 1, 1, 0.75f));
                b->FillEllipse(D2D1::Ellipse(e, S * 0.009f, S * 0.009f), br.Get());
            }
        }
        break; }
    case 1: {   // summer: long fern / palm fronds of slender paired leaflets
        auto g = Blade(f, 0.11f, 0.2f);
        int n = variant ? 2 : 3;
        for (int i = 0; i < n; ++i) {
            Bez z = Stem({ -S * 0.04f, -S * 0.04f }, fan0 + (fan1 - fan0) * (i + rng.r(0.2f, 0.5f)) / n, S * rng.r(0.9f, 1.08f), rng.r(-28.f, 28.f));
            stem(z, S * 0.005f, 0.5f);
            for (float t = 0.08f; t < 0.97f; t += 0.055f) {
                float len = S * 0.2f * (1.05f - t * 0.6f);
                for (float side : { -1.f, 1.f }) blade(g.Get(), z.At(t), z.Angle(t) + side * rng.r(38.f, 50.f), len, 1.f, rng.r(0.36f, 0.5f));
            }
        }
        break; }
    case 2: {   // autumn: olive-like sprays and a few falling season leaves
        auto g = Blade(f, 0.2f, 0.3f);
        for (int i = 0; i < 3; ++i) {
            Bez z = Stem({ -S * 0.03f, -S * 0.03f }, fan0 + (fan1 - fan0) * (i + rng.r(0.1f, 0.6f)) / 3.f, S * rng.r(0.6f, 0.82f), rng.r(-30.f, 30.f));
            stem(z, S * 0.005f, 0.55f);
            for (float t = 0.12f; t < 0.97f; t += rng.r(0.07f, 0.1f)) {
                float side = rng.f() < 0.5f ? -1.f : 1.f;
                blade(g.Get(), z.At(t), z.Angle(t) + side * rng.r(25.f, 65.f), S * rng.r(0.09f, 0.13f), 1.f, rng.r(0.4f, 0.6f));
            }
        }
        if (seasonGeo_[2] || BuildPath(f, kLeafShapes[2], seasonGeo_[2]))
            for (int k = 0; k < 4; ++k) {   // falling leaves, away from the stems
                float r = S * rng.r(0.55f, 0.85f), ang = rng.r(15.f, 75.f) / 57.29578f, sz = S * rng.r(0.07f, 0.1f);
                b->SetTransform(D2D1::Matrix3x2F::Scale(sz, sz) * D2D1::Matrix3x2F::Rotation(rng.r(0.f, 360.f)) *
                                D2D1::Matrix3x2F::Translation(std::cos(ang) * r, std::sin(ang) * r));
                br->SetColor(D2D1::ColorF(1, 1, 1, rng.r(0.4f, 0.55f))); b->FillGeometry(seasonGeo_[2].Get(), br.Get());
                b->SetTransform(D2D1::Matrix3x2F::Identity());
            }
        break; }
    default: {  // winter: evergreen sprigs of needles and a bare twig
        for (int i = 0; i < 2; ++i) {
            Bez z = Stem({ -S * 0.03f, -S * 0.03f }, fan0 + (fan1 - fan0) * (i * 0.55f + rng.r(0.1f, 0.3f)), S * rng.r(0.7f, 0.9f), rng.r(-18.f, 18.f));
            stem(z, S * 0.006f, 0.6f);
            for (float t = 0.1f; t < 0.98f; t += 0.016f) {
                D2D1_POINT_2F o = z.At(t); float len = S * 0.065f * (1.1f - t * 0.5f);
                for (float side : { -1.f, 1.f }) {
                    float r = (z.Angle(t) + side * rng.r(48.f, 62.f)) / 57.29578f;
                    br->SetColor(D2D1::ColorF(1, 1, 1, 0.45f));
                    b->DrawLine(o, { o.x + std::cos(r) * len, o.y + std::sin(r) * len }, br.Get(), S * 0.0032f, round.Get());
                }
            }
        }
        std::function<void(D2D1_POINT_2F, float, float, int)> twig = [&](D2D1_POINT_2F o, float deg, float len, int depth) {
            Bez z = Stem(o, deg, len, rng.r(-20.f, 20.f));
            stem(z, S * 0.0022f * (depth + 1), 0.55f);
            if (depth == 0) return;
            for (int k = 0; k < 2; ++k) { float t = rng.r(0.4f, 0.85f); twig(z.At(t), z.Angle(t) + (k ? 1 : -1) * rng.r(22.f, 40.f), len * rng.r(0.45f, 0.6f), depth - 1); }
        };
        twig({ -S * 0.02f, -S * 0.02f }, (fan0 + fan1) * 0.5f + rng.r(-6.f, 6.f), S * 0.75f, 3);
        break; }
    }
    if (FAILED(b->EndDraw())) return false;

    // Crisp: a touch of blur so it reads as a shadow; soft: the wide, offset cast shadow.
    auto blurInto = [&](ID2D1Bitmap1* t, float sigma) {
        ComPtr<ID2D1Effect> e;
        if (FAILED(b->CreateEffect(CLSID_D2D1GaussianBlur, &e))) return false;
        e->SetInput(0, mask.Get());
        e->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, sigma);
        b->SetTarget(t); b->BeginDraw(); b->Clear(D2D1::ColorF(0, 0, 0, 0)); b->DrawImage(e.Get());
        return SUCCEEDED(b->EndDraw());
    };
    if (!blurInto(a.crisp.Get(), 1.1f) || !blurInto(a.soft.Get(), 9.f)) return false;
    b->SetTarget(nullptr);
    foliage_[season][variant] = a;
    return true;
}

void Gfx::Foliage(int season, int variant, float ox, float oy, float size, bool flipX, bool flipY, D2D1_COLOR_F c, float sdx, float sdy) {
    season = std::clamp(season, 0, 3); variant = variant ? 1 : 0;
    if (c.a * opacity_ <= 0.002f || size < 8.f) return;
    FoliageArt& a = foliage_[season][variant];
    if (!a.crisp && !BakeFoliage(season, variant)) return;
    D2D1_MATRIX_3X2_F old; dc_->GetTransform(&old);
    const float k = size / kFol;
    const D2D1_RECT_F src{ 0, 0, kFol, kFol };
    D2D1_MATRIX_3X2_F local = D2D1::Matrix3x2F::Scale(flipX ? -k : k, flipY ? -k : k);
    dc_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);   // required by FillOpacityMask
    dc_->SetTransform(local * D2D1::Matrix3x2F::Translation(ox + sdx, oy + sdy) * old);
    dc_->FillOpacityMask(a.soft.Get(), Brush(WithAlpha(c, 0.55f)), &src, &src);
    dc_->SetTransform(local * D2D1::Matrix3x2F::Translation(ox, oy) * old);
    dc_->FillOpacityMask(a.crisp.Get(), Brush(c), &src, &src);
    dc_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    dc_->SetTransform(old);
}
