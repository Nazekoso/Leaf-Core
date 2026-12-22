#include "Ui.h"

bool SystemAnimations() {
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on != FALSE;
}

void Ui::BeginFrame() {
    animating_ = false;
    wantHand = false;
    tips_.clear();
    acc.clear();
    focusRectValid_ = false;
    lastFocusOrder_.swap(focusOrder_);
    focusOrder_.clear();
    if ((keyTab || keyShiftTab) && !lastFocusOrder_.empty()) {
        focusVisible_ = true;
        auto it = std::find(lastFocusOrder_.begin(), lastFocusOrder_.end(), focus_);
        int n = (int)lastFocusOrder_.size();
        int i = it == lastFocusOrder_.end() ? (keyShiftTab ? n - 1 : 0)
                                            : ((int)(it - lastFocusOrder_.begin()) + (keyShiftTab ? n - 1 : 1)) % n;
        focus_ = lastFocusOrder_[i];
    }
    if (pressed) { focusVisible_ = false; pressX_ = mx; pressY_ = my; }
    motion_ = SystemAnimations();
}

void Ui::EndFrame() {
    // Tooltips requested this frame fade in; the rest fade out from their last position.
    for (auto& [id, t] : tipState_) t.show = false;
    for (auto& t : tips_) { t.show = true; tipState_[t.id] = t; }
    for (auto it = tipState_.begin(); it != tipState_.end();) {
        Tooltip(it->second.id, it->second.anchor, it->second.text, it->second.mono, it->second.show, it->second.head);
        auto a = anims_.find(it->first);
        if (!it->second.show && (a == anims_.end() || a->second <= 0.f)) it = tipState_.erase(it); else ++it;
    }
    if (!mouseDown) active_ = 0;
    pressed = released = false;
    wheel = 0;
    keyTab = keyShiftTab = keyActivate = false;
    invoke_ = 0;
    chars.clear(); keyBack = false; setValId_ = 0;
}

AccNode& Ui::AccAdd(Id id, AccRole role, const std::wstring& name, const RectF& r, bool enabled) {
    AccNode n;
    n.id = id; n.role = role; n.name = name; n.rect = r; n.enabled = enabled;
    n.offscreen = !(r.r() > hitClip_.x && r.x < hitClip_.r() && r.b() > hitClip_.y && r.y < hitClip_.b());
    acc.push_back(std::move(n));
    return acc.back();
}

float Ui::Anim(Id id, float target, float speed) {
    auto it = anims_.find(id);
    if (it == anims_.end()) { anims_[id] = target; return target; }
    float& v = it->second;
    float k = 1.f - expf(-speed * dt);
    v += (target - v) * k;
    if (fabsf(target - v) < 0.002f) v = target;
    else animating_ = true;
    return v;
}

bool Ui::Focusable(Id id, const RectF& r) {
    focusOrder_.push_back(id);
    if (!acc.empty() && acc.back().id == id) acc.back().focusable = true;
    if (focus_ == id) { focusRect_ = r; focusRectValid_ = true; }
    return focus_ == id && focusVisible_;
}

void Ui::FocusRing(const RectF& r, float rad) {
    g.StrokeRound(RectF{ r.x - 3, r.y - 3, r.w + 6, r.h + 6 }, rad + 3, pal.accent2, 2.f);
}

void Ui::Glow(Id id, const RectF& r, float rad, float lit, const D2D1_COLOR_F* color, bool dense) {
    const float down = Lit(PartId(id, Part::Down), lit > 0.3f && mouseDown && Hover(r) && r.contains(pressX_, pressY_));
    if (lit < 0.01f) return;
    const D2D1_COLOR_F c = color ? *color : pal.accent;
    if (down > 0.01f || dense) g.FillRound(r, rad, WithAlpha(c, 0.10f * down + (dense ? 0.08f * lit : 0.f)));
    if (!dense) {
        // Overlapping rings, weaker the further out: a blur without the cost of one.
        const float spread = std::min(r.w, r.h) < 48 ? 5.f : kGlow;
        for (float d = 1; d <= spread; ++d) {
            const float t = 1 - d / (spread + 1);
            g.StrokeRound(r.inset(-d), rad + d, WithAlpha(c, 0.15f * lit * t * t), 2.f);
        }
    }
    g.StrokeRound(r, rad, WithAlpha(c, (dense ? 0.25f : 0.5f) * lit), 1.f);
}

void Ui::BeginList(const RectF& list, float scroll, float maxScroll, float bleed) {
    list_ = list; listScroll_ = scroll; listMax_ = maxScroll;
    const RectF r{ list.x - kGlow, list.y - bleed, list.w + 2 * kGlow, list.h + 2 * bleed };
    const float len = kFade + bleed;
    if (maxScroll > 0) g.PushFade(r, len, Clamp01(scroll / len), Clamp01((maxScroll - scroll) / len));
    else g.PushClip(r);
    SetHitClip(list);
}

void Ui::EndList() {
    ClearHitClip();
    if (listMax_ <= 0) { g.PopClip(); return; }
    g.PopFade();
    const float th = std::max(30.f, list_.h * list_.h / (listMax_ + list_.h));
    g.FillRound({ list_.r() + 10, list_.y + (list_.h - th) * std::min(1.f, listScroll_ / listMax_), 4, th }, 2, WithAlpha(pal.textFaint, 0.35f));
}

float Ui::Reveal(float scroll, float top, float h, float viewH, float maxScroll) {
    const float m = std::clamp((viewH - h) / 2, 0.f, kFade + 4);   // 4: the focus ring
    const float most = top - m, least = std::min(most, top + h + m - viewH);   // taller than the view: its top
    return std::clamp(std::clamp(scroll, least, most), 0.f, maxScroll);
}

bool Ui::Button(Id id, const RectF& r, const std::wstring& label, BtnStyle st, bool enabled, wchar_t icon) {
    bool hov = enabled && Hover(r);
    if (hov) wantHand = true;
    if (hov && pressed) active_ = id;
    bool down = active_ == id && mouseDown && hov;
    bool clicked = enabled && hov && released && active_ == id;
    AccAdd(id, AccRole::Button, label, r, enabled);
    bool focused = Focusable(id, r);
    if (enabled && FocusActivated(id)) clicked = true;

    float h = Lit(PartId(id, Part::Hover), enabled && (hov || focused));
    float p = Anim(PartId(id, Part::Press), down ? 1.f : 0.f, 26.f);
    float en = Anim(PartId(id, Part::Enabled), enabled ? 1.f : 0.f, 10.f);
    float scale = 1.f - 0.03f * p;
    RectF q{ r.x + r.w * (1 - scale) / 2, r.y + r.h * (1 - scale) / 2, r.w * scale, r.h * scale };
    float rad = std::min(q.h / 2, 10.f);
    float o = g.Opacity();
    g.SetOpacity(o * (0.45f + 0.55f * en));

    D2D1_COLOR_F fg = pal.text;
    switch (st) {
    case BtnStyle::Primary: {
        D2D1_COLOR_F a = LerpColor(pal.accent, Rgba(0xFFFFFF), 0.12f * h), b = LerpColor(pal.accent2, Rgba(0xFFFFFF), 0.12f * h);
        g.SoftShadow(q, rad, WithAlpha(pal.accent, 0.35f), 8.f);
        g.FillRoundGradient(q, rad, a, b);
        g.StrokeRound(q, rad, Rgba(0xFFFFFF, 0.18f + 0.12f * h));
        fg = pal.onAccent;
        break;
    }
    case BtnStyle::Danger:
        g.FillRound(q, rad, WithAlpha(pal.err, 0.14f + 0.10f * h));
        g.StrokeRound(q, rad, WithAlpha(pal.err, 0.35f));
        fg = pal.err;
        break;
    case BtnStyle::Secondary:
        g.FillRound(q, rad, LerpColor(pal.surface, pal.surfaceHi, h));
        g.StrokeRound(q, rad, pal.stroke);
        break;
    case BtnStyle::Subtle:
        g.FillRound(q, rad, WithAlpha(pal.surfaceHi, h));
        fg = LerpColor(pal.textDim, pal.text, h);
        break;
    }
    Glow(id, q, rad, h, st == BtnStyle::Danger ? &pal.err : nullptr);
    if (icon) {
        float tw = g.MeasureText(label, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        float total = label.empty() ? 16.f : 16.f + 8.f + tw;
        float x0 = q.x + (q.w - total) / 2;
        g.Icon(icon, { x0, q.y, 16, q.h }, 14.f, fg);
        if (!label.empty()) g.Text(label, { x0 + 24, q.y, tw + 4, q.h }, 13.5f, fg, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    } else {
        g.Text(label, q, 13.5f, fg, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
    }
    g.SetOpacity(o);
    if (focused) FocusRing(q, rad);
    if (clicked) animating_ = true;   // the click changes state after this frame was built: draw once more
    return clicked;
}

bool Ui::IconButton(Id id, const RectF& r, wchar_t icon, D2D1_COLOR_F color, bool enabled, const std::wstring& tip) {
    bool hov = enabled && Hover(r);
    if (hov) wantHand = true;
    if (hov && pressed) active_ = id;
    bool clicked = enabled && hov && released && active_ == id;
    AccAdd(id, AccRole::Button, tip, r, enabled);
    bool focused = Focusable(id, r);
    if (enabled && FocusActivated(id)) clicked = true;
    float h = Lit(PartId(id, Part::Hover), enabled && (hov || focused));
    float p = Anim(PartId(id, Part::Press), (active_ == id && mouseDown && hov) ? 1.f : 0.f, 26.f);
    float rad = std::min(r.w, r.h) / 2;
    g.FillRound(r, rad, WithAlpha(pal.surfaceHi, h));
    Glow(id, r, rad, h, color.r == pal.err.r && color.g == pal.err.g && color.b == pal.err.b ? &pal.err : nullptr);
    float s = 1.f - 0.12f * p;
    g.Icon(icon, r, 14.f * s, WithAlpha(color, enabled ? 1.f : 0.4f));
    if (focused) FocusRing(r, rad);
    if (!tip.empty() && (hov || focused)) tips_.push_back({ PartId(id, Part::Tip), r, tip, false });
    if (clicked) animating_ = true;
    return clicked;
}

bool Ui::Checkbox(Id id, const RectF& box, bool& value, bool enabled, const RectF* extraHit, const std::wstring& name, float hitRad) {
    bool hov = enabled && (Hover(box) || (extraHit && Hover(*extraHit)));
    if (hov) wantHand = true;
    if (hov && pressed) active_ = id;
    bool clicked = enabled && hov && released && active_ == id;
    AccNode& n = AccAdd(id, AccRole::CheckBox, name, extraHit ? *extraHit : box, enabled);
    bool focused = Focusable(id, extraHit ? *extraHit : box);
    if (enabled && FocusActivated(id)) clicked = true;
    if (clicked) value = !value;
    n.toggled = value;

    float on = Anim(PartId(id, Part::Value), value ? 1.f : 0.f, 18.f);
    float h = Lit(PartId(id, Part::Hover), enabled && (hov || focused));
    float o = g.Opacity();
    if (!enabled) g.SetOpacity(o * 0.45f);
    float rad = 5.f;
    const bool card = hitRad > 0 && extraHit;
    Glow(id, card ? *extraHit : box, card ? hitRad : rad, h);
    g.FillRound(box, rad, LerpColor(pal.surface, pal.surfaceHi, h));
    g.StrokeRound(box, rad, LerpColor(WithAlpha(pal.textFaint, 0.8f), pal.accent, on), 1.2f);
    if (on > 0.01f) {
        float s = 0.6f + 0.4f * on;
        RectF f{ box.x + box.w * (1 - s) / 2, box.y + box.h * (1 - s) / 2, box.w * s, box.h * s };
        g.SetOpacity(g.Opacity() * on);
        g.FillRoundGradient(f, rad * s, pal.accent, pal.accent2);
        // Check mark drawn as two strokes that "write" themselves in as `on` grows.
        float cx = box.x + box.w / 2, cy = box.y + box.h / 2, k = box.w / 20.f;
        D2D1_POINT_2F a{ cx - 5 * k, cy + 0.5f * k }, b{ cx - 1.5f * k, cy + 4 * k }, c{ cx + 5.5f * k, cy - 4 * k };
        float t1 = Clamp01(on * 2), t2 = Clamp01(on * 2 - 1);
        g.Line(a.x, a.y, Lerp(a.x, b.x, t1), Lerp(a.y, b.y, t1), pal.onAccent, 2.f);
        if (t2 > 0) g.Line(b.x, b.y, Lerp(b.x, c.x, t2), Lerp(b.y, c.y, t2), pal.onAccent, 2.f);
    }
    g.SetOpacity(o);
    if (focused) FocusRing(box, rad);
    if (clicked) animating_ = true;
    return clicked;
}

void Ui::InfoBadge(Id id, float cx, float cy, const std::wstring& tooltip, bool mono, const std::wstring& name, const wchar_t* head) {
    RectF r{ cx - 9, cy - 9, 18, 18 };
    RectF hit = r.inset(-4);
    bool hov = Hover(hit);
    // Keyboard users reach the badge with Tab; focus shows the same tooltip as hover.
    AccAdd(id, AccRole::Text, name.empty() ? std::wstring(T(mono ? L"Comando original del BAT" : L"Información")) : name, hit);
    AccHelp(tooltip);
    bool focused = Focusable(id, hit);
    hov = hov || focused;
    float h = Anim(PartId(id, Part::Hover), hov ? 1.f : 0.f, 16.f);
    g.FillEllipse(cx, cy, 9, 9, LerpColor(WithAlpha(pal.textFaint, 0.16f), WithAlpha(pal.accent, 0.9f), h));
    g.Text(L"!", r, 12.f, LerpColor(pal.textDim, pal.onAccent, h), DWRITE_FONT_WEIGHT_BOLD, Align::Center);
    if (hov) tips_.push_back({ PartId(id, Part::Tip), r, tooltip, mono, true, head });
    if (focused) FocusRing(r, 9);
}

void Ui::Tooltip(Id tid, const RectF& anchor, const std::wstring& text, bool mono, bool show, const wchar_t* head) {
    if (!head) head = T(L"COMANDO ORIGINAL DEL BAT");
    float t = Anim(tid, show ? 1.f : 0.f, 16.f);
    if (t <= 0.01f) return;
    if (!show && t < 0.02f) return;
    const float pad = 12.f, maxW = 420.f, fs = mono ? 12.5f : 12.5f;
    float th = 0;
    g.SetMono(mono);
    float tw = g.MeasureText(text, fs, DWRITE_FONT_WEIGHT_NORMAL, maxW, &th);
    const float headH = mono ? 20.f : 0.f;   // caption above command lines
    g.SetMono(false);
    if (mono) tw = std::max(tw, g.MeasureText(head, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD));
    g.SetMono(mono);
    float w = tw + pad * 2 + 2, h = th + pad * 2 + headH;
    float x = anchor.x + anchor.w / 2 - w / 2;
    float y = anchor.b() + 10.f + 6.f * (1 - t);
    D2D1_SIZE_F sz = g.dc()->GetSize();
    bool above = y + h > sz.height - 8;
    if (above) y = anchor.y - 10.f - h - 6.f * (1 - t);
    x = std::clamp(x, 8.f, sz.width - w - 8.f);
    RectF r{ x, y, w, h };
    float o = g.Opacity();
    g.SetOpacity(t);
    g.SoftShadow(r, 10, pal.shadow, 12);
    D2D1_COLOR_F bg = pal.baseOpaque; bg.a = 1.f;           // opaque, in the season's own base tone
    bg = LerpColor(bg, pal.accent, 0.06f);
    g.FillRound(r, 10, bg);
    g.StrokeRoundGradient(r, 10, WithAlpha(pal.accent, 0.55f), WithAlpha(pal.accent2, 0.35f), 1.f);
    // Small arrow pointing at the anchor.
    float ax = std::clamp(anchor.x + anchor.w / 2, r.x + 14, r.r() - 14);
    float ay = above ? r.b() : r.y;
    ComPtr<ID2D1PathGeometry> geo;
    if (SUCCEEDED(g.factory()->CreatePathGeometry(&geo))) {
        ComPtr<ID2D1GeometrySink> s; geo->Open(&s);
        float d = above ? 6.f : -6.f;
        s->BeginFigure({ ax - 7, ay }, D2D1_FIGURE_BEGIN_FILLED);
        s->AddLine({ ax, ay + d }); s->AddLine({ ax + 7, ay });
        s->EndFigure(D2D1_FIGURE_END_CLOSED); s->Close();
        ComPtr<ID2D1SolidColorBrush> b; D2D1_COLOR_F c = bg; c.a *= t;
        g.dc()->CreateSolidColorBrush(c, &b);
        g.dc()->FillGeometry(geo.Get(), b.Get());
    }
    if (mono) {
        g.SetMono(false);
        g.Text(head, { r.x + pad, r.y + pad - 2, tw + 2, 16 }, 10.5f, pal.accent, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        g.SetMono(true);
    }
    g.Text(text, { r.x + pad, r.y + pad + headH, tw + 2, th + 2 }, fs, pal.text, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
    g.SetMono(false);
    g.SetOpacity(o);
}

void Ui::SideTip(Id tid, const RectF& anchor, const std::wstring& text, bool show) {
    float t = Anim(tid, show ? 1.f : 0.f, 16.f);
    if (t <= 0.01f || text.empty()) return;
    const float pad = 12.f, maxW = 300.f, fs = 12.5f, gap = 10.f;
    float th = 0, tw = g.MeasureText(text, fs, DWRITE_FONT_WEIGHT_NORMAL, maxW, &th);
    float w = tw + pad * 2 + 2, h = th + pad * 2;
    D2D1_SIZE_F sz = g.dc()->GetSize();
    bool right = anchor.r() + gap + w <= sz.width - 8 || anchor.x - gap - w < 8;
    float slide = 8.f * (1 - t) * (right ? -1 : 1);   // grows out sideways from the anchor
    float x = (right ? anchor.r() + gap : anchor.x - gap - w) + slide;
    float y = std::clamp(anchor.y + anchor.h / 2 - h / 2, 8.f, std::max(8.f, sz.height - h - 8));
    RectF r{ x, y, w, h };
    float o = g.Opacity();
    g.SetOpacity(t);
    g.SoftShadow(r, 10, pal.shadow, 14);
    D2D1_COLOR_F bg = pal.baseOpaque; bg.a = 1.f;           // the season's own opaque base
    bg = LerpColor(bg, pal.accent, 0.06f);
    g.FillRound(r, 10, bg);
    g.StrokeRoundGradient(r, 10, WithAlpha(pal.accent, 0.7f), WithAlpha(pal.accent2, 0.5f), 1.f);
    float ay = std::clamp(anchor.y + anchor.h / 2, r.y + 12, r.b() - 12), ax = right ? r.x : r.r(), d = right ? -6.f : 6.f;
    ComPtr<ID2D1PathGeometry> geo;
    if (SUCCEEDED(g.factory()->CreatePathGeometry(&geo))) {
        ComPtr<ID2D1GeometrySink> s; geo->Open(&s);
        s->BeginFigure({ ax, ay - 7 }, D2D1_FIGURE_BEGIN_FILLED);
        s->AddLine({ ax + d, ay }); s->AddLine({ ax, ay + 7 });
        s->EndFigure(D2D1_FIGURE_END_CLOSED); s->Close();
        ComPtr<ID2D1SolidColorBrush> b; D2D1_COLOR_F c = bg; c.a = t;
        g.dc()->CreateSolidColorBrush(c, &b);
        g.dc()->FillGeometry(geo.Get(), b.Get());
    }
    g.Text(text, { r.x + pad, r.y + pad, tw + 2, th + 2 }, fs, pal.text, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
    g.SetOpacity(o);
}

bool Ui::Switch(Id id, const RectF& r, bool on, bool enabled, const std::wstring& name) {
    bool hov = enabled && Hover(r);
    if (hov) wantHand = true;
    if (hov && pressed) active_ = id;
    bool clicked = enabled && hov && released && active_ == id;
    AccNode& n = AccAdd(id, AccRole::CheckBox, name, r, enabled);
    n.toggled = on;
    bool focused = Focusable(id, r);
    if (enabled && FocusActivated(id)) clicked = true;
    float k = Anim(PartId(id, Part::Value), on ? 1.f : 0.f, 14.f);   // thumb position, eased
    float h = Lit(PartId(id, Part::Hover), enabled && (hov || focused));
    float o = g.Opacity();
    if (!enabled) g.SetOpacity(o * 0.45f);
    float rad = r.h / 2;
    D2D1_COLOR_F offTrack = LerpColor(pal.surface, pal.surfaceHi, h);
    g.FillRound(r, rad, offTrack);
    if (k > 0.01f) { g.SetOpacity(g.Opacity() * k); g.FillRoundGradient(r, rad, pal.accent, pal.accent2); g.SetOpacity(enabled ? o : o * 0.45f); }
    g.StrokeRound(r, rad, LerpColor(WithAlpha(pal.textFaint, 0.9f), WithAlpha(pal.accent, 0.9f), k), 1.2f);
    Glow(id, r, rad, h);
    float tr = rad - 4 + 1.f * h;
    float cx = r.x + rad + (r.w - 2 * rad) * k, cy = r.y + rad;
    g.FillEllipse(cx, cy, tr, tr, LerpColor(pal.textDim, pal.onAccent, k));
    g.SetOpacity(o);
    if (focused) FocusRing(r, rad);
    if (clicked) animating_ = true;
    return clicked;
}

void Ui::Indeterminate(const RectF& r, D2D1_COLOR_F c) {
    animating_ = true;
    float rad = r.h / 2;
    g.FillRound(r, rad, WithAlpha(c, 0.14f));
    g.PushClip(r);
    // Two staggered luminous segments sweeping with ease-in-out; continuous, no percentages.
    for (int i = 0; i < 2; ++i) {
        float ph = (float)fmod(time * 0.55 + i * 0.5, 1.0);
        float e = ph < 0.5f ? 2 * ph * ph : 1 - powf(-2 * ph + 2, 2) / 2;
        float segW = r.w * (0.28f + 0.12f * sinf(ph * 3.14159f));
        float x = r.x - segW + (r.w + segW) * e;
        RectF s{ x, r.y, segW, r.h };
        g.FillRoundGradient(s, rad, WithAlpha(c, 0.0f), c);
        g.FillRoundGradient(RectF{ x + segW * 0.5f, r.y, segW * 0.5f, r.h }, rad, c, WithAlpha(pal.accent2, 0.9f));
    }
    g.PopClip();
}

void Ui::ProgressBar(const RectF& r, float frac, D2D1_COLOR_F c) {
    float rad = r.h / 2;
    g.FillRound(r, rad, WithAlpha(c, 0.14f));
    frac = Clamp01(frac);
    if (frac > 0) g.FillRoundGradient(RectF{ r.x, r.y, std::max(r.h, r.w * frac), r.h }, rad, c, pal.accent2);
}

void Ui::Spinner(float cx, float cy, float rad, D2D1_COLOR_F c, float w) {
    animating_ = true;
    float t = (float)time;
    float start = fmodf(t * 300.f, 360.f);
    float sweep = 60.f + 200.f * (0.5f + 0.5f * sinf(t * 2.6f));
    g.StrokeEllipse(cx, cy, rad, rad, WithAlpha(c, 0.15f), w);
    g.Arc(cx, cy, rad, start, sweep, c, w);
}

void Ui::Card(const RectF& r, float rad, float hover) {
    g.SoftShadow(r, rad, WithAlpha(pal.shadow, 0.6f + 0.4f * hover), 6.f + 4.f * hover);
    g.FillRound(r, rad, LerpColor(pal.surface, pal.surfaceHi, hover));
    // Top-lit hairline: brighter on the upper edge, gives the glassy edge.
    g.StrokeRoundGradient(r, rad, WithAlpha(Rgba(0xFFFFFF), 0.10f + 0.25f * (1 - dark) + 0.08f * hover), pal.stroke, 1.f);
}

void Ui::Pill(const RectF& r, const std::wstring& text, D2D1_COLOR_F c) {
    g.FillRound(r, r.h / 2, WithAlpha(c, 0.15f));
    g.Text(text, r, 11.5f, c, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
}

bool Ui::TextBox(Id id, const RectF& r, std::wstring& text, const std::wstring& placeholder, const std::wstring& name, bool enabled, wchar_t icon) {
    bool changed = false;
    if (enabled && setValId_ == id) { text = setVal_.substr(0, 200); changed = true; }
    bool hov = enabled && Hover(r);
    if (hov && pressed) SetFocus(id, false);
    const bool has = enabled && focus_ == id;
    if (has) {
        for (wchar_t c : chars) if (c >= 32 && c != 127 && text.size() < 200) { text += c; changed = true; }
        // shortcut: edits at the end only (no caret movement or selection); enough for search fields.
        if (keyBack && !text.empty()) { text.pop_back(); changed = true; }
    }
    AccNode& n = AccAdd(id, AccRole::Edit, name, r, enabled);
    n.value = text;
    bool focused = Focusable(id, r);
    float f = Anim(PartId(id, Part::Value), has ? 1.f : 0.f, 14.f), h = Lit(PartId(id, Part::Hover), hov || has);
    g.FillRound(r, 10, LerpColor(pal.surface, pal.surfaceHi, std::max(f, h * 0.6f)));
    g.StrokeRound(r, 10, LerpColor(pal.stroke, WithAlpha(pal.accent, 0.7f), f), 1.f + f * 0.5f);
    Glow(id, r, 10, h);
    g.Icon(icon, { r.x + 6, r.y, 26, r.h }, 13.f, LerpColor(pal.textFaint, pal.accent, f));
    RectF tr{ r.x + 34, r.y, r.w - 34 - (text.empty() ? 10.f : 34.f), r.h };
    if (text.empty()) g.Text(placeholder, tr, 13.f, WithAlpha(pal.textFaint, enabled ? 1.f : 0.5f));
    else {
        g.PushClip(tr);
        float tw = g.MeasureText(text, 13.f);
        float x0 = tw > tr.w - 4 ? tr.r() - 4 - tw : tr.x;   // keep the end (where typing happens) visible
        g.Text(text, { x0, tr.y, tw + 8, tr.h }, 13.f, pal.text);
        if (has) g.FillRect({ x0 + tw + 1, r.y + r.h / 2 - 9, 1.5f, 18 }, pal.accent);
        g.PopClip();
    }
    if (has && text.empty()) g.FillRect({ tr.x, r.y + r.h / 2 - 9, 1.5f, 18 }, pal.accent);
    if (focused) FocusRing(r, 10);
    if (!text.empty() && IconButton(id + 2, { r.r() - 32, r.y + (r.h - 28) / 2, 28, 28 }, Glyph::Close, pal.textDim, enabled, T(icon == Glyph::Search ? L"Borrar búsqueda" : L"Borrar"))) {
        text.clear(); changed = true; SetFocus(id, false);
    }
    if (changed) animating_ = true;
    return changed;
}

float Ui::SegmentedWidth(const std::vector<SegItem>& items) {
    float w = 8;
    for (auto& it : items) w += g.MeasureText(it.label, 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + (it.glyph ? 52.f : 32.f);
    return w;
}

int Ui::Segmented(Id id, float x, float y, float h, const std::vector<SegItem>& items, int sel, bool enabled, float* outW) {
    std::vector<float> tw, sx;
    float w = SegmentedWidth(items), cx = x + 4;
    for (auto& it : items) { float t = g.MeasureText(it.label, 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + (it.glyph ? 52.f : 32.f); tw.push_back(t); sx.push_back(cx); cx += t; }
    if (outW) *outW = w;
    RectF seg{ x, y, w, h };
    g.FillRound(seg, 10, pal.surface);
    g.StrokeRound(seg, 10, pal.stroke);
    int chosen = -1;
    if (sel >= 0 && sel < (int)items.size()) {
        float hx = Anim(PartId(id, Part::SegX), sx[sel], 16.f), hw = Anim(PartId(id, Part::SegW), tw[sel], 16.f);
        g.FillRound({ hx, seg.y + 3, hw, h - 6 }, 8, pal.surfaceHi);
        g.StrokeRound({ hx, seg.y + 3, hw, h - 6 }, 8, WithAlpha(pal.accent, 0.35f));
    }
    for (size_t i = 0; i < items.size(); ++i) {
        RectF r{ sx[i], seg.y + 3, tw[i], h - 6 };
        Id iid = id + 1000 + i * 7;
        bool hov = enabled && Hover(r);
        if (hov) wantHand = true;
        AccNode& n = AccAdd(iid, AccRole::Tab, items[i].label, r, enabled);
        n.selected = (int)i == sel;
        bool focused = enabled && Focusable(iid, r);
        if (enabled && ((hov && released) || FocusActivated(iid))) { chosen = (int)i; animating_ = true; }
        float s = Anim(PartId(iid, Part::Value), (int)i == sel ? 1.f : 0.f, 14.f), hv = Lit(PartId(iid, Part::Hover), hov || focused);
        D2D1_COLOR_F c = LerpColor(pal.textDim, pal.text, std::max(s, hv * 0.7f));
        Glow(iid, r, 8, hv);
        float lw = g.MeasureText(items[i].label, 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        float x0 = r.x + (r.w - lw - (items[i].glyph ? 24.f : 0.f)) / 2;
        if (items[i].glyph) { g.Icon(items[i].glyph, { x0, r.y, 16, r.h }, 13.f, LerpColor(c, pal.accent, s)); x0 += 24; }
        g.Text(items[i].label, { x0, r.y, lw + 4, r.h }, 13.f, c, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        if (focused) FocusRing(r, 8);
    }
    return chosen;
}
