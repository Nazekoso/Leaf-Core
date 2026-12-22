#include "Dialog.h"
#include "../core/Host.h"
#include <shellapi.h>

namespace Dlg {
namespace {
Id Sub(const char* pre, const char* s, uint64_t salt = 0) { return MakeId((std::string(pre) + s).c_str(), salt); }
float Semi(Ui& ui, const std::wstring& s) { return ui.g.MeasureText(s, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD); }
float Tall(Ui& ui, const std::wstring& s, float w, bool mono = false, bool bold = false) {
    float h = 0; ui.g.SetMono(mono); ui.g.MeasureText(s, mono ? 11.5f : 13.f, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, w, &h); ui.g.SetMono(false);
    return std::ceil(h) + 2;
}
void Para(Ui& ui, const std::wstring& s, const RectF& r, D2D1_COLOR_F c, bool mono = false, bool bold = false) {
    ui.g.SetMono(mono);
    ui.g.Text(s, { r.x, r.y, r.w + 2, r.h + 2 }, mono ? 11.5f : 13.f, c, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
    ui.g.SetMono(false);
}
float Wheel(Ui& ui, Id id, const RectF& list, float& target, float maxScroll) {
    if (ui.Hover(list)) target -= ui.wheel * 90.f;
    target = std::clamp(target, 0.f, maxScroll);
    return ui.Anim(id, target, 16.f);
}
}

RectF Card(Ui& ui, const RectF& area, Id in, float w, float h, wchar_t icon, D2D1_COLOR_F c, const std::wstring& title, const std::wstring& sub, float& o) {
    float t = ui.Anim(in, 1.f, 12.f);
    ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
    o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
    RectF r{ area.x + (area.w - w) / 2, area.y + (area.h - h) / 2 + 12 * (1 - t), w, h };
    ui.g.SoftShadow(r, 16, Rgba(0x000000, 0.35f), 24.f);
    D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
    ui.g.FillRound(r, 16, solid);
    ui.g.FillRound(r, 16, ui.pal.surfaceHi);
    ui.g.StrokeRound(r, 16, ui.pal.stroke);
    ui.g.FillEllipse(r.x + 44, r.y + 46, 20, 20, WithAlpha(c, 0.14f));
    ui.g.Icon(icon, { r.x + 24, r.y + 26, 40, 40 }, 16.f, c);
    ui.g.Text(title, { r.x + 78, r.y + 22, r.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    if (ui.Hover({ r.x + 78, r.y + 22, r.w - 100, 24 }) && ui.g.MeasureText(title, 16.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) > r.w - 100) ui.ShowTip(PartId(in, Part::Value), { r.x + 78, r.y + 22, r.w - 100, 24 }, title);
    ui.g.Text(sub, { r.x + 78, r.y + 48, r.w - 100, 18 }, 12.5f, ui.pal.textFaint);
    return r;
}

void Open(Ui& ui, const char* pre, float& scroll) {
    scroll = 0;
    ui.AnimSet(Sub(pre, "-in"), 0.f); ui.AnimSet(Sub(pre, "-scroll"), 0.f);
    ui.SetFocus(Sub(pre, "-no"), true);
    ui.KeepAnimating();
}

int Explain(Ui& ui, const RectF& area, const char* pre, wchar_t icon, const std::wstring& title, const std::wstring& sub,
            const std::vector<Line>& lines, std::vector<Act> acts, float& scroll) {
    const float cw = std::min(660.f, area.w - 32), w = cw - 48;
    struct Box { float bw, h; };
    std::vector<Box> bx; float body = 0;
    for (auto& l : lines) {
        Box b{ l.what < 0 ? 0.f : Semi(ui, l.button) + (l.icon ? 50 : 36), 0 };
        b.h = Tall(ui, l.text, b.bw ? w - b.bw - 16 : w, l.mono, bx.empty());
        if (b.bw && !l.label.empty()) b.h = std::max(b.h, 18.f);
        body += (l.label.empty() ? 0.f : 18.f) + std::max(b.h, b.bw && l.label.empty() ? 34.f : 0.f) + 10;
        bx.push_back(b);
    }
    float all = -10; for (auto& a : acts) { a.w = Semi(ui, a.label) + (a.icon ? 50 : 44); all += a.w + 10; }
    // Too wide for one row: as many rows as needed, the main button always in the last one.
    std::vector<std::pair<size_t, size_t>> rows;
    if (all <= w) rows.push_back({ 0, acts.size() });
    else {
        size_t end = acts.size();
        while (end) {
            size_t from = end; float x = -10;
            const size_t half = rows.empty() && acts.size() > 2 ? acts.size() / 2 : 0;   // two even rows when they fit
            while (from > half && x + acts[from - 1].w + 10 <= w) x += acts[--from].w + 10;
            if (from == end) --from;
            rows.insert(rows.begin(), { from, end }); end = from;
        }
    }
    const float foot = 18.f + 44.f * rows.size();
    const float ch = std::min(84 + body + foot + 8, area.h - 16);
    float o;
    RectF c = Card(ui, area, Sub(pre, "-in"), cw, ch, icon, ui.pal.warn, title, sub, o);
    RectF list{ c.x + 24, c.y + 84, w, ch - 84 - foot };
    const float maxScroll = std::max(0.f, body - list.h), sy = Wheel(ui, Sub(pre, "-scroll"), list, scroll, maxScroll);
    std::wstring said = sub;
    for (auto& l : lines) said += L". " + (l.label.empty() ? L"" : l.label + L": ") + l.text;
    ui.AccText(Sub(pre, "-t"), c, title);
    ui.AccHelp(said);
    int hit = -1;
    const Id focus = ui.Focused();
    ui.BeginList(list, sy, maxScroll, 0);
    float y = list.y - sy;
    for (size_t i = 0; i < lines.size(); ++i) {
        auto& l = lines[i]; const float top = y, lab = l.label.empty() ? 0.f : 18.f, tall = std::max(bx[i].h, bx[i].bw && !lab ? 34.f : 0.f);
        if (lab) ui.g.Text(l.label, { list.x, y, w - (bx[i].bw ? bx[i].bw + 16 : 0), 16 }, 11.5f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        y += lab;
        Para(ui, l.text, { list.x, y, bx[i].bw ? w - bx[i].bw - 16 : w, bx[i].h }, l.warn ? ui.pal.warn : ui.pal.textDim, l.mono, i == 0);
        if (bx[i].bw) {
            const Id bid = Sub(pre, "-line", i);
            if (ui.Button(bid, { list.r() - bx[i].bw - 2, top + (lab + tall - 32) / 2, bx[i].bw, 32 }, l.button, BtnStyle::Secondary, l.enabled, l.icon)) hit = l.what;
            ui.acc.back().name = l.button + L": " + (l.label.empty() ? l.text : l.label);
            if (focus == bid) scroll = Ui::Reveal(scroll, top - list.y + sy, lab + tall, list.h, maxScroll);
        }
        y += tall + 10;
    }
    ui.EndList();
    float by = c.b() - 12 - 44.f * rows.size();
    for (auto& [from, to] : rows) {
        float x = c.r() - 24 + 10; for (size_t i = from; i < to; ++i) x -= acts[i].w + 10;
        for (size_t i = from; i < to; ++i) {
            if (ui.Button(Sub(pre, (std::string("-") + acts[i].id).c_str()), { x, by, acts[i].w, 38 }, acts[i].label, acts[i].st, acts[i].enabled, acts[i].icon)) hit = acts[i].what;
            x += acts[i].w + 10;
        }
        by += 44;
    }
    ui.g.SetOpacity(o);
    return hit;
}

int Ask(Ui& ui, const RectF& area, const char* pre, const std::wstring& title, const std::wstring& sub, const std::wstring& body,
        const std::vector<Row>& rows, const std::wstring& yesL, float& scroll, Tick* tick) {
    const float cw = std::min(580.f, area.w - 32), w = cw - 48, rh = 46;
    const float bh = body.empty() ? 0.f : Tall(ui, body, w) + 2;
    const float noteH = tick && !tick->note.empty() ? Tall(ui, tick->note, tick->shown ? w - 32 : w) : 0.f;
    const float th = tick ? (tick->shown ? 28.f : 0.f) + noteH + (tick->shown || noteH ? 14.f : 0.f) : 0.f;
    const float want = rows.size() * rh, fixed = 84 + bh + 10 + th + 74, ch = std::min({ fixed + want, fixed + 5.5f * rh, area.h - 16 });
    float o;
    RectF c = Card(ui, area, Sub(pre, "-in"), cw, ch, Glyph::Delete, ui.pal.err, title, sub, o);
    Para(ui, body, { c.x + 24, c.y + 84, w, bh }, ui.pal.textDim);
    RectF list{ c.x + 24, c.y + 84 + bh + 10, w, std::max(0.f, ch - fixed) };
    const float maxScroll = std::max(0.f, want - list.h), sy = Wheel(ui, Sub(pre, "-scroll"), list, scroll, maxScroll);
    std::wstring said = sub + L". " + body;
    for (auto& r : rows) said += L". " + r.name + L": " + r.detail;
    if (noteH) said += L". " + tick->note;
    ui.AccText(Sub(pre, "-t"), c, title);
    ui.AccHelp(said);
    ui.BeginList(list, sy, maxScroll, 0);
    for (size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i]; float y = list.y + i * rh - sy;
        if (i) ui.g.Line(list.x, y, list.r(), y, WithAlpha(ui.pal.textFaint, 0.16f));
        ui.g.Text(r.name, { list.x, y + 5, w, 18 }, 13.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(r.detail, { list.x, y + 23, w, 18 }, 12.f, ui.pal.textFaint);
        if (ui.Hover({ list.x, y, w, rh }) && ui.g.MeasureText(r.detail, 12.f) > w) ui.ShowTip(Sub(pre, "-tip", i), { list.x, y, w, rh }, r.tip);
    }
    ui.EndList();
    if (tick) {
        float y = list.b() + 8;
        if (tick->shown) {
            RectF hit{ list.x - 6, y - 2, w + 12, 28 };
            ui.Checkbox(Sub(pre, "-tick"), { list.x, y + 2, 20, 20 }, tick->on, true, &hit, tick->label);
            ui.AccHelp(tick->note);
            ui.g.Text(tick->label, { list.x + 32, y, w - 32, 24 }, 13.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            y += 28;
        }
        if (noteH) Para(ui, tick->note, { tick->shown ? list.x + 32 : list.x, y, tick->shown ? w - 32 : w, noteH }, ui.pal.warn);
    }
    const float bw = std::max(Semi(ui, T(L"Cancelar")), Semi(ui, yesL)) + 52;
    RectF yes{ c.r() - 24 - bw, c.b() - 56, bw, 38 }, no{ yes.x - 10 - bw, yes.y, bw, 38 };
    int r = -1;
    if (ui.Button(Sub(pre, "-no"), no, T(L"Cancelar"))) r = 0;
    else if (ui.Button(Sub(pre, "-yes"), yes, yesL, BtnStyle::Danger, true, Glyph::Delete)) r = 1;
    ui.g.SetOpacity(o);
    return r;
}

int Saved(Ui& ui, const RectF& area, const char* pre, const std::vector<Row>& rows, bool idle, float& scroll) {
    const float cw = std::min(620.f, area.w - 32), w = cw - 48, rh = 58;
    const size_t n = rows.size();
    const float want = std::max<size_t>(1, n) * rh, ch = std::min({ 84 + want + 74, 84 + 5.5f * rh + 74, area.h - 16 });
    std::wstring title = T(L"Entradas eliminadas"), sub = T(L"Copias guardadas por Leaf Core: restaurar una la deja como estaba.");
    float o; int r = Nothing;
    RectF c = Card(ui, area, Sub(pre, "-in"), cw, ch, kUndo, ui.pal.accent, title, sub, o);
    ui.AccText(Sub(pre, "-t"), c, title);
    ui.AccHelp(sub);
    RectF list{ c.x + 24, c.y + 84, w, ch - 84 - 74 };
    const float maxScroll = std::max(0.f, want - list.h), sy = Wheel(ui, Sub(pre, "-scroll"), list, scroll, maxScroll);
    std::wstring l = T(L"Restaurar entrada");
    const float bw = Semi(ui, l) + 50, tw = w - bw - 16;
    bool locked = false;
    ui.BeginList(list, sy, maxScroll, 0);
    if (!n) {
        std::wstring s = T(L"No has eliminado ninguna entrada.");
        ui.g.Text(s, list, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Center);
        ui.AccText(Sub(pre, "-none"), list, s);
    }
    const Id focus = ui.Focused();
    for (size_t i = 0; i < n; ++i) {
        const Row& s = rows[i]; float y = list.y + i * rh - sy;
        if (i) ui.g.Line(list.x, y, list.r(), y, WithAlpha(ui.pal.textFaint, 0.16f));
        ui.g.Text(s.name, { list.x, y + 10, tw, 20 }, 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(s.detail, { list.x, y + 30, tw, 18 }, 12.f, ui.pal.textFaint);
        ui.AccText(Sub(pre, "-row", i), { list.x, y, tw, rh }, s.name);
        ui.AccHelp(s.detail);
        if (ui.Hover({ list.x, y, tw, rh }) && ui.g.MeasureText(s.detail, 12.f) > tw) ui.ShowTip(Sub(pre, "-tip", i), { list.x, y, tw, rh }, s.tip);
        const Id bid = Sub(pre, "-go", i); RectF br{ list.r() - bw - 8, y + 12, bw, 34 };
        if (ui.Button(bid, br, l, BtnStyle::Secondary, s.can && idle, kUndo)) r = (int)i;
        ui.acc.back().name = Lang::Fmt(T(L"Restaurar {0}"), { s.name });
        if (!s.can) {
            locked = true;
            ui.AccHelp(T(L"Hace falta abrir Leaf Core como administrador."));
            if (ui.Hover(br)) ui.ShowTip(Sub(pre, "-adm", i), br, T(L"Hace falta abrir Leaf Core como administrador."));
        }
        if (focus == bid) scroll = Ui::Reveal(scroll, i * rh, rh, list.h, maxScroll);
    }
    ui.EndList();
    const float zw = Semi(ui, T(L"Cerrar")) + 52;
    if (locked) {
        std::wstring e = T(L"Reiniciar como administrador"); const float ew = Semi(ui, e) + 50;
        if (ui.Button(Sub(pre, "-elev"), { c.r() - 24 - zw - 10 - ew, c.b() - 56, ew, 38 }, e, BtnStyle::Secondary, idle, Glyph::Shield)) r = Elevate;
    }
    if (ui.Button(Sub(pre, "-no"), { c.r() - 24 - zw, c.b() - 56, zw, 38 }, T(L"Cerrar"))) r = Closed;
    ui.g.SetOpacity(o);
    return r;
}

bool Tag(Ui& ui, Id id, const RectF& slot, const std::wstring& text, D2D1_COLOR_F c, const std::wstring& name, const std::wstring& tip, bool live, RectF* drawn) {
    const float ph = 28, pw = std::min(slot.w, ui.g.MeasureText(text, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 36);
    RectF pr{ slot.r() - pw, slot.y + (slot.h - ph) / 2, pw, ph };
    if (drawn) *drawn = pr;
    const bool over = live && ui.Hover(pr);
    if (over) ui.wantHand = true;
    ui.AccAdd(id, AccRole::Button, name, pr, live);
    ui.AccHelp(tip);
    const bool focused = ui.Focusable(id, pr);
    const float lit = ui.Lit(id, over || focused);
    ui.g.FillRound(pr, ph / 2, WithAlpha(c, 0.15f + 0.08f * lit));
    ui.Glow(id, pr, ph / 2, std::max(lit, 0.3f), &c);
    ui.g.Text(text, { pr.x + 12, pr.y, pr.w - 30, ph }, 11.5f, c, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.g.Icon(Glyph::Forward, { pr.r() - 21, pr.y, 12, ph }, 8.f, c);
    if (focused) ui.FocusRing(pr, ph / 2);
    if (over && !tip.empty()) ui.ShowTip(PartId(id, Part::Value), pr, tip);
    return live && ((over && ui.released) || ui.FocusActivated(id));
}

bool Bulk(Ui& ui, const char* pre, const RectF& b, const std::wstring& text, const std::wstring& button, bool enabled) {
    ui.g.FillRound(b, 10, WithAlpha(ui.pal.warn, 0.10f));
    ui.g.StrokeRound(b, 10, WithAlpha(ui.pal.warn, 0.30f));
    ui.g.Icon(Glyph::Warning, { b.x + 10, b.y, 26, b.h }, 14.f, ui.pal.warn);
    const float w = Semi(ui, button) + 50;
    ui.g.Text(text, { b.x + 42, b.y, b.w - 42 - w - 18, b.h }, 13.f, ui.pal.text);
    ui.AccText(Sub(pre, "-t"), b, text);
    return ui.Button(MakeId(pre), { b.r() - w - 6, b.y + (b.h - 32) / 2, w, 32 }, button, BtnStyle::Danger, enabled, Glyph::Delete);
}

void Notice::Set(LazyText t, bool w, LazyText b, wchar_t i, std::function<void(Ui&)> f) {
    text = std::move(t); warn = w; button = std::move(b); icon = i; go = std::move(f); ++seq;
    Host::Announce(Show(text));
}

bool Notice::Draw(Ui& ui, const char* pre, const RectF& b, bool live) {
    std::wstring s = Show(text);
    if (s.empty()) return false;
    float t = ui.Anim(Sub(pre, "", seq), 1.f, 8.f);
    float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
    D2D1_COLOR_F c = warn ? ui.pal.warn : ui.pal.ok;
    ui.g.FillRound(b, 10, WithAlpha(c, 0.10f));
    ui.g.StrokeRound(b, 10, WithAlpha(c, 0.30f));
    ui.g.Icon(warn ? Glyph::Warning : Glyph::Check, { b.x + 10, b.y, 26, b.h }, 14.f, c);
    std::wstring l = Show(button);
    const float bw = l.empty() ? 0.f : Semi(ui, l) + (icon ? 50 : 36), tw = b.w - 90 - bw;
    ui.g.Text(s, { b.x + 42, b.y, tw, b.h }, 13.f, ui.pal.text);
    if (ui.g.MeasureText(s, 13.f) > tw && ui.Hover({ b.x, b.y, b.w - 48 - bw, b.h })) ui.ShowTip(Sub(pre, "-tip"), b, s);
    ui.AccText(Sub(pre, "-t"), b, s);
    const bool act = bw > 0 && ui.Button(Sub(pre, "-go"), { b.r() - 44 - bw, b.y + (b.h - 32) / 2, bw, 32 }, l, BtnStyle::Secondary, live, icon);
    const bool shut = ui.IconButton(Sub(pre, "-x"), { b.r() - 36, b.y + (b.h - 28) / 2, 28, 28 }, Glyph::Close, ui.pal.textDim, live, T(L"Cerrar aviso"));
    ui.g.SetOpacity(o);
    if (act) { auto f = go; if (f) f(ui); }   // it may replace this very notice
    else if (shut) Clear();
    return true;
}

bool Launch(const std::wstring& what) { return (INT_PTR)ShellExecuteW(nullptr, L"open", what.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32; }
void Reveal(const std::wstring& file) {
    std::wstring args = L"/select,\"" + file + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}
}
