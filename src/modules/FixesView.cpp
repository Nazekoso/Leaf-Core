#include "FixesView.h"
#include <shellapi.h>

using namespace Fixes;

namespace {
constexpr float kRow = 80, kGap = 8, kHead = 30;

// Case and accents do not matter: "camara" finds "cámara".
bool Contains(const std::wstring& text, const std::wstring& part) {
    return FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC,
                           text.c_str(), (int)text.size(), part.c_str(), (int)part.size(), nullptr, nullptr, nullptr, 0) >= 0;
}
}

void FixesView::Refresh() {
    if (loading_ || running_ >= 0) return;
    loading_ = true;
    std::thread([this] {
        std::vector<std::pair<Diagnosis, bool>> r;
        for (int i = 0; i < (int)All().size(); ++i) r.push_back({ Diagnose(i), CanUndo(i) });
        bool prot = SystemProtectionOn();
        Host::Post([this, r = std::move(r), prot] {
            items_.resize(r.size());
            for (size_t i = 0; i < r.size(); ++i) { items_[i].d = r[i].first; items_[i].undo = r[i].second; }
            protection_ = prot; loading_ = false; loaded_ = true;
        });
    }).detach();
}

bool FixesView::OnEscape() {
    if (box_.Escape()) return true;
    if (ask_ < 0) return false;
    ask_ = -1;
    return true;
}

bool FixesView::Matches(int fix) const {
    if (find_.empty()) return true;
    const Info& f = All()[fix];
    return Contains(std::wstring(T(f.title)) + L" " + T(f.desc) + L" " + f.command, find_);
}

void FixesView::Run(int fix, bool undo, bool point) {
    if (running_ >= 0) return;
    running_ = fix;
    items_[fix].done = false;
    now_ = undo ? Lazy(L"Deshaciendo el cambio...") : point ? Lazy(L"Creando un punto de restauración...") : Lazy(L"Aplicando el arreglo...");
    std::thread([this, fix, undo, point] {
        Outcome o;
        RestorePoint rp = RestorePoint::Created;
        if (undo) o = Undo(fix);
        else {
            if (point) rp = CreateRestorePoint();
            // The point was asked for: without it nothing is changed.
            if (rp == RestorePoint::Off || rp == RestorePoint::Failed)
                o.text = Lazy(L"No se pudo crear el punto de restauración, así que no se ha cambiado nada. Puedes repetir sin él.");
            else o = Apply(fix, [this](LazyText t) { Host::Post([this, t] { now_ = t; }); });
        }
        Diagnosis d = Diagnose(fix);
        bool can = CanUndo(fix);
        Host::Post([this, fix, undo, o, d, can] {
            Item& it = items_[fix];
            it.d = d; it.undo = can; it.last = o; it.done = true; it.undone = undo;
            running_ = -1; now_ = nullptr;
            Host::Announce(std::wstring(T(All()[fix].title)) + L". " + Show(o.text));
        });
    }).detach();
}

void FixesView::Draw(Ui& ui, const RectF& a, bool live) {
    const bool admin = Host::IsAdmin();
    float y = a.y;
    if (!admin) {
        RectF b{ a.x, y, a.w, 58 };
        ui.Card(b, 12, 0);
        ui.g.FillRound(b, 12, WithAlpha(ui.pal.warn, 0.08f));
        ui.g.Icon(Glyph::Shield, { b.x + 14, b.y, 28, b.h }, 18.f, ui.pal.warn);
        std::wstring t = T(L"La mayoría de los arreglos necesita permisos de administrador.");
        ui.g.Text(t, { b.x + 52, b.y + 10, b.w - 300, 20 }, 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(T(L"Se volverá a abrir con elevación (UAC) aquí mismo."), { b.x + 52, b.y + 30, b.w - 300, 18 }, 12.f, ui.pal.textFaint);
        ui.AccText(MakeId("fx-admin"), b, t);
        if (ui.Button(MakeId("fx-elev"), { b.r() - 228, b.y + 12, 214, 34 }, T(L"Reiniciar como administrador"), BtnStyle::Secondary, running_ < 0, Glyph::Shield))
            Host::RestartAsAdmin(PageRepair);
        y += 68;
    }
    // Search, and the way to Windows' own troubleshooters.
    std::wstring tl = T(L"Solucionadores de Windows");
    float tw = ui.g.MeasureText(tl, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 60;
    if (ui.TextBox(MakeId("fx-find"), { a.x, y, a.w - tw - 10, 36 }, find_, T(L"¿Qué te está fallando?"), T(L"Buscar un arreglo"), live)) scroll_ = 0;
    if (ui.Button(MakeId("fx-ts"), { a.r() - tw, y, tw, 36 }, tl, BtnStyle::Secondary, live, Glyph::Windows))
        ShellExecuteW(Host::Window(), L"open", L"ms-settings:troubleshoot", nullptr, nullptr, SW_SHOWNORMAL);
    ui.acc.back().help = T(L"Abre los solucionadores de problemas en la Configuración de Windows.");
    y += 46;

    RectF list{ a.x, y, a.w, a.b() - y };
    if (!loaded_) {
        ui.Spinner(list.x + list.w / 2, list.y + 50, 14, ui.pal.accent);
        ui.KeepAnimating();
        return;
    }
    // Detected first, then by group.
    struct Section { std::wstring name; std::vector<int> fixes; bool hot; };
    std::vector<Section> sections;
    Section hot{ T(L"Detectado en este equipo"), {}, true };
    for (int i = 0; i < (int)items_.size(); ++i) if (items_[i].d.status == Status::Issue && Matches(i)) hot.fixes.push_back(i);
    if (!hot.fixes.empty()) sections.push_back(hot);
    for (int g = 0; g < (int)Group::Count; ++g) {
        Section s{ T(GroupName((Group)g)), {}, false };
        for (int i = 0; i < (int)items_.size(); ++i) if (All()[i].group == (Group)g && items_[i].d.status != Status::Issue && items_[i].d.status != Status::Absent && Matches(i)) s.fixes.push_back(i);
        if (!s.fixes.empty()) sections.push_back(s);
    }
    if (sections.empty()) {
        std::wstring t = T(L"Ningún arreglo coincide con la búsqueda.");
        ui.g.Text(t, { list.x, list.y + 40, list.w, 24 }, 15.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        ui.AccText(MakeId("fx-none"), { list.x, list.y + 40, list.w, 24 }, t);
        return;
    }
    float content = -kGap;
    for (auto& s : sections) content += kHead + s.fixes.size() * (kRow + kGap) + kGap;
    float maxScroll = std::max(0.f, content - list.h);
    if (live && ui.Hover(list)) scroll_ -= ui.wheel * 120.f;
    scroll_ = std::clamp(scroll_, 0.f, maxScroll);
    float scroll = ui.Anim(MakeId("fx-scroll"), scroll_, 16.f);
    ui.BeginList(list, scroll, maxScroll);
    Id focus = ui.Focused();
    float focusTop = -1;
    y = list.y - scroll;
    for (size_t k = 0; k < sections.size(); ++k) {
        auto& s = sections[k];
        RectF h{ list.x + 4, y, list.w - 8, kHead - 6 };
        ui.g.Text(s.name, h, 12.5f, s.hot ? ui.pal.warn : ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.AccAdd(MakeId("fx-head", s.hot ? 99 : (uint64_t)All()[s.fixes[0]].group), AccRole::Text, s.name, h).offscreen = h.b() < list.y || h.y > list.b();
        y += kHead;
        for (int i : s.fixes) {
            RectF r{ list.x, y, list.w, kRow };
            size_t before = ui.acc.size();
            // Rows out of view are drawn too (clipped): Tab and Narrator reach every button.
            DrawRow(ui, i, r, live);
            for (size_t n = before; n < ui.acc.size(); ++n) {
                if (r.b() < list.y || r.y > list.b()) ui.acc[n].offscreen = true;
                if (focus && ui.acc[n].id == focus) focusTop = y - list.y + scroll;
            }
            y += kRow + kGap;
        }
        y += kGap;
    }
    ui.EndList();
    if (focusTop >= 0 && focus != lastFocus_)   // follow the focus when it moves, never against the wheel
        scroll_ = Ui::Reveal(scroll_, focusTop, kRow, list.h, maxScroll);
    lastFocus_ = focus;
}

void FixesView::Ask(Ui& ui, int fix, bool undo) { ask_ = fix; askUndo_ = undo; point_ = protection_; ui.AnimSet(MakeId("fx-ask-in"), 0.f); ui.SetFocus(MakeId("fx-ask-no"), true); }

std::wstring FixesView::Line(int i) const {
    const Item& it = items_[i];
    if (running_ == i) return Show(now_);
    if (it.done) return Show(it.last.text);
    if (it.d.note) return Show(it.d.note);
    if (it.d.found.empty()) return T(All()[i].desc);
    std::wstring l;
    for (auto* w : it.d.found) l += (l.empty() ? L"" : L", ") + std::wstring(T(w));
    return Lang::Fmt(T(L"Bloqueado: {0}"), { l });
}

Advice::State FixesView::Next(int i) const {
    const Item& it = items_[i];
    if (running_ == i) return Advice::State::Count;
    if (it.done) return !it.last.ok ? Advice::State::FixFailed : it.last.warn && !it.undone ? Advice::State::FixWarn : Advice::State::Count;
    return it.d.status == Status::Unavailable || (it.d.status == Status::Issue && !it.d.fixable) ? Advice::State::FixUnavailable : Advice::State::Count;
}

void FixesView::DrawRow(Ui& ui, int i, const RectF& r, bool live) {
    const Info& f = All()[i];
    Item& it = items_[i];
    const bool active = running_ == i, allowed = !(f.flags & NeedsAdmin) || Host::IsAdmin();
    float act = ui.Anim(MakeId("fx-act", i), active ? 1.f : 0.f, 8.f);
    ui.Card(r, 14, act * 0.6f);
    if (act > 0.01f) ui.g.StrokeRoundGradient(r, 14, WithAlpha(ui.pal.accent, 0.6f * act), WithAlpha(ui.pal.accent2, 0.3f * act), 1.2f);

    const bool unavailable = it.d.status == Status::Unavailable || !it.d.fixable;
    // State: the last result wins over the diagnosis.
    std::wstring pill; D2D1_COLOR_F c = ui.pal.accent;
    if (active) pill = T(L"En curso");
    else if (it.done && !it.last.ok) { pill = T(L"Con errores"); c = ui.pal.err; }
    else if (it.done && it.undone) { pill = T(L"Deshecho"); c = ui.pal.textDim; }
    else if (it.done && it.last.warn) { pill = T(L"Hecho con avisos"); c = ui.pal.warn; }
    else if (it.done) { pill = T(L"Hecho"); c = ui.pal.ok; }
    else if (it.d.status == Status::Unavailable) { pill = T(L"No disponible"); c = ui.pal.textDim; }
    else if (it.d.status == Status::Issue) { pill = T(L"Detectado"); c = ui.pal.warn; }
    else if (it.d.status == Status::Off) { pill = T(L"A revisar"); c = ui.pal.accent2; }
    else if (it.d.status == Status::Ok) { pill = T(L"Sin problemas"); c = ui.pal.ok; }

    float cx = r.x + 38, cy = r.y + r.h / 2;
    ui.g.FillEllipse(cx, cy, 18, 18, WithAlpha(c, 0.14f));
    if (active) ui.Spinner(cx, cy, 19, ui.pal.accent, 2.f);
    ui.g.Icon(f.glyph, { cx - 18, cy - 18, 36, 36 }, 15.f, c);

    // Buttons at the right, the same column in every row.
    std::wstring go = T(L"Arreglar");
    float bw = std::max(104.f, ui.g.MeasureText(go, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 36);
    RectF btn{ r.r() - 18 - bw, cy - 17, bw, 34 };
    if (ui.Button(MakeId("fx-go", i), btn, go, it.d.status == Status::Issue && !unavailable ? BtnStyle::Primary : BtnStyle::Secondary, live && allowed && !unavailable && running_ < 0)) Ask(ui, i, false);
    ui.acc.back().name = go + L": " + T(f.title);
    float right = btn.x - 12;
    if (it.undo) {
        RectF u{ btn.x - 44, cy - 17, 34, 34 };
        if (ui.IconButton(MakeId("fx-undo", i), u, 0xE7A7, ui.pal.textDim, live && allowed && running_ < 0, T(L"Deshacer"))) Ask(ui, i, true);
        right = u.x - 12;
    }

    const bool more = Next(i) != Advice::State::Count;   // its tag opens the solution
    float pw = pill.empty() ? 0 : ui.g.MeasureText(pill, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + (more ? 36 : 22);
    std::wstring title = T(f.title);
    std::wstring line = Line(i);
    float tx = r.x + 72, lh = 0;
    ui.g.MeasureText(line, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, right - tx, &lh);
    float ty = r.y + ui.Anim(MakeId("fx-ty", i), active || lh > 24 ? 11.f : 19.f, 12.f);   // a single line is centred with the icon and the button
    float tw = std::min(ui.g.MeasureText(title, 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 2, right - tx - pw - 40);
    ui.g.Text(title, { tx, ty, tw, 22 }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.AccText(MakeId("fx-row", i), r, title);
    ui.AccHelp((pill.empty() ? L"" : Lang::Fmt(T(L"Estado: {0}"), { pill }) + L". ") + line);
    ui.InfoBadge(MakeId("fx-info", i), tx + tw + 14, ty + 11, it.d.tech + f.command, true, Lang::Fmt(T(L"Detalles técnicos: {0}"), { title }), T(L"DETALLES TÉCNICOS"));
    if (more) { if (Dlg::Tag(ui, MakeId("fx-tag", i), { tx + tw + 30, ty - 3, pw, 28 }, pill, c, pill + L": " + title, T(L"Ver qué pasa y las soluciones"), live && running_ < 0)) box_.Show(ui, "fx-why", i); }
    else if (pw) ui.Pill({ tx + tw + 30, ty, pw, 22 }, pill, c);
    if (active) {
        ui.g.Text(line, { tx, ty + 24, right - tx, 18 }, 12.5f, ui.pal.textDim);
        ui.Indeterminate({ tx, ty + 48, right - tx, 4 }, ui.pal.accent);
    } else
        ui.g.Text(line, { tx, ty + 24, right - tx, 36 }, 12.5f, it.done && !it.last.ok ? ui.pal.err : it.done ? ui.pal.textDim : ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
}

void FixesView::DrawAsk(Ui& ui, const RectF& area) {
    if (box_.Open()) {
        const int i = box_.item; const Advice::State s = Next(i);
        const bool allowed = !(All()[i].flags & NeedsAdmin) || Host::IsAdmin();
        if (s == Advice::State::Count) box_.item = -1;
        else if (box_.Draw(ui, area, "fx-why", PageRepair, T(All()[i].title), Line(i), s, running_ < 0 && allowed) == Advice::Retry) Ask(ui, i, items_[i].undone);
        return;
    }
    if (ask_ < 0) return;
    const int i = ask_;
    const Info& f = All()[i];
    float t = ui.Anim(MakeId("fx-ask-in"), 1.f, 12.f);
    ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
    float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
    std::vector<std::wstring> body;
    if (askUndo_) body.push_back(T(L"Se restaurará lo que había antes del arreglo, según la copia que guardó Leaf Core."));
    else body.push_back(T(f.effect));
    if (f.flags & RestartsShell) body.push_back(T(L"La barra de tareas desaparecerá unos segundos y se cerrarán las ventanas de carpetas."));
    if (f.flags & NeedsRestart) body.push_back(T(L"Tendrás que reiniciar Windows para terminar. Leaf Core no lo reiniciará."));
    const bool offer = !askUndo_ && (f.flags & OffersRestorePoint);
    if (offer && !protection_) body.push_back(T(L"Restaurar sistema está desactivado en este equipo, así que no se creará un punto de restauración."));

    const float cw = std::min(560.f, area.w - 48);
    std::vector<float> hs; float bodyH = 0;
    for (auto& s : body) { float h = 0; ui.g.MeasureText(s, 13.f, DWRITE_FONT_WEIGHT_NORMAL, cw - 52, &h); hs.push_back(std::max(20.f, h + 2)); bodyH += hs.back() + 8; }
    const bool check = offer && protection_;
    float ch = 84 + bodyH + (check ? 34 : 0) + 72;
    RectF c{ area.x + (area.w - cw) / 2, area.y + (area.h - ch) / 2 + 12 * (1 - t), cw, ch };
    ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 24.f);
    D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
    ui.g.FillRound(c, 16, solid);
    ui.g.FillRound(c, 16, ui.pal.surfaceHi);
    ui.g.StrokeRound(c, 16, ui.pal.stroke);
    ui.g.FillEllipse(c.x + 44, c.y + 46, 20, 20, WithAlpha(ui.pal.accent, 0.16f));
    ui.g.Icon(f.glyph, { c.x + 24, c.y + 26, 40, 40 }, 15.f, ui.pal.accent);
    std::wstring title = T(askUndo_ ? L"¿Deshacer este arreglo?" : L"¿Aplicar este arreglo?"), sub = T(f.title);
    ui.g.Text(title, { c.x + 78, c.y + 22, c.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.g.Text(sub, { c.x + 78, c.y + 48, c.w - 100, 18 }, 12.5f, ui.pal.textFaint);
    float y = c.y + 84;
    std::wstring all;
    for (size_t k = 0; k < body.size(); ++k) {
        ui.g.Text(body[k], { c.x + 24, y, c.w - 48, hs[k] + 4 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        y += hs[k] + 8; all += L" " + body[k];
    }
    ui.AccText(MakeId("fx-ask-t"), c, title);
    ui.AccHelp(sub + L"." + all);
    if (check) {
        std::wstring l = T(L"Crear antes un punto de restauración");
        RectF box{ c.x + 24, y + 2, 20, 20 }, hit{ c.x + 24, y, c.w - 48, 24 };
        ui.Checkbox(MakeId("fx-ask-point"), box, point_, true, &hit, l);
        ui.g.Text(l, { c.x + 54, y, c.w - 78, 24 }, 13.f, ui.pal.text);
    }
    std::wstring yes = T(askUndo_ ? L"Deshacer" : L"Arreglar"), no = T(L"Cancelar");
    float bw = std::max(ui.g.MeasureText(yes, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(no, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
    RectF ry{ c.r() - 24 - bw, c.b() - 58, bw, 38 }, rn{ ry.x - 10 - bw, ry.y, bw, 38 };
    if (ui.Button(MakeId("fx-ask-no"), rn, no, BtnStyle::Secondary)) ask_ = -1;
    else if (ui.Button(MakeId("fx-ask-yes"), ry, yes, BtnStyle::Primary, true, askUndo_ ? (wchar_t)0xE7A7 : Glyph::Repair)) {
        bool undo = askUndo_; ask_ = -1;
        Run(i, undo, check && point_);
    }
    ui.g.SetOpacity(o);
}
