#include "SelfUpdateUi.h"
#include "SelfUpdateEngine.h"
#include "../core/Host.h"
#include "../core/Settings.h"
#include <ctime>

namespace {
using namespace SelfUpdate;

enum class St { Idle, Checking, UpToDate, Available, Downloading, Waiting, Installing, Done, Failed };

struct State {
    St st = St::Idle;
    bool card = false;            // the notice is on screen
    Release rel;                  // valid from Available on
    std::wstring notes, from;     // from: version that was replaced (Done)
    Result err = Result::Ok;
    float progress = 0;
    int shownPct = -1;
    std::shared_ptr<std::atomic<bool>> cancel;
    HANDLE lock = INVALID_HANDLE_VALUE;   // held from the download until the app closes
    std::wstring file, sha;       // verified exe ready to install
    std::wstring previous;        // version that can be restored
    RectF rect;
} s;

const wchar_t* ErrText(Result r) {
    switch (r) {
    // i18n-table
    case Result::Network: return L"No se pudo conectar con GitHub. Comprueba tu conexión a Internet e inténtalo de nuevo.";
    case Result::RateLimit: return L"GitHub ha limitado las consultas desde tu conexión. Inténtalo de nuevo dentro de una hora.";
    case Result::BadData: return L"La información de la actualización no es válida. No se ha instalado nada.";
    case Result::BadHash: return L"La descarga no coincide con la publicada (SHA-256). Se ha descartado y no se ha instalado nada.";
    case Result::Disk: return L"No se pudieron escribir los archivos. Comprueba el espacio libre del disco.";
    case Result::Denied: case Result::Declined: return L"Windows no dio permiso para actualizar la carpeta de Leaf Core. Sigue la versión que tenías.";
    case Result::InUse: return L"Leaf Core está abierto en otra ventana. Ciérrala e inténtalo de nuevo.";
    case Result::NotStarted: return L"La versión nueva no pudo iniciarse. Se mantiene la versión anterior con tus preferencias.";
    case Result::Busy: return L"Ya hay otra actualización de Leaf Core en curso.";
    default: return L"No se pudo completar la actualización.";
    // end-table
    }
}

void Release_Lock() { if (s.lock != INVALID_HANDLE_VALUE) { CloseHandle(s.lock); s.lock = INVALID_HANDLE_VALUE; } }

void Fail(Result r) {
    Release_Lock();
    s.st = St::Failed; s.err = r; s.card = true;
    Host::Announce(T(ErrText(r)));
}

void Install() {   // the verified exe is in s.file
    if (Host::AnyBusy()) { s.st = St::Waiting; return; }
    s.st = St::Installing;
    Host::Announce(T(L"Instalando la actualización. Leaf Core se cerrará y se volverá a abrir."));
    std::thread([file = s.file, sha = s.sha] {
        HANDLE p = nullptr;
        Result r = StartInstall(file, sha, p);
        if (r != Result::Ok) { Host::Post([r] { Fail(r); }); return; }
        Host::Post([] { Release_Lock(); PostMessageW(Host::Window(), WM_CLOSE, 0, 0); });
        WaitForSingleObject(p, INFINITE);   // only returns if the updater gives up while the app is still open
        DWORD code = 0; GetExitCodeProcess(p, &code); CloseHandle(p);
        Host::Post([code] { Fail(code ? (Result)code : Result::NotStarted); });
    }).detach();
}

void BeginUpdate() {
    s.card = true;
    if ((s.lock = Lock()) == INVALID_HANDLE_VALUE) { Fail(Result::Busy); return; }
    s.st = St::Downloading; s.progress = 0; s.shownPct = -1;
    s.cancel = std::make_shared<std::atomic<bool>>(false);
    Host::Announce(T(L"Descargando la actualización"));
    std::thread([rel = s.rel, cancel = s.cancel] {
        std::wstring file;
        int last = -1;
        Result r = Download(rel, [&](float f) {
            int pct = (int)(f * 100);
            if (pct != last) { last = pct; Host::Post([f] { s.progress = f; }); }
        }, *cancel, file);
        Host::Post([r, file] {
            if (r == Result::Cancelled) { Release_Lock(); s.st = St::Available; return; }
            if (r != Result::Ok) { Fail(r); return; }
            s.file = file; s.sha = s.rel.sha256;
            Install();
        });
    }).detach();
}

void Restore() {
    s.card = true;
    if ((s.lock = Lock()) == INVALID_HANDLE_VALUE) { Fail(Result::Busy); return; }
    if (Result r = PreparePrevious(s.file, s.sha); r != Result::Ok) { Fail(r); return; }
    Install();
}

// "Recordar más tarde": the same version stays quiet for a day.
void Later() {
    s.card = false;
    Settings::Set(L"update_later", s.rel.version + L"|" + std::to_wstring((long long)time(nullptr) + 24 * 3600));
}
bool Snoozed(const std::wstring& version) {
    std::wstring v = Settings::Get(L"update_later");
    size_t bar = v.find(L'|');
    return bar != std::wstring::npos && v.substr(0, bar) == version && _wtoi64(v.c_str() + bar + 1) > (long long)time(nullptr);
}

bool CanCheck() { return s.st == St::Idle || s.st == St::UpToDate || s.st == St::Available || s.st == St::Failed || s.st == St::Done; }
}

namespace SelfUpdateUi {

void Start(const std::wstring& updatedFrom, int failed) {
    s.previous = PreviousVersion();
    if (failed) Fail((Result)failed);
    else if (!updatedFrom.empty() && updatedFrom != Current()) {
        s.st = St::Done; s.from = updatedFrom; s.card = true;
        Host::Announce(Lang::Fmt(T(L"Leaf Core {0} instalado"), { Current() }));
    }
    std::thread([] { Sleep(3000); CleanUp(); }).detach();   // the updater needs a moment to end
}

void CheckNow(bool manual) {
    if (!CanCheck() || (!manual && s.card)) return;   // never replaces a notice that is being read
    St before = s.st;
    s.st = St::Checking;
    if (manual) s.card = false;
    std::thread([manual, before] {
        Release rel; bool found = false;
        Result r = Check(rel, found);
        Host::Post([=] {
            if (r != Result::Ok) {
                if (!manual) { s.st = before == St::Available ? before : St::Idle; return; }   // offline at startup is not news
                s.st = St::Failed; s.err = r;
                Host::Announce(T(ErrText(r)));
                return;
            }
            if (!found) { s.st = St::UpToDate; if (manual) Host::Announce(T(L"Leaf Core está actualizado")); return; }
            s.rel = rel; s.notes = PlainNotes(rel.notes, 5); s.st = St::Available;
            if (manual || !Snoozed(rel.version)) {
                s.card = true;
                Host::Announce(Lang::Fmt(T(L"Hay una versión nueva de Leaf Core: {0}"), { rel.version }));
            }
        });
    }).detach();
}

RectF CardRect(Ui& ui, const RectF& c) {
    if (!s.card) return {};
    const float w = std::min(400.f, c.w - 32), in = w - 40;
    auto textH = [&](const std::wstring& t, float fs) { float h = 0; ui.g.MeasureText(t, fs, DWRITE_FONT_WEIGHT_NORMAL, in, &h); return h; };
    float h = 78;
    switch (s.st) {
    case St::Available: if (!s.notes.empty()) h += 24 + std::min(textH(s.notes, 12.5f), 150.f) + 10; h += 54; break;
    case St::Downloading: h += 38 + 54; break;
    case St::Waiting: case St::Installing: h += 30 + 8; break;
    case St::Done: h += 54; break;
    case St::Failed: h += textH(T(ErrText(s.err)), 12.5f) + 10 + 54; break;
    default: return {};
    }
    s.rect = { c.r() - w - 16, c.b() - h - 16, w, h };
    return s.rect;
}

void DrawCard(Ui& ui, const RectF& content) {
    if (s.st == St::Waiting && !Host::AnyBusy()) Install();
    RectF c = CardRect(ui, content);
    float t = ui.Anim(MakeId("su-in"), c.w > 0 ? 1.f : 0.f, 12.f);
    if (c.w <= 0) return;
    c.y += 14 * (1 - t);
    float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
    ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 22.f);
    D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
    ui.g.FillRound(c, 16, solid);
    ui.g.FillRound(c, 16, ui.pal.surfaceHi);
    ui.g.StrokeRound(c, 16, WithAlpha(ui.pal.accent, 0.45f));

    const bool bad = s.st == St::Failed, done = s.st == St::Done;
    D2D1_COLOR_F tone = bad ? ui.pal.err : done ? ui.pal.ok : ui.pal.accent;
    std::wstring title, sub;
    const std::wstring target = s.rel.version;
    switch (s.st) {
    case St::Available: title = T(L"Nueva versión de Leaf Core"); break;
    case St::Downloading: title = T(L"Descargando la actualización"); break;
    case St::Waiting: title = T(L"Actualización lista"); break;
    case St::Installing: title = T(L"Instalando la actualización"); break;
    case St::Done: title = T(L"Actualización completada"); break;
    default: title = T(L"No se pudo actualizar"); break;
    }
    if (done) sub = Lang::Fmt(T(L"Leaf Core ha pasado de {0} a {1}"), { s.from, Current() });
    else if (s.st == St::Available || s.st == St::Downloading) sub = Lang::Fmt(T(L"Instalada: {0}  \x2192  Disponible: {1}"), { Current(), target });
    else sub = Lang::Fmt(T(L"Versión instalada: {0}"), { Current() });
    ui.g.FillEllipse(c.x + 38, c.y + 38, 18, 18, WithAlpha(tone, 0.16f));
    ui.g.Icon(bad ? Glyph::Warning : done ? Glyph::Check : Glyph::Download, { c.x + 20, c.y + 20, 36, 36 }, 14.f, tone);
    ui.g.Text(title, { c.x + 68, c.y + 17, c.w - 88, 22 }, 15.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.g.Text(sub, { c.x + 68, c.y + 40, c.w - 80, 18 }, 12.f, ui.pal.textDim);
    AccNode& n = ui.AccAdd(MakeId("su-card"), AccRole::Text, title, c);
    n.help = sub;

    const float x = c.x + 20, w = c.w - 40;
    float y = c.y + 72;
    if (s.st == St::Available && !s.notes.empty()) {
        ui.g.Text(T(L"Novedades"), { x, y, w, 18 }, 12.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        RectF r{ x, y + 24, w, c.b() - 64 - (y + 24) };
        float nh = 0; ui.g.MeasureText(s.notes, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, r.w, &nh);
        const float maxScroll = std::max(0.f, nh - r.h);
        static float notesScroll = 0;
        if (ui.Hover(r)) notesScroll -= ui.wheel * 60.f;
        notesScroll = std::clamp(notesScroll, 0.f, maxScroll);
        const float sy = ui.Anim(MakeId("su-notes"), notesScroll, 16.f);
        ui.BeginList(r, sy, maxScroll, 0);
        ui.g.Text(s.notes, { r.x, r.y - sy, r.w, nh + 4 }, 12.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.EndList();
        n.help += L". " + s.notes;
    } else if (s.st == St::Downloading) {
        ui.ProgressBar({ x, y + 8, w, 6 }, ui.Anim(MakeId("su-prog"), s.progress, 12.f), ui.pal.accent);
        std::wstring p = Lang::Fmt(T(L"{0} % de {1}"), { std::to_wstring((int)(s.progress * 100)), FormatBytes(s.rel.size) });
        ui.g.Text(p, { x, y + 20, w, 18 }, 12.f, ui.pal.textFaint);
        ui.AccText(MakeId("su-pct"), { x, y + 20, w, 18 }, p);
    } else if (s.st == St::Waiting || s.st == St::Installing) {
        const wchar_t* m = s.st == St::Waiting ? T(L"Se instalará cuando termine la operación en curso.") : T(L"Leaf Core se cerrará y se volverá a abrir en unos segundos.");
        ui.Indeterminate({ x, y + 2, w, 4 }, ui.pal.accent);
        ui.g.Text(m, { x, y + 12, w, 18 }, 12.f, ui.pal.textDim);
        ui.AccText(MakeId("su-wait"), { x, y + 12, w, 18 }, m);
    } else if (bad) {
        std::wstring m = T(ErrText(s.err));
        ui.g.Text(m, { x, y, w, c.b() - 64 - y }, 12.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("su-err"), { x, y, w, 40 }, m);
    }

    const float bh = 36, by = c.b() - 20 - bh, half = (w - 10) / 2;
    if (s.st == St::Available) {
        if (ui.Button(MakeId("su-later"), { x, by, half, bh }, T(L"Recordar más tarde"), BtnStyle::Secondary)) Later();
        else if (ui.Button(MakeId("su-now"), { x + half + 10, by, half, bh }, T(L"Actualizar ahora"), BtnStyle::Primary)) BeginUpdate();
    } else if (s.st == St::Downloading) {
        if (ui.Button(MakeId("su-cancel"), { x + half + 10, by, half, bh }, T(L"Cancelar"), BtnStyle::Secondary)) *s.cancel = true;
    } else if (done) {
        if (ui.Button(MakeId("su-ok"), { x + half + 10, by, half, bh }, T(L"Entendido"), BtnStyle::Primary)) { s.card = false; s.st = St::Idle; CheckNow(false); }
    } else if (bad) {
        if (ui.Button(MakeId("su-close"), { x, by, half, bh }, T(L"Cerrar"), BtnStyle::Secondary)) s.card = false;
        else if (ui.Button(MakeId("su-retry"), { x + half + 10, by, half, bh }, T(L"Reintentar"), BtnStyle::Primary)) CheckNow(true);
    }
    ui.g.SetOpacity(o);
}

void DrawSettings(Ui& ui, const RectF& a) {
    const float w = std::min(a.w, 620.f);
    RectF c{ a.x, a.y, w, 136 };
    ui.Card(c, 14);
    std::wstring cur = Current(), line = Lang::Fmt(T(L"Versión instalada: {0}"), { cur });
    ui.g.Text(line, { c.x + 20, c.y + 16, c.w - 40, 22 }, 15.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.AccText(MakeId("su-ver"), { c.x + 20, c.y + 16, c.w - 40, 22 }, Lang::Fmt(T(L"Versión instalada: {0}"), { cur }));
    if (IsBeta(cur)) ui.Pill({ c.x + 32 + ui.g.MeasureText(line, 15.f, DWRITE_FONT_WEIGHT_SEMI_BOLD), c.y + 17, 52, 20 }, L"BETA", ui.pal.accent);

    const bool avail = s.st == St::Available;
    std::wstring st;
    D2D1_COLOR_F col = ui.pal.textDim;
    switch (s.st) {
    case St::Checking: st = T(L"Buscando actualizaciones..."); break;
    case St::UpToDate: st = T(L"Leaf Core está actualizado"); col = ui.pal.ok; break;
    case St::Available: st = Lang::Fmt(T(L"Versión disponible: {0}"), { s.rel.version }); col = ui.pal.accent; break;
    case St::Downloading: st = T(L"Descargando la actualización"); break;
    case St::Waiting: case St::Installing: st = T(L"Instalando la actualización"); break;
    case St::Failed: st = T(ErrText(s.err)); col = ui.pal.err; break;
    default: st = T(L"Leaf Core busca versiones nuevas al abrirse y cada seis horas."); break;
    }
    ui.g.Text(st, { c.x + 20, c.y + 41, c.w - 40, 34 }, 12.5f, col, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);   // errors may need two lines
    ui.AccText(MakeId("su-state"), { c.x + 20, c.y + 42, c.w - 40, 18 }, st);
    std::wstring l = avail ? T(L"Actualizar ahora") : T(L"Buscar actualizaciones");
    float bw = ui.g.MeasureText(l, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 60;
    if (ui.Button(MakeId("su-check"), { c.x + 20, c.y + 82, bw, 36 }, l, BtnStyle::Primary, CanCheck(), avail ? Glyph::Download : Glyph::Refresh)) {
        if (avail) BeginUpdate(); else CheckNow(true);
    }

    float y = c.b() + 18;
    if (!s.previous.empty()) {
        std::wstring p = Lang::Fmt(T(L"Volver a la versión {0}"), { s.previous });
        float pw = ui.g.MeasureText(p, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 40;
        if (ui.Button(MakeId("su-prev"), { a.x, y, pw, 36 }, p, BtnStyle::Secondary, CanCheck())) Restore();
        y += 48;
    }
    ui.g.Text(T(L"Las actualizaciones se descargan de GitHub, se comprueban con SHA-256 y conservan tus preferencias."),
              { a.x, y, w, 36 }, 12.f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
    std::wstring about = Lang::Fmt(T(L"Leaf Core es software libre (licencia MIT), desarrollado con asistencia de inteligencia artificial. Código, licencias y créditos: {0}"), { L"github.com/" + Repo() });
    ui.g.Text(about, { a.x, y + 40, w, 36 }, 12.f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
    ui.AccText(MakeId("su-about"), { a.x, y + 40, w, 36 }, about);
}
}
