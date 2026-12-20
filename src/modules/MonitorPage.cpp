#include "../core/Host.h"
#include "../ui/Ui.h"
#include "StartupEngine.h"
#include <shellapi.h>
#include <thread>

// Monitor: two independent views. "Inicio de Windows" lists what starts with the session and
// enables/disables it the way Task Manager does (never deleting anything).
namespace {

using Startup::Entry;

enum class View { System, Startup };
enum class SFilter { All, Enabled, Disabled, Suspicious };

const wchar_t* SourceText(Startup::Source s) {
    switch (s) {
    case Startup::Source::RunUser: return L"Registro (usuario)";
    case Startup::Source::RunMachine: case Startup::Source::RunMachine32: return L"Registro (todos los usuarios)";
    case Startup::Source::RunOnceUser: case Startup::Source::RunOnceMachine: return L"Registro (una sola vez)";
    case Startup::Source::FolderUser: return L"Carpeta Inicio (usuario)";
    case Startup::Source::FolderCommon: return L"Carpeta Inicio (todos los usuarios)";
    case Startup::Source::Task: return L"Tarea programada";
    }
    return L"";
}
const wchar_t* ImpactText(Startup::Impact i) {
    switch (i) { case Startup::Impact::High: return L"Alto"; case Startup::Impact::Medium: return L"Medio"; case Startup::Impact::Low: return L"Bajo"; default: return L"Sin datos"; }
}

class MonitorPage : public Page {
public:
    bool Busy() const override { return toggling_; }
    const wchar_t* BusyText() const override { return L"Cambio en el inicio de Windows"; }
    bool OnEscape() override { if (confirm_ < 0) return false; confirm_ = -1; return true; }
    void OnShow() override { if (!loaded_ && !loading_) Load(); }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        const bool live = confirm_ < 0;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 24 };
        ui.g.Text(T(L"Monitor"), { a.x, a.y, a.w - 80, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring sub = Subtitle();
        ui.g.Text(sub, { a.x, a.y + 36, a.w - 80, 20 }, 13.f, ui.pal.textFaint);
        ui.AccText(MakeId("mo-title"), { a.x, a.y, a.w - 80, 36 }, T(L"Monitor"));
        ui.AccText(MakeId("mo-sub"), { a.x, a.y + 36, a.w - 80, 20 }, sub);
        if (ui.IconButton(MakeId("mo-refresh"), { a.r() - 40, a.y + 6, 40, 40 }, Glyph::Refresh, ui.pal.textDim, live && !loading_ && !toggling_, T(L"Actualizar lista")))
            Load();
        DrawStartup(ui, a, live);
        if (confirm_ >= 0) DrawConfirm(ui, area);
    }

private:
    std::vector<Entry> items_;
    std::vector<size_t> view_;
    std::wstring query_;
    SFilter filter_ = SFilter::All;
    bool loaded_ = false, loading_ = false, toggling_ = false;
    int gen_ = 0;
    LazyText info_;
    bool infoWarn_ = false;
    int infoSeq_ = 0;
    float scrollTarget_ = 0;
    int listSeq_ = 0;
    int confirm_ = -1;
    std::wstring busyKey_;

    void Info(LazyText s, bool warn) { info_ = std::move(s); infoWarn_ = warn; ++infoSeq_; Host::Announce(Show(info_)); }

    std::wstring Subtitle() const {
        if (loading_ && items_.empty()) return T(L"Leyendo los programas de inicio...");
        int on = 0, sus = 0;
        for (auto& e : items_) { if (e.enabled) ++on; if (e.suspicious) ++sus; }
        std::wstring s = Lang::Fmt(T(L"{0} programas de inicio  \x00B7  {1} activados"), { std::to_wstring(items_.size()), std::to_wstring(on) });
        if (sus) s += L"  \x00B7  " + Lang::Fmt(T(L"{0} para revisar"), { std::to_wstring(sus) });
        return s;
    }

    static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
    static std::wstring Display(const Entry& e) {
        if (e.src == Startup::Source::Task) { size_t p = e.name.find_last_of(L'\\'); return p == std::wstring::npos ? e.name : e.name.substr(p + 1); }
        if (e.src == Startup::Source::FolderUser || e.src == Startup::Source::FolderCommon) {
            std::wstring n = e.name; size_t p = n.find_last_of(L'.'); if (p != std::wstring::npos && p > 0) n.resize(p); return n;
        }
        return e.name;
    }

    void Load() {
        loading_ = true; info_ = nullptr;
        int gen = ++gen_;
        std::thread([this, gen] {
            std::vector<Entry> list = Startup::List();
            Host::Post([this, gen, list = std::move(list)]() mutable {
                if (gen != gen_) return;
                items_ = std::move(list);
                loading_ = false; loaded_ = true; confirm_ = -1;
                Refilter();
                Host::Announce(Subtitle());
            });
        }).detach();
    }

    void Refilter() {
        view_.clear();
        std::wstring q = Lower(query_);
        while (!q.empty() && q.back() == L' ') q.pop_back();
        for (size_t i = 0; i < items_.size(); ++i) {
            const Entry& e = items_[i];
            if (filter_ == SFilter::Enabled && !e.enabled) continue;
            if (filter_ == SFilter::Disabled && e.enabled) continue;
            if (filter_ == SFilter::Suspicious && !e.suspicious) continue;
            if (!q.empty() && Lower(Display(e)).find(q) == std::wstring::npos && Lower(e.publisher).find(q) == std::wstring::npos
                && Lower(e.command).find(q) == std::wstring::npos) continue;
            view_.push_back(i);
        }
        std::stable_sort(view_.begin(), view_.end(), [&](size_t x, size_t y) { return _wcsicmp(Display(items_[x]).c_str(), Display(items_[y]).c_str()) < 0; });
        ++listSeq_;
        scrollTarget_ = 0;
    }

    void DrawStartup(Ui& ui, const RectF& a, bool live) {
        const float ty = a.y + 70, bh = 36;
        std::vector<Ui::SegItem> filters = { { T(L"Todos"), 0 }, { T(L"Activados"), 0 }, { T(L"Desactivados"), 0 }, { T(L"Para revisar"), 0 } };
        float fw = ui.SegmentedWidth(filters);
        float sw = std::clamp(a.w - fw - 12, 200.f, 340.f);
        bool oneRow = sw + 12 + fw <= a.w;
        if (!oneRow) sw = std::min(340.f, a.w);
        if (ui.TextBox(MakeId("mo-search"), { a.x, ty, sw, bh }, query_, T(L"Buscar por nombre, fabricante o comando"), T(L"Buscar programas de inicio"), live)) Refilter();
        int f = ui.Segmented(MakeId("mo-filter"), oneRow ? a.r() - fw : a.x, oneRow ? ty : ty + bh + 8, bh, filters, (int)filter_, live);
        if (f >= 0 && f != (int)filter_) { filter_ = (SFilter)f; Refilter(); }

        float listTop = (oneRow ? ty : ty + bh + 8) + bh + 14;
        std::wstring info = Show(info_);
        if (!info.empty()) {
            float t = ui.Anim(MakeId("mo-info", infoSeq_), 1.f, 8.f);
            RectF b{ a.x, listTop, a.w, 40 };
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
            D2D1_COLOR_F c = infoWarn_ ? ui.pal.warn : ui.pal.ok;
            ui.g.FillRound(b, 10, WithAlpha(c, 0.10f));
            ui.g.StrokeRound(b, 10, WithAlpha(c, 0.30f));
            ui.g.Icon(infoWarn_ ? Glyph::Warning : Glyph::Check, { b.x + 10, b.y, 26, b.h }, 14.f, c);
            ui.g.Text(info, { b.x + 42, b.y, b.w - 90, b.h }, 13.f, ui.pal.text);
            ui.AccText(MakeId("mo-info-t"), b, info);
            if (ui.IconButton(MakeId("mo-info-x"), { b.r() - 36, b.y + 6, 28, 28 }, Glyph::Close, ui.pal.textDim, live, T(L"Cerrar aviso"))) info_ = nullptr;
            ui.g.SetOpacity(o);
            listTop += 50;
        }
        RectF list{ a.x, listTop, a.w, a.b() - listTop };
        if (loading_ && items_.empty()) {
            ui.Spinner(list.x + 12, list.y + 14, 8, ui.pal.accent, 2.f);
            ui.g.Text(T(L"Leyendo los programas de inicio..."), { list.x + 30, list.y + 2, 400, 24 }, 13.f, ui.pal.textDim);
            ui.KeepAnimating();
            return;
        }
        if (view_.empty()) {
            std::wstring title = T(items_.empty() ? L"Ningún programa se inicia con Windows" : L"Ningún programa coincide");
            ui.g.Text(title, { list.x, list.y + 40, list.w, 24 }, 15.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
            ui.AccText(MakeId("mo-empty"), { list.x, list.y + 40, list.w, 24 }, title);
            return;
        }
        const float rh = 66, gap = 8;
        float content = view_.size() * (rh + gap), maxScroll = std::max(0.f, content - list.h);
        if (live && ui.Hover(list)) scrollTarget_ -= ui.wheel * 120.f;
        scrollTarget_ = std::clamp(scrollTarget_, 0.f, maxScroll);
        float scroll = ui.Anim(MakeId("mo-scroll"), scrollTarget_, 16.f);
        ui.g.PushClip({ list.x - 8, list.y, list.w + 16, list.h });
        ui.SetHitClip(list);
        Id focusBefore = ui.Focused();
        float focusRow = -1;
        for (size_t k = 0; k < view_.size(); ++k) {
            float y = list.y + k * (rh + gap) - scroll;
            float e = ui.Anim(MakeId("mo-row-in", (uint64_t)listSeq_ * 65536 + k), 1.f, std::max(4.f, 12.f - k * 0.6f));
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * e);
            size_t before = ui.acc.size();
            DrawRow(ui, view_[k], { list.x + 16 * (1 - e), y, list.w, rh }, live);
            for (size_t n = before; n < ui.acc.size(); ++n) if (ui.acc[n].id == focusBefore) focusRow = (float)k;
            ui.g.SetOpacity(o);
        }
        ui.ClearHitClip();
        ui.g.PopClip();
        if (focusRow >= 0) {
            float top = focusRow * (rh + gap);
            if (top < scrollTarget_) scrollTarget_ = top;
            else if (top + rh > scrollTarget_ + list.h) scrollTarget_ = top + rh - list.h;
            scrollTarget_ = std::clamp(scrollTarget_, 0.f, maxScroll);
        }
        if (maxScroll > 0) {
            float th = std::max(30.f, list.h * list.h / content);
            ui.g.FillRound({ list.r() + 10, list.y + (list.h - th) * (scroll / maxScroll), 4, th }, 2, WithAlpha(ui.pal.textFaint, 0.35f));
        }
    }

    std::wstring Details(const Entry& e) const {
        std::wstring d = Lang::Fmt(T(L"Origen: {0}."), { T(SourceText(e.src)) });
        if (!e.publisher.empty()) d += L" " + Lang::Fmt(T(L"Fabricante {0}."), { e.publisher });
        d += std::wstring(L" ") + T(e.signedOk ? L"Firmado digitalmente." : L"Sin firma digital.");
        d += L" " + Lang::Fmt(T(L"Impacto en el arranque: {0}."), { T(ImpactText(e.impact)) });
        d += L" " + Lang::Fmt(T(L"Comando: {0}"), { e.command });
        if (e.suspicious) d += L" " + Lang::Fmt(T(L"Para revisar: {0}"), { T(e.suspicious) });
        return d;
    }

    void DrawRow(Ui& ui, size_t idx, const RectF& r, bool live) {
        Entry& e = items_[idx];
        Id id = MakeId(e.Key(), 0x1A17);
        bool hov = ui.Hover(r);
        bool busyRow = toggling_ && busyKey_ == e.Key();
        float h = ui.Anim(id, hov ? 1.f : 0.f, 14.f);
        ui.Card(r, 12, h * 0.8f);
        float off = ui.Anim(id + 3, e.enabled ? 0.f : 1.f, 10.f);
        if (e.suspicious) ui.g.FillRound(r, 12, WithAlpha(ui.pal.warn, 0.05f));
        std::wstring name = Display(e);
        ui.AccText(id + 1, { r.x, r.y, r.w * 0.4f, r.h }, name);
        ui.AccHelp(Details(e));

        // Actions: Ubicación, Activar/Desactivar.
        const wchar_t* lTog = T(e.enabled ? L"Desactivar" : L"Activar");
        float wLoc = ui.g.MeasureText(T(L"Ubicación"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
        float wTog = std::max(ui.g.MeasureText(T(L"Desactivar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(T(L"Activar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 50;
        bool labels = r.w - (wLoc + wTog + 8) - 14 >= 500;
        float actW = labels ? wLoc + wTog + 8 : 34 * 2 + 4;
        float ax0 = r.r() - 14 - actW, by = r.y + r.h / 2 - (labels ? 16.f : 17.f);
        bool canTog = !e.readOnly && live && !toggling_;
        std::wstring locName = Lang::Fmt(T(L"Abrir la ubicación de {0}"), { name });
        std::wstring togName = Lang::Fmt(T(e.enabled ? L"Desactivar {0}" : L"Activar {0}"), { name });
        bool cLoc, cTog;
        if (labels) {
            cLoc = ui.Button(id + 10, { ax0, by, wLoc, 32 }, T(L"Ubicación"), BtnStyle::Secondary, e.exists && live, Glyph::OpenFolder);
            ui.acc.back().name = locName;
            cTog = ui.Button(id + 13, { ax0 + wLoc + 8, by, wTog, 32 }, lTog, BtnStyle::Secondary, canTog, Glyph::Power);
            ui.acc.back().name = togName;
        } else {
            cLoc = ui.IconButton(id + 10, { ax0, by, 34, 34 }, Glyph::OpenFolder, ui.pal.textDim, e.exists && live, locName);
            cTog = ui.IconButton(id + 13, { ax0 + 38, by, 34, 34 }, Glyph::Power, e.enabled ? ui.pal.accent : ui.pal.textDim, canTog, togName);
        }
        if (e.readOnly) ui.AccHelp(T(L"Las entradas de una sola vez se ejecutan en el próximo inicio y se borran solas: no se pueden desactivar."));
        if (cLoc) {
            std::wstring args = L"/select,\"" + e.target + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        }
        if (cTog) {
            if (e.enabled) { confirm_ = (int)idx; ui.AnimSet(MakeId("mo-cf-in"), 0.f); ui.SetFocus(MakeId("mo-cf-no"), true); }
            else Toggle(idx, true);   // turning back on restores Windows' default: no confirmation needed
        }

        // Icon, name, publisher and source.
        float cx = r.x + 30, cy = r.y + r.h / 2;
        D2D1_COLOR_F tint = LerpColor(ui.pal.accent, ui.pal.textFaint, off);
        ui.g.FillEllipse(cx, cy, 17, 17, WithAlpha(tint, 0.16f));
        ui.g.Icon(e.src == Startup::Source::Task ? Glyph::Refresh : Glyph::Power, { cx - 17, cy - 17, 34, 34 }, 13.f, tint);
        float tagW = 112, impW = 92;
        float xTag = ax0 - 10 - tagW, xImp = xTag - 10 - impW;
        float tx = r.x + 58, nameW = std::max(60.f, xImp - 10 - tx);
        ui.g.Text(name, { tx, r.y + 13, nameW, 20 }, 14.f, LerpColor(ui.pal.text, ui.pal.textDim, off * 0.6f), DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring line2 = (e.publisher.empty() ? std::wstring(T(L"Fabricante desconocido")) : e.publisher) + L"  \x00B7  " + T(SourceText(e.src));
        ui.g.Text(line2, { tx, r.y + 35, nameW, 18 }, 12.f, ui.pal.textFaint);
        // Impact (Windows' own boot measurements when it has any).
        D2D1_COLOR_F ic = e.impact == Startup::Impact::High ? ui.pal.err : e.impact == Startup::Impact::Medium ? ui.pal.warn : ui.pal.textDim;
        ui.g.Text(T(ImpactText(e.impact)), { xImp, r.y + 13, impW, 20 }, 12.5f, ic, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(T(L"Impacto"), { xImp, r.y + 35, impW, 18 }, 11.f, ui.pal.textFaint);
        if (hov && e.delayMs && ui.Hover({ xImp, r.y, impW, r.h }))
            ui.Tooltip(id + 6, { xImp, r.y + 10, impW, 46 }, Lang::Fmt(T(L"Windows midió un retraso de hasta {0} ms en el arranque por este programa."), { std::to_wstring(e.delayMs) }), false, true);

        std::wstring tag; D2D1_COLOR_F tc = ui.pal.textFaint;
        if (busyRow) { tag = T(L"Aplicando"); tc = ui.pal.accent2; }
        else if (e.suspicious) { tag = T(L"Para revisar"); tc = ui.pal.warn; }
        else if (e.enabled) { tag = T(L"Activado"); tc = ui.pal.ok; }
        else { tag = T(L"Desactivado"); tc = ui.pal.textFaint; }
        float pw = std::min(tagW, ui.g.MeasureText(tag, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22);
        RectF pr{ xTag + tagW - pw, r.y + r.h / 2 - 11, pw, 22 };
        ui.Pill(pr, tag, tc);
        if (hov && ui.Hover(pr) && e.suspicious) ui.Tooltip(id + 7, pr, T(e.suspicious), false, true);
        if (hov && ui.Hover({ tx, r.y, nameW, r.h })) ui.Tooltip(id + 8, { tx, r.y + 10, nameW, 46 }, e.command, true, true);
    }

    void DrawConfirm(Ui& ui, const RectF& area) {
        if (confirm_ >= (int)items_.size() || items_[confirm_].readOnly || !items_[confirm_].enabled) { confirm_ = -1; return; }
        const Entry& e = items_[confirm_];
        float t = ui.Anim(MakeId("mo-cf-in"), 1.f, 12.f);
        ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        float cw = std::min(500.f, area.w - 48), chh = e.microsoftOrDriver ? 262.f : 220.f;
        RectF c{ area.x + (area.w - cw) / 2, area.y + (area.h - chh) / 2 + 12 * (1 - t), cw, chh };
        ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 24.f);
        D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
        ui.g.FillRound(c, 16, solid);
        ui.g.FillRound(c, 16, ui.pal.surfaceHi);
        ui.g.StrokeRound(c, 16, ui.pal.stroke);
        ui.g.FillEllipse(c.x + 44, c.y + 46, 20, 20, WithAlpha(ui.pal.warn, 0.14f));
        ui.g.Icon(Glyph::Power, { c.x + 24, c.y + 26, 40, 40 }, 17.f, ui.pal.warn);
        std::wstring title = Lang::Fmt(T(L"¿Desactivar {0} al iniciar Windows?"), { Display(e) });
        std::wstring sub = (e.publisher.empty() ? std::wstring(T(L"Fabricante desconocido")) : e.publisher) + L"  \x00B7  " + T(SourceText(e.src));
        ui.g.Text(title, { c.x + 78, c.y + 22, c.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(sub, { c.x + 78, c.y + 48, c.w - 100, 18 }, 12.5f, ui.pal.textFaint);
        std::wstring body = T(L"El programa dejará de abrirse al iniciar sesión. No se borra nada: puedes volver a activarlo aquí o en el Administrador de tareas.");
        if (e.microsoftOrDriver) body += std::wstring(L"\n\n") + T(L"Atención: es de Microsoft o de un fabricante de controladores o seguridad. Desactivarlo puede afectar al sonido, el panel táctil, la protección u otras funciones.");
        ui.g.Text(body, { c.x + 24, c.y + 84, c.w - 48, chh - 84 - 70 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("mo-cf-t"), c, title);
        ui.AccHelp(sub + L". " + body);
        float bw = std::max(ui.g.MeasureText(T(L"Cancelar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(T(L"Desactivar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
        RectF yes{ c.r() - 24 - bw, c.b() - 60, bw, 38 }, no{ yes.x - 10 - bw, yes.y, bw, 38 };
        if (ui.Button(MakeId("mo-cf-no"), no, T(L"Cancelar"), BtnStyle::Secondary, true, 0)) confirm_ = -1;
        else if (ui.Button(MakeId("mo-cf-yes"), yes, T(L"Desactivar"), BtnStyle::Danger, true, Glyph::Power)) { size_t i = (size_t)confirm_; confirm_ = -1; Toggle(i, false); }
        ui.g.SetOpacity(o);
    }

    void Toggle(size_t i, bool enable) {
        if (i >= items_.size() || toggling_ || items_[i].readOnly) return;
        Entry e = items_[i];
        if (e.needsAdmin && !Host::IsAdmin()) {
            Info(Lazy(L"Este cambio necesita permisos de administrador. Reinicia Leaf Core como administrador desde Limpieza o Reparar."), true);
            return;
        }
        toggling_ = true; busyKey_ = e.Key(); info_ = nullptr;
        std::thread([this, e, enable] {
            DWORD err = Startup::SetEnabled(e, enable);
            Host::Post([this, e, enable, err] {
                toggling_ = false; busyKey_.clear();
                std::wstring n = Display(e);
                if (err) { Info([n, err] { return Lang::Fmt(T(L"No se pudo cambiar {0} (error {1}). No se ha modificado nada."), { n, std::to_wstring(err) }); }, true); return; }
                for (auto& x : items_) if (x.Key() == e.Key()) x.enabled = enable;
                Refilter();
                if (enable) Info([n] { return Lang::Fmt(T(L"{0} se abrirá al iniciar Windows."), { n }); }, false);
                else Info([n] { return Lang::Fmt(T(L"{0} ya no se abrirá al iniciar Windows."), { n }); }, false);
            });
        }).detach();
    }
};

}

std::unique_ptr<Page> MakeMonitorPage() { return std::make_unique<MonitorPage>(); }
