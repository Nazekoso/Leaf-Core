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
    target_.Reset(); dc_.Reset(); d2dDevice_.Reset(); swap_.Reset(); visual_.Reset(); dcompTarget_.Reset(); dcomp_.Reset(); d3d_.Reset(); brush_.Reset();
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
