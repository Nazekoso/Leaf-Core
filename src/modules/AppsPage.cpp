#include "../core/Host.h"
#include "../core/Settings.h"
#include "../ui/Dialog.h"
#include "AppsEngine.h"
#include <set>
#include <thread>

// Aplicaciones: everything Windows lists as installed, with search, filters, sorting and details.
// Uninstalling always goes through the app's own uninstaller (or Windows Settings for Store apps)
// after a confirmation. Every "Para revisar" opens its explanation with what can be done: an entry
// whose app is gone can be taken out of the list, always with a copy to put it back, and the folder
// it left behind can go to the Recycle Bin if the user ticks it. Nothing is ever deleted for good.
namespace {

using Apps::InstalledApp;

enum class Filter { All, Review };
enum class Sort { Name, Publisher, Date, Size };

struct Item {
    InstalledApp a;
    uint64_t size = 0;           // EstimatedSize, or the folder size once measured
    bool measured = false;       // size comes from walking the install folder
    Apps::Review review;
    bool Marked() const { return Apps::Blocks(review); }
    // Its own uninstaller would fail, or take the good version with it: "Solucionar" instead.
    bool Broken() const { return review.why != Apps::Why::None && !(Apps::Options(a, review) & Apps::RunUninstaller); }
};
std::wstring g_solve;            // app asked for from another section, see ShowAppSolutions()

class AppsPage : public Page {
public:
    bool Busy() const override { return uninstalling_ || working_; }
    const wchar_t* BusyText() const override { return working_ ? L"Cambio en la lista de aplicaciones" : L"Desinstalación de una aplicación"; }
    bool OnEscape() override {
        if (!un_.empty()) { un_.clear(); return true; }
        if (!removeAsk_.empty()) { removeAsk_.clear(); return true; }
        if (fix_ >= 0) { CloseFix(); return true; }
        if (savedOpen_) { savedOpen_ = false; return true; }
        return false;
    }
    void OnShow() override {
        if (!g_solve.empty()) { again_ = std::move(g_solve); g_solve.clear(); failed_.insert(again_); if (!uninstalling_ && !working_) Load(); }
        else if (!loaded_ && !loading_) Load();
    }

    void Draw(Ui& ui, const RectF& area) override {
        const float pad = 36;
        const bool live = un_.empty() && fix_ < 0 && removeAsk_.empty() && !savedOpen_, idle = live && !loading_ && !uninstalling_ && !working_;
        RectF a{ area.x + pad, area.y + 8, area.w - 2 * pad, area.h - 8 - 24 };
        ui.g.Text(T(L"Aplicaciones"), { a.x, a.y, a.w - 80, 36 }, 26.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring sub = Subtitle();
        ui.g.Text(sub, { a.x, a.y + 36, a.w - 80, 20 }, 13.f, ui.pal.textFaint);
        ui.AccText(MakeId("ap-title"), { a.x, a.y, a.w - 80, 36 }, T(L"Aplicaciones"));
        ui.AccText(MakeId("ap-sub"), { a.x, a.y + 36, a.w - 80, 20 }, sub);
        if (ui.IconButton(MakeId("ap-refresh"), { a.r() - 40, a.y + 6, 40, 40 }, Glyph::Refresh, ui.pal.textDim, idle, T(L"Actualizar lista")))
            Load();
        {
            std::wstring l = Lang::Fmt(T(L"Entradas eliminadas ({0})"), { std::to_wstring(saved_.size()) });
            float lw = ui.g.MeasureText(l, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50, room = a.r() - 48 - lw;
            const bool wide = room > a.x + 16 + std::max(ui.g.MeasureText(sub, 13.f), ui.g.MeasureText(T(L"Aplicaciones"), 26.f, DWRITE_FONT_WEIGHT_SEMI_BOLD));
            if (wide ? ui.Button(MakeId("ap-saved"), { room, a.y + 8, lw, 36 }, l, BtnStyle::Secondary, live && !working_, Dlg::kUndo)
                     : ui.IconButton(MakeId("ap-saved"), { a.r() - 88, a.y + 6, 40, 40 }, Dlg::kUndo, ui.pal.textDim, live && !working_, l)) OpenSaved(ui);
        }
        if (!again_.empty() && !loading_ && live) {   // back to the dialog of one app, or the good news
            std::wstring key = std::move(again_); again_.clear();
            for (size_t i = 0; i < items_.size(); ++i) if (items_[i].a.Key() == key) {
                if (items_[i].Marked()) OpenFix(ui, i);
                else Info([n = items_[i].a.name] { return Lang::Fmt(T(L"{0}: comprobado, ya no hay nada que revisar."), { n }); }, false);
                break;
            }
        }

        // Two-column grid: the left column (search over sort, same width) starts at the list's left
        // edge, the right column (filter, refresh) ends at its right edge. Narrow: filter drops a row.
        const float ty = a.y + 70, bh = 36;
        std::vector<Ui::SegItem> filters = { { T(L"Todas"), 0 }, { T(L"Para revisar"), 0 } };
        std::vector<Ui::SegItem> sorts = { { T(L"Nombre"), 0 }, { T(L"Fabricante"), 0 }, { T(L"Fecha"), 0 }, { T(L"Tamaño"), 0 } };
        const float dirW = 36;
        float fw = ui.SegmentedWidth(filters), sortW = ui.SegmentedWidth(sorts) + 6 + dirW;
        float sw = std::min(sortW, a.w);
        bool oneRow = sw + 24 + fw <= a.w;
        if (ui.TextBox(MakeId("ap-search"), { a.x, ty, sw, bh }, query_, T(L"Buscar por nombre o fabricante"), T(L"Buscar aplicaciones"), live)) Refilter();
        float fy = oneRow ? ty : ty + bh + 8, fx = oneRow ? a.r() - fw : a.x;
        int f = ui.Segmented(MakeId("ap-filter"), fx, fy, bh, filters, (int)filter_, live);
        if (f >= 0 && f != (int)filter_) { filter_ = (Filter)f; Refilter(); }

        float sy = fy + bh + 10;
        const float sx0 = a.x;
        float segW = 0;
        int s = ui.Segmented(MakeId("ap-sort"), sx0, sy, bh, sorts, (int)sort_, live, &segW);
        if (s >= 0) {
            if (s == (int)sort_) desc_ = !desc_;
            else { sort_ = (Sort)s; desc_ = sort_ == Sort::Date || sort_ == Sort::Size; }   // newest / largest first
            Refilter();
        }
        ui.AccHelp(T(L"Ordenar por"));
        RectF dirR{ sx0 + sw - dirW, sy, dirW, bh };   // framed like the selector beside it: both rows end on the same edge
        ui.g.FillRound(dirR, 10, ui.pal.surface);
        ui.g.StrokeRound(dirR, 10, ui.pal.stroke);
        if (ui.IconButton(MakeId("ap-dir"), dirR, desc_ ? Glyph::SortDown : Glyph::SortUp, ui.pal.textDim, live,
                          T(desc_ ? L"Orden descendente" : L"Orden ascendente"))) { desc_ = !desc_; Refilter(); }
        if (measuring_) {   // right column, ending at the filter's right edge
            float tw = ui.g.MeasureText(T(L"Midiendo carpetas..."), 12.f), mx = a.r() - tw - 22;
            if (mx > sx0 + sw + 24) {
                ui.Spinner(mx + 8, sy + bh / 2, 6, ui.pal.accent, 1.5f);
                ui.g.Text(T(L"Midiendo carpetas..."), { mx + 22, sy, tw + 2, bh }, 12.f, ui.pal.textFaint);
            }
        }

        float listTop = sy + bh + 14;
        if (note_.Draw(ui, "ap-info", { a.x, listTop, a.w, 40 }, live && !working_)) listTop += 50;
        std::vector<Item> dead;   // several entries of apps that are gone: all of them in one go
        for (auto& it : items_) if (it.Marked() && it.review.removable && it.review.why != Apps::Why::OtherVersion && !Locked(it.a)) dead.push_back(it);
        if (dead.size() > 1) {
            if (Dlg::Bulk(ui, "ap-dead", { a.x, listTop, a.w, 44 }, Lang::Fmt(T(L"{0} aplicaciones ya no tienen un desinstalador que funcione."), { std::to_wstring(dead.size()) }), T(L"Quitar todas de la lista"), idle))
                AskRemove(ui, dead);
            listTop += 54;
        }
        RectF list{ a.x, listTop, a.w, a.b() - listTop };
        if (loading_ && items_.empty()) DrawLoading(ui, list);
        else if (view_.empty()) Empty(ui, list);
        else DrawList(ui, list, live);

        if (!un_.empty()) DrawConfirm(ui, area);
        else if (!removeAsk_.empty()) DrawRemoveConfirm(ui, area);
        else if (fix_ >= 0) DrawFix(ui, area);
        else if (savedOpen_) DrawSaved(ui, area);
    }

private:
    std::vector<Item> items_;
    std::vector<size_t> view_;        // indices into items_, filtered and sorted
    std::wstring query_;
    Filter filter_ = Filter::All;
    Sort sort_ = Sort::Name;
    bool desc_ = false;
    bool loaded_ = false, loading_ = false, measuring_ = false, uninstalling_ = false, working_ = false;
    int gen_ = 0;                     // list generation: results of an older load are dropped
    std::shared_ptr<std::atomic<bool>> stopMeasure_;
    Dlg::Notice note_;
    float scrollTarget_ = 0;
    int listSeq_ = 0;
    std::vector<InstalledApp> un_;    // the app (one or none) whose uninstaller awaits confirmation
    int fix_ = -1;                    // index into items_ whose warning is explained
    std::vector<Item> removeAsk_;     // entries whose removal awaits confirmation
    Dlg::Tick tick_;                  // its "also the folder" box
    std::vector<Apps::Saved> saved_;  // copies of the removed ones
    bool savedOpen_ = false;
    float fixScroll_ = 0, removeScroll_ = 0, savedScroll_ = 0;
    std::set<std::wstring> failed_;   // apps whose uninstaller could not be opened
    std::wstring again_;              // app whose dialog opens after reading the list
    std::shared_ptr<std::atomic<bool>> stopFolder_;   // the check of the folder behind the dialog
    Apps::FolderCheck folder_;
    bool folderReady_ = false;
    std::wstring busyKey_;            // the app whose uninstaller is open
    float btnW_ = 0;                  // one width for every row action, so columns line up

    using Go = std::function<void(Ui&)>;
    void Info(LazyText s, bool warn, LazyText button = {}, wchar_t icon = 0, Go go = {}) { note_.Set(std::move(s), warn, std::move(button), icon, std::move(go)); }
    void InfoReload(LazyText s) { Info(std::move(s), true, Lazy(L"Actualizar lista"), Glyph::Refresh, [this](Ui&) { Load(); }); }
    static bool Locked(const InstalledApp& a) { return a.root == HKEY_LOCAL_MACHINE && !Host::IsAdmin(); }   // installed for everybody
    static std::wstring Joined(const std::wstring& a, const std::wstring& b) { return a.empty() ? b : b.empty() ? a : a + L"  \x00B7  " + b; }
    static std::wstring About(const InstalledApp& a) { return Joined(a.publisher, a.version); }

    void OpenSaved(Ui& ui) { savedOpen_ = true; saved_ = Apps::ListSaved(); Dlg::Open(ui, "ap-sv", savedScroll_); }
    void AskUninstall(Ui& ui, const InstalledApp& a) { un_ = { a }; ui.AnimSet(MakeId("ap-cf-in"), 0.f); ui.SetFocus(MakeId("ap-cf-no"), true); }
    void CheckFolder(const Item& it) {
        folder_ = {}; folderReady_ = true;
        if (stopFolder_) *stopFolder_ = true;
        if (!(Apps::Options(it.a, it.review) & Apps::TakeOut) || it.a.location.empty()) return;
        folderReady_ = false;
        auto stop = stopFolder_ = std::make_shared<std::atomic<bool>>(false);
        std::thread([this, stop, a = it.a] {
            Apps::FolderCheck c = Apps::CheckFolder(a, stop.get());
            Host::Post([this, stop, c] { if (stop == stopFolder_ && !*stop) { folder_ = c; folderReady_ = true; } });
        }).detach();
    }
    void OpenFix(Ui& ui, size_t i) { fix_ = (int)i; Dlg::Open(ui, "ap-fx", fixScroll_); CheckFolder(items_[i]); }
    void CloseFix() { fix_ = -1; if (stopFolder_) *stopFolder_ = true; }

    std::wstring Subtitle() const {
        if (loading_ && items_.empty()) return T(L"Leyendo las aplicaciones instaladas...");
        uint64_t total = 0; int review = 0;
        for (auto& it : items_) { total += it.size; if (it.Marked()) ++review; }
        std::wstring s = std::to_wstring(items_.size()) + T(items_.size() == 1 ? L" aplicación instalada" : L" aplicaciones instaladas");
        if (total) s += L"  \x00B7  " + Lang::Fmt(T(L"{0} en disco"), { FormatBytes(total) });
        if (review) s += L"  \x00B7  " + std::to_wstring(review) + T(L" para revisar");
        if (view_.size() != items_.size() && !items_.empty()) s += L"  \x00B7  " + Lang::Fmt(T(L"{0} mostradas"), { std::to_wstring(view_.size()) });
        return s;
    }

    static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
    static std::wstring DateText(int d) {
        if (!d) return L"";
        SYSTEMTIME st{}; st.wYear = (WORD)(d / 10000); st.wMonth = (WORD)(d / 100 % 100); st.wDay = (WORD)(d % 100);
        wchar_t b[64];   // Windows' short date format for the user's region
        if (GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, b, 64, nullptr)) return b;
        swprintf_s(b, L"%02d/%02d/%04d", st.wDay, st.wMonth, st.wYear);
        return b;
    }
    std::wstring SizeText(const Item& it) const { return it.size ? (it.measured ? L"\x2248 " : L"") + FormatBytes(it.size) : L""; }

    void Load() {
        loading_ = true; note_.Clear();
        if (stopMeasure_) *stopMeasure_ = true;
        int gen = ++gen_;
        std::thread([this, gen, failed = failed_] {
            std::vector<InstalledApp> reg = Updater::ListInstalled(), store = Apps::ListStoreApps();
            std::vector<InstalledApp> all = reg;
            all.insert(all.end(), store.begin(), store.end());
            std::vector<Item> items;
            for (auto& a : all) {
                Item it; it.a = a; it.size = a.size;
                if (!a.store) it.review = Apps::Inspect(a, all, failed.count(a.Key()) != 0);
                items.push_back(std::move(it));
            }
            std::vector<Apps::Saved> saved = Apps::ListSaved();
            Host::Post([this, gen, items = std::move(items), saved = std::move(saved)]() mutable {
                if (gen != gen_) return;
                const std::wstring open = fix_ >= 0 && fix_ < (int)items_.size() ? items_[fix_].a.Key() : L"";
                items_ = std::move(items); saved_ = std::move(saved);
                loading_ = false; loaded_ = true;
                // A dialog opened while the list was being read stays, unless its app is gone or fine now.
                auto at = [this](const std::wstring& key) { int i = (int)items_.size() - 1; while (i >= 0 && items_[i].a.Key() != key) --i; return i; };
                if (const int i = open.empty() ? -1 : at(open); i >= 0 && items_[i].review.why != Apps::Why::None) fix_ = i; else if (fix_ >= 0) CloseFix();
                if (!un_.empty() && at(un_[0].Key()) < 0) un_.clear();
                for (auto& x : removeAsk_) if (at(x.a.Key()) < 0) { removeAsk_.clear(); break; }   // the rest is checked again before acting
                Refilter();
                Host::Announce(Subtitle());
                Measure(gen);
            });
        }).detach();
    }

    // Folder sizes for entries that do not record one, one at a time in the background.
    void Measure(int gen) {
        std::vector<std::pair<size_t, std::wstring>> todo;
        for (size_t i = 0; i < items_.size(); ++i)
            if (!items_[i].size && !items_[i].a.location.empty()) todo.emplace_back(i, items_[i].a.location);
        if (todo.empty()) return;
        auto stop = std::make_shared<std::atomic<bool>>(false);
        stopMeasure_ = stop;
        measuring_ = true;
        std::thread([this, gen, todo, stop] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            for (auto& [i, dir] : todo) {
                if (*stop) break;
                uint64_t b = 0;
                if (Apps::FolderSize(dir, b, stop.get()) && b)
                    Host::Post([this, gen, i = i, b] { if (gen == gen_ && i < items_.size()) { items_[i].size = b; items_[i].measured = true; } });
            }
            Host::Post([this, gen] { if (gen == gen_) { measuring_ = false; if (sort_ == Sort::Size) Refilter(); } });
        }).detach();
    }

    void Refilter() {
        view_.clear();
        std::wstring q = Lower(query_);
        while (!q.empty() && q.back() == L' ') q.pop_back();
        for (size_t i = 0; i < items_.size(); ++i) {
            const Item& it = items_[i];
            if (filter_ == Filter::Review && !it.Marked()) continue;
            if (!q.empty() && Lower(it.a.name).find(q) == std::wstring::npos && Lower(it.a.publisher).find(q) == std::wstring::npos) continue;
            view_.push_back(i);
        }
        auto byName = [&](size_t x, size_t y) { return _wcsicmp(items_[x].a.name.c_str(), items_[y].a.name.c_str()) < 0; };
        std::stable_sort(view_.begin(), view_.end(), [&](size_t x, size_t y) {
            const Item &a = items_[x], &b = items_[y];
            int c = 0;
            switch (sort_) {
            case Sort::Name: c = _wcsicmp(a.a.name.c_str(), b.a.name.c_str()); break;
            case Sort::Publisher:   // apps without a publisher go last either way
                if (a.a.publisher.empty() != b.a.publisher.empty()) return b.a.publisher.empty();
                c = _wcsicmp(a.a.publisher.c_str(), b.a.publisher.c_str()); break;
            case Sort::Date: if (!a.a.date != !b.a.date) return b.a.date == 0; c = a.a.date < b.a.date ? -1 : a.a.date > b.a.date; break;
            case Sort::Size: if (!a.size != !b.size) return b.size == 0; c = a.size < b.size ? -1 : a.size > b.size; break;
            }
            if (c) return desc_ ? c > 0 : c < 0;
            return byName(x, y);
        });
        ++listSeq_;
        scrollTarget_ = 0;
    }

    void DrawLoading(Ui& ui, const RectF& list) {
        ui.Spinner(list.x + 12, list.y + 14, 8, ui.pal.accent, 2.f);
        ui.g.Text(T(L"Leyendo las aplicaciones instaladas..."), { list.x + 30, list.y + 2, 400, 24 }, 13.f, ui.pal.textDim);
        float y = list.y + 38;
        for (int i = 0; i < 6 && y + 60 < list.b(); ++i, y += 68) {
            RectF r{ list.x, y, list.w, 60 };
            ui.g.FillRound(r, 12, ui.pal.surface);
            ui.g.FillEllipse(r.x + 30, r.y + 30, 16, 16, WithAlpha(ui.pal.textFaint, 0.12f));
            ui.g.FillRound({ r.x + 60, r.y + 16, 180, 11 }, 5, WithAlpha(ui.pal.textFaint, 0.14f));
            ui.g.FillRound({ r.x + 60, r.y + 34, 120, 9 }, 4, WithAlpha(ui.pal.textFaint, 0.10f));
        }
        ui.KeepAnimating();
    }

    void Empty(Ui& ui, const RectF& list) {
        bool none = items_.empty();
        std::wstring title = T(none ? L"No se encontraron aplicaciones" : L"Ninguna aplicación coincide");
        std::wstring body = T(none ? L"Windows no ha devuelto ninguna aplicación instalada." : L"Prueba con otra búsqueda u otro filtro.");
        float t = ui.Anim(MakeId("ap-empty", listSeq_), 1.f, 7.f);
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        float cw = std::min(480.f, list.w);
        RectF c{ list.x + list.w / 2 - cw / 2, list.y + 30 + 10 * (1 - t), cw, 150 };
        ui.Card(c, 16, 0);
        ui.g.Icon(none ? Glyph::Apps : Glyph::Search, { c.x, c.y + 22, c.w, 40 }, 26.f, ui.pal.accent);
        ui.g.Text(title, { c.x + 20, c.y + 72, c.w - 40, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        ui.g.Text(body, { c.x + 30, c.y + 100, c.w - 60, 36 }, 12.5f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, false, true);
        ui.AccText(MakeId("ap-empty-t"), c, title);
        ui.AccHelp(body);
        ui.g.SetOpacity(o);
    }

    void DrawList(Ui& ui, const RectF& list, bool live) {
        const float rh = 66, gap = 8;
        // Every row shares the same column grid: the action buttons take the width of the widest
        // label any row can show, and a row without a button leaves its slot empty.
        btnW_ = 50 + std::max({ ui.g.MeasureText(T(L"Ubicación"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD),
                                ui.g.MeasureText(T(L"Desinstalar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD),
                                ui.g.MeasureText(T(L"Solucionar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD),
                                ui.g.MeasureText(T(L"Configuración"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) });
        float content = view_.size() * (rh + gap);
        float maxScroll = std::max(0.f, content - list.h);
        if (live && ui.Hover(list)) scrollTarget_ -= ui.wheel * 120.f;
        scrollTarget_ = std::clamp(scrollTarget_, 0.f, maxScroll);
        float scroll = ui.Anim(MakeId("ap-scroll"), scrollTarget_, 16.f);
        ui.BeginList(list, scroll, maxScroll);
        Id focusBefore = ui.Focused();
        float focusRow = -1;
        for (size_t k = 0; k < view_.size(); ++k) {
            float y = list.y + k * (rh + gap) - scroll;
            bool visible = y + rh > list.y - 200 && y < list.b() + 200;
            // Every row registers its widgets (Tab and Narrator reach them); far rows skip drawing.
            float e = visible ? ui.Anim(MakeId("ap-row-in", (uint64_t)listSeq_ * 65536 + k), 1.f, std::max(4.f, 12.f - k * 0.6f)) : 1.f;
            float o = ui.g.Opacity(); ui.g.SetOpacity(o * e);
            size_t before = ui.acc.size();
            DrawRow(ui, view_[k], { list.x + 16 * (1 - e), y, list.w, rh }, live, visible);
            for (size_t n = before; n < ui.acc.size(); ++n) if (ui.acc[n].id == focusBefore) focusRow = (float)k;
            ui.g.SetOpacity(o);
        }
        ui.EndList();
        if (focusRow >= 0) scrollTarget_ = Ui::Reveal(scrollTarget_, focusRow * (rh + gap), rh, list.h, maxScroll);
    }

    bool CanUninstall(const Item& it) const { return !it.a.essential && (it.a.store || !it.a.uninstall.empty()); }

    std::wstring Details(const Item& it) const {
        std::wstring d;
        auto add = [&](const wchar_t* pat, const std::wstring& v) { if (!v.empty()) { if (!d.empty()) d += L" "; d += Lang::Fmt(T(pat), { v }); } };
        add(L"Fabricante {0}.", it.a.publisher);
        add(L"Versión instalada {0}.", it.a.version);
        add(L"Instalada el {0}.", DateText(it.a.date));
        add(L"Tamaño {0}.", SizeText(it));
        add(L"Ubicación {0}.", it.a.location);
        if (it.a.store) d += std::wstring(L" ") + T(L"Aplicación de Microsoft Store.");
        if (it.a.essential) d += std::wstring(L" ") + T(L"Componente de Windows: Leaf Core no lo desinstala.");
        if (it.review.text) d += L" " + Lang::Fmt(T(L"Para revisar: {0}"), { T(it.review.text) });
        return d;
    }

    void DrawRow(Ui& ui, size_t idx, const RectF& r, bool live, bool visible) {
        Item& it = items_[idx];
        Id id = MakeId(it.a.Key() + it.a.subkey, 0xA995);
        bool idle = live && !uninstalling_ && !working_ && !Updater::UninstallRunning();
        bool hov = visible && live && ui.Hover(r);
        bool busyRow = uninstalling_ && busyKey_ == it.a.Key();
        const bool review = filter_ == Filter::Review && it.Marked(), broken = it.Broken();
        if (visible) {
            float h = ui.Anim(id, hov ? 1.f : 0.f, 14.f);
            ui.Card(r, 12, h * 0.8f);
            if (it.Marked()) ui.g.FillRound(r, 12, WithAlpha(ui.pal.warn, 0.05f));
        }
        ui.AccText(id + 1, { r.x, r.y, r.w * 0.4f, r.h }, it.a.name);
        ui.AccHelp(Details(it));

        // Actions: Ubicación, then Desinstalar (or Configuración for Store apps).
        const wchar_t* lDel = T(broken ? L"Solucionar" : it.a.store ? L"Configuración" : L"Desinstalar");
        const wchar_t gDel = broken ? Glyph::Repair : it.a.store ? Glyph::Gear : Glyph::Delete;
        const float wLoc = btnW_, wDel = btnW_;
        bool labels = r.w - (wLoc + wDel + 8) - 14 >= 520;
        float actW = labels ? wLoc + wDel + 8 : 34 * 2 + 4;
        float ax0 = r.r() - 14 - actW, by = r.y + r.h / 2 - (labels ? 16.f : 17.f);
        bool hasLoc = !it.a.location.empty();
        bool canDel = (broken || CanUninstall(it)) && idle;
        bool cLoc, cDel = false;
        std::wstring locName = Lang::Fmt(T(L"Abrir la ubicación de {0}"), { it.a.name });
        std::wstring delName = Lang::Fmt(T(broken ? L"Solucionar {0}" : it.a.store ? L"Abrir Configuración para desinstalar {0}" : L"Desinstalar {0}"), { it.a.name });
        if (labels) {
            cLoc = ui.Button(id + 10, { ax0, by, wLoc, 32 }, T(L"Ubicación"), BtnStyle::Secondary, hasLoc && live, Glyph::OpenFolder);
            ui.acc.back().name = locName;
        } else cLoc = ui.IconButton(id + 10, { ax0, by, 34, 34 }, Glyph::OpenFolder, ui.pal.textDim, hasLoc && live, locName);
        ui.acc.back().help = hasLoc ? it.a.location : T(L"Windows no tiene registrada la carpeta de esta aplicación.");
        if (!it.a.essential) {
            if (labels) {
                cDel = ui.Button(id + 13, { ax0 + wLoc + 8, by, wDel, 32 }, lDel, broken ? BtnStyle::Primary : review ? BtnStyle::Danger : BtnStyle::Secondary, canDel, gDel);
                ui.acc.back().name = delName;
            } else cDel = ui.IconButton(id + 13, { ax0 + 38, by, 34, 34 }, gDel, broken ? ui.pal.accent : review ? ui.pal.err : ui.pal.textDim, canDel, delName);
            if (broken) ui.AccHelp(T(it.review.text));
            else if (it.a.store) ui.AccHelp(T(L"Las aplicaciones de Microsoft Store se desinstalan desde Configuración de Windows."));
            else if (it.a.uninstall.empty()) ui.AccHelp(T(L"La aplicación no tiene un desinstalador registrado."));
        }
        if (cLoc && !Apps::OpenFolder(it.a.location)) {
            LazyText m = Lazy(L"La carpeta registrada para esta aplicación ya no existe.");
            if (it.review.why != Apps::Why::None) Info(m, true, Lazy(L"Ver soluciones"), Glyph::Forward, [this, k = it.a.Key()](Ui& ui) { for (size_t i = 0; i < items_.size(); ++i) if (items_[i].a.Key() == k) { OpenFix(ui, i); break; } });
            else InfoReload(m);
        }
        if (cDel) { if (broken) OpenFix(ui, idx); else AskUninstall(ui, it.a); }
        if (!visible && it.review.why == Apps::Why::None) return;   // a marked one keeps its tag within reach of Tab and Narrator

        // Monogram, name, then publisher and version (or the current operation).
        D2D1_COLOR_F tints[4] = { ui.pal.accent, ui.pal.accent2, ui.pal.accent3, ui.pal.ok };
        D2D1_COLOR_F tint = tints[MakeId(it.a.name) % 4];
        float cx = r.x + 30, cy = r.y + r.h / 2;
        ui.g.FillEllipse(cx, cy, 17, 17, WithAlpha(tint, 0.18f));
        if (it.a.store) ui.g.Icon(Glyph::Store, { cx - 17, cy - 17, 34, 34 }, 14.f, tint);
        else ui.g.Text(std::wstring(1, it.a.name.empty() ? L'?' : (wchar_t)towupper(it.a.name[0])), { cx - 17, cy - 17, 34, 34 }, 14.f, tint, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);

        // Columns from the right: tag, size, date (dropped first when narrow).
        float tagW = 118, sizeW = 84, dateW = 86;
        float right = ax0 - 10;
        float xTag = right - tagW;
        bool showDate = xTag - sizeW - dateW - 20 - (r.x + 58) >= 200;
        float xSize = xTag - 10 - sizeW, xDate = showDate ? xSize - 10 - dateW : xSize;
        float tx = r.x + 58, nameW = std::max(60.f, xDate - 10 - tx);
        ui.g.Text(it.a.name, { tx, r.y + 13, nameW, 20 }, 14.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        std::wstring line2 = busyRow ? std::wstring(T(L"Desinstalador abierto: sigue sus pasos para terminar."))
                           : it.a.publisher.empty() ? it.a.version : it.a.version.empty() ? it.a.publisher : it.a.publisher + L"  \x00B7  " + it.a.version;
        if (review && !busyRow) {   // Para revisar: why it is listed, in place of publisher/version
            ui.g.Icon(Glyph::Warning, { tx, r.y + 35, 14, 18 }, 11.f, ui.pal.warn);
            ui.g.Text(T(it.review.text), { tx + 18, r.y + 35, nameW - 18, 18 }, 12.f, ui.pal.warn);
            if (hov && ui.Hover({ tx, r.y + 33, nameW, 22 })) ui.ShowTip(id + 9, { tx, r.y + 33, std::min(nameW, ui.g.MeasureText(T(it.review.text), 12.f) + 18), 22 }, T(it.review.text));
        } else ui.g.Text(line2, { tx, r.y + 35, nameW, 18 }, 12.f, busyRow ? ui.pal.textDim : ui.pal.textFaint);
        if (showDate) ui.g.Text(DateText(it.a.date), { xDate, r.y, dateW, r.h }, 12.f, ui.pal.textDim);
        ui.g.Text(SizeText(it), { xSize, r.y, sizeW, r.h }, 12.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);

        std::wstring tag; D2D1_COLOR_F tc = ui.pal.textFaint;
        if (busyRow) { tag = T(L"Desinstalando"); tc = ui.pal.accent2; }
        else if (it.a.essential) { tag = T(L"Sistema"); tc = ui.pal.textFaint; }
        else if (it.review.why != Apps::Why::None) { tag = T(it.review.reviewed ? L"Revisada" : L"Para revisar"); tc = it.review.reviewed ? ui.pal.textDim : ui.pal.warn; }
        else if (it.a.store) { tag = T(L"Store"); tc = ui.pal.accent; }
        const RectF slot{ xTag, r.y, tagW, r.h };
        if (it.review.why != Apps::Why::None && !busyRow && !it.a.essential) {   // the tag is the way to the explanation and its options
            if (Dlg::Tag(ui, id + 20, slot, tag, tc, Lang::Fmt(T(L"Opciones para {0}"), { it.a.name }), T(it.review.text), idle)) OpenFix(ui, idx);
        } else if (!tag.empty()) {
            float pw = std::min(tagW, ui.g.MeasureText(tag, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22);
            RectF pr{ slot.r() - pw, r.y + r.h / 2 - 11, pw, 22 };
            ui.Pill(pr, tag, tc);
            if (hov && it.a.essential && ui.Hover(pr)) ui.ShowTip(id + 7, pr, T(L"Componente de Windows: Leaf Core no lo desinstala."));
        }
        if (live && hovLoc(ui, it, ax0, by, labels, wLoc)) ui.ShowTip(id + 8, { ax0, by, labels ? wLoc : 34.f, 34 }, it.a.location);
        if (busyRow) ui.Indeterminate({ r.x + 14, r.b() - 6, r.w - 28, 3 }, ui.pal.accent);
    }

    static bool hovLoc(Ui& ui, const Item& it, float x, float y, bool labels, float w) {
        return !it.a.location.empty() && ui.Hover({ x, y, labels ? w : 34.f, 34 });
    }

    // What the warning of an app means, its data and everything that can be done about it.
    void DrawFix(Ui& ui, const RectF& area) {
        if (fix_ >= (int)items_.size() || items_[fix_].review.why == Apps::Why::None) { CloseFix(); return; }
        Item& it = items_[fix_];
        const InstalledApp& a = it.a;
        const Apps::Review& v = it.review;
        const int can = Apps::Options(a, v);
        const bool elevate = (can & Apps::TakeOut) && Locked(a), idle = !working_ && !uninstalling_ && !Updater::UninstallRunning();
        enum { Close, Elevate, Out, Other, Start, Review, Again, Device, Folder, Version = 100 };
        std::vector<Dlg::Line> ls{ { L"", T(v.text), true }, { L"", T(Apps::Help(v.why, v)) } };
        std::vector<InstalledApp> each;
        if (v.why == Apps::Why::OtherVersion) {   // every version with its own way out, the one of this row first
            each = { a }; each.insert(each.end(), v.versions.begin(), v.versions.end());
            for (size_t i = 0; i < each.size(); ++i) {
                auto& x = each[i]; const Item* own = nullptr;
                for (auto& o : items_) if (o.a.Key() == x.Key()) own = &o;
                const bool bad = own && own != &it && own->Broken(), old = v.leftover && !i;   // the leftover goes with "Quitar de la lista"
                ls.push_back({ Joined(Joined(x.name, x.version.empty() ? L"" : Lang::Fmt(T(L"versión {0}"), { x.version })), x.date ? Lang::Fmt(T(L"instalada el {0}"), { DateText(x.date) }) : L""),
                               x.location.empty() ? std::wstring(T(L"Windows no tiene registrada la carpeta de esta aplicación.")) : x.location, false, false,
                               old || (!bad && x.uninstall.empty()) ? -1 : Version + (int)i, T(bad ? L"Solucionar" : L"Desinstalar"), bad ? Glyph::Repair : Glyph::Delete, idle });
            }
        } else if (can & Apps::TakeOut) {
            if (!folderReady_) ls.push_back({ T(L"Su carpeta"), T(L"Comprobando su carpeta...") });
            else if (folder_.state != Apps::FolderState::None) {
                ls.push_back({ T(L"Su carpeta sigue en el disco"), a.location + (folder_.bytes ? L" (" + FormatBytes(folder_.bytes) + L")" : L""), true, false, Folder, T(L"Abrir carpeta"), Glyph::OpenFolder });
                ls.push_back({ L"", T(L"Puede que la aplicación todavía funcione: mira dentro antes de quitarla.") + std::wstring(L" ") +
                               (Apps::Help(folder_.state) ? Lang::Fmt(T(Apps::Help(folder_.state)), { folder_.who }) : std::wstring(T(L"Si ya no la quieres, al quitarla de la lista podrás enviar también su carpeta a la Papelera."))) });
            } else if (!a.location.empty()) ls.push_back({ T(L"Su carpeta"), a.location + L"  \x00B7  " + T(L"ya no existe") });
        } else if (!a.location.empty()) ls.push_back({ T(L"Su carpeta"), a.location, false, false, v.why == Apps::Why::NoFolder ? -1 : Folder, T(L"Abrir carpeta"), Glyph::OpenFolder });
        if (!v.other.empty()) ls.push_back({ T(L"Desinstalador que sí funciona"), v.other, false, true });
        if (!a.uninstall.empty()) ls.push_back({ T(L"Comando para desinstalar"), a.uninstall, false, true });
        ls.push_back({ T(L"Dónde está la entrada"), Apps::Where(a), false, true });
        if (v.security) ls.push_back({ L"", T(L"Atención: parece de un programa de seguridad. Comprueba que ya no lo usas antes de cambiar nada."), true });
        if (elevate) ls.push_back({ L"", T(L"Esta entrada es de todo el equipo: para cambiarla, Leaf Core tiene que abrirse como administrador."), true });

        const bool changes = can & (Apps::TakeOut | Apps::UseOther);
        std::vector<Dlg::Act> acts{ { Close, T(changes ? L"Cancelar" : L"Cerrar") } };
        if (can & Apps::MarkReviewed) acts.push_back({ Review, T(v.reviewed ? L"Quitar la marca" : L"Marcar como revisada"), BtnStyle::Secondary, Glyph::Check, "mark" });
        if ((can & Apps::CheckAgain) || folder_.state == Apps::FolderState::InUse) acts.push_back({ Again, T(L"Comprobar de nuevo"), BtnStyle::Secondary, Glyph::Refresh, "again" });
        if (can & Apps::DeviceManager) acts.push_back({ Device, T(L"Administrador de dispositivos"), BtnStyle::Secondary, Glyph::Gear, "dev" });
        if ((can & Apps::RunUninstaller) && v.why != Apps::Why::OtherVersion) acts.push_back({ Start, T(L"Desinstalar"), BtnStyle::Danger, Glyph::Delete, "run", idle });
        if (can & Apps::UseOther) acts.push_back({ Other, T(L"Desinstalar con el otro"), BtnStyle::Danger, Glyph::Delete, "other", idle });
        if (elevate) acts.push_back({ Elevate, T(L"Reiniciar como administrador"), BtnStyle::Primary, Glyph::Shield, "elev" });
        else if (can & Apps::TakeOut) acts.push_back({ Out, T(L"Quitar de la lista"), BtnStyle::Danger, Glyph::Delete, "del", idle });
        const int hit = Dlg::Explain(ui, area, "ap-fx", changes ? Glyph::Repair : Glyph::Warning, a.name, About(a), ls, acts, fixScroll_);
        if (hit >= Version) {
            InstalledApp x = each[hit - Version];
            for (size_t i = 0; i < items_.size(); ++i) if (items_[i].a.Key() == x.Key() && &items_[i] != &it && items_[i].Broken()) { OpenFix(ui, i); return; }
            CloseFix(); AskUninstall(ui, x);
            return;
        }
        switch (hit) {
        case Close: CloseFix(); break;
        case Elevate: Host::RestartAsAdmin(PageApps); break;
        case Out: { std::vector<Item> one{ it }; fix_ = -1; AskRemove(ui, one); break; }   // the check of its folder goes on
        case Other: { InstalledApp x = a; x.uninstall = v.other; CloseFix(); AskUninstall(ui, x); break; }
        case Start: { InstalledApp x = a; CloseFix(); AskUninstall(ui, x); break; }
        case Device: Dlg::Launch(L"devmgmt.msc"); break;
        case Folder: if (!Apps::OpenFolder(a.location)) { again_ = a.Key(); CloseFix(); Load(); } break;
        case Again: again_ = a.Key(); failed_.erase(again_); CloseFix(); Load(); break;
        case Review: {
            CloseFix();
            const std::wstring n = a.name;
            if (!Apps::SetReviewed(a, it.review, !v.reviewed)) Info(Lazy(L"No se pudo guardar la preferencia."), true, Lazy(L"Abrir su carpeta"), Glyph::OpenFolder, [](Ui&) { Dlg::Launch(Settings::Dir()); });
            else if (v.reviewed) Info([n] { return Lang::Fmt(T(L"{0} queda como revisada. Volverá a avisar si algo cambia."), { n }); }, false);
            else Info([n] { return Lang::Fmt(T(L"{0} vuelve a estar para revisar."), { n }); }, false);
            Refilter();
            break;
        }
        }
    }

    void AskRemove(Ui& ui, const std::vector<Item>& list) { removeAsk_ = list; tick_ = {}; Dlg::Open(ui, "ap-rm", removeScroll_); }

    void DrawRemoveConfirm(Ui& ui, const RectF& area) {
        const size_t n = removeAsk_.size();
        const Item& first = removeAsk_[0];
        std::wstring title = n == 1 ? Lang::Fmt(T(L"¿Quitar {0} de la lista?"), { first.a.name }) : Lang::Fmt(T(L"¿Quitar {0} aplicaciones de la lista?"), { std::to_wstring(n) });
        std::wstring sub = n == 1 ? About(first.a) : std::wstring(T(L"Ya no tienen un desinstalador que funcione."));
        std::wstring body = T(L"Se borra solo su entrada en la lista de aplicaciones de Windows: ningún archivo ni ninguna otra clave. Leaf Core guarda antes una copia, y podrás restaurarla en «Entradas eliminadas».");
        for (auto& x : removeAsk_) if (x.review.security) { body += L"\n\n" + (n > 1 ? x.a.name + L". " : std::wstring()) + T(L"Atención: parece de un programa de seguridad. Comprueba que ya no lo usas antes de cambiar nada."); break; }
        std::vector<Dlg::Row> rows;
        for (auto& x : removeAsk_) { std::wstring w = Apps::Where(x.a); rows.push_back({ Joined(x.a.name, x.a.version), w, w }); }
        // The folder: only for one app, and only when every check says that it belongs to it alone.
        tick_.shown = false; tick_.note.clear();
        if (n == 1 && first.review.why != Apps::Why::OtherVersion) {
            if (!folderReady_) tick_.note = T(L"Comprobando su carpeta...");
            else if (folder_.state == Apps::FolderState::Ok) {
                tick_.shown = true;
                tick_.label = T(L"Enviar también su carpeta a la Papelera");
                tick_.note = first.a.location + L" (" + FormatBytes(folder_.bytes) + L"). " + T(L"Puede contener partidas guardadas o archivos personales: ábrela antes si tienes dudas.");
            } else if (folder_.state != Apps::FolderState::None) tick_.note = T(L"Su carpeta se queda donde está.") + std::wstring(L" ") + Lang::Fmt(T(Apps::Help(folder_.state)), { folder_.who });
        } else if (n > 1) tick_.note = T(L"Si alguna conserva su carpeta, se queda donde está.");
        const int r = Dlg::Ask(ui, area, "ap-rm", title, sub, body, rows, T(L"Quitar"), removeScroll_, &tick_);
        if (r < 0) return;
        std::vector<Item> l = std::move(removeAsk_); removeAsk_.clear();
        const bool also = r && tick_.shown && tick_.on;
        if (stopFolder_) *stopFolder_ = true;
        if (r) Remove(std::move(l), also);
    }

    void DrawSaved(Ui& ui, const RectF& area) {
        std::vector<Dlg::Row> rows;
        for (auto& s : saved_) { std::wstring w = Apps::Where(s.a); rows.push_back({ Joined(s.a.name, s.a.version), s.when + L"  \x00B7  " + w, w, !Locked(s.a) }); }
        const int r = Dlg::Saved(ui, area, "ap-sv", rows, !working_ && !uninstalling_, savedScroll_);
        if (r == Dlg::Elevate) Host::RestartAsAdmin(PageApps);
        else if (r != Dlg::Nothing) { savedOpen_ = false; if (r >= 0) PutBack({ saved_[r].file }); }
    }

    static std::wstring Failed(const std::wstring& n, const Apps::Removal& r) {
        const std::wstring err = std::to_wstring(r.err);
        switch (r.step) {
        case Apps::Removal::NotAllowed: return Lang::Fmt(T(L"No se quitó {0}: Leaf Core no quita de la lista componentes de Windows ni controladores."), { n });
        case Apps::Removal::Changed: return Lang::Fmt(T(L"No se quitó {0}: su entrada ha cambiado desde que se leyó."), { n });
        case Apps::Removal::Found: return Lang::Fmt(T(L"No se quitó {0}: ahora su desinstalador existe o no se puede comprobar."), { n });
        case Apps::Removal::Backup: return Lang::Fmt(T(L"No se quitó {0}: no se pudo guardar la copia (error {1})."), { n, err });
        default: return Lang::Fmt(T(L"No se pudo quitar {0} (error {1}). Su entrada sigue como estaba."), { n, err });
        }
    }

    void Remove(std::vector<Item> list, bool folder) {
        if (working_ || uninstalling_ || list.empty()) return;
        working_ = true; note_.Clear();
        std::thread([this, list = std::move(list), folder] {
            std::vector<Apps::Removal> rs; Apps::FolderCheck fc; DWORD fe = 0;
            for (auto& x : list) rs.push_back(Apps::Remove(x.a, x.review.stamp));
            const bool moved = folder && rs[0].step == Apps::Removal::Done;
            if (moved) fc = Apps::RecycleFolder(list[0].a, fe);
            Host::Post([this, list, rs, moved, fc, fe] {
                working_ = false;
                std::vector<std::wstring> files; std::wstring first; size_t done = 0, bad = rs.size();
                for (size_t i = 0; i < rs.size(); ++i) {
                    if (rs[i].step != Apps::Removal::Done) { if (bad == rs.size()) bad = i; continue; }
                    if (!done++) first = list[i].a.name;
                    if (!rs[i].file.empty()) files.push_back(rs[i].file);
                }
                const LazyText ok = [first, done] { return done == 1 ? Lang::Fmt(T(L"{0} ya no está en la lista de aplicaciones."), { first }) : Lang::Fmt(T(L"{0} aplicaciones quitadas de la lista."), { std::to_wstring(done) }); };
                const LazyText undo = files.empty() ? LazyText() : Lazy(L"Deshacer eliminación");
                const Go back = [this, files](Ui&) { PutBack(files); };
                Load();
                if (bad != rs.size()) {
                    const LazyText m = [ok, done, n = list[bad].a.name, r = rs[bad]] { return (done ? Show(ok) + L" " : std::wstring()) + Failed(n, r); };
                    if (!files.empty()) Info(m, true, undo, Dlg::kUndo, back);
                    else if (rs[bad].step == Apps::Removal::Backup) Info(m, true, Lazy(L"Abrir su carpeta"), Glyph::OpenFolder, [](Ui&) { Dlg::Launch(Settings::Dir()); });
                    else InfoReload(m);
                } else if (moved && (fc.state != Apps::FolderState::Ok || fe)) {
                    Info([ok, fc, fe] { return Show(ok) + L" " + (fe ? Lang::Fmt(T(L"Su carpeta no se pudo enviar a la Papelera (error {0}) y sigue donde estaba."), { std::to_wstring(fe) })
                                                                     : T(L"Su carpeta se queda donde está.") + std::wstring(L" ") + (Apps::Help(fc.state) ? Lang::Fmt(T(Apps::Help(fc.state)), { fc.who }) : std::wstring())); },
                         true, Lazy(L"Abrir carpeta"), Glyph::OpenFolder, [d = list[0].a.location](Ui&) { Apps::OpenFolder(d); });
                } else Info([ok, moved] { return Show(ok) + (moved ? std::wstring(L" ") + T(L"Su carpeta está en la Papelera: se restaura desde allí.") : L""); }, false, undo, Dlg::kUndo, back);
            });
        }).detach();
    }

    void PutBack(std::vector<std::wstring> files) {
        if (working_ || files.empty()) return;
        working_ = true; note_.Clear();
        std::thread([this, files] {
            std::vector<Apps::Saved> all = Apps::ListSaved();
            size_t done = 0; DWORD err = 0; std::wstring bad, last;
            for (auto& f : files) {
                std::wstring n; for (auto& s : all) if (s.file == f) n = s.a.name;
                if (DWORD r = Apps::Restore(f)) { if (!err) { err = r; bad = n; } } else { ++done; last = n; }
            }
            Host::Post([this, done, err, bad, last] {
                working_ = false;
                LazyText m = [done, err, bad, last] {
                    std::wstring s = done == 1 ? Lang::Fmt(T(L"{0} vuelve a estar en la lista de aplicaciones, como antes."), { last }) : done ? Lang::Fmt(T(L"{0} entradas restauradas."), { std::to_wstring(done) }) : L"";
                    if (!err) return s;
                    return (s.empty() ? s : s + L" ") + (err == ERROR_ALREADY_EXISTS ? Lang::Fmt(T(L"No se restauró {0}: ya hay otra entrada con ese nombre."), { bad })
                                                                                     : Lang::Fmt(T(L"No se pudo restaurar {0} (error {1})."), { bad, std::to_wstring(err) }));
                };
                Load();
                if (err) Info(m, true, Lazy(L"Entradas eliminadas"), Dlg::kUndo, [this](Ui& ui) { OpenSaved(ui); });
                else Info(m, false);
            });
        }).detach();
    }

    // Confirmation card; nothing runs until the main button is pressed.
    void DrawConfirm(Ui& ui, const RectF& area) {
        const InstalledApp app = un_[0];
        float t = ui.Anim(MakeId("ap-cf-in"), 1.f, 12.f);
        ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
        float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
        float cw = std::min(480.f, area.w - 48), chh = 228;
        RectF c{ area.x + (area.w - cw) / 2, area.y + (area.h - chh) / 2 + 12 * (1 - t), cw, chh };
        ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 24.f);
        D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
        ui.g.FillRound(c, 16, solid);
        ui.g.FillRound(c, 16, ui.pal.surfaceHi);
        ui.g.StrokeRound(c, 16, ui.pal.stroke);
        D2D1_COLOR_F ic = app.store ? ui.pal.accent : ui.pal.err;
        ui.g.FillEllipse(c.x + 44, c.y + 46, 20, 20, WithAlpha(ic, 0.14f));
        ui.g.Icon(app.store ? Glyph::Gear : Glyph::Delete, { c.x + 24, c.y + 26, 40, 40 }, 17.f, ic);
        std::wstring title = Lang::Fmt(T(L"¿Desinstalar {0}?"), { app.name });
        std::wstring sub = app.publisher.empty() ? app.version : app.version.empty() ? app.publisher : app.publisher + L"  \x00B7  " + app.version;
        ui.g.Text(title, { c.x + 78, c.y + 22, c.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(sub, { c.x + 78, c.y + 48, c.w - 100, 18 }, 12.5f, ui.pal.textFaint);
        std::wstring body = T(app.store
            ? L"Es una aplicación de Microsoft Store. Se abrirá Configuración de Windows > Aplicaciones: búscala allí y pulsa Desinstalar. Leaf Core no la elimina por su cuenta."
            : L"Se abrirá el desinstalador de la aplicación con su propio asistente. Sigue sus pasos para terminar. Leaf Core no borra archivos ni claves del Registro por su cuenta.");
        ui.g.Text(body, { c.x + 24, c.y + 86, c.w - 48, 64 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("ap-cf-t"), c, title);
        ui.AccHelp(sub + L". " + body);
        const wchar_t* yesL = T(app.store ? L"Abrir Configuración" : L"Desinstalar");
        float bw = std::max(ui.g.MeasureText(T(L"Cancelar"), 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(yesL, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
        RectF yes{ c.r() - 24 - bw, c.b() - 60, bw, 38 }, no{ yes.x - 10 - bw, yes.y, bw, 38 };
        if (ui.Button(MakeId("ap-cf-no"), no, T(L"Cancelar"), BtnStyle::Secondary, true, 0)) un_.clear();
        else if (ui.Button(MakeId("ap-cf-yes"), yes, yesL, app.store ? BtnStyle::Primary : BtnStyle::Danger, true, app.store ? Glyph::Gear : Glyph::Delete))
        { un_.clear(); Run(app); }
        ui.g.SetOpacity(o);
    }

    void Run(InstalledApp app) {
        if (app.store) {
            if (!Apps::OpenWindowsAppsSettings()) Info(Lazy(L"No se pudo abrir Configuración de Windows."), true, Lazy(L"Volver a intentar"), Glyph::Refresh, [this, app](Ui&) { Run(app); });
            else Info([n = app.name] { return Lang::Fmt(T(L"Configuración abierta: busca {0} y pulsa Desinstalar. Después pulsa Actualizar lista."), { n }); }, false);
            return;
        }
        if (uninstalling_ || working_ || Updater::UninstallRunning()) return;
        uninstalling_ = true; note_.Clear(); busyKey_ = app.Key();
        Host::Announce(Lang::Fmt(T(L"Abriendo el desinstalador de {0}"), { app.name }));
        std::thread([this, app] {
            Updater::UninstallResult r = Updater::Uninstall(app);
            Host::Post([this, r, app] {
                uninstalling_ = false; busyKey_.clear();
                std::wstring n = app.name;
                if (r.removed) Info([n] { return Lang::Fmt(T(L"{0} se ha desinstalado."), { n }); }, false);
                else if (!r.started && r.startError == ERROR_BUSY) Info(Lazy(L"Ya hay un desinstalador abierto. Termina ese primero."), true);
                else if (r.startError == ERROR_CANCELLED || r.exitCode == 1602 || r.exitCode == ERROR_CANCELLED) Info([n] { return Lang::Fmt(T(L"Desinstalación de {0} cancelada: la aplicación sigue instalada."), { n }); }, true, Lazy(L"Volver a intentar"), Glyph::Refresh, [this, app](Ui& ui) { AskUninstall(ui, app); });
                else if (!r.started) {   // the same solutions as for one that is known to be gone
                    failed_.insert(app.Key());
                    Info([n, e = r.startError] { return Lang::Fmt(T(L"No se pudo abrir el desinstalador de {0} (error {1})."), { n, std::to_wstring(e) }); }, true, Lazy(L"Ver soluciones"), Glyph::Forward, [this, k = app.Key()](Ui&) { again_ = k; });
                }
                else if (r.exitCode) Info([n, c = r.exitCode] { return Lang::Fmt(T(L"El desinstalador de {0} terminó con el código {1}: la aplicación sigue instalada."), { n, std::to_wstring(c) }); }, true, Lazy(L"Volver a intentar"), Glyph::Refresh, [this, app](Ui& ui) { AskUninstall(ui, app); });
                else InfoReload([n] { return Lang::Fmt(T(L"{0} sigue instalada. Si el desinstalador sigue abierto, termina sus pasos y pulsa Actualizar lista."), { n }); });
                Dlg::Notice keep = note_;
                Load();                       // the list always reflects Windows after an uninstaller
                note_ = keep;
            });
        }).detach();
    }
};

}

void ShowAppSolutions(const std::wstring& key) { g_solve = key; Host::ShowPage(PageApps); }
std::unique_ptr<Page> MakeAppsPage() { return std::make_unique<AppsPage>(); }
