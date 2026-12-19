#include "../core/Host.h"
#include "../core/Settings.h"
#include "../ui/Ui.h"
#include "UpdaterEngine.h"

namespace {

enum class RS { Available, Queued, Updating, Done, Failed, Cancelled };

struct Row {
    Updater::Package p;
    bool selected = false;
    RS st = RS::Available;
    LazyText msg;             // built when shown (WinGet's own lines are kept as they came)
};

enum class ScanState { None, Scanning, Ready, Missing, Error };

class UpdaterPage : public Page {
public:
    UpdaterPage() { excluded_ = Settings::LoadExclusions(); }

    bool Busy() const override { return updating_ || scan_ == ScanState::Scanning; }
    const wchar_t* BusyText() const override { return updating_ ? L"Actualización de aplicaciones con WinGet" : L"Búsqueda de actualizaciones"; }

    void OnShow() override { if (scan_ == ScanState::None) StartScan(false); }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 24 };
        ui.g.Text(T(L"Actualizaciones"), { a.x, a.y, a.w - 80, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(Subtitle(), { a.x, a.y + 36, a.w - 80, 20 }, 13.f, ui.pal.textFaint);
        ui.AccText(MakeId("up-title"), { a.x, a.y, a.w - 80, 36 }, T(L"Actualizaciones"));
        ui.AccText(MakeId("up-sub"), { a.x, a.y + 36, a.w - 80, 20 }, Subtitle());
        bool idle = !Busy();
        if (ui.IconButton(MakeId("up-refresh"), { a.r() - 40, a.y + 6, 40, 40 }, Glyph::Refresh, ui.pal.textDim, idle, T(L"Buscar de nuevo")))
            StartScan(false);

        // Toolbar: buttons sized to their labels; the action group wraps to a second row when narrow.
        float ty = a.y + 70, bh = 36;
        bool haveRows = scan_ == ScanState::Ready && !rows_.empty();
        auto bw = [&](const std::wstring& label, bool icon) { return ui.g.MeasureText(label, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + (icon ? 52.f : 32.f); };
        const std::wstring lAll = T(L"Seleccionar todas"), lNone = T(L"Deseleccionar todas"), lAllUp = T(L"Actualizar todo"),
            lSel = Lang::Fmt(T(L"Actualizar seleccionadas ({0})"), { std::to_wstring(CountSelected()) }), lStop = T(stop_ ? L"Deteniendo..." : L"Detener tras la actual"),
            lCancel = T(cancel_ ? L"Cancelando..." : L"Cancelar");
        float wAll = bw(lAll, false), wNone = bw(lNone, false);
        float leftW = wAll + 8 + wNone;
        float rightW = updating_ ? bw(lStop, true) + 8 + bw(lCancel, true)
                     : scan_ == ScanState::Scanning ? bw(lCancel, true) : bw(lSel, false) + 8 + bw(lAllUp, true);
        bool wrap = leftW + 16 + rightW > a.w;
        float ry = wrap ? ty + bh + 8 : ty;
        if (ui.Button(MakeId("up-all"), { a.x, ty, wAll, bh }, lAll, BtnStyle::Secondary, haveRows && idle, 0)) SelectAll(true);
        if (ui.Button(MakeId("up-none"), { a.x + wAll + 8, ty, wNone, bh }, lNone, BtnStyle::Secondary, haveRows && idle, 0)) SelectAll(false);
        float rx = a.r();
        auto right = [&](const char* key, const std::wstring& label, BtnStyle st, bool en, wchar_t ic) {
            float w = bw(label, ic != 0);
            rx -= w;
            bool c = ui.Button(MakeId(key), { rx, ry, w, bh }, label, st, en, ic);
            rx -= 8;
            return c;
        };
        if (updating_) {
            // Cancel kills WinGet and any installer it started; "stop" lets the current one finish.
            if (right("up-cancel", lCancel, BtnStyle::Danger, !cancel_, Glyph::Cancel)) { cancel_ = true; stop_ = true; }
            ui.AccHelp(T(L"Detiene WinGet y el instalador en curso inmediatamente y no procesa el resto de la cola."));
            if (right("up-stop", lStop, BtnStyle::Secondary, !stop_, 0)) stop_ = true;
        } else if (scan_ == ScanState::Scanning) {
            if (right("up-cancel-scan", lCancel, BtnStyle::Danger, !cancel_, Glyph::Cancel)) cancel_ = true;
        } else {
            if (right("up-go-all", lAllUp, BtnStyle::Primary, idle && scan_ != ScanState::Missing, Glyph::Download)) StartScan(true);
            ui.AccHelp(T(L"Vuelve a buscar y actualiza una a una todas las aplicaciones no excluidas."));
            if (right("up-go-sel", lSel, BtnStyle::Secondary, idle && CountSelected() > 0, 0)) UpdateSelected();
        }

        float listTop = (wrap ? ry : ty) + bh + 14;
        std::wstring info = Show(info_);
        if (!info.empty()) {
            float t = ui.Anim(MakeId("up-info", infoSeq_), 1.f, 8.f);
            RectF b{ a.x, listTop, a.w, 40 };
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
            D2D1_COLOR_F c = infoWarn_ ? ui.pal.warn : ui.pal.ok;
            ui.g.FillRound(b, 10, WithAlpha(c, 0.10f));
            ui.g.StrokeRound(b, 10, WithAlpha(c, 0.30f));
            ui.g.Icon(infoWarn_ ? Glyph::Warning : Glyph::Check, { b.x + 10, b.y, 26, b.h }, 14.f, c);
            ui.g.Text(info, { b.x + 42, b.y, b.w - 90, b.h }, 13.f, ui.pal.text);
            ui.AccText(MakeId("up-info-t"), b, info);
            if (ui.IconButton(MakeId("up-info-x"), { b.r() - 36, b.y + 6, 28, 28 }, Glyph::Close, ui.pal.textDim, true, T(L"Cerrar aviso"))) info_ = nullptr;
            ui.g.SetOpacity(o);
            listTop += 50;
        }
        RectF list{ a.x, listTop, a.w, a.b() - listTop };

        switch (scan_) {
        case ScanState::Scanning: DrawScanning(ui, list); break;
        case ScanState::Missing:
            EmptyState(ui, list, Glyph::Package, T(L"WinGet no está disponible en este equipo"),
                       T(L"Instala \"Instalador de aplicaciones\" desde Microsoft Store para usar el Updater. Limpieza y Reparar siguen funcionando con normalidad."));
            break;
        case ScanState::Error:
            EmptyState(ui, list, Glyph::Warning, T(L"WinGet no pudo consultar las actualizaciones"), Show(scanError_));
            break;
        case ScanState::Ready:
            if (rows_.empty()) EmptyState(ui, list, Glyph::Check, T(L"Todo está al día"), T(L"WinGet no ha encontrado actualizaciones disponibles."));
            else DrawList(ui, list);
            break;
        default: break;
        }
    }

private:
    std::vector<Row> rows_;
    Settings::IdSet excluded_;
    ScanState scan_ = ScanState::None;
    bool updating_ = false;
    std::atomic<bool> stop_{ false }, cancel_{ false };
    LazyText scanError_, info_;
    bool infoWarn_ = false;
    int infoSeq_ = 0;
    float scrollTarget_ = 0;
    int listSeq_ = 0;

    bool IsExcluded(const std::wstring& id) const { return excluded_.count(id) != 0; }
    bool Selectable(const Row& r) const { return r.p.valid && !IsExcluded(r.p.id) && r.st != RS::Queued && r.st != RS::Updating; }
    int CountSelected() const { int n = 0; for (auto& r : rows_) if (r.selected && Selectable(r)) ++n; return n; }

    void Info(LazyText s, bool warn) { info_ = std::move(s); infoWarn_ = warn; ++infoSeq_; Host::Announce(Show(info_)); }

    std::wstring Subtitle() const {
        if (scan_ == ScanState::Scanning) return T(L"Buscando actualizaciones...");
        if (scan_ != ScanState::Ready) return T(L"Gestiona las actualizaciones de tus aplicaciones con WinGet.");
        int ex = 0; for (auto& r : rows_) if (IsExcluded(r.p.id)) ++ex;
        std::wstring s = std::to_wstring(rows_.size()) + T(rows_.size() == 1 ? L" actualización disponible" : L" actualizaciones disponibles");
        if (ex) s += L"  \x00B7  " + std::to_wstring(ex) + T(ex == 1 ? L" excluida" : L" excluidas");
        if (updating_) s += std::wstring(L"  \x00B7  ") + T(L"Actualizando aplicación...");
        return s;
    }

    void SelectAll(bool v) { for (auto& r : rows_) r.selected = v && Selectable(r); }

    void EmptyState(Ui& ui, const RectF& list, wchar_t glyph, const std::wstring& title, const std::wstring& body) {
        float t = ui.Anim(MakeId("up-empty", (int)scan_), 1.f, 7.f);
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        float cw = std::min(520.f, list.w);
        RectF c{ list.x + list.w / 2 - cw / 2, list.y + 30 + 10 * (1 - t), cw, 180 };
        ui.Card(c, 16, 0);
        ui.g.RadialGlow(c.x + c.w / 2, c.y + 50, 70, 50, WithAlpha(ui.pal.accent, 0.25f));
        ui.g.Icon(glyph, { c.x, c.y + 26, c.w, 44 }, 30.f, ui.pal.accent);
        ui.g.Text(title, { c.x + 20, c.y + 82, c.w - 40, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        ui.g.Text(body, { c.x + 30, c.y + 110, c.w - 60, 56 }, 12.5f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, false, true);
        ui.AccText(MakeId("up-empty-t"), c, title);
        ui.AccHelp(body);
        ui.g.SetOpacity(o);
    }

    void DrawScanning(Ui& ui, const RectF& list) {
        ui.Spinner(list.x + 12, list.y + 14, 8, ui.pal.accent, 2.f);
        ui.g.Text(T(L"Buscando actualizaciones..."), { list.x + 30, list.y + 2, 400, 24 }, 13.f, ui.pal.textDim);
        // Skeleton rows with a soft shimmer.
        float y = list.y + 38;
        for (int i = 0; i < 6 && y + 60 < list.b(); ++i, y += 68) {
            RectF r{ list.x, y, list.w, 60 };
            float ph = (float)fmod(ui.time * 0.8 - i * 0.08, 1.4);
            ui.g.FillRound(r, 12, ui.pal.surface);
            ui.g.FillEllipse(r.x + 66, r.y + 30, 16, 16, WithAlpha(ui.pal.textFaint, 0.12f));
            ui.g.FillRound({ r.x + 94, r.y + 16, 180, 11 }, 5, WithAlpha(ui.pal.textFaint, 0.14f));
            ui.g.FillRound({ r.x + 94, r.y + 34, 120, 9 }, 4, WithAlpha(ui.pal.textFaint, 0.10f));
            ui.g.FillRound({ r.r() - 200, r.y + 24, 120, 11 }, 5, WithAlpha(ui.pal.textFaint, 0.10f));
            ui.g.PushClip(r);
            float sx = r.x - 200 + (r.w + 400) * (ph / 1.4f);
            ui.g.RadialGlow(sx, r.y + 30, 160, 60, WithAlpha(ui.pal.accent2, 0.10f));
            ui.g.PopClip();
        }
        ui.KeepAnimating();
    }

    void DrawList(Ui& ui, const RectF& list) {
        const float rh = 66, gap = 8;
        float content = rows_.size() * (rh + gap);
        float maxScroll = std::max(0.f, content - list.h);
        if (ui.Hover(list)) scrollTarget_ -= ui.wheel * 120.f;
        scrollTarget_ = std::clamp(scrollTarget_, 0.f, maxScroll);
        float scroll = ui.Anim(MakeId("up-scroll"), scrollTarget_, 16.f);

        ui.g.PushClip({ list.x - 8, list.y, list.w + 16, list.h });
        ui.SetHitClip(list);
        Id focusBefore = ui.Focused();
        float focusRow = -1;
        for (size_t i = 0; i < rows_.size(); ++i) {
            float y = list.y + i * (rh + gap) - scroll;
            // Rows outside the viewport still register their widgets so Tab and Narrator reach them.
            float e = ui.Anim(MakeId("up-row-in", (uint64_t)listSeq_ * 4096 + i), 1.f, std::max(4.f, 12.f - i * 0.6f));
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * e);
            size_t before = ui.acc.size();
            DrawRow(ui, rows_[i], { list.x + 16 * (1 - e), y, list.w, rh }, i);
            for (size_t k = before; k < ui.acc.size(); ++k) if (ui.acc[k].id == focusBefore) focusRow = (float)i;
            ui.g.SetOpacity(o);
        }
        ui.ClearHitClip();
        ui.g.PopClip();
        // Keyboard focus moved to a row outside the viewport: scroll it into view.
        if (focusRow >= 0) {
            float top = focusRow * (rh + gap);
            if (top < scrollTarget_) scrollTarget_ = top;
            else if (top + rh > scrollTarget_ + list.h) scrollTarget_ = top + rh - list.h;
            scrollTarget_ = std::clamp(scrollTarget_, 0.f, maxScroll);
        }

        // Scrollbar.
        if (maxScroll > 0) {
            float th = std::max(30.f, list.h * list.h / content);
            float ty = list.y + (list.h - th) * (scroll / maxScroll);
            ui.g.FillRound({ list.r() + 10, ty, 4, th }, 2, WithAlpha(ui.pal.textFaint, 0.35f));
        }
    }

    void DrawRow(Ui& ui, Row& row, const RectF& r, size_t idx) {
        Id id = MakeId(row.p.id, 0x5157 + idx * 7919);   // index too: the same id can appear in several rows
        bool ex = IsExcluded(row.p.id);
        bool hov = ui.Hover(r);
        float h = ui.Anim(id, hov ? 1.f : 0.f, 14.f);
        float exA = ui.Anim(id + 1, ex ? 1.f : 0.f, 10.f);
        ui.Card(r, 12, h * 0.8f);
        if (exA > 0.01f) ui.g.FillRound(r, 12, WithAlpha(ui.pal.warn, 0.06f * exA));

        bool sel = row.selected && Selectable(row);
        RectF box{ r.x + 16, r.y + r.h / 2 - 10, 20, 20 };
        if (ui.Checkbox(id + 2, box, sel, Selectable(row) && !updating_, nullptr, Lang::Fmt(T(L"Seleccionar {0}"), { row.p.name }))) row.selected = sel;
        ui.AccHelp(RowDescription(row, ex));

        // Monogram avatar tinted from the id hash.
        D2D1_COLOR_F tints[4] = { ui.pal.accent, ui.pal.accent2, ui.pal.accent3, ui.pal.ok };
        D2D1_COLOR_F tint = tints[id % 4];
        float ax = r.x + 66, ay = r.y + r.h / 2;
        ui.g.FillEllipse(ax, ay, 17, 17, WithAlpha(tint, 0.18f));
        std::wstring mono(1, row.p.name.empty() ? L'?' : (wchar_t)towupper(row.p.name[0]));
        ui.g.Text(mono, { ax - 17, ay - 17, 34, 34 }, 14.f, tint, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);

        float right = r.r() - 14;
        RectF lockR{ right - 34, r.y + r.h / 2 - 17, 34, 34 };
        // Narrow rows: versions stacked on two lines and the source moved next to the id.
        const bool narrow = r.w < 900;
        float statusW = 150, verW = narrow ? 130.f : 230.f, srcW = narrow ? 0.f : 64.f;
        float xStatus = lockR.x - 10 - statusW, xSrc = xStatus - 10 - srcW, xVer = (narrow ? xStatus : xSrc) - 10 - verW;
        float tx = r.x + 96, nameW = std::max(60.f, xVer - tx - 10);
        ui.g.Text(row.p.name, { tx, r.y + 13, nameW, 20 }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring msg = Show(row.msg);
        if (row.st == RS::Updating || row.st == RS::Failed || row.st == RS::Cancelled || (row.st == RS::Done && !msg.empty())) {
            ui.g.Text(msg, { tx, r.y + 35, nameW, 18 }, 12.f, row.st == RS::Failed ? ui.pal.err : row.st == RS::Cancelled ? ui.pal.warn : ui.pal.textDim);
        } else {
            ui.g.SetMono(true);
            ui.g.Text(narrow && !row.p.source.empty() ? row.p.id + L" \x00B7 " + row.p.source : row.p.id, { tx, r.y + 35, nameW, 18 }, 11.5f, ui.pal.textFaint);
            ui.g.SetMono(false);
        }

        // Versions.
        if (narrow) {
            ui.g.SetMono(true);
            ui.g.Text(row.p.installed, { xVer, r.y + 13, verW, 20 }, 12.f, ui.pal.textDim);
            ui.g.SetMono(false);
            ui.g.Icon(0xE72A /* forward arrow */, { xVer, r.y + 34, 14, 18 }, 10.f, ui.pal.textFaint);
            ui.g.SetMono(true);
            ui.g.Text(row.p.available, { xVer + 18, r.y + 34, verW - 18, 18 }, 12.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.SetMono(false);
        } else {
            ui.g.SetMono(true);
            float iw = std::min(ui.g.MeasureText(row.p.installed, 12.f), verW * 0.45f);
            ui.g.Text(row.p.installed, { xVer, r.y, iw + 2, r.h }, 12.f, ui.pal.textDim);
            ui.g.SetMono(false);
            ui.g.Icon(0xE72A /* forward arrow */, { xVer + iw + 4, r.y, 20, r.h }, 10.f, ui.pal.textFaint);
            ui.g.SetMono(true);
            ui.g.Text(row.p.available, { xVer + iw + 28, r.y, verW - iw - 28, r.h }, 12.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            ui.g.SetMono(false);
            if (!row.p.source.empty()) ui.Pill({ xSrc, r.y + r.h / 2 - 11, srcW, 22 }, row.p.source, ui.pal.textDim);
        }

        // Status.
        std::wstring pill; D2D1_COLOR_F pc = ui.pal.accent2;
        if (!row.p.valid) { pill = T(L"Sin información suficiente"); pc = ui.pal.textFaint; }
        else switch (row.st) {
            case RS::Queued: pill = T(L"En cola"); pc = ui.pal.textDim; break;
            case RS::Updating: pill = T(L"Actualizando"); pc = ui.pal.accent2; break;
            case RS::Done: pill = T(L"Actualizada"); pc = ui.pal.ok; break;
            case RS::Failed: pill = T(L"Fallida"); pc = ui.pal.err; break;
            case RS::Cancelled: pill = T(L"Cancelada"); pc = ui.pal.warn; break;
            default: pill = T(ex ? L"Excluida" : L"Disponible"); pc = ex ? ui.pal.warn : ui.pal.accent; break;
        }
        float pw = std::min(statusW, ui.g.MeasureText(pill, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22);
        ui.Pill({ xStatus + statusW - pw, r.y + r.h / 2 - 11, pw, 22 }, pill, pc);
        if (!row.p.valid && hov)
            ui.Tooltip(id + 7, { xStatus + statusW - pw, r.y + r.h / 2 - 11, pw, 22 },
                       T(L"El identificador de WinGet de este paquete no se pudo leer completo.\nPor seguridad no se actualizará automáticamente."), false, true);

        // Exclusion lock.
        bool lockable = row.p.valid && row.st != RS::Queued && row.st != RS::Updating;
        float lk = ui.Anim(id + 3, ex ? 1.f : 0.f, 12.f);
        if (lk > 0.01f) ui.g.FillEllipse(lockR.x + 17, lockR.y + 17, 17 * (0.7f + 0.3f * lk), 17 * (0.7f + 0.3f * lk), WithAlpha(ui.pal.warn, 0.16f * lk));
        if (ui.IconButton(id + 4, lockR, ex ? Glyph::Lock : Glyph::Unlock, ex ? ui.pal.warn : ui.pal.textFaint, lockable,
                          T(ex ? L"Excluida de las actualizaciones. Pulsa para permitirla." : L"Excluir de futuras actualizaciones")))
            ToggleExclusion(row);
        ui.acc.back().name = Lang::Fmt(T(ex ? L"Permitir actualizaciones de {0}" : L"Excluir de las actualizaciones: {0}"), { row.p.name });

        if (row.st == RS::Updating) ui.Indeterminate({ r.x + 14, r.b() - 6, r.w - 28, 3 }, ui.pal.accent);
    }

    std::wstring RowDescription(const Row& row, bool ex) const {
        std::wstring d = Lang::Fmt(T(L"Identificador {0}. Versión instalada {1}, disponible {2}."), { row.p.id, row.p.installed, row.p.available });
        if (!row.p.source.empty()) d += L" " + Lang::Fmt(T(L"Origen {0}."), { row.p.source });
        if (!row.p.valid) d += std::wstring(L" ") + T(L"Sin información suficiente: no se actualizará automáticamente.");
        else if (ex) d += std::wstring(L" ") + T(L"Excluida de las actualizaciones.");
        switch (row.st) {
        case RS::Queued: d += std::wstring(L" ") + T(L"En cola."); break;
        case RS::Updating: d += std::wstring(L" ") + T(L"Actualizando."); break;
        case RS::Done: d += std::wstring(L" ") + T(L"Actualizada."); break;
        case RS::Failed: d += L" " + Lang::Fmt(T(L"Fallida: {0}"), { Show(row.msg) }); break;
        case RS::Cancelled: d += L" " + Lang::Fmt(T(L"Cancelada: {0}"), { Show(row.msg) }); break;
        default: break;
        }
        return d;
    }

    void ToggleExclusion(Row& row) {
        Settings::IdSet next = excluded_;
        bool nowEx = !IsExcluded(row.p.id);
        if (nowEx) next.insert(row.p.id); else next.erase(row.p.id);
        if (!Settings::SaveExclusions(next)) { Info(Lazy(L"No se pudo guardar la lista de exclusiones en %LOCALAPPDATA%\\LeafCore. No se ha cambiado nada."), true); return; }
        excluded_ = std::move(next);
        if (nowEx) row.selected = false;
    }

    void StartScan(bool thenUpdateAll) {
        if (Busy()) return;
        ScanState before = scan_;
        scan_ = ScanState::Scanning;
        info_ = nullptr;
        cancel_ = false;
        std::thread([this, thenUpdateAll, before] {
            Updater::ScanResult r = Updater::Scan(&cancel_);
            Settings::IdSet ex = Settings::LoadExclusions();   // re-read the persistent list
            Host::Post([this, r, ex, thenUpdateAll, before] {
                excluded_ = ex;
                cancel_ = false;
                if (r.cancelled || r.timedOut) {
                    // Keep the previous list if there was one; nothing is updated from a partial scan.
                    scan_ = before == ScanState::Ready ? ScanState::Ready : ScanState::Error;
                    LazyText m = Lazy(r.cancelled ? L"Búsqueda cancelada." : L"WinGet no respondió en 5 minutos y se ha detenido. Prueba a buscar de nuevo.");
                    scanError_ = m;
                    Info(m, true);
                    return;
                }
                if (r.wingetMissing) {
                    scan_ = ScanState::Missing;
                } else if (!r.startError && (!r.packages.empty() || r.exitCode == 0 || r.exitCode == 0x8A15002B)) {
                    rows_.clear();
                    for (auto& p : r.packages) {
                        Row row; row.p = p;
                        row.selected = false;
                        rows_.push_back(row);
                    }
                    scan_ = ScanState::Ready;
                    ++listSeq_;
                    scrollTarget_ = 0;
                    if (!thenUpdateAll) Host::Announce(Subtitle());
                } else {
                    scan_ = ScanState::Error;
                    scanError_ = [e = r.startError, code = r.exitCode, last = r.lastLine] {
                        return e ? Lang::Fmt(T(L"No se pudo ejecutar winget.exe (error {0})."), { std::to_wstring(e) })
                                 : Updater::DescribeExit(code) + (last.empty() ? L"" : L"\n" + last);
                    };
                }
                if (thenUpdateAll && scan_ == ScanState::Ready) {
                    std::vector<size_t> idx;
                    for (size_t i = 0; i < rows_.size(); ++i)
                        if (rows_[i].p.valid && !IsExcluded(rows_[i].p.id)) idx.push_back(i);
                    if (rows_.empty()) Info(Lazy(L"No hay actualizaciones disponibles."), false);
                    else if (idx.empty()) Info(Lazy(L"No hay actualizaciones permitidas: todas las aplicaciones con actualización están excluidas o sin información suficiente."), true);
                    else StartQueue(idx);
                }
            });
        }).detach();
    }

    void UpdateSelected() {
        std::vector<size_t> idx;
        for (size_t i = 0; i < rows_.size(); ++i) if (rows_[i].selected && Selectable(rows_[i])) idx.push_back(i);
        if (!idx.empty()) StartQueue(idx);
    }

    void StartQueue(const std::vector<size_t>& idx) {
        updating_ = true; stop_ = false; cancel_ = false; info_ = nullptr;
        // Rows are addressed by index (rows_ cannot change while updating): two rows with the
        // same id keep separate states.
        std::vector<std::pair<size_t, Updater::Package>> jobs;
        for (size_t i : idx) {
            // Final guard: never queue an excluded or unidentifiable package.
            if (!rows_[i].p.valid || IsExcluded(rows_[i].p.id)) continue;
            rows_[i].st = RS::Queued; rows_[i].msg = nullptr; rows_[i].selected = false;
            jobs.emplace_back(i, rows_[i].p);
        }
        std::thread([this, jobs] {
            int ok = 0, fail = 0, skipped = 0, cancelled = 0;
            for (size_t k = 0; k < jobs.size(); ++k) {
                const auto& [i, p] = jobs[k];
                if (stop_) { skipped = (int)(jobs.size() - k); break; }
                Host::Post([this, i = i] { rows_[i].st = RS::Updating; rows_[i].msg = Lazy(L"Actualizando aplicación..."); });
                uint64_t last = 0;
                auto res = Updater::Upgrade(p, [&, i = i](const std::wstring& line) {
                    uint64_t now = GetTickCount64();
                    if (now - last < 150) return;
                    last = now;
                    Host::Post([this, i, line] { if (rows_[i].st == RS::Updating) rows_[i].msg = [line] { return line; }; });
                }, &cancel_);
                RS st;
                LazyText msg;
                if (res.cancelled) { st = RS::Cancelled; msg = Lazy(L"Cancelada: WinGet y el instalador se han detenido"); ++cancelled; }
                else if (res.timedOut) { st = RS::Failed; msg = Lazy(L"Sin respuesta en 30 minutos: WinGet se ha detenido"); ++fail; }
                else if (res.started && res.exitCode == 0) { st = RS::Done; msg = Lazy(L"Actualizada correctamente"); ++ok; }
                else {
                    st = RS::Failed; ++fail;
                    msg = [started = res.started, e = res.startError, code = res.exitCode, last = res.lastLine] {
                        std::wstring m = !started ? Lang::Fmt(T(L"No se pudo ejecutar winget (error {0})"), { std::to_wstring(e) }) : Updater::DescribeExit(code);
                        if (!last.empty()) m += L"  \x00B7  " + last;
                        return m;
                    };
                }
                Host::Post([this, i = i, st, msg] { rows_[i].st = st; rows_[i].msg = msg; });
            }
            Host::Post([this, ok, fail, skipped, cancelled] {
                updating_ = false;
                for (auto& r : rows_) if (r.st == RS::Queued) r.st = RS::Available;
                bool wasCancel = cancel_.load();
                LazyText s = [=] {
                    std::wstring t = std::to_wstring(ok) + T(ok == 1 ? L" aplicación actualizada" : L" aplicaciones actualizadas");
                    if (fail) t += L"  \x00B7  " + std::to_wstring(fail) + T(fail == 1 ? L" fallida" : L" fallidas");
                    if (cancelled) t += L"  \x00B7  " + std::to_wstring(cancelled) + T(cancelled == 1 ? L" cancelada" : L" canceladas");
                    if (skipped) t += L"  \x00B7  " + std::to_wstring(skipped) + T(wasCancel ? L" sin procesar (cancelado)" : L" sin procesar (detenido)");
                    return t;
                };
                cancel_ = false;
                Info(s, fail > 0 || skipped > 0 || cancelled > 0);
            });
        }).detach();
    }
};

}

std::unique_ptr<Page> MakeUpdaterPage() { return std::make_unique<UpdaterPage>(); }
