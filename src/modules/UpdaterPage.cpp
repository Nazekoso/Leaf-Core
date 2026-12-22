#include "../core/Host.h"
#include "../core/Settings.h"
#include "AdviceUi.h"
#include "UpdaterEngine.h"

namespace {

enum class RS { Available, Queued, Updating, Done, Failed, Cancelled, Uninstalling };

// One line of the list: an app with an update, or (in "Todas las apps") any installed app.
struct Row {
    Updater::Package p;       // for apps without an update: name and installed version only
    bool hasUpdate = false;
    int app = -1;             // index in apps_ (the Registry entry), -1 if not found
    bool selected = false;
    RS st = RS::Available;
    Advice::State adv = Advice::State::UpFailed;   // what to do about it, when it failed
    LazyText msg;             // built when shown (the tool's own lines are kept as they came)
};

enum class ScanState { None, Scanning, Ready, Missing, Error };

constexpr wchar_t kAllApps = 0xE71D;

class UpdaterPage : public Page {
public:
    UpdaterPage() { excluded_ = Settings::LoadExclusions(); }

    bool Busy() const override { return updating_ || uninstalling_ || scan_ == ScanState::Scanning; }
    const wchar_t* BusyText() const override {
        return uninstalling_ ? L"Desinstalación de una aplicación" : updating_ ? L"Actualización de aplicaciones" : L"Búsqueda de actualizaciones";
    }
    bool OnEscape() override { if (box_.Escape()) return true; if (confirm_ < 0) return false; confirm_ = -1; return true; }

    void OnShow() override { if (scan_ == ScanState::None) StartScan(false); }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        const bool live = confirm_ < 0 && !box_.Open();   // the confirmation card takes all input while open
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 24 };
        ui.g.Text(T(L"Actualizaciones"), { a.x, a.y, a.w - 80, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(Subtitle(), { a.x, a.y + 36, a.w - 80, 20 }, 13.f, ui.pal.textFaint);
        ui.AccText(MakeId("up-title"), { a.x, a.y, a.w - 80, 36 }, T(L"Actualizaciones"));
        ui.AccText(MakeId("up-sub"), { a.x, a.y + 36, a.w - 80, 20 }, Subtitle());
        bool idle = !Busy() && live;
        if (ui.IconButton(MakeId("up-refresh"), { a.r() - 40, a.y + 6, 40, 40 }, Glyph::Refresh, ui.pal.textDim, idle, T(L"Buscar de nuevo")))
            StartScan(false);

        // Toolbar: view selector and selection on the left, update actions on the right; the
        // right group wraps to a second row when the window is narrow.
        float ty = a.y + 70, bh = 36;
        bool haveRows = !rows_.empty() && (all_ || scan_ == ScanState::Ready);
        auto bw = [&](const std::wstring& label, bool icon) { return ui.g.MeasureText(label, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + (icon ? 52.f : 32.f); };
        const std::wstring lAll = T(L"Seleccionar todas"), lNone = T(L"Deseleccionar todas"), lAllUp = T(L"Actualizar todo"),
            lSel = Lang::Fmt(T(L"Actualizar seleccionadas ({0})"), { std::to_wstring(CountSelected()) }), lStop = T(stop_ ? L"Deteniendo..." : L"Detener tras la actual"),
            lCancel = T(cancel_ ? L"Cancelando..." : L"Cancelar");
        DrawViewSelector(ui, a.x, ty, bh, idle);
        float wAll = bw(lAll, false), wNone = bw(lNone, false);
        // Selection buttons sit under the view selector, with the update actions level with them
        // on the right (on a row of their own when the window is too narrow).
        float rightW = updating_ ? bw(lStop, true) + 8 + bw(lCancel, true)
                     : scan_ == ScanState::Scanning ? bw(lCancel, true) : bw(lSel, false) + 8 + bw(lAllUp, true);
        const float sy = ty + bh + 8;
        float ry = wAll + 8 + wNone + 16 + rightW <= a.w ? sy : sy + bh + 8;
        if (ui.Button(MakeId("up-all"), { a.x, sy, wAll, bh }, lAll, BtnStyle::Secondary, haveRows && idle, 0)) SelectAll(true);
        if (ui.Button(MakeId("up-none"), { a.x + wAll + 8, sy, wNone, bh }, lNone, BtnStyle::Secondary, haveRows && idle, 0)) SelectAll(false);
        float rx = a.r();
        auto right = [&](const char* key, const std::wstring& label, BtnStyle st, bool en, wchar_t ic) {
            float w = bw(label, ic != 0);
            rx -= w;
            bool c = ui.Button(MakeId(key), { rx, ry, w, bh }, label, st, en, ic);
            rx -= 8;
            return c;
        };
        if (updating_) {
            // Cancel kills the update and any installer it started; "stop" lets the current one finish.
            if (right("up-cancel", lCancel, BtnStyle::Danger, !cancel_ && live, Glyph::Cancel)) { cancel_ = true; stop_ = true; }
            ui.AccHelp(T(L"Detiene la actualización en curso inmediatamente y no procesa el resto de la cola."));
            if (right("up-stop", lStop, BtnStyle::Secondary, !stop_ && live, 0)) stop_ = true;
        } else if (scan_ == ScanState::Scanning) {
            if (right("up-cancel-scan", lCancel, BtnStyle::Danger, !cancel_ && live, Glyph::Cancel)) cancel_ = true;
        } else {
            if (right("up-go-all", lAllUp, BtnStyle::Primary, idle && scan_ != ScanState::Missing, Glyph::Download)) StartScan(true);
            ui.AccHelp(T(L"Vuelve a buscar y actualiza una a una todas las aplicaciones no bloqueadas."));
            if (right("up-go-sel", lSel, BtnStyle::Secondary, idle && CountSelected() > 0, 0)) UpdateSelected();
        }

        float listTop = std::max(sy, ry) + bh + 14;
        if (note_.Draw(ui, "up-info", { a.x, listTop, a.w, 40 }, live)) listTop += 50;
        RectF list{ a.x, listTop, a.w, a.b() - listTop };

        if (scan_ == ScanState::Scanning && rows_.empty()) DrawScanning(ui, list);
        else if (all_ && !apps_.empty()) DrawList(ui, list, live);
        else switch (scan_) {
        case ScanState::Scanning: DrawScanning(ui, list); break;
        case ScanState::Missing:
            EmptyState(ui, list, Glyph::Package, T(L"No se pueden buscar actualizaciones"), L"", Advice::State::ScanMissing, live);
            break;
        case ScanState::Error:
            EmptyState(ui, list, Glyph::Warning, T(L"No se pudieron consultar las actualizaciones"), Show(scanError_), Advice::State::ScanFailed, live);
            break;
        case ScanState::Ready:
            if (rows_.empty()) EmptyState(ui, list, Glyph::Check, T(L"Todo está al día"), T(L"No hay actualizaciones disponibles."));
            else DrawList(ui, list, live);
            break;
        default: break;
        }

        if (confirm_ >= 0) DrawConfirm(ui, area);
        if (box_.item >= (int)rows_.size()) box_.item = -1;
        if (box_.Open()) DrawAdvice(ui, area);
    }

private:
    std::vector<Updater::Package> pkgs_;        // from the last update search
    std::vector<Updater::InstalledApp> apps_;   // Windows' installed-apps list
    std::vector<Row> rows_;
    bool all_ = false;                          // view: false = with update, true = all apps
    Settings::IdSet excluded_;
    ScanState scan_ = ScanState::None;
    bool updating_ = false, uninstalling_ = false;
    std::atomic<bool> stop_{ false }, cancel_{ false };
    LazyText scanError_;
    Dlg::Notice note_;
    AdviceBox box_;                             // row whose warning is being explained
    float scrollTarget_ = 0;
    int listSeq_ = 0;
    int confirm_ = -1;                          // row asking for uninstall confirmation

    // Block key: the WinGet id, or the Registry entry for apps WinGet cannot name.
    std::wstring LockKey(const Row& r) const {
        if (r.p.valid) return r.p.id;
        return r.app >= 0 ? apps_[r.app].Key() : L"";
    }
    bool IsExcluded(const Row& r) const { std::wstring k = LockKey(r); return !k.empty() && excluded_.count(k) != 0; }
    bool Selectable(const Row& r) const { return r.hasUpdate && r.p.valid && !IsExcluded(r) && r.st != RS::Queued && r.st != RS::Updating && r.st != RS::Uninstalling; }
    bool CanUninstall(const Row& r) const { return r.app >= 0 && !apps_[r.app].essential && !apps_[r.app].uninstall.empty(); }
    int CountSelected() const { int n = 0; for (auto& r : rows_) if (r.selected && Selectable(r)) ++n; return n; }

    void Info(LazyText s, bool warn, LazyText button = {}, wchar_t icon = 0, std::function<void(Ui&)> go = {}) { note_.Set(std::move(s), warn, std::move(button), icon, std::move(go)); }
    void InfoScan(LazyText s) { Info(std::move(s), true, Lazy(L"Buscar de nuevo"), Glyph::Refresh, [this](Ui&) { StartScan(false); }); }

    // The state of a row that needs something from the user, or Count.
    Advice::State Next(const Row& r) const {
        if (r.st == RS::Failed || r.st == RS::Cancelled) return r.adv;
        return r.st == RS::Available && r.hasUpdate && !r.p.valid && !IsExcluded(r) ? Advice::State::UpNoId : Advice::State::Count;
    }

    void DrawAdvice(Ui& ui, const RectF& area) {
        const size_t i = (size_t)box_.item; Row& r = rows_[i];
        const Advice::State s = Next(r);
        if (s == Advice::State::Count) { box_.item = -1; return; }
        const bool ex = IsExcluded(r), can = r.hasUpdate && r.p.valid && !ex;
        std::wstring what = s == Advice::State::UpNoId ? std::wstring(T(L"Sin información suficiente: no se actualizará automáticamente.")) : Show(r.msg);
        switch (box_.Draw(ui, area, "up-fx", PageUpdater, r.p.name, what, s, !Busy(), (can ? 0 : Advice::Retry) | (ex || LockKey(r).empty() ? Advice::Block : 0))) {
        case Advice::Retry: StartQueue({ i }); break;
        case Advice::Rescan: r.st = RS::Available; r.msg = nullptr; StartScan(false); break;
        case Advice::Block: if (ToggleExclusion(r)) { r.st = RS::Available; r.msg = nullptr; } break;
        }
    }

    std::wstring Subtitle() const {
        if (scan_ == ScanState::Scanning) return T(L"Buscando actualizaciones...");
        int up = 0, ex = 0;
        for (auto& r : rows_) { if (r.hasUpdate) ++up; if (IsExcluded(r)) ++ex; }
        if (all_ && !apps_.empty()) {
            std::wstring s = std::to_wstring(apps_.size()) + T(apps_.size() == 1 ? L" aplicación instalada" : L" aplicaciones instaladas");
            if (scan_ == ScanState::Ready) s += L"  \x00B7  " + std::to_wstring(up) + T(up == 1 ? L" con actualización" : L" con actualizaciones");
            if (ex) s += L"  \x00B7  " + std::to_wstring(ex) + T(ex == 1 ? L" bloqueada" : L" bloqueadas");
            return s;
        }
        if (scan_ != ScanState::Ready) return T(L"Gestiona las actualizaciones de tus aplicaciones.");
        std::wstring s = std::to_wstring(up) + T(up == 1 ? L" actualización disponible" : L" actualizaciones disponibles");
        if (ex) s += L"  \x00B7  " + std::to_wstring(ex) + T(ex == 1 ? L" bloqueada" : L" bloqueadas");
        if (updating_) s += std::wstring(L"  \x00B7  ") + T(L"Actualizando aplicación...");
        return s;
    }

    void SelectAll(bool v) { for (auto& r : rows_) r.selected = v && Selectable(r); }

    // "Con actualización | Todas las apps": same segmented control as Ajustes. Returns its width.
    float DrawViewSelector(Ui& ui, float x, float y, float h, bool enabled) {
        const wchar_t* labels[2] = { T(L"Con actualización"), T(L"Todas las apps") };
        const wchar_t glyphs[2] = { Glyph::Update, kAllApps };
        float tw[2], w = 8;
        for (int i = 0; i < 2; ++i) { tw[i] = ui.g.MeasureText(labels[i], 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD); w += tw[i] + 52; }
        RectF seg{ x, y, w, h };
        ui.g.FillRound(seg, 10, ui.pal.surface);
        ui.g.StrokeRound(seg, 10, ui.pal.stroke);
        float sx[2] = { seg.x + 4, seg.x + 4 + tw[0] + 52 };
        float hx = ui.Anim(MakeId("up-segx"), sx[all_ ? 1 : 0], 16.f), hw = ui.Anim(MakeId("up-segw"), tw[all_ ? 1 : 0] + 52, 16.f);
        ui.g.FillRound({ hx, seg.y + 3, hw, h - 6 }, 8, ui.pal.surfaceHi);
        ui.g.StrokeRound({ hx, seg.y + 3, hw, h - 6 }, 8, WithAlpha(ui.pal.accent, 0.35f));
        for (int i = 0; i < 2; ++i) {
            RectF r{ sx[i], seg.y + 3, tw[i] + 52, h - 6 };
            Id id = MakeId("up-view", i);
            bool hov = enabled && ui.Hover(r);
            if (hov) ui.wantHand = true;
            AccNode& n = ui.AccAdd(id, AccRole::Tab, labels[i], r, enabled);
            n.selected = all_ == (i == 1);
            bool focused = enabled && ui.Focusable(id, r);
            if (enabled && ((hov && ui.released) || ui.FocusActivated(id)) && all_ != (i == 1)) { all_ = i == 1; Rebuild(); }
            float s = ui.Anim(id, all_ == (i == 1) ? 1.f : 0.f, 14.f), hv = ui.Lit(id + 1, hov || focused);
            ui.Glow(id, r, 8, hv);
            D2D1_COLOR_F c = LerpColor(ui.pal.textDim, ui.pal.text, std::max(s, hv * 0.7f));
            float x0 = r.x + (r.w - tw[i] - 24) / 2;
            ui.g.Icon(glyphs[i], { x0, r.y, 16, r.h }, 13.f, LerpColor(c, ui.pal.accent, s));
            ui.g.Text(labels[i], { x0 + 24, r.y, tw[i] + 4, r.h }, 13.f, c, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            if (focused) ui.FocusRing(r, 8);
        }
        return w;
    }

    // Rows for the current view. Per-row results (updated, failed...) survive a view change.
    void Rebuild() {
        std::vector<Row> old = std::move(rows_);
        rows_.clear();
        std::vector<bool> used(apps_.size(), false);
        for (auto& p : pkgs_) {
            Row r; r.p = p; r.hasUpdate = true; r.app = Updater::MatchApp(p, apps_);
            if (r.app >= 0) used[r.app] = true;
            rows_.push_back(std::move(r));
        }
        if (all_) {
            for (size_t i = 0; i < apps_.size(); ++i) {
                if (used[i]) continue;
                Row r; r.app = (int)i;
                r.p.name = apps_[i].name; r.p.installed = apps_[i].version;
                rows_.push_back(std::move(r));
            }
            std::stable_sort(rows_.begin(), rows_.end(), [](const Row& x, const Row& y) { return _wcsicmp(x.p.name.c_str(), y.p.name.c_str()) < 0; });
        }
        for (auto& r : rows_)
            for (auto& o : old)
                if (o.p.name == r.p.name && o.p.installed == r.p.installed && o.hasUpdate == r.hasUpdate) {
                    r.st = o.st; r.msg = o.msg; r.adv = o.adv; r.selected = o.selected; break;
                }
        ++listSeq_;
        scrollTarget_ = 0;
        confirm_ = -1; box_.item = -1;
    }

    // next: what to do about it, with its buttons.
    void EmptyState(Ui& ui, const RectF& list, wchar_t glyph, const std::wstring& title, std::wstring body, Advice::State next = Advice::State::Count, bool live = false) {
        const Advice::Info in = Advice::Of(next);
        if (in.help) body += (body.empty() ? L"" : L"\n") + std::wstring(T(in.help));
        float t = ui.Anim(MakeId("up-empty", (int)scan_), 1.f, 7.f);
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        float cw = std::min(520.f, list.w), bh = 0;
        ui.g.MeasureText(body, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, cw - 60, &bh);
        bh = std::clamp(bh + 4, 56.f, 110.f);
        RectF c{ list.x + list.w / 2 - cw / 2, list.y + 30 + 10 * (1 - t), cw, 124 + bh + (in.acts ? 52.f : 0.f) };
        ui.Card(c, 16, 0);
        ui.g.RadialGlow(c.x + c.w / 2, c.y + 50, 70, 50, WithAlpha(ui.pal.accent, 0.25f));
        ui.g.Icon(glyph, { c.x, c.y + 26, c.w, 44 }, 30.f, ui.pal.accent);
        ui.g.Text(title, { c.x + 20, c.y + 82, c.w - 40, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        ui.g.Text(body, { c.x + 30, c.y + 110, c.w - 60, bh }, 12.5f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, false, true);
        ui.AccText(MakeId("up-empty-t"), c, title);
        ui.AccHelp(body);
        if (in.acts) {
            std::wstring l = T(in.linkText), again = T(L"Buscar de nuevo");
            float lw = ui.g.MeasureText(l, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50, aw = ui.g.MeasureText(again, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
            float x = c.x + (c.w - lw - 10 - aw) / 2, y = c.b() - 54;
            const bool first = next == Advice::State::ScanMissing;   // the shop first, then look again
            if (ui.Button(MakeId("up-empty-link"), { x, y, lw, 36 }, l, first ? BtnStyle::Primary : BtnStyle::Secondary, live, Glyph::Windows)) Dlg::Launch(in.link);
            if (ui.Button(MakeId("up-empty-scan"), { x + lw + 10, y, aw, 36 }, again, first ? BtnStyle::Secondary : BtnStyle::Primary, live && !Busy(), Glyph::Refresh)) StartScan(false);
        }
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

    void DrawList(Ui& ui, const RectF& list, bool live) {
        const float rh = 66, gap = 8;
        float content = rows_.size() * (rh + gap);
        float maxScroll = std::max(0.f, content - list.h);
        if (live && ui.Hover(list)) scrollTarget_ -= ui.wheel * 120.f;
        scrollTarget_ = std::clamp(scrollTarget_, 0.f, maxScroll);
        float scroll = ui.Anim(MakeId("up-scroll"), scrollTarget_, 16.f);

        ui.BeginList(list, scroll, maxScroll);
        Id focusBefore = ui.Focused();
        float focusRow = -1;
        for (size_t i = 0; i < rows_.size(); ++i) {
            float y = list.y + i * (rh + gap) - scroll;
            // Rows outside the viewport still register their widgets so Tab and Narrator reach them.
            float e = ui.Anim(MakeId("up-row-in", (uint64_t)listSeq_ * 4096 + i), 1.f, std::max(4.f, 12.f - i * 0.6f));
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * e);
            size_t before = ui.acc.size();
            DrawRow(ui, rows_[i], { list.x + 16 * (1 - e), y, list.w, rh }, i, live);
            for (size_t k = before; k < ui.acc.size(); ++k) if (ui.acc[k].id == focusBefore) focusRow = (float)i;
            ui.g.SetOpacity(o);
        }
        ui.EndList();
        // Keyboard focus moved to a row outside the viewport: scroll it into view.
        if (focusRow >= 0) scrollTarget_ = Ui::Reveal(scrollTarget_, focusRow * (rh + gap), rh, list.h, maxScroll);

    }

    void DrawRow(Ui& ui, Row& row, const RectF& r, size_t idx, bool live) {
        Id id = MakeId(row.p.name + row.p.id, 0x5157 + idx * 7919);   // index too: the same app can appear twice
        bool ex = IsExcluded(row);
        bool hov = ui.Hover(r);
        float h = ui.Anim(id, hov ? 1.f : 0.f, 14.f);
        float exA = ui.Anim(id + 1, ex ? 1.f : 0.f, 10.f);
        ui.Card(r, 12, h * 0.8f);
        if (exA > 0.01f) ui.g.FillRound(r, 12, WithAlpha(ui.pal.warn, 0.06f * exA));
        bool busyRow = row.st == RS::Queued || row.st == RS::Updating || row.st == RS::Uninstalling;
        bool idle = live && !Busy();

        bool sel = row.selected && Selectable(row);
        RectF box{ r.x + 16, r.y + r.h / 2 - 10, 20, 20 };
        if (ui.Checkbox(id + 2, box, sel, Selectable(row) && !updating_ && live, nullptr, Lang::Fmt(T(L"Seleccionar {0}"), { row.p.name }))) row.selected = sel;
        ui.AccHelp(RowDescription(row, ex));

        // Monogram avatar tinted from the name hash.
        D2D1_COLOR_F tints[4] = { ui.pal.accent, ui.pal.accent2, ui.pal.accent3, ui.pal.ok };
        D2D1_COLOR_F tint = tints[MakeId(row.p.name) % 4];
        float ax = r.x + 66, ay = r.y + r.h / 2;
        ui.g.FillEllipse(ax, ay, 17, 17, WithAlpha(tint, 0.18f));
        std::wstring mono(1, row.p.name.empty() ? L'?' : (wchar_t)towupper(row.p.name[0]));
        ui.g.Text(mono, { ax - 17, ay - 17, 34, 34 }, 14.f, tint, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);

        // Actions on the right: Actualizar, Bloquear, Desinstalar. Labelled when there is room,
        // icons with the same names (tooltip and Narrator) when the window is narrow.
        const wchar_t* lUp = T(L"Actualizar");
        const wchar_t* lLock = T(ex ? L"Desbloquear" : L"Bloquear");
        const wchar_t* lDel = T(L"Desinstalar");
        float wUp = ui.g.MeasureText(lUp, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50, wLock = std::max(ui.g.MeasureText(T(L"Desbloquear"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD),
              ui.g.MeasureText(T(L"Bloquear"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 50, wDel = ui.g.MeasureText(lDel, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
        // Labelled buttons first, making room by stacking the versions; icons only when still too narrow.
        float statusW = 118, tx = r.x + 96;
        float labelled = wUp + wLock + wDel + 16;
        auto room = [&](float acts, float ver) { return r.w - (tx - r.x) - 14 - acts - 10 - statusW - 10 - ver; };
        bool labels = room(labelled, 120.f) >= 170;
        const bool narrow = labels ? room(labelled, 210.f) < 170 : room(3 * 34 + 8, 210.f) < 170;
        float verW = narrow ? 120.f : 210.f;
        float actW = labels ? labelled : 3 * 34 + 8;
        float ax0 = r.r() - 14 - actW, by = r.y + r.h / 2 - (labels ? 16.f : 17.f);
        bool canUp = row.hasUpdate && row.p.valid && !ex && !busyRow && idle;
        bool canLock = !LockKey(row).empty() && !busyRow && live && !uninstalling_;
        bool canDel = CanUninstall(row) && !busyRow && idle && !Updater::UninstallRunning();   // one uninstaller at a time, also across sections
        const wchar_t* why = row.app < 0 ? L"No figura en la lista de aplicaciones instaladas de Windows: no se puede desinstalar desde aquí."
                           : apps_[row.app].essential ? L"Componente de Windows: Leaf Core no lo desinstala."
                           : apps_[row.app].uninstall.empty() ? L"La aplicación no tiene un desinstalador registrado." : L"";
        bool cUp, cLock, cDel;
        if (labels) {
            cUp = ui.Button(id + 10, { ax0, by, wUp, 32 }, lUp, BtnStyle::Secondary, canUp, Glyph::Download);
            ui.acc.back().name = Lang::Fmt(T(L"Actualizar {0}"), { row.p.name });
            cLock = ui.Button(id + 13, { ax0 + wUp + 8, by, wLock, 32 }, lLock, BtnStyle::Secondary, canLock, ex ? Glyph::Unlock : Glyph::Lock);
            cDel = ui.Button(id + 16, { ax0 + wUp + wLock + 16, by, wDel, 32 }, lDel, BtnStyle::Secondary, canDel, Glyph::Delete);
        } else {
            cUp = ui.IconButton(id + 10, { ax0, by, 34, 34 }, Glyph::Download, ui.pal.textDim, canUp, Lang::Fmt(T(L"Actualizar {0}"), { row.p.name }));
            cLock = ui.IconButton(id + 13, { ax0 + 38, by, 34, 34 }, ex ? Glyph::Unlock : Glyph::Lock, ex ? ui.pal.warn : ui.pal.textDim, canLock, lLock);
            cDel = ui.IconButton(id + 16, { ax0 + 76, by, 34, 34 }, Glyph::Delete, ui.pal.textDim, canDel, lDel);
        }
        // The Desinstalar node is the last one added: name it and say why it is unavailable.
        ui.acc.back().name = Lang::Fmt(T(L"Desinstalar {0}"), { row.p.name });
        if (*why) ui.AccHelp(T(why));
        ui.acc[ui.acc.size() - 2].name = Lang::Fmt(T(ex ? L"Desbloquear {0}" : L"Bloquear {0}"), { row.p.name });
        ui.acc[ui.acc.size() - 2].help = T(ex ? L"Leaf Core volverá a proponer sus actualizaciones." : L"La aplicación sigue en la lista, pero Leaf Core deja de proponer sus actualizaciones.");
        if (cUp) StartQueue({ (size_t)(&row - rows_.data()) });
        if (cLock) ToggleExclusion(row);
        if (cDel) { confirm_ = (int)(&row - rows_.data()); ui.AnimSet(MakeId("up-cf-in", confirm_), 0.f); ui.SetFocus(MakeId("up-cf-no"), true); }

        // Text column: name, then publisher (or the current operation's message).
        float xStatus = ax0 - 10 - statusW, xVer = xStatus - 10 - verW;
        float nameW = std::max(60.f, xVer - tx - 10);
        ui.g.Text(row.p.name, { tx, r.y + 13, nameW, 20 }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring msg = Show(row.msg);
        if (row.st == RS::Updating || row.st == RS::Failed || row.st == RS::Cancelled || row.st == RS::Uninstalling || (row.st == RS::Done && !msg.empty())) {
            ui.g.Text(msg, { tx, r.y + 35, nameW, 18 }, 12.f, row.st == RS::Failed ? ui.pal.err : row.st == RS::Cancelled ? ui.pal.warn : ui.pal.textDim);
        } else {
            std::wstring pub = row.app >= 0 ? apps_[row.app].publisher : L"";
            ui.g.Text(pub.empty() ? row.p.id : pub, { tx, r.y + 35, nameW, 18 }, 12.f, ui.pal.textFaint);
        }

        // Versions: installed -> available (stacked when narrow), or just the installed one.
        ui.g.SetMono(true);
        if (!row.hasUpdate) {
            ui.g.Text(row.p.installed, { xVer, r.y, verW, r.h }, 12.f, ui.pal.textDim);
        } else if (narrow) {
            ui.g.Text(row.p.installed, { xVer, r.y + 13, verW, 20 }, 12.f, ui.pal.textDim);
            ui.g.SetMono(false);
            ui.g.Icon(0xE72A /* forward arrow */, { xVer, r.y + 34, 14, 18 }, 10.f, ui.pal.textFaint);
            ui.g.SetMono(true);
            ui.g.Text(row.p.available, { xVer + 18, r.y + 34, verW - 18, 18 }, 12.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        } else {
            float iw = std::min(ui.g.MeasureText(row.p.installed, 12.f), verW * 0.45f);
            ui.g.Text(row.p.installed, { xVer, r.y, iw + 2, r.h }, 12.f, ui.pal.textDim);
            ui.g.SetMono(false);
            ui.g.Icon(0xE72A /* forward arrow */, { xVer + iw + 4, r.y, 20, r.h }, 10.f, ui.pal.textFaint);
            ui.g.SetMono(true);
            ui.g.Text(row.p.available, { xVer + iw + 28, r.y, verW - iw - 28, r.h }, 12.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        }
        ui.g.SetMono(false);

        // Status.
        std::wstring pill = StatusText(row, ex); D2D1_COLOR_F pc = ui.pal.accent2;
        switch (row.st) {
        case RS::Queued: pc = ui.pal.textDim; break;
        case RS::Done: pc = ui.pal.ok; break;
        case RS::Failed: pc = ui.pal.err; break;
        case RS::Cancelled: pc = ui.pal.warn; break;
        case RS::Updating: case RS::Uninstalling: pc = ui.pal.accent2; break;
        default: pc = ex ? ui.pal.warn : !row.hasUpdate ? ui.pal.textFaint : row.p.valid ? ui.pal.accent : ui.pal.textFaint; break;
        }
        const RectF slot{ xStatus, r.y + r.h / 2 - 14, statusW, 28 };
        if (Next(row) != Advice::State::Count) {
            if (Dlg::Tag(ui, MakeId("up-tag", idx), slot, pill, pc, pill + L": " + row.p.name, T(L"Ver qué pasa y las soluciones"), idle)) box_.Show(ui, "up-fx", (int)idx);
        } else {
            float pw = std::min(statusW, ui.g.MeasureText(pill, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22);
            ui.Pill({ slot.r() - pw, slot.y + 3, pw, 22 }, pill, pc);
        }

        if (row.st == RS::Updating || row.st == RS::Uninstalling) ui.Indeterminate({ r.x + 14, r.b() - 6, r.w - 28, 3 }, ui.pal.accent);
    }

    std::wstring StatusText(const Row& row, bool ex) const {
        switch (row.st) {
        case RS::Queued: return T(L"En cola");
        case RS::Updating: return T(L"Actualizando");
        case RS::Uninstalling: return T(L"Desinstalando");
        case RS::Done: return T(L"Actualizada");
        case RS::Failed: return T(L"Fallida");
        case RS::Cancelled: return T(L"Cancelada");
        default: break;
        }
        if (ex) return T(L"Bloqueada");
        if (!row.hasUpdate) return T(L"Al día");
        return T(row.p.valid ? L"Disponible" : L"Sin información suficiente");
    }

    std::wstring RowDescription(const Row& row, bool ex) const {
        std::wstring d = row.hasUpdate ? Lang::Fmt(T(L"Versión instalada {0}, disponible {1}."), { row.p.installed, row.p.available })
                                       : Lang::Fmt(T(L"Versión instalada {0}."), { row.p.installed });
        if (row.app >= 0 && !apps_[row.app].publisher.empty()) d += L" " + Lang::Fmt(T(L"Fabricante {0}."), { apps_[row.app].publisher });
        if (row.hasUpdate && !row.p.valid) d += std::wstring(L" ") + T(L"Sin información suficiente: no se actualizará automáticamente.");
        else if (ex) d += std::wstring(L" ") + T(L"Bloqueada: Leaf Core no propone sus actualizaciones.");
        switch (row.st) {
        case RS::Queued: d += std::wstring(L" ") + T(L"En cola."); break;
        case RS::Updating: d += std::wstring(L" ") + T(L"Actualizando."); break;
        case RS::Uninstalling: d += std::wstring(L" ") + T(L"Desinstalando."); break;
        case RS::Done: d += std::wstring(L" ") + T(L"Actualizada."); break;
        case RS::Failed: d += L" " + Lang::Fmt(T(L"Fallida: {0}"), { Show(row.msg) }); break;
        case RS::Cancelled: d += L" " + Lang::Fmt(T(L"Cancelada: {0}"), { Show(row.msg) }); break;
        default: break;
        }
        return d;
    }

    // Uninstall confirmation: a card over the page; nothing runs until "Desinstalar" is pressed.
    void DrawConfirm(Ui& ui, const RectF& area) {
        if (confirm_ >= (int)rows_.size() || !CanUninstall(rows_[confirm_])) { confirm_ = -1; return; }
        const Row& row = rows_[confirm_];
        const Updater::InstalledApp& app = apps_[row.app];
        float t = ui.Anim(MakeId("up-cf-in", confirm_), 1.f, 12.f);
        ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        float cw = std::min(480.f, area.w - 48), chh = 228;
        RectF c{ area.x + (area.w - cw) / 2, area.y + (area.h - chh) / 2 + 12 * (1 - t), cw, chh };
        ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 24.f);
        D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;   // nothing behind may show through the dialog
        ui.g.FillRound(c, 16, solid);
        ui.g.FillRound(c, 16, ui.pal.surfaceHi);
        ui.g.StrokeRound(c, 16, ui.pal.stroke);
        ui.g.FillEllipse(c.x + 44, c.y + 46, 20, 20, WithAlpha(ui.pal.err, 0.14f));
        ui.g.Icon(Glyph::Delete, { c.x + 24, c.y + 26, 40, 40 }, 17.f, ui.pal.err);
        std::wstring title = Lang::Fmt(T(L"¿Desinstalar {0}?"), { app.name });
        std::wstring sub = app.publisher.empty() ? app.version : app.version.empty() ? app.publisher : app.publisher + L"  \x00B7  " + app.version;
        ui.g.Text(title, { c.x + 78, c.y + 22, c.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(sub, { c.x + 78, c.y + 48, c.w - 100, 18 }, 12.5f, ui.pal.textFaint);
        std::wstring body = T(L"Se abrirá el desinstalador de la aplicación con su propio asistente. Sigue sus pasos para terminar. Leaf Core no borra archivos ni claves del Registro por su cuenta.");
        ui.g.Text(body, { c.x + 24, c.y + 86, c.w - 48, 64 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("up-cf-t"), c, title);
        ui.AccHelp(sub + L". " + body);
        float bw2 = std::max(ui.g.MeasureText(T(L"Cancelar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(T(L"Desinstalar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
        RectF yes{ c.r() - 24 - bw2, c.b() - 60, bw2, 38 }, no{ yes.x - 10 - bw2, yes.y, bw2, 38 };
        if (ui.Button(MakeId("up-cf-no"), no, T(L"Cancelar"), BtnStyle::Secondary, true, 0)) confirm_ = -1;
        else if (ui.Button(MakeId("up-cf-yes"), yes, T(L"Desinstalar"), BtnStyle::Danger, true, Glyph::Delete)) StartUninstall((size_t)confirm_);
        ui.g.SetOpacity(o);
    }

    void StartUninstall(size_t i) {
        confirm_ = -1;
        if (i >= rows_.size() || !CanUninstall(rows_[i]) || Busy()) return;
        Updater::InstalledApp app = apps_[rows_[i].app];
        uninstalling_ = true; note_.Clear();
        rows_[i].st = RS::Uninstalling;
        rows_[i].msg = Lazy(L"Desinstalador abierto: sigue sus pasos para terminar.");
        Host::Announce(Lang::Fmt(T(L"Abriendo el desinstalador de {0}"), { app.name }));
        std::thread([this, app] {
            Updater::UninstallResult r = Updater::Uninstall(app);
            std::vector<Updater::InstalledApp> apps = Updater::ListInstalled();
            Host::Post([this, r, app, apps] {
                uninstalling_ = false;
                apps_ = apps;
                if (r.removed) {
                    // The update offer for it goes away with the app.
                    std::vector<Updater::InstalledApp> one{ app };
                    pkgs_.erase(std::remove_if(pkgs_.begin(), pkgs_.end(), [&](const Updater::Package& p) { return Updater::MatchApp(p, one) == 0; }), pkgs_.end());
                }
                Rebuild();
                for (auto& row : rows_) if (row.st == RS::Uninstalling) row.st = RS::Available;
                std::wstring n = app.name;
                if (r.removed) Info([n] { return Lang::Fmt(T(L"{0} se ha desinstalado."), { n }); }, false);
                else if (!r.started) Info([n, e = r.startError] { return Lang::Fmt(T(L"No se pudo abrir el desinstalador de {0} (error {1})."), { n, std::to_wstring(e) }); }, true,
                                         Lazy(L"Ver soluciones"), Glyph::Repair, [k = app.Key()](Ui&) { ShowAppSolutions(k); });
                else if (r.exitCode == 1602 || r.exitCode == ERROR_CANCELLED) Info([n] { return Lang::Fmt(T(L"Desinstalación de {0} cancelada: la aplicación sigue instalada."), { n }); }, true);
                else if (r.exitCode) Info([n, c = r.exitCode] { return Lang::Fmt(T(L"El desinstalador de {0} terminó con el código {1}: la aplicación sigue instalada."), { n, std::to_wstring(c) }); }, true,
                                          Lazy(L"Volver a intentar"), Glyph::Refresh, [this, k = app.Key()](Ui& ui) {
                                              for (size_t i = 0; i < rows_.size(); ++i) if (CanUninstall(rows_[i]) && apps_[rows_[i].app].Key() == k) { confirm_ = (int)i; ui.AnimSet(MakeId("up-cf-in", confirm_), 0.f); ui.SetFocus(MakeId("up-cf-no"), true); } });
                else InfoScan([n] { return Lang::Fmt(T(L"{0} sigue instalada. Si el desinstalador sigue abierto, termina sus pasos y pulsa Buscar de nuevo."), { n }); });
            });
        }).detach();
    }

    bool ToggleExclusion(Row& row) {
        std::wstring key = LockKey(row);
        if (key.empty()) return false;
        Settings::IdSet next = excluded_;
        bool nowEx = !excluded_.count(key);
        if (nowEx) next.insert(key); else next.erase(key);
        if (!Settings::SaveExclusions(next)) { Info(Lazy(L"No se pudo guardar la lista de bloqueos en %LOCALAPPDATA%\\LeafCore. No se ha cambiado nada."), true, Lazy(L"Abrir su carpeta"), Glyph::OpenFolder, [](Ui&) { Dlg::Launch(Settings::Dir()); }); return false; }
        excluded_ = std::move(next);
        if (nowEx) row.selected = false;
        return true;
    }

    void StartScan(bool thenUpdateAll) {
        if (Busy()) return;
        ScanState before = scan_;
        scan_ = ScanState::Scanning;
        note_.Clear();
        cancel_ = false;
        std::thread([this, thenUpdateAll, before] {
            std::vector<Updater::InstalledApp> apps = Updater::ListInstalled();
            Updater::ScanResult r = Updater::Scan(&cancel_);
            Settings::IdSet ex = Settings::LoadExclusions();   // re-read the persistent list
            Host::Post([this, r, ex, apps, thenUpdateAll, before] {
                excluded_ = ex;
                apps_ = apps;
                cancel_ = false;
                if (r.cancelled || r.timedOut) {
                    // Keep the previous list if there was one; nothing is updated from a partial scan.
                    scan_ = before == ScanState::Ready ? ScanState::Ready : ScanState::Error;
                    LazyText m = Lazy(r.cancelled ? L"Búsqueda cancelada." : L"La búsqueda no respondió en 5 minutos y se ha detenido. Prueba a buscar de nuevo.");
                    scanError_ = m;
                    Rebuild();
                    InfoScan(m);
                    return;
                }
                if (r.wingetMissing) {
                    scan_ = ScanState::Missing;
                    pkgs_.clear();
                } else if (!r.startError && (!r.packages.empty() || r.exitCode == 0 || r.exitCode == 0x8A15002B)) {
                    pkgs_ = r.packages;
                    scan_ = ScanState::Ready;
                } else {
                    scan_ = ScanState::Error;
                    pkgs_.clear();
                    scanError_ = [e = r.startError, code = r.exitCode, last = r.lastLine] {
                        return e ? Lang::Fmt(T(L"No se pudo iniciar la búsqueda (error {0})."), { std::to_wstring(e) })
                                 : Updater::DescribeExit(code) + (last.empty() ? L"" : L"\n" + last);
                    };
                }
                Rebuild();
                if (scan_ == ScanState::Ready && !thenUpdateAll) Host::Announce(Subtitle());
                if (thenUpdateAll && scan_ == ScanState::Ready) {
                    std::vector<size_t> idx;
                    for (size_t i = 0; i < rows_.size(); ++i)
                        if (rows_[i].hasUpdate && rows_[i].p.valid && !IsExcluded(rows_[i])) idx.push_back(i);
                    if (pkgs_.empty()) Info(Lazy(L"No hay actualizaciones disponibles."), false);
                    else if (idx.empty()) Info(Lazy(L"No hay actualizaciones permitidas: todas las aplicaciones con actualización están bloqueadas o sin información suficiente."), true);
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
        if (Busy()) return;
        updating_ = true; stop_ = false; cancel_ = false; note_.Clear();
        // Rows are addressed by index (rows_ cannot change while updating): two rows with the
        // same id keep separate states.
        std::vector<std::pair<size_t, Updater::Package>> jobs;
        for (size_t i : idx) {
            // Final guard: never queue a blocked, unidentifiable or up-to-date package.
            if (i >= rows_.size() || !rows_[i].hasUpdate || !rows_[i].p.valid || IsExcluded(rows_[i])) continue;
            rows_[i].st = RS::Queued; rows_[i].msg = nullptr; rows_[i].selected = false;
            jobs.emplace_back(i, rows_[i].p);
        }
        if (jobs.empty()) { updating_ = false; return; }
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
                const Advice::State adv = Advice::Update(res.started, res.timedOut, res.cancelled, res.started ? res.exitCode : res.startError);
                if (res.cancelled) { st = RS::Cancelled; msg = Lazy(L"Cancelada: la actualización y su instalador se han detenido"); ++cancelled; }
                else if (res.timedOut) { st = RS::Failed; msg = Lazy(L"Sin respuesta en 30 minutos: la actualización se ha detenido"); ++fail; }
                else if (res.started && res.exitCode == 0) { st = RS::Done; msg = Lazy(L"Actualizada correctamente"); ++ok; }
                else {
                    st = RS::Failed; ++fail;
                    msg = [started = res.started, e = res.startError, code = res.exitCode, last = res.lastLine] {
                        std::wstring m = !started ? Lang::Fmt(T(L"No se pudo iniciar la actualización (error {0})"), { std::to_wstring(e) }) : Updater::DescribeExit(code);
                        if (!last.empty()) m += L"  \x00B7  " + last;
                        return m;
                    };
                }
                Host::Post([this, i = i, st, msg, adv] { rows_[i].adv = adv; rows_[i].st = st; rows_[i].msg = msg; });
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
                if (!fail) Info(s, skipped > 0 || cancelled > 0);
                else Info(s, true, Lazy(L"Reintentar las fallidas"), Glyph::Refresh, [this](Ui&) {
                    std::vector<size_t> idx;
                    for (size_t i = 0; i < rows_.size(); ++i) if (rows_[i].st == RS::Failed && Selectable(rows_[i])) idx.push_back(i);
                    if (!idx.empty()) StartQueue(idx); });
            });
        }).detach();
    }
};

}

std::unique_ptr<Page> MakeUpdaterPage() { return std::make_unique<UpdaterPage>(); }
