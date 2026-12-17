#include "../core/Host.h"
#include "../core/Settings.h"
#include "../ui/Ui.h"
#include "UpdaterEngine.h"

namespace {

enum class RS { Available, Queued, Updating, Done, Failed };

struct Row {
    Updater::Package p;
    bool selected = false;
    RS st = RS::Available;
    std::wstring msg;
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
        ui.g.Text(L"Actualizaciones", { a.x, a.y, a.w - 80, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(Subtitle(), { a.x, a.y + 36, a.w - 80, 20 }, 13.f, ui.pal.textFaint);
        bool idle = !Busy();
        if (ui.IconButton(MakeId("up-refresh"), { a.r() - 40, a.y + 6, 40, 40 }, Glyph::Refresh, ui.pal.textDim, idle, L"Buscar de nuevo"))
            StartScan(false);

        // Toolbar.
        float ty = a.y + 70, bh = 36;
        bool haveRows = scan_ == ScanState::Ready && !rows_.empty();
        float x = a.x;
        auto tb = [&](const char* key, const std::wstring& label, float w, BtnStyle st, bool en, wchar_t ic) {
            bool c = ui.Button(MakeId(key), { x, ty, w, bh }, label, st, en, ic);
            x += w + 8;
            return c;
        };
        if (tb("up-all", L"Seleccionar todas", 156, BtnStyle::Secondary, haveRows && idle, 0)) SelectAll(true);
        if (tb("up-none", L"Deseleccionar todas", 168, BtnStyle::Secondary, haveRows && idle, 0)) SelectAll(false);
        float rx = a.r();
        if (updating_) {
            if (ui.Button(MakeId("up-stop"), { rx - 200, ty, 200, bh }, stop_ ? L"Deteniendo..." : L"Detener tras la actual", BtnStyle::Danger, !stop_, Glyph::Cancel))
                stop_ = true;
        } else {
            if (ui.Button(MakeId("up-go-all"), { rx - 170, ty, 170, bh }, L"Actualizar todo", BtnStyle::Primary, idle && scan_ != ScanState::Missing, Glyph::Download))
                StartScan(true);
            if (ui.Button(MakeId("up-go-sel"), { rx - 170 - 8 - 214, ty, 214, bh }, L"Actualizar seleccionadas (" + std::to_wstring(CountSelected()) + L")",
                          BtnStyle::Secondary, idle && CountSelected() > 0, 0))
                UpdateSelected();
        }

        float listTop = ty + bh + 14;
        if (!info_.empty()) {
            float t = ui.Anim(MakeId("up-info", infoSeq_), 1.f, 8.f);
            RectF b{ a.x, listTop, a.w, 40 };
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
            D2D1_COLOR_F c = infoWarn_ ? ui.pal.warn : ui.pal.ok;
            ui.g.FillRound(b, 10, WithAlpha(c, 0.10f));
            ui.g.StrokeRound(b, 10, WithAlpha(c, 0.30f));
            ui.g.Icon(infoWarn_ ? Glyph::Warning : Glyph::Check, { b.x + 10, b.y, 26, b.h }, 14.f, c);
            ui.g.Text(info_, { b.x + 42, b.y, b.w - 90, b.h }, 13.f, ui.pal.text);
            if (ui.IconButton(MakeId("up-info-x"), { b.r() - 36, b.y + 6, 28, 28 }, Glyph::Close, ui.pal.textDim)) info_.clear();
            ui.g.SetOpacity(o);
            listTop += 50;
        }
        RectF list{ a.x, listTop, a.w, a.b() - listTop };

        switch (scan_) {
        case ScanState::Scanning: DrawScanning(ui, list); break;
        case ScanState::Missing:
            EmptyState(ui, list, Glyph::Package, L"WinGet no está disponible en este equipo",
                       L"Instala \"Instalador de aplicaciones\" desde Microsoft Store para usar el Updater. Limpieza y Reparar siguen funcionando con normalidad.");
            break;
        case ScanState::Error:
            EmptyState(ui, list, Glyph::Warning, L"WinGet no pudo consultar las actualizaciones", scanError_);
            break;
        case ScanState::Ready:
            if (rows_.empty()) EmptyState(ui, list, Glyph::Check, L"Todo está al día", L"WinGet no ha encontrado actualizaciones disponibles.");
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
    std::atomic<bool> stop_{ false };
    std::wstring scanError_, info_;
    bool infoWarn_ = false;
    int infoSeq_ = 0;
    float scrollTarget_ = 0;
    int listSeq_ = 0;

    bool IsExcluded(const std::wstring& id) const { return excluded_.count(id) != 0; }
    bool Selectable(const Row& r) const { return r.p.valid && !IsExcluded(r.p.id) && r.st != RS::Queued && r.st != RS::Updating; }
    int CountSelected() const { int n = 0; for (auto& r : rows_) if (r.selected && Selectable(r)) ++n; return n; }

    void Info(const std::wstring& s, bool warn) { info_ = s; infoWarn_ = warn; ++infoSeq_; }

    std::wstring Subtitle() const {
        if (scan_ == ScanState::Scanning) return L"Buscando actualizaciones...";
        if (scan_ != ScanState::Ready) return L"Gestiona las actualizaciones de tus aplicaciones con WinGet.";
        int ex = 0; for (auto& r : rows_) if (IsExcluded(r.p.id)) ++ex;
        std::wstring s = std::to_wstring(rows_.size()) + (rows_.size() == 1 ? L" actualización disponible" : L" actualizaciones disponibles");
        if (ex) s += L"  \x00B7  " + std::to_wstring(ex) + (ex == 1 ? L" excluida" : L" excluidas");
        if (updating_) s += L"  \x00B7  Actualizando aplicación...";
        return s;
    }

    void SelectAll(bool v) { for (auto& r : rows_) r.selected = v && Selectable(r); }

    void EmptyState(Ui& ui, const RectF& list, wchar_t glyph, const std::wstring& title, const std::wstring& body) {
        float t = ui.Anim(MakeId("up-empty", (int)scan_), 1.f, 7.f);
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        RectF c{ list.x + list.w / 2 - 260, list.y + 30 + 10 * (1 - t), 520, 180 };
        ui.Card(c, 16, 0);
        ui.g.RadialGlow(c.x + c.w / 2, c.y + 50, 70, 50, WithAlpha(ui.pal.accent, 0.25f));
        ui.g.Icon(glyph, { c.x, c.y + 26, c.w, 44 }, 30.f, ui.pal.accent);
        ui.g.Text(title, { c.x + 20, c.y + 82, c.w - 40, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        ui.g.Text(body, { c.x + 30, c.y + 110, c.w - 60, 56 }, 12.5f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, false, true);
        ui.g.SetOpacity(o);
    }

    void DrawScanning(Ui& ui, const RectF& list) {
        ui.Spinner(list.x + 12, list.y + 14, 8, ui.pal.accent, 2.f);
        ui.g.Text(L"Buscando actualizaciones...", { list.x + 30, list.y + 2, 400, 24 }, 13.f, ui.pal.textDim);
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
        for (size_t i = 0; i < rows_.size(); ++i) {
            float y = list.y + i * (rh + gap) - scroll;
            if (y + rh < list.y - 2 || y > list.b() + 2) continue;
            float e = ui.Anim(MakeId("up-row-in", (uint64_t)listSeq_ * 4096 + i), 1.f, std::max(4.f, 12.f - i * 0.6f));
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * e);
            DrawRow(ui, rows_[i], { list.x + 16 * (1 - e), y, list.w, rh }, i);
            ui.g.SetOpacity(o);
        }
        ui.ClearHitClip();
        ui.g.PopClip();

        // Scrollbar.
        if (maxScroll > 0) {
            float th = std::max(30.f, list.h * list.h / content);
            float ty = list.y + (list.h - th) * (scroll / maxScroll);
            ui.g.FillRound({ list.r() + 10, ty, 4, th }, 2, WithAlpha(ui.pal.textFaint, 0.35f));
        }
    }

    void DrawRow(Ui& ui, Row& row, const RectF& r, size_t idx) {
        Id id = MakeId(row.p.id, 0x5157);
        bool ex = IsExcluded(row.p.id);
        bool hov = ui.Hover(r);
        float h = ui.Anim(id, hov ? 1.f : 0.f, 14.f);
        float exA = ui.Anim(id + 1, ex ? 1.f : 0.f, 10.f);
        ui.Card(r, 12, h * 0.8f);
        if (exA > 0.01f) ui.g.FillRound(r, 12, WithAlpha(ui.pal.warn, 0.06f * exA));

        bool sel = row.selected && Selectable(row);
        RectF box{ r.x + 16, r.y + r.h / 2 - 10, 20, 20 };
        if (ui.Checkbox(id + 2, box, sel, Selectable(row) && !updating_)) row.selected = sel;

        // Monogram avatar tinted from the id hash.
        D2D1_COLOR_F tints[4] = { ui.pal.accent, ui.pal.accent2, ui.pal.accent3, ui.pal.ok };
        D2D1_COLOR_F tint = tints[id % 4];
        float ax = r.x + 66, ay = r.y + r.h / 2;
        ui.g.FillEllipse(ax, ay, 17, 17, WithAlpha(tint, 0.18f));
        std::wstring mono(1, row.p.name.empty() ? L'?' : (wchar_t)towupper(row.p.name[0]));
        ui.g.Text(mono, { ax - 17, ay - 17, 34, 34 }, 14.f, tint, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);

        float right = r.r() - 14;
        RectF lockR{ right - 34, r.y + r.h / 2 - 17, 34, 34 };
        float statusW = 150, verW = 230, srcW = 64;
        float xStatus = lockR.x - 10 - statusW, xSrc = xStatus - 10 - srcW, xVer = xSrc - 10 - verW;
        float tx = r.x + 96, nameW = std::max(60.f, xVer - tx - 10);
        ui.g.Text(row.p.name, { tx, r.y + 13, nameW, 20 }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        if (row.st == RS::Updating || row.st == RS::Failed || (row.st == RS::Done && !row.msg.empty())) {
            ui.g.Text(row.msg, { tx, r.y + 35, nameW, 18 }, 12.f, row.st == RS::Failed ? ui.pal.err : ui.pal.textDim);
        } else {
            ui.g.SetMono(true);
            ui.g.Text(row.p.id, { tx, r.y + 35, nameW, 18 }, 11.5f, ui.pal.textFaint);
            ui.g.SetMono(false);
        }

        // Versions.
        ui.g.SetMono(true);
        float iw = std::min(ui.g.MeasureText(row.p.installed, 12.f), verW * 0.45f);
        ui.g.Text(row.p.installed, { xVer, r.y, iw + 2, r.h }, 12.f, ui.pal.textDim);
        ui.g.SetMono(false);
        ui.g.Icon(0xE72A /* forward arrow */, { xVer + iw + 4, r.y, 20, r.h }, 10.f, ui.pal.textFaint);
        ui.g.SetMono(true);
        ui.g.Text(row.p.available, { xVer + iw + 28, r.y, verW - iw - 28, r.h }, 12.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.SetMono(false);
        if (!row.p.source.empty()) ui.Pill({ xSrc, r.y + r.h / 2 - 11, srcW, 22 }, row.p.source, ui.pal.textDim);

        // Status.
        std::wstring pill; D2D1_COLOR_F pc = ui.pal.accent2;
        if (!row.p.valid) { pill = L"Sin información suficiente"; pc = ui.pal.textFaint; }
        else switch (row.st) {
            case RS::Queued: pill = L"En cola"; pc = ui.pal.textDim; break;
            case RS::Updating: pill = L"Actualizando"; pc = ui.pal.accent2; break;
            case RS::Done: pill = L"Actualizada"; pc = ui.pal.ok; break;
            case RS::Failed: pill = L"Fallida"; pc = ui.pal.err; break;
            default: pill = ex ? L"Excluida" : L"Disponible"; pc = ex ? ui.pal.warn : ui.pal.accent; break;
        }
        float pw = std::min(statusW, ui.g.MeasureText(pill, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22);
        ui.Pill({ xStatus + statusW - pw, r.y + r.h / 2 - 11, pw, 22 }, pill, pc);
        if (!row.p.valid && hov)
            ui.Tooltip(id + 7, { xStatus + statusW - pw, r.y + r.h / 2 - 11, pw, 22 },
                       L"El identificador de WinGet de este paquete no se pudo leer completo.\nPor seguridad no se actualizará automáticamente.", false, true);

        // Exclusion lock.
        bool lockable = row.p.valid && row.st != RS::Queued && row.st != RS::Updating;
        float lk = ui.Anim(id + 3, ex ? 1.f : 0.f, 12.f);
        if (lk > 0.01f) ui.g.FillEllipse(lockR.x + 17, lockR.y + 17, 17 * (0.7f + 0.3f * lk), 17 * (0.7f + 0.3f * lk), WithAlpha(ui.pal.warn, 0.16f * lk));
        if (ui.IconButton(id + 4, lockR, ex ? Glyph::Lock : Glyph::Unlock, ex ? ui.pal.warn : ui.pal.textFaint, lockable,
                          ex ? L"Excluida de las actualizaciones. Pulsa para permitirla." : L"Excluir de futuras actualizaciones"))
            ToggleExclusion(row);

        if (row.st == RS::Updating) ui.Indeterminate({ r.x + 14, r.b() - 6, r.w - 28, 3 }, ui.pal.accent);
        (void)idx;
    }

    void ToggleExclusion(Row& row) {
        Settings::IdSet next = excluded_;
        bool nowEx = !IsExcluded(row.p.id);
        if (nowEx) next.insert(row.p.id); else next.erase(row.p.id);
        if (!Settings::SaveExclusions(next)) { Info(L"No se pudo guardar la lista de exclusiones en %LOCALAPPDATA%\\WindowsToolkit. No se ha cambiado nada.", true); return; }
        excluded_ = std::move(next);
        if (nowEx) row.selected = false;
    }

    void StartScan(bool thenUpdateAll) {
        if (Busy()) return;
        scan_ = ScanState::Scanning;
        info_.clear();
        std::thread([this, thenUpdateAll] {
            Updater::ScanResult r = Updater::Scan();
            Settings::IdSet ex = Settings::LoadExclusions();   // re-read the persistent list
            Host::Post([this, r, ex, thenUpdateAll] {
                excluded_ = ex;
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
                } else {
                    scan_ = ScanState::Error;
                    scanError_ = r.startError ? L"No se pudo ejecutar winget.exe (error " + std::to_wstring(r.startError) + L")."
                                              : Updater::DescribeExit(r.exitCode) + (r.lastLine.empty() ? L"" : L"\n" + r.lastLine);
                }
                if (thenUpdateAll && scan_ == ScanState::Ready) {
                    std::vector<size_t> idx;
                    for (size_t i = 0; i < rows_.size(); ++i)
                        if (rows_[i].p.valid && !IsExcluded(rows_[i].p.id)) idx.push_back(i);
                    if (rows_.empty()) Info(L"No hay actualizaciones disponibles.", false);
                    else if (idx.empty()) Info(L"No hay actualizaciones permitidas: todas las aplicaciones con actualización están excluidas o sin información suficiente.", true);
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
        updating_ = true; stop_ = false; info_.clear();
        std::vector<Updater::Package> pkgs;
        for (size_t i : idx) {
            // Final guard: never queue an excluded or unidentifiable package.
            if (!rows_[i].p.valid || IsExcluded(rows_[i].p.id)) continue;
            rows_[i].st = RS::Queued; rows_[i].msg.clear(); rows_[i].selected = false;
            pkgs.push_back(rows_[i].p);
        }
        std::thread([this, pkgs] {
            int ok = 0, fail = 0, skipped = 0;
            for (size_t k = 0; k < pkgs.size(); ++k) {
                const auto& p = pkgs[k];
                if (stop_) { skipped = (int)(pkgs.size() - k); break; }
                std::wstring id = p.id;
                Host::Post([this, id] { if (Row* r = Find(id)) { r->st = RS::Updating; r->msg = L"Actualizando aplicación..."; } });
                uint64_t last = 0;
                auto res = Updater::Upgrade(p, [&](const std::wstring& line) {
                    uint64_t now = GetTickCount64();
                    if (now - last < 150) return;
                    last = now;
                    Host::Post([this, id, line] { if (Row* r = Find(id)) r->msg = line; });
                });
                bool good = res.started && res.exitCode == 0;
                std::wstring msg = !res.started ? L"No se pudo ejecutar winget (error " + std::to_wstring(res.startError) + L")"
                                                : Updater::DescribeExit(res.exitCode);
                if (!good && !res.lastLine.empty()) msg += L"  \x00B7  " + res.lastLine;
                good ? ++ok : ++fail;
                Host::Post([this, id, good, msg] { if (Row* r = Find(id)) { r->st = good ? RS::Done : RS::Failed; r->msg = good ? L"Actualizada correctamente" : msg; } });
            }
            Host::Post([this, ok, fail, skipped] {
                updating_ = false;
                for (auto& r : rows_) if (r.st == RS::Queued) r.st = RS::Available;
                std::wstring s = std::to_wstring(ok) + (ok == 1 ? L" aplicación actualizada" : L" aplicaciones actualizadas");
                if (fail) s += L"  \x00B7  " + std::to_wstring(fail) + (fail == 1 ? L" fallida" : L" fallidas");
                if (skipped) s += L"  \x00B7  " + std::to_wstring(skipped) + L" sin procesar (detenido)";
                Info(s, fail > 0 || skipped > 0);
            });
        }).detach();
    }

    Row* Find(const std::wstring& id) {
        for (auto& r : rows_) if (r.p.id == id) return &r;
        return nullptr;
    }
};

}

std::unique_ptr<Page> MakeUpdaterPage() { return std::make_unique<UpdaterPage>(); }
