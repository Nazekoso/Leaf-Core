#include "DriveDetail.h"
#include "AdviceEngine.h"
#include "../ui/Dialog.h"

namespace DriveUi {

namespace {
LazyText Pat(const wchar_t* es, std::wstring a = L"", std::wstring b = L"", std::wstring c = L"") {
    return [es, a, b, c] { return Lang::Fmt(T(es), { a, b, c }); };
}
std::wstring Colon(wchar_t c) { return c ? std::wstring(1, c) + L":" : L"?"; }
std::wstring Num(double v, int dec) {   // separators of the interface language, like FormatBytes
    wchar_t in[48], out[64]; swprintf_s(in, L"%.*f", dec, v);
    const Lang::Id l = Lang::Current();
    wchar_t sep[2] = { l == Lang::En ? L'.' : L',', 0 }, grp[2] = { l == Lang::En ? L',' : l == Lang::Fr ? L'\x00A0' : L'.', 0 };
    NUMBERFMTW f{ (UINT)dec, 1, 3, sep, grp, 1 };
    return GetNumberFormatEx(LOCALE_NAME_INVARIANT, 0, in, &f, out, 64) ? out : in;
}
}

// ---------- operations ----------
std::map<int, Protect> GuardOf(const std::vector<Disk>& d) { std::map<int, Protect> r; for (auto& x : d) r[x.number] = WhyProtected(x); return r; }

void Shared::Start(int disk, bool canStop, LazyText title, std::function<std::function<void()>(Ctx&)> work) {
    if (job.running) return;
    job = {}; job.running = true; job.canStop = canStop; job.disk = disk; job.title = title;
    job.cancel = std::make_shared<Cancel>(false);
    std::thread([this, work = std::move(work), cancel = job.cancel, title] {
        Ctx c{ cancel.get(), [this](LazyText t, float f) { Host::Post([this, t, f] { if (t) job.now = t; job.frac = f; }); } };
        auto finish = work(c);
        auto fresh = Drives::List(); auto g = GuardOf(fresh);
        Host::Post([this, cancel, finish = std::move(finish), fresh = std::move(fresh), g = std::move(g), title]() mutable {
            job.running = false;
            Apply(std::move(fresh), std::move(g));
            finish();
            Host::Announce(Lang::Fmt(T(L"{0}: terminado."), { DriveUi::Shared::Text(title) }));
        });
    }).detach();
}

void Shared::Analyse(const std::vector<Disk>& which) {
    if (which.empty()) return;
    for (auto& d : which) { auto& s = Of(d); s.analysed = false; s.log.clear(); }
    Start(which.size() == 1 ? which[0].number : -1, true, Lazy(L"Analizando"), [this, which](Ctx& c) {
        std::vector<std::pair<std::wstring, Report>> out;
        for (size_t i = 0; i < which.size() && !c.Stopped(); ++i) {
            Host::Post([this, n = which[i].number] { job.disk = n; });
            const float f = which.size() > 1 ? (float)i / which.size() : -1;
            Report r = Analyze(which[i], c.cancel, [&](LazyText t) { c.say(t, f); });
            if (r.cancelled) break;
            Host::Post([this, k = Key(which[i]), r] { auto& s = states[k]; s.rep = r; s.analysed = true; });   // each card as soon as it is ready
        }
        return [] {};
    });
}

bool HasHealable(const DiskState& s) { return std::any_of(s.rep.found.begin(), s.rep.found.end(), [](auto& f) { return Healable(f.p); }); }

namespace {
Line CheckLine(const Volume& v, const Drives::ChkResult& r) {
    std::wstring c = Colon(v.letter);
    if (!r.ran) return { Tone::Err, Pat(L"{0} no se pudo comprobar: {1}", c, ErrorText(r.code)) };
    if (r.scheduled) return { Tone::Info, Pat(L"{0} se reparará en el próximo reinicio de Windows.", c) };
    switch (r.code) {
    case 0: return { Tone::Ok, Pat(L"{0} sistema de archivos sin errores.", c) };
    case 1: return { Tone::Ok, Pat(L"{0} errores reparados.", c) };
    case 2: return { Tone::Ok, Pat(L"{0} limpieza menor completada: no había errores graves.", c) };
    default: return { Tone::Err, Pat(L"{0} no se pudieron corregir todos los errores.", c) };
    }
}
Line OptimizeLine(const Disk& d, const Volume& v, Ctx& c) {
    std::wstring l = Colon(v.letter);
    if (d.kind == Kind::Hdd) {
        c.say(Pat(L"Analizando la fragmentación de {0}", l), -1);
        int rec = Drives::DefragRecommended(v);
        if (rec == 0) return { Tone::Ok, Pat(L"{0} no necesita desfragmentarse.", l) };
        if (rec < 0) return { Tone::Info, Pat(L"{0} no se pudo analizar la fragmentación.", l) };
        c.say(Pat(L"Desfragmentando {0} (puede tardar)", l), -1);
        DWORD e = Drives::Defrag(v, c.cancel);
        if (e == ERROR_CANCELLED) return { Tone::Info, Pat(L"{0} optimización detenida.", l) };
        return e ? Line{ Tone::Err, Pat(L"{0} no se pudo desfragmentar (código {1}).", l, std::to_wstring(e)) } : Line{ Tone::Ok, Pat(L"{0} desfragmentada.", l) };
    }
    c.say(Pat(L"Enviando TRIM a {0}", l), -1);
    DWORD e = Drives::ReTrim(v, c.cancel);
    if (e == ERROR_CANCELLED) return { Tone::Info, Pat(L"{0} optimización detenida.", l) };
    return e ? Line{ Tone::Err, Pat(L"{0} no se pudo completar el TRIM (código {1}).", l, std::to_wstring(e)) } : Line{ Tone::Ok, Pat(L"{0} TRIM completado.", l) };
}
bool CanOptimize(const Disk& d) { return !d.usb && !d.removable && d.kind != Kind::Unknown && d.readOnly != 1; }
}

// Only what loses no data. The rest is in the panel of the disk, each tool with its own warning.
void Shared::Heal(const Disk& disk) {
    std::vector<Finding> todo;
    for (auto& f : Of(disk).rep.found) if (Healable(f.p)) todo.push_back(f);
    Start(disk.number, true, Lazy(L"Sanando"), [this, disk, todo](Ctx& c) {
        std::vector<Line> log;
        Disk d = disk;
        if (std::any_of(todo.begin(), todo.end(), [](auto& f) { return f.p == Problem::Offline || f.p == Problem::ReadOnly; })) {
            c.say(Lazy(L"Conectando el disco..."), -1);
            DWORD e = MakeUsable(d);
            log.push_back(e ? Line{ Tone::Err, Pat(L"No se pudo cambiar el estado del disco: {0}", ErrorText(e)) } : Line{ Tone::Ok, Lazy(L"El disco vuelve a estar conectado y admite escritura.") });
            Sleep(1500);   // its volumes appear now
            for (auto& x : Drives::List()) if (Key(x) == Key(disk)) d = x;
        }
        for (auto& f : todo) {
            if (c.Stopped()) break;
            std::wstring l = Colon(f.v.letter);
            if (f.p == Problem::BootSector) {
                c.say(Pat(L"Recuperando la partición {0}", l), -1);
                DWORD e = RecoverPartition(d, f.v);
                log.push_back(e ? Line{ Tone::Err, Pat(L"{0} no se pudo recuperar: {1}", l, ErrorText(e)) } : Line{ Tone::Ok, Pat(L"{0} partición recuperada con sus archivos.", l) });
            } else if (f.p == Problem::FsSpot || f.p == Problem::FsOffline) {
                if (f.v.system || f.p == Problem::FsOffline) {
                    DWORD e = Drives::ScheduleBootCheck(f.v);
                    log.push_back(e ? Line{ Tone::Err, Pat(L"{0} no se pudo programar la reparación (error {1}).", l, std::to_wstring(e)) } : Line{ Tone::Info, Pat(L"{0} se reparará en el próximo reinicio de Windows.", l) });
                    continue;
                }
                c.say(Pat(L"Reparando {0} (inaccesible unos segundos)", l), -1);
                auto r = Drives::SpotFix(f.v);
                if (r.ok && r.status >= 0 && r.status <= 2) log.push_back({ Tone::Ok, Pat(L"{0} errores reparados.", l) });
                else if (Drives::ScheduleBootCheck(f.v) == 0) log.push_back({ Tone::Info, Pat(L"{0} no se pudo reparar ahora; se reparará en el próximo reinicio.", l) });
                else log.push_back({ Tone::Err, Pat(L"{0} no se pudo reparar (error {1}).", l, std::to_wstring(r.ok ? (DWORD)r.status : r.error)) });
            } else if (f.p == Problem::FsCheck) {
                c.say(Pat(L"Reparando {0}", l), -1);
                log.push_back(CheckLine(f.v, Drives::Chkdsk(f.v, false, [&](float p) { c.say(nullptr, p); })));
            }
        }
        if (CanOptimize(d) && Drives::Assess(d.kind, d.h).state != State::Bad)   // a failing disk gets no extra work
            for (auto& v : d.vols) { if (c.Stopped()) break; if (!v.raw && !v.locked && v.fs == L"NTFS") log.push_back(OptimizeLine(d, v, c)); }
        c.say(Lazy(L"Comprobando el resultado..."), -1);
        for (auto& x : Drives::List()) if (Key(x) == Key(disk)) d = x;
        Report r = Analyze(d, c.cancel, [&](LazyText t) { c.say(t, -1); });
        return [this, k = Key(disk), log, r] { auto& s = states[k]; s.log = log; if (!r.cancelled) { s.rep = r; s.analysed = true; } };
    });
}

// ---------- texts ----------
const wchar_t* StateText(State s) {   // i18n-table
    switch (s) {
    case State::Good: return L"Buena";
    case State::Watch: return L"Vigilar";
    case State::Bad: return L"Requiere atención";
    default: return L"Sin datos de salud";   // end-table
    }
}
D2D1_COLOR_F StateColor(const Palette& p, State s) { return s == State::Good ? p.ok : s == State::Watch ? p.warn : s == State::Bad ? p.err : p.textFaint; }
D2D1_COLOR_F ToneColor(const Palette& p, Tone t) { return t == Tone::Ok ? p.ok : t == Tone::Info ? p.accent2 : t == Tone::Warn ? p.warn : p.err; }
wchar_t ToneGlyph(Tone t) { return t == Tone::Ok ? Glyph::Check : t == Tone::Info ? Glyph::Info : t == Tone::Warn ? Glyph::Warning : Glyph::Error; }
std::wstring DiskTitle(const Disk& d) { return d.model.empty() ? std::wstring(T(L"Unidad")) : d.model; }
std::wstring DiskSub(const Disk& d) {
    std::wstring s;
    if (!d.vendor.empty()) s += d.vendor + L"  \x00B7  ";
    s += std::wstring(T(Drives::KindText(d.kind))) + L"  \x00B7  " + FormatBytes(d.size) + L"  \x00B7  " + Lang::Fmt(T(L"Disco {0}"), { std::to_wstring(d.number) });
    if (d.usb) s += L"  \x00B7  USB";
    return s;
}
std::wstring Rate(double mbs) { return Num(mbs, mbs < 10 ? 1 : 0) + L" MB/s"; }

std::wstring ErrorText(DWORD e) {
    const wchar_t* t = nullptr;   // i18n-table
    switch (e) {
    case ERROR_SHARING_VIOLATION: t = L"hay archivos abiertos en el disco. Ciérralos y vuelve a intentarlo."; break;
    case ERROR_ACCESS_DENIED: t = L"Windows no permite el acceso al disco."; break;
    case ERROR_WRITE_PROTECT: t = L"el disco está protegido contra escritura."; break;
    case ERROR_DEVICE_REINITIALIZATION_NEEDED: t = L"el disco ha cambiado o se ha desconectado. Actualiza la lista."; break;
    case ERROR_DEVICE_NOT_CONNECTED: case ERROR_NO_SUCH_DEVICE: case ERROR_DEV_NOT_EXIST: case ERROR_NOT_READY: case ERROR_FILE_NOT_FOUND: t = L"el disco ha dejado de responder."; break;
    case ERROR_CRC: case ERROR_IO_DEVICE: case ERROR_SECTOR_NOT_FOUND: t = L"el disco tiene un fallo físico."; break;
    }   // end-table
    if (t) return T(t);
    wchar_t b[300] = {}; DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, b, 300, nullptr);
    while (n && (b[n - 1] == L'\n' || b[n - 1] == L'\r' || b[n - 1] == L' ')) b[--n] = 0;
    return Lang::Fmt(T(L"error {0}"), { std::to_wstring(e) }) + (n ? L". " + std::wstring(b) : L"");
}

LazyText Summary(const DiskState& s, Tone* tone) {
    auto worst = [](Problem p) { return p == Problem::HealthBad || p == Problem::BadSectors || p == Problem::HardReadOnly || p == Problem::RawUnknown; };
    *tone = Tone::Ok;
    if (s.rep.found.empty()) return Lazy(L"Sin problemas: el disco se lee bien y sus archivos están en orden.");
    const Finding* first = &s.rep.found[0];
    *tone = Tone::Warn;
    for (auto& f : s.rep.found) if (worst(f.p)) { first = &f; *tone = Tone::Err; break; }
    if (s.rep.found.size() == 1) { if (first->p == Problem::PendingBoot || first->p == Problem::BitLocker) *tone = Tone::Info; return Describe(*first); }
    LazyText t = Describe(*first); std::wstring more = std::to_wstring(s.rep.found.size() - 1);
    return [t, more] { return DriveUi::Shared::Text(t) + L"  " + Lang::Fmt(T(L"(y {0} más)"), { more }); };
}

// ---------- confirmation ----------
void Confirm::Show(Ui& ui, Level l, wchar_t g, std::wstring t, std::wstring s, std::vector<std::wstring> b, std::wstring y, std::function<void()> f) {
    open = true; level = l; step = 0; glyph = g; title = std::move(t); sub = std::move(s); body = std::move(b); yes = std::move(y); go = std::move(f);
    tick_ = false; word_.clear();
    ui.AnimSet(MakeId("dd-ask-in"), 0.f); ui.SetFocus(MakeId("dd-ask-no"), true);
}

void Confirm::Draw(Ui& ui, const RectF& area) {
    if (!open) return;
    float t = ui.Anim(MakeId("dd-ask-in"), 1.f, 12.f);
    ui.g.FillRound(area, 0, WithAlpha(Rgba(0x000000), 0.45f * t));
    float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
    const bool second = step == 1;
    const std::wstring word = T(L"BORRAR");
    std::vector<std::wstring> text = body;
    if (second && level == Erase) text = { T(L"Se perderá todo lo que haya en este disco, en todas sus particiones. No se puede deshacer."), Lang::Fmt(T(L"Escribe {0} para confirmar."), { word }) };
    else if (second) text = { T(L"Si algo falla a mitad, por ejemplo un corte de luz o un cable suelto, se pueden perder archivos de este disco.") };
    const float cw = std::min(580.f, area.w - 48);
    std::vector<float> hs; float bodyH = 0;
    for (auto& s : text) { float h = 0; ui.g.MeasureText(s, 13.f, DWRITE_FONT_WEIGHT_NORMAL, cw - 52, &h); hs.push_back(std::max(20.f, h + 2)); bodyH += hs.back() + 8; }
    float ch = 84 + bodyH + (second ? 48 : 0) + 72;
    RectF c{ area.x + (area.w - cw) / 2, area.y + (area.h - ch) / 2 + 12 * (1 - t), cw, ch };
    const D2D1_COLOR_F col = level == Erase ? ui.pal.err : level == Careful ? ui.pal.warn : ui.pal.accent;
    ui.g.SoftShadow(c, 16, Rgba(0x000000, 0.35f), 24.f);
    D2D1_COLOR_F solid = ui.pal.baseOpaque; solid.a = 1.f;
    ui.g.FillRound(c, 16, solid);
    ui.g.FillRound(c, 16, ui.pal.surfaceHi);
    ui.g.StrokeRound(c, 16, level == Erase ? WithAlpha(ui.pal.err, 0.45f) : ui.pal.stroke);
    ui.g.FillEllipse(c.x + 44, c.y + 46, 20, 20, WithAlpha(col, 0.16f));
    ui.g.Icon(second ? Glyph::Warning : glyph, { c.x + 24, c.y + 26, 40, 40 }, 15.f, col);
    std::wstring head = second ? std::wstring(T(level == Erase ? L"Última confirmación" : L"Antes de empezar")) : title;
    ui.g.Text(head, { c.x + 78, c.y + 22, c.w - 100, 24 }, 16.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.g.Text(sub, { c.x + 78, c.y + 48, c.w - 100, 18 }, 12.5f, ui.pal.textFaint);
    float y = c.y + 84; std::wstring all;
    for (size_t k = 0; k < text.size(); ++k) {
        ui.g.Text(text[k], { c.x + 24, y, c.w - 48, hs[k] + 4 }, 13.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        y += hs[k] + 8; all += L" " + text[k];
    }
    ui.AccText(MakeId("dd-ask-t"), c, head);
    ui.AccHelp(sub + L"." + all);
    bool ready = true;
    if (second && level == Erase) {
        std::wstring name = Lang::Fmt(T(L"Escribe {0} para confirmar."), { word });
        ui.TextBox(MakeId("dd-ask-word"), { c.x + 24, y, 260, 36 }, word_, word, name, true, Glyph::Edit);
        ready = CompareStringEx(LOCALE_NAME_INVARIANT, NORM_IGNORECASE, word_.c_str(), -1, word.c_str(), -1, nullptr, nullptr, 0) == CSTR_EQUAL;
    } else if (second) {
        std::wstring l = T(L"Tengo una copia de mis archivos o no los necesito");
        RectF box{ c.x + 24, y + 8, 20, 20 }, hit{ c.x + 24, y + 4, c.w - 48, 28 };
        ui.Checkbox(MakeId("dd-ask-tick"), box, tick_, true, &hit, l);
        ui.g.Text(l, { c.x + 54, y + 6, c.w - 78, 24 }, 13.f, ui.pal.text);
        ready = tick_;
    }
    const bool last = level == Simple || second;
    std::wstring yl = last ? yes : std::wstring(T(L"Continuar")), nl = T(L"Cancelar");
    float bw = std::max(ui.g.MeasureText(yl, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD), ui.g.MeasureText(nl, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) + 52;
    RectF ry{ c.r() - 24 - bw, c.b() - 58, bw, 38 }, rn{ ry.x - 10 - bw, ry.y, bw, 38 };
    if (ui.Button(MakeId("dd-ask-no"), rn, nl, BtnStyle::Secondary)) open = false;
    else if (ui.Button(MakeId("dd-ask-yes", step), ry, yl, level == Erase ? BtnStyle::Danger : BtnStyle::Primary, ready, last ? glyph : (wchar_t)0)) {
        if (last) { open = false; auto f = std::move(go); go = nullptr; if (f) f(); }
        else { step = 1; ui.SetFocus(MakeId(level == Erase ? "dd-ask-word" : "dd-ask-no"), true); ui.KeepAnimating(); }
    }
    ui.g.SetOpacity(o);
}

void AskHeal(Ui& ui, Confirm& c, Shared& s, const Disk& d) {
    std::vector<std::wstring> body;
    bool other = false, bad = false;
    auto& st = s.Of(d);
    for (auto& f : st.rep.found) {
        std::wstring l = Colon(f.v.letter);
        switch (f.p) {
        case Problem::Offline: case Problem::ReadOnly: body.push_back(T(L"Conecta el disco y le quita el modo de solo lectura.")); break;
        case Problem::BootSector: body.push_back(Lang::Fmt(T(L"{0} recupera la partición con la copia que guarda el propio disco. Los sectores dañados se guardan antes en un archivo."), { l })); break;
        case Problem::FsSpot: case Problem::FsCheck:
            body.push_back(f.v.system ? Lang::Fmt(T(L"{0}: se reparará en el próximo reinicio. Leaf Core no reiniciará el equipo."), { std::wstring(1, f.v.letter) })
                                      : Lang::Fmt(T(L"{0}: se repara ahora. Durante unos segundos no se podrá usar; cierra los archivos abiertos en esa unidad."), { std::wstring(1, f.v.letter) })); break;
        case Problem::FsOffline: body.push_back(Lang::Fmt(T(L"{0}: se reparará en el próximo reinicio. Leaf Core no reiniciará el equipo."), { std::wstring(1, f.v.letter) })); break;
        case Problem::PendingBoot: break;
        case Problem::HealthBad: bad = true; break;
        default: other = true;
        }
    }
    if (CanOptimize(d) && !bad) body.push_back(T(d.kind == Kind::Hdd ? L"Desfragmenta las unidades que lo necesiten." : L"Optimiza el disco con TRIM."));
    if (bad) body.push_back(T(L"Este disco muestra señales de fallo: haz una copia de seguridad antes de reparar."));
    if (other) body.push_back(T(L"Quedan problemas que necesitan otra herramienta: ábrelo y entra en Herramientas."));
    if (body.empty()) body.push_back(T(L"No hay nada que reparar."));
    body.push_back(T(L"No se borra ni se formatea nada."));
    c.Show(ui, Confirm::Simple, Glyph::Health, T(L"¿Sanar este disco?"), DiskTitle(d), body, T(L"Sanar"), [&s, d] { s.Heal(d); });
}

// ---------- panel ----------
void Detail::Show(Ui& ui, const Disk& d) {
    key_ = Shared::Key(d); tab_ = 0; vol_ = d.vols.empty() ? L'\0' : d.vols[0].letter;
    for (auto& x : scroll_) x = 0;
    ui.AnimSet(MakeId("dd-in"), 0.f);
    ui.SetFocus(MakeId("dd-back"), false);
}

void Detail::Draw(Ui& ui, const RectF& area, bool live) {
    const Disk* found = nullptr;
    for (auto& d : s_.disks) if (Shared::Key(d) == key_) found = &d;
    float t = ui.Anim(MakeId("dd-in"), 1.f, 12.f);
    float o = ui.g.Opacity(); ui.g.SetOpacity(o * t);
    RectF a{ area.x + 36 + 18 * (1 - t), area.y + 8, area.w - 72, area.h - 8 - 24 };
    if (ui.IconButton(MakeId("dd-back"), { a.x - 8, a.y + 6, 40, 40 }, Glyph::Back, ui.pal.text, live, T(L"Volver a la lista"))) { Close(); ui.g.SetOpacity(o); return; }
    if (!found) {
        std::wstring m = T(L"Este disco ya no está conectado.");
        ui.g.Text(m, { a.x, a.y + 120, a.w, 24 }, 15.f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        ui.AccText(MakeId("dd-gone"), { a.x, a.y + 120, a.w, 24 }, m);
        ui.g.SetOpacity(o);
        return;
    }
    const Disk d = *found;
    DiskState& st = s_.Of(d);
    auto as = Drives::Assess(d.kind, d.h);
    const D2D1_COLOR_F sc = StateColor(ui.pal, as.state);
    std::wstring bl = T(st.analysed ? L"SANAR" : L"ANALIZAR"), health = T(StateText(as.state));
    float bw = std::max(150.f, ui.g.MeasureText(bl, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 64), pw = ui.g.MeasureText(health, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 22;
    RectF btn{ a.r() - bw, a.y + 4, bw, 42 };
    if (ui.Button(MakeId("dd-main"), btn, bl, !st.analysed || HasHealable(st) ? BtnStyle::Primary : BtnStyle::Secondary, live && !s_.job.running && Host::IsAdmin(), st.analysed ? Glyph::Health : Glyph::Search)) {
        if (st.analysed) AskHeal(ui, ask_, s_, d); else s_.Analyse({ d });
    }
    float tx = a.x + 42, tw = btn.x - 16 - tx;
    std::wstring title = DiskTitle(d);
    float mw = std::min(ui.g.MeasureText(title, 22.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 4, tw - pw - 12);
    ui.g.Text(title, { tx, a.y, mw, 30 }, 22.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.Pill({ tx + mw + 10, a.y + 5, pw, 22 }, health, sc);
    ui.g.Text(DiskSub(d), { tx, a.y + 31, tw, 18 }, 12.5f, ui.pal.textFaint);
    ui.AccText(MakeId("dd-title"), { tx, a.y, tw, 50 }, title + L", " + health);
    float y = a.y + 62;
    y += Banner(ui, d, a.x, y, a.w, live);
    std::vector<Ui::SegItem> tabs{ { T(L"Resumen"), Glyph::Info }, { T(L"Salud"), Glyph::Health }, { T(L"Velocidad"), Glyph::Speed }, { T(L"Sectores"), Glyph::Scan }, { T(L"Herramientas"), Glyph::Repair } };
    if (ui.SegmentedWidth(tabs) > a.w) for (auto& x : tabs) x.glyph = 0;
    if (int k = ui.Segmented(MakeId("dd-tabs"), a.x, y, 36, tabs, tab_, live); k >= 0) tab_ = k;
    y += 48;

    RectF list{ a.x, y, a.w, a.b() - y };
    float maxScroll = std::max(0.f, height_[tab_] - list.h);
    if (live && ui.Hover(list)) scroll_[tab_] -= ui.wheel * 120.f;
    scroll_[tab_] = std::clamp(scroll_[tab_], 0.f, maxScroll);
    float sy = ui.Anim(MakeId("dd-scroll", tab_), scroll_[tab_], 16.f);
    ui.BeginList(list, sy, maxScroll);
    RectF in{ list.x, list.y + 4 - sy, list.w, list.h };
    float h = tab_ == 0 ? Overview(ui, d, in, live) : tab_ == 1 ? Health(ui, d, in) : tab_ == 2 ? SpeedTab(ui, d, in, live) : tab_ == 3 ? SurfaceTab(ui, d, in, live) : Tools(ui, d, in, live);
    if (std::fabs(h + 16 - height_[tab_]) > 0.5f) { height_[tab_] = h + 16; ui.KeepAnimating(); }
    ui.EndList();
    if (ui.Focused() != lastFocus_) {   // Tab reaches what is out of view: bring it in
        lastFocus_ = ui.Focused();
        if (const RectF* f = ui.FocusRect(); f && f->x >= list.x - 1 && f->y + sy >= list.y && live)
            scroll_[tab_] = Ui::Reveal(scroll_[tab_], f->y - list.y + sy, f->h, list.h, maxScroll);
    }
    ui.g.SetOpacity(o);
}

float Detail::Banner(Ui& ui, const Disk& d, float x, float y, float w, bool live) {
    const Job& j = s_.job;
    if (!Host::IsAdmin()) {
        RectF b{ x, y, w, 52 };
        ui.g.FillRound(b, 12, WithAlpha(ui.pal.warn, 0.10f));
        ui.g.Icon(Glyph::Shield, { b.x + 14, b.y, 28, b.h }, 16.f, ui.pal.warn);
        std::wstring t = T(L"La salud de los discos y su mantenimiento necesitan permisos de administrador.");
        ui.g.Text(t, { b.x + 50, b.y, b.w - 300, b.h }, 13.f, ui.pal.text, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, true, true);
        ui.AccText(MakeId("dd-admin"), b, t);
        if (ui.Button(MakeId("dd-elev"), { b.r() - 228, b.y + 9, 214, 34 }, T(L"Reiniciar como administrador"), BtnStyle::Secondary, live, Glyph::Shield)) Host::RestartAsAdmin(PageDrives);
        return 64;
    }
    if (!j.running) return 0;
    RectF b{ x, y, w, 62 };
    ui.Card(b, 12, 0.3f);
    ui.g.StrokeRoundGradient(b, 12, WithAlpha(ui.pal.accent, 0.5f), WithAlpha(ui.pal.accent2, 0.3f), 1.2f);
    ui.Spinner(b.x + 28, b.y + 28, 11, ui.pal.accent, 2.5f);
    std::wstring head = ::Show(j.title), now = ::Show(j.now);
    if (j.disk >= 0 && j.disk != d.number) for (auto& o : s_.disks) if (o.number == j.disk) head += L": " + DiskTitle(o);
    if (j.frac >= 0) head += L"  \x00B7  " + Num(j.frac * 100, 0) + L" %";
    ui.g.Text(head, { b.x + 52, b.y + 8, b.w - 200, 20 }, 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.g.Text(now, { b.x + 52, b.y + 28, b.w - 200, 18 }, 12.f, ui.pal.textDim);
    ui.AccText(MakeId("dd-job"), b, head); ui.AccHelp(now);
    if (j.canStop && ui.Button(MakeId("dd-stop"), { b.r() - 126, b.y + 12, 112, 32 }, T(L"Detener"), BtnStyle::Secondary, live && !*j.cancel, Glyph::Cancel)) *j.cancel = true;
    RectF bar{ b.x + 16, b.b() - 8, b.w - 32, 3 };
    if (j.frac >= 0) ui.ProgressBar(bar, ui.Anim(MakeId("dd-bar"), j.frac, 8.f), ui.pal.accent); else ui.Indeterminate(bar, ui.pal.accent);
    return 74;
}

namespace {
float Heading(Ui& ui, const std::wstring& t, float x, float y, float w) {
    ui.g.Text(t, { x + 4, y, w, 22 }, 12.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.AccText(MakeId(t, 77), { x + 4, y, w, 22 }, t);
    return 28;
}
// One line with its icon, wrapped if needed. Returns its height.
float Row(Ui& ui, Id id, const Line& l, float x, float y, float w) {
    std::wstring t = Show(l.text); float h = 0;
    ui.g.MeasureText(t, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, w - 26, &h); h = std::max(18.f, h);
    ui.g.Icon(ToneGlyph(l.tone), { x, y, 18, 18 }, 12.f, ToneColor(ui.pal, l.tone));
    ui.g.Text(t, { x + 26, y, w - 26, h + 4 }, 12.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
    ui.AccText(id, { x, y, w, h }, t);
    return h + 6;
}
float Lines(Ui& ui, const char* id, const std::vector<Line>& v, float x, float y, float w) {
    if (v.empty()) return 0;
    float h = 12;
    for (auto& l : v) { float k = 0; ui.g.MeasureText(Show(l.text), 12.5f, DWRITE_FONT_WEIGHT_NORMAL, w - 58, &k); h += std::max(18.f, k) + 6; }
    h += 6;
    ui.Card({ x, y, w, h }, 12, 0);
    float ly = y + 12;
    for (size_t i = 0; i < v.size(); ++i) ly += Row(ui, MakeId(id, i), v[i], x + 16, ly, w - 32);
    return h;
}
void Cell(Ui& ui, Id id, const RectF& c, const std::wstring& label, const std::wstring& value, float size = 15.f) {
    ui.g.FillRound(c, 10, WithAlpha(ui.pal.surfaceHi, 0.6f));
    ui.g.Text(label, { c.x + 12, c.y + 7, c.w - 16, 16 }, 11.f, ui.pal.textFaint);
    float fs = size, tw = ui.g.MeasureText(value, fs, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    if (tw > c.w - 20) fs = std::max(10.5f, fs * (c.w - 20) / tw);
    ui.g.Text(value, { c.x + 12, c.y + 23, c.w - 16, c.h - 28 }, fs, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ui.AccText(id, c, label + L": " + value);
}
float Grid(Ui& ui, const char* id, const std::vector<std::pair<std::wstring, std::wstring>>& v, float x, float y, float w) {
    int cols = w > 760 ? 4 : 3; float cw = (w + 8) / cols;
    for (size_t i = 0; i < v.size(); ++i) Cell(ui, MakeId(id, i), { x + (i % cols) * cw, y + (i / cols) * 58.f, cw - 8, 50 }, v[i].first, v[i].second, 13.5f);
    return ((v.size() + cols - 1) / cols) * 58.f;
}
std::wstring YesNo(int v) { return v < 0 ? T(L"No disponible") : v ? T(L"Sí") : T(L"No"); }
}

// What is wrong with the disk, each thing with what to do about it and its buttons. Returns its height, 0 when there is nothing.
float Detail::Todo(Ui& ui, const Disk& d, float x, float y, float w, bool live) {
    struct It { Tone tone; std::wstring text; Advice::Info in; wchar_t letter; float h1 = 0, h2 = 0; };
    std::vector<It> v;
    DiskState& st = s_.Of(d);
    auto add = [&](const Finding& f) { DiskState one; one.rep.found = { f }; Tone k; Summary(one, &k); v.push_back({ k, ::Show(Describe(f)), Advice::Of(f.p), f.v.letter }); };
    for (auto& f : st.rep.found) add(f);
    const auto as = Drives::Assess(d.kind, d.h).state;
    if (!st.analysed && (as == State::Bad || as == State::Watch)) { Finding f{}; f.p = as == State::Bad ? Problem::HealthBad : Problem::HealthWatch; add(f); }
    if (st.cap && st.cap->verdict == Verdict::Fake)
        v.push_back({ Tone::Err, Lang::Fmt(T(L"Almacenamiento falso: anuncia {0}, pero solo guarda {1}. Lo que pase de ahí se pierde."), { FormatBytes(st.cap->claimed ? st.cap->claimed : d.size), FormatBytes(st.cap->real) }), Advice::Of(Advice::State::DriveFake), 0 });
    if (v.empty()) return 0;
    const float tw = w - 58; float h = 12;
    for (auto& i : v) {
        i.h1 = i.h2 = 0;
        ui.g.MeasureText(i.text, 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, tw, &i.h1); ui.g.MeasureText(T(i.in.help), 12.5f, DWRITE_FONT_WEIGHT_NORMAL, tw, &i.h2);
        h += i.h1 + 4 + i.h2 + 10 + 32 + 16;
    }
    ui.Card({ x, y, w, h }, 12, 0);
    float iy = y + 14;
    const bool idle = live && !s_.job.running, admin = idle && Host::IsAdmin();
    for (size_t n = 0; n < v.size(); ++n) {
        const It& i = v[n];
        if (n) ui.g.Line(x + 16, iy - 9, x + w - 16, iy - 9, WithAlpha(ui.pal.textFaint, 0.16f));
        ui.g.Icon(ToneGlyph(i.tone), { x + 16, iy, 18, 18 }, 12.f, ToneColor(ui.pal, i.tone));
        ui.g.Text(i.text, { x + 42, iy, tw, i.h1 + 4 }, 13.f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Left, false, true);
        ui.g.Text(T(i.in.help), { x + 42, iy + i.h1 + 4, tw, i.h2 + 4 }, 12.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("dd-find", n), { x, iy, w, i.h1 + i.h2 + 4 }, i.text); ui.AccHelp(T(i.in.help));
        float bx = x + 42; const float by = iy + i.h1 + 4 + i.h2 + 10; int k = 0;
        auto button = [&](unsigned what, const std::wstring& l, wchar_t g, bool on, bool first = false) {
            if (!(i.in.acts & what)) return false;
            const float bw = ui.g.MeasureText(l, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
            RectF b{ bx, by, bw, 32 }; bx += bw + 8;
            const bool hit = ui.Button(MakeId("dd-do", n * 16 + k++), b, l, first ? BtnStyle::Primary : BtnStyle::Secondary, on, g);
            ui.acc.back().name = l + L": " + i.text;
            return hit;
        };
        if (button(Advice::Heal, T(L"Sanar"), Glyph::Health, admin, true)) AskHeal(ui, ask_, s_, d);
        if (i.letter && button(Advice::Drive, Lang::Fmt(T(L"Abrir {0}"), { Colon(i.letter) }), Glyph::OpenFolder, live)) Dlg::Launch(std::wstring(1, i.letter) + L":\\");
        if (button(Advice::Sectors, T(L"Sectores"), Glyph::Scan, live)) { tab_ = 3; ui.KeepAnimating(); }
        if (button(Advice::Tools, T(L"Herramientas"), Glyph::Repair, live)) { tab_ = 4; ui.KeepAnimating(); }
        if (button(Advice::Link, i.in.linkText ? T(i.in.linkText) : L"", Glyph::Windows, live)) Dlg::Launch(i.in.link);
        if (button(Advice::Analyse, T(L"Analizar de nuevo"), Glyph::Refresh, admin)) s_.Analyse({ d });
        iy = by + 32 + 18;
    }
    return h;
}

float Detail::Overview(Ui& ui, const Disk& d, RectF a, bool live) {
    float y = a.y; DiskState& st = s_.Of(d);
    if (!st.log.empty()) {
        if (std::any_of(st.log.begin(), st.log.end(), [](auto& l) { return l.tone == Tone::Err; })) {   // what failed is repeated from there
            std::wstring l = T(L"Herramientas"); const float bw = ui.g.MeasureText(l, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
            if (ui.Button(MakeId("dd-log-go"), { a.r() - bw - 2, y - 2, bw, 28 }, l, BtnStyle::Secondary, live, Glyph::Repair)) tab_ = 4;
        }
        y += Heading(ui, T(L"Última operación"), a.x, y, a.w); y += Lines(ui, "dd-log", st.log, a.x, y, a.w) + 14; }
    y += Heading(ui, T(L"Estado"), a.x, y, a.w);
    if (float h = Todo(ui, d, a.x, y, a.w, live)) y += h + 10;
    std::vector<Line> f;
    if (!st.analysed) f.push_back({ Tone::Info, Lazy(L"Todavía no se ha analizado. El análisis no borra nada; si Windows encuentra un fallo menor, lo corrige al momento.") });
    else {
        Tone t; LazyText sum = Summary(st, &t);
        if (st.rep.found.empty()) f.push_back({ t, sum });
        for (auto& n : st.rep.notes) f.push_back({ Tone::Ok, n });
    }
    for (auto* r : Drives::Assess(d.kind, d.h).reasons) f.push_back({ Tone::Warn, Lazy(r) });
    y += Lines(ui, "dd-state", f, a.x, y, a.w) + 14;
    y += Heading(ui, T(L"Información"), a.x, y, a.w);
    const std::wstring na = T(L"No disponible");
    auto text = [&](const std::wstring& s) { return s.empty() ? na : s; };
    y += Grid(ui, "dd-info", {
        { T(L"Marca"), text(d.vendor) }, { T(L"Número de serie"), text(d.serial) }, { T(L"Firmware"), text(d.firmware) }, { T(L"Conexión"), text(d.bus) },
        { T(L"Capacidad"), FormatBytes(d.size) }, { T(L"Tabla de particiones"), d.gpt == 1 ? L"GPT" : d.gpt == 0 ? L"MBR" : std::wstring(T(L"Ninguna")) },
        { T(L"Particiones"), std::to_wstring(d.partitions) }, { T(L"Tamaño de sector"), std::to_wstring(d.logicalSector) + L" / " + std::to_wstring(d.physicalSector) },
        { T(L"Admite TRIM"), YesNo(d.trim) }, { T(L"Solo lectura"), YesNo(d.readOnly) }, { T(L"Conectado en Windows"), YesNo(d.offline < 0 ? -1 : !d.offline) },
        { T(L"Capacidad comprobada"), !st.cap ? std::wstring(T(L"Sin comprobar")) : st.cap->verdict == Verdict::Genuine ? std::wstring(T(L"Real")) : st.cap->verdict == Verdict::Fake ? Lang::Fmt(T(L"Falsa: {0} reales"), { FormatBytes(st.cap->real) }) : na } }, a.x, y, a.w) + 6;
    std::vector<const Volume*> vols;
    for (auto& v : d.vols) vols.push_back(&v);
    for (auto& v : d.noLetter) vols.push_back(&v);
    if (!vols.empty()) y += Heading(ui, T(L"Particiones con archivos"), a.x, y, a.w);
    for (auto* v : vols) {
        RectF r{ a.x, y, a.w, 46 };
        ui.Card(r, 10, 0);
        std::wstring l = v->letter ? Colon(v->letter) : L"\x2014", name = v->label.empty() ? std::wstring(T(L"Disco local")) : v->label;
        std::wstring fs = v->locked ? L"BitLocker" : v->raw ? std::wstring(T(L"No reconocida")) : v->fs;
        std::wstring right = v->total ? Lang::Fmt(T(L"{0} libres de {1}"), { FormatBytes(v->free), FormatBytes(v->total) }) : FormatBytes(v->length);
        ui.g.FillRound({ r.x + 14, r.y + 10, 34, 26 }, 8, WithAlpha(ui.pal.accent, 0.12f));
        ui.g.Text(l, { r.x + 14, r.y + 10, 34, 26 }, 13.f, ui.pal.accent, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        float rx = r.r() - 16;
        // Nearly full: the way to make room. Limpieza only cleans the unit of Windows; the others are opened.
        if (v->letter && !v->raw && !v->locked && v->total && v->free < v->total * 15 / 100) {
            std::wstring b = v->system ? std::wstring(T(L"Liberar espacio")) : Lang::Fmt(T(L"Abrir {0}"), { l }); const float bw = ui.g.MeasureText(b, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 50;
            if (ui.Button(MakeId("dd-free", v->offset), { r.r() - 8 - bw, r.y + 7, bw, 32 }, b, BtnStyle::Secondary, live, v->system ? Glyph::Sparkle : Glyph::OpenFolder)) { if (v->system) Host::ShowPage(PageCleaner); else Dlg::Launch(std::wstring(1, v->letter) + L":\\"); }
            rx -= bw + 4;
        }
        ui.g.Text(name + L"  \x00B7  " + fs, { r.x + 60, r.y, rx - 214 - 12 - (r.x + 60), r.h }, 13.f, v->raw ? ui.pal.err : ui.pal.text);
        ui.g.Text(right, { rx - 214, r.y, 214, r.h }, 12.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
        ui.AccText(MakeId("dd-vol", v->offset), r, l + L" " + name + L", " + fs + L", " + right);
        y += 52;
    }
    return y - a.y;
}

float Detail::Health(Ui& ui, const Disk& d, RectF a) {
    float y = a.y; const auto& h = d.h; const std::wstring na = T(L"No disponible");
    auto n = [&](int64_t v, const wchar_t* unit = L"") { return v < 0 ? na : Num((double)v, 0) + unit; };
    auto tb = [&](double v) { return v < 0 ? na : FormatBytes((uint64_t)(v * 1e12)); };
    if (!h.source && h.windows < 0) {
        y += Lines(ui, "dd-nosmart", { { Tone::Info, Lazy(d.fileBacked ? L"Es un disco virtual: no tiene datos de salud." : L"Este disco o su adaptador no comparten los datos de salud (SMART). La lectura de sectores sí funciona.") } }, a.x, y, a.w) + 14;
    }
    std::vector<std::pair<std::wstring, std::wstring>> v{
        { T(L"Temperatura"), n(h.tempC, L" \x00B0" L"C") }, { T(L"Horas de uso"), n(h.powerOnHours, L" h") }, { T(L"Encendidos"), n(h.powerCycles) } };
    if (d.kind != Kind::Hdd) v.push_back({ T(L"Vida útil estimada"), n(h.lifePct, L" %") });
    v.push_back({ T(L"Datos escritos"), tb(h.writtenTB) });
    if (d.kind == Kind::NvmeSsd) {
        v.push_back({ T(L"Datos leídos"), tb(h.readTB) }); v.push_back({ T(L"Reserva disponible"), n(h.sparePct, L" %") }); v.push_back({ T(L"Errores no corregidos"), n(h.mediaErrors) });
        v.push_back({ T(L"Apagados inesperados"), n(h.unsafeStops) }); v.push_back({ T(L"Entradas de error"), n(h.errorLog) });
    } else {
        v.push_back({ T(L"Sectores reasignados"), n(h.reallocated) }); v.push_back({ T(L"Sectores pendientes"), n(h.pending) }); v.push_back({ T(L"Sectores ilegibles"), n(h.uncorrectable) });
    }
    y += Grid(ui, "dd-smart", v, a.x, y, a.w) + 6;
    if (h.attrs.empty()) return y - a.y;
    y += Heading(ui, T(L"Tabla SMART"), a.x, y, a.w);
    const float rh = 26, c[5] = { a.x + 16, a.r() - 420, a.r() - 330, a.r() - 240, a.r() - 150 };
    ui.Card({ a.x, y, a.w, rh * (h.attrs.size() + 1) + 14 }, 12, 0);
    y += 6;
    auto cell = [&](int i, const std::wstring& t, D2D1_COLOR_F col, bool b) { ui.g.Text(t, { c[i], y, i == 0 ? c[1] - c[0] - 8 : i == 4 ? 134.f : 80.f, rh }, 12.f, col, b ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, i ? Align::Right : Align::Left); };
    const std::wstring head[5] = { T(L"Atributo"), T(L"Actual"), T(L"Peor"), T(L"Umbral"), T(L"Valor") };
    for (int i = 0; i < 5; ++i) cell(i, head[i], ui.pal.textFaint, true);
    y += rh;
    for (size_t i = 0; i < h.attrs.size(); ++i) {
        auto& x = h.attrs[i];
        const wchar_t* nm = Drives::AttrName(x.id);
        wchar_t id[8]; swprintf_s(id, L"%02X  ", x.id);
        std::wstring name = id + (nm ? std::wstring(T(nm)) : Lang::Fmt(T(L"Atributo {0}"), { std::to_wstring(x.id) }));
        bool failed = x.threshold > 0 && x.value <= x.threshold, bad = (x.id == 5 || x.id == 197 || x.id == 198) && (x.raw & 0xFFFFFFFF);
        uint64_t raw = x.id == 190 || x.id == 194 ? x.raw & 0xFF : x.id == 9 ? x.raw & 0xFFFFFFFF : x.raw;
        if (i % 2 == 0) ui.g.FillRect({ a.x + 6, y, a.w - 12, rh }, WithAlpha(ui.pal.text, 0.025f));
        D2D1_COLOR_F col = failed ? ui.pal.err : bad ? ui.pal.warn : ui.pal.text;
        std::wstring s[5] = { name, std::to_wstring(x.value), std::to_wstring(x.worst), x.threshold < 0 ? L"\x2014" : std::to_wstring(x.threshold), Num((double)raw, 0) };
        for (int k = 0; k < 5; ++k) cell(k, s[k], k ? (failed || bad ? col : ui.pal.textDim) : col, false);
        ui.AccText(MakeId("dd-attr", i), { a.x, y, a.w, rh }, name + L": " + s[4]);
        ui.AccHelp(head[1] + L" " + s[1] + L", " + head[2] + L" " + s[2] + L", " + head[3] + L" " + s[3]);
        y += rh;
    }
    return y + 14 - a.y;
}

void Detail::Chart(Ui& ui, const Disk& d, const RectF& r) {
    ui.Card(r, 12, 0);
    auto it = s_.live.find(d.number);
    static const std::vector<Sample> none;
    const auto& v = it == s_.live.end() ? none : it->second;
    float peak = 1;
    for (auto& s : v) peak = std::max({ peak, s.read, s.write });
    float p10 = powf(10.f, floorf(log10f(peak))); peak = peak <= p10 ? p10 : peak <= 2 * p10 ? 2 * p10 : peak <= 5 * p10 ? 5 * p10 : 10 * p10;   // a round top
    Sample now = v.empty() ? Sample{} : v.back();
    // Legend with the current values.
    float lx = r.x + 16;
    auto legend = [&](const wchar_t* es, double x, D2D1_COLOR_F c) {
        std::wstring t = std::wstring(T(es)) + L"  " + Rate(x);
        ui.g.FillRound({ lx, r.y + 18, 10, 3 }, 1.5f, c);
        ui.g.Text(t, { lx + 16, r.y + 8, 200, 22 }, 12.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        lx += ui.g.MeasureText(t, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 40;
        return t; };
    std::wstring all = legend(L"Lectura", now.read, ui.pal.accent);   // one by one: each call moves lx
    all += L", " + legend(L"Escritura", now.write, ui.pal.accent3);
    std::wstring rest = Lang::Fmt(T(L"Ocupado {0} %  \x00B7  Respuesta {1} ms"), { Num(now.busy * 100, 0), Num(now.latency, 1) });
    ui.g.Text(rest, { r.x + 16, r.y + 8, r.w - 32, 22 }, 12.f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Right);
    ui.AccText(MakeId("dd-chart"), r, all + L", " + rest);
    RectF p{ r.x + 16, r.y + 40, r.w - 88, r.h - 56 };
    for (int i = 0; i <= 2; ++i) {
        float gy = p.y + p.h * i / 2;
        ui.g.FillRect({ p.x, gy, p.w, 1 }, WithAlpha(ui.pal.textFaint, 0.18f));
        ui.g.Text(Num(peak * (2 - i) / 2, peak < 10 ? 1 : 0), { p.r() + 8, gy - 8, 56, 16 }, 10.5f, ui.pal.textFaint);
    }
    auto line = [&](float Sample::* m, D2D1_COLOR_F c) {
        for (size_t i = 1; i < v.size(); ++i) {
            auto X = [&](size_t k) { return p.r() - (float)(v.size() - 1 - k) * p.w / 59; };
            ui.g.Line(X(i - 1), p.b() - p.h * (v[i - 1].*m) / peak, X(i), p.b() - p.h * (v[i].*m) / peak, c, 2.f);
        } };
    line(&Sample::write, ui.pal.accent3);
    line(&Sample::read, ui.pal.accent);
}

float Detail::SpeedTab(Ui& ui, const Disk& d, RectF a, bool live) {
    float y = a.y; DiskState& st = s_.Of(d);
    y += Heading(ui, T(L"Actividad ahora"), a.x, y, a.w);
    Chart(ui, d, { a.x, y, a.w, 170 }); y += 184;
    y += Heading(ui, T(L"Prueba de velocidad"), a.x, y, a.w);
    const bool admin = Host::IsAdmin();
    const std::wstring na = L"\x2014";
    Speed s = st.speed.value_or(Speed{});
    float cw = (a.w + 8) / 4;
    auto mb = [&](double v) { return v < 0 ? na : Rate(v); };
    auto io = [&](double v) { return v < 0 ? na : Num(v, 0) + L" IOPS"; };
    Cell(ui, MakeId("dd-sp", 0), { a.x, y, cw - 8, 66 }, T(L"Lectura seguida"), mb(s.readMBs), 20.f);
    Cell(ui, MakeId("dd-sp", 1), { a.x + cw, y, cw - 8, 66 }, T(L"Escritura seguida"), mb(s.writeMBs), 20.f);
    Cell(ui, MakeId("dd-sp", 2), { a.x + 2 * cw, y, cw - 8, 66 }, T(L"Lectura aleatoria 4K"), io(s.readIops), 20.f);
    Cell(ui, MakeId("dd-sp", 3), { a.x + 3 * cw, y, cw - 8, 66 }, T(L"Escritura aleatoria 4K"), io(s.writeIops), 20.f);
    y += 78;
    std::wstring l = T(L"Medir velocidad"); float bw = ui.g.MeasureText(l, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 64;
    if (ui.Button(MakeId("dd-sp-go"), { a.x, y, bw, 38 }, l, BtnStyle::Primary, live && admin && !s_.job.running, Glyph::Speed)) RunSpeed(d);
    std::wstring note = st.speed ? s.error ? Lang::Fmt(T(L"No se pudo medir: {0}"), { ErrorText(s.error) }) : s.cancelled ? std::wstring(T(L"Prueba detenida."))
                          : s.letter ? Lang::Fmt(T(L"Medido en {0}. Tiempo de respuesta: {1} ms."), { Colon(s.letter), Num(s.latencyUs / 1000, 2) })
                          : Lang::Fmt(T(L"Solo lectura: no hay espacio libre donde escribir la prueba. Tiempo de respuesta: {0} ms."), { Num(s.latencyUs / 1000, 2) })
                          : std::wstring(T(L"Dura menos de un minuto en la mayoría de los discos. Crea un archivo temporal en el espacio libre y lo borra al terminar."));
    ui.g.Text(note, { a.x + bw + 16, y, a.w - bw - 16, 38 }, 12.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, true, true);
    ui.AccText(MakeId("dd-sp-note"), { a.x + bw + 16, y, a.w - bw - 16, 38 }, note);
    return y + 50 - a.y;
}

float Detail::SurfaceTab(Ui& ui, const Disk& d, RectF a, bool live) {
    float y = a.y; DiskState& st = s_.Of(d);
    const Surface* s = st.surface ? &*st.surface : nullptr;
    const bool can = live && !s_.job.running && Host::IsAdmin();
    const int cols = 48, rows = (int)kCells / cols;
    const float gap = 3, cw = (a.w - 32 + gap) / cols, chh = 17;
    RectF m{ a.x, y, a.w, rows * chh + 64 };
    ui.Card(m, 12, 0);
    int bad = 0, slow = 0;
    for (size_t i = 0; i < kCells; ++i) {
        uint8_t c = s && i < s->cells.size() ? s->cells[i] : (uint8_t)Unread;
        bad += c == Bad; slow += c == Slow;
        D2D1_COLOR_F col = c == Good ? WithAlpha(ui.pal.ok, 0.75f) : c == Slow ? ui.pal.warn : c == Bad ? ui.pal.err : WithAlpha(ui.pal.text, 0.07f);
        ui.g.FillRound({ m.x + 16 + (i % cols) * cw, m.y + 16 + (i / cols) * chh, cw - gap, chh - gap }, 3, col);
    }
    float lx = m.x + 16, ly = m.b() - 34;
    auto key = [&](const wchar_t* es, D2D1_COLOR_F c) { std::wstring t = T(es); ui.g.FillRound({ lx, ly + 6, 10, 10 }, 3, c); ui.g.Text(t, { lx + 16, ly, 160, 22 }, 11.5f, ui.pal.textDim); lx += ui.g.MeasureText(t, 11.5f) + 38; };
    key(L"Bien", WithAlpha(ui.pal.ok, 0.75f)); key(L"Lento", ui.pal.warn); key(L"Ilegible", ui.pal.err); key(L"Sin leer", WithAlpha(ui.pal.text, 0.14f));
    std::wstring info;
    if (s) {
        uint64_t bytes = 0; for (auto& x : s->bad) bytes += x.len;
        info = s->error ? Lang::Fmt(T(L"La lectura se interrumpió: {0}"), { ErrorText(s->error) })
             : Lang::Fmt(T(s->bad.empty() ? L"{0} leídos, sin errores" : L"{0} leídos, {1} ilegibles"), { FormatBytes(s->read), FormatBytes(bytes) });
    }
    ui.g.Text(info, { lx, ly, m.r() - 16 - lx, 22 }, 12.f, bad ? ui.pal.err : ui.pal.textDim, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Right);
    ui.AccText(MakeId("dd-map"), m, T(L"Mapa de sectores")); ui.AccHelp(info);
    y = m.b() + 12;
    std::wstring q = T(L"Lectura rápida"), f = T(L"Lectura completa");
    float qw = ui.g.MeasureText(q, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 60, fw = ui.g.MeasureText(f, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 60;
    if (ui.Button(MakeId("dd-sf-q"), { a.x, y, qw, 38 }, q, BtnStyle::Secondary, can, Glyph::Search)) RunSurface(d, false);
    if (ui.Button(MakeId("dd-sf-f"), { a.x + qw + 10, y, fw, 38 }, f, BtnStyle::Primary, can, Glyph::Scan)) RunSurface(d, true);
    const std::wstring hint = T(L"Solo lee, no cambia nada. La rápida mira unos 600 puntos; la completa lee todo el disco y puede tardar horas en los grandes.");
    const float hw = a.w - qw - fw - 26; float hh = 0;                // three lines in the smallest window
    ui.g.MeasureText(hint, 12.f, DWRITE_FONT_WEIGHT_NORMAL, hw, &hh); hh = std::max(38.f, hh + 4);
    ui.g.Text(hint, { a.x + qw + fw + 26, y, hw, hh }, 12.f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, true, true);
    y += hh + 14;
    if (!s || (s->bad.empty() && !slow)) return y - a.y;
    std::vector<Line> l;
    if (slow && s->bad.empty()) l.push_back({ Tone::Warn, Lazy(L"Hay zonas que responden despacio. Puede ser otra tarea usando el disco; si se repite siempre en el mismo sitio, es desgaste.") });
    if (!s->bad.empty()) {
        l.push_back({ Tone::Err, Lazy(L"Lo que había en los sectores ilegibles ya no se puede leer. Repararlos hace que el disco los sustituya por otros de reserva; no recupera su contenido.") });
        for (size_t i = 0; i < st.files.size() && i < 8; ++i) l.push_back({ Tone::Warn, Pat(L"Archivo afectado: {0}", st.files[i]) });
        if (st.files.size() > 8) l.push_back({ Tone::Warn, Pat(L"Y {0} archivos más.", std::to_wstring(st.files.size() - 8)) });
        if (st.filesUnknown) l.push_back({ Tone::Info, Lazy(L"Puede haber otros archivos afectados que no se pueden identificar.") });
        if (s->truncated) l.push_back({ Tone::Err, Lazy(L"Hay demasiados sectores ilegibles para enumerarlos: este disco está fallando. Copia lo que puedas y sustitúyelo.") });
    }
    y += Lines(ui, "dd-sf", l, a.x, y, a.w) + 12;
    if (!s->bad.empty()) {
        const Protect g = s_.Guard(d);
        std::wstring r = T(L"Reparar sectores"); float rw = ui.g.MeasureText(r, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 60;
        if (ui.Button(MakeId("dd-sf-fix"), { a.x, y, rw, 38 }, r, BtnStyle::Primary, can && g == Protect::No, Glyph::Repair))
            ask_.Show(ui, Confirm::Careful, Glyph::Repair, T(L"¿Reparar los sectores ilegibles?"), DiskTitle(d), {
                T(L"Leaf Core intenta leerlos otra vez. Los que respondan se conservan; el resto se sobrescribe con ceros para que el disco los sustituya."),
                T(L"Los archivos que usaban esos sectores quedarán dañados. Copia antes lo que necesites."),
                T(L"El disco no se podrá usar mientras tanto.") }, T(L"Reparar"), [this, d] { RunSectors(d); });
        if (g != Protect::No) {
            std::wstring t = T(L"Windows está usando este disco. En Herramientas puedes programar la reparación para el próximo reinicio.");
            ui.g.Text(t, { a.x + rw + 16, y, a.w - rw - 16, 38 }, 12.5f, ui.pal.textDim, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, true, true);
            ui.AccText(MakeId("dd-sf-why"), { a.x + rw + 16, y, a.w - rw - 16, 38 }, t);
        }
        y += 50;
    }
    return y - a.y;
}

float Detail::Tools(Ui& ui, const Disk& d, RectF a, bool live) {
    float y = a.y; DiskState& st = s_.Of(d);
    const bool can = live && !s_.job.running && Host::IsAdmin();
    if (!st.log.empty()) { y += Lines(ui, "dd-tlog", st.log, a.x, y, a.w) + 14; }
    const Volume* v = nullptr;
    for (auto& x : d.vols) if (x.letter == vol_) v = &x;
    if (!v && !d.vols.empty()) { v = &d.vols[0]; vol_ = v->letter; }
    auto tool = [&](int id, wchar_t glyph, const std::wstring& title, const std::wstring& desc, const std::wstring& label, bool on, const std::wstring& why, BtnStyle style) {
        float dh = 0, bw = std::max(120.f, ui.g.MeasureText(label, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 36), tw = a.w - bw - 100;
        const std::wstring& text = on || why.empty() ? desc : why;
        ui.g.MeasureText(text, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, tw, &dh);
        RectF r{ a.x, y, a.w, std::max(68.f, dh + 46) };
        ui.Card(r, 12, 0);
        D2D1_COLOR_F c = style == BtnStyle::Danger ? ui.pal.err : ui.pal.accent;
        ui.g.FillEllipse(r.x + 36, r.y + r.h / 2, 18, 18, WithAlpha(c, on ? 0.14f : 0.06f));
        ui.g.Icon(glyph, { r.x + 18, r.y + r.h / 2 - 18, 36, 36 }, 15.f, on ? c : ui.pal.textFaint);
        ui.g.Text(title, { r.x + 68, r.y + 12, tw, 20 }, 13.5f, ui.pal.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        ui.g.Text(text, { r.x + 68, r.y + 33, tw, dh + 4 }, 12.5f, ui.pal.textFaint, DWRITE_FONT_WEIGHT_NORMAL, Align::Left, false, true);
        ui.AccText(MakeId("dd-tool-t", id), { r.x, r.y, r.w - bw - 20, r.h }, title); ui.AccHelp(text);
        bool hit = ui.Button(MakeId("dd-tool", id), { r.r() - bw - 16, r.y + r.h / 2 - 17, bw, 34 }, label, style, can && on);
        ui.acc.back().name = label + L": " + title;
        y += r.h + 8;
        return hit;
    };
    const std::wstring name = DiskTitle(d);
    y += Heading(ui, T(L"Reparar sin borrar"), a.x, y, a.w - 200);
    if (d.vols.size() > 1) {   // which volume the tools below work on
        std::vector<Ui::SegItem> it; int sel = 0;
        for (size_t i = 0; i < d.vols.size(); ++i) { it.push_back({ Colon(d.vols[i].letter), 0 }); if (d.vols[i].letter == vol_) sel = (int)i; }
        if (int k = ui.Segmented(MakeId("dd-vols"), a.x, y, 32, it, sel, live); k >= 0) { vol_ = d.vols[k].letter; v = &d.vols[k]; }
        y += 42;
    }
    const std::wstring noVol = T(L"Este disco no tiene ninguna unidad que se pueda usar ahora."), l = v ? Colon(v->letter) : L"";
    const bool usable = v && !v->raw && !v->locked && !v->fs.empty();
    const std::wstring when = v && v->system ? T(L"Windows está en esta unidad: se hará en el próximo reinicio, antes de que arranque. Leaf Core no reiniciará el equipo.")
                                             : T(L"La unidad no se podrá usar hasta que termine. Cierra los archivos que tengas abiertos en ella.");
    if (tool(0, Glyph::Repair, Lang::Fmt(T(L"Reparar el sistema de archivos de {0}"), { l }), T(L"Corrige carpetas, nombres y espacio mal anotados. Úsalo si hay archivos que no se abren o Windows avisa de errores."), T(L"Reparar"), usable, noVol, BtnStyle::Secondary))
        ask_.Show(ui, Confirm::Simple, Glyph::Repair, Lang::Fmt(T(L"¿Reparar {0}?"), { l }), name, { when, T(L"No se puede detener a mitad.") }, T(L"Reparar"), [this, d, x = *v] { RunCheck(d, x, false); });
    if (tool(1, Glyph::Scan, Lang::Fmt(T(L"Rescatar datos de sectores dañados en {0}"), { l }), T(L"Lee toda la unidad, recupera lo que aún responde y aparta las zonas dañadas para que Windows no las use. Puede tardar horas."), T(L"Rescatar"), usable, noVol, BtnStyle::Secondary))
        ask_.Show(ui, Confirm::Careful, Glyph::Scan, Lang::Fmt(T(L"¿Rescatar los datos de {0}?"), { l }), name, { when, T(L"Puede tardar horas y no se puede detener a mitad."),
            T(L"Si el disco está fallando, copia antes tus archivos importantes: leerlo entero lo fuerza.") }, T(L"Rescatar"), [this, d, x = *v] { RunCheck(d, x, true); });
    const Finding* boot = nullptr;
    for (auto& f : st.rep.found) if (f.p == Problem::BootSector) boot = &f;
    if (tool(2, Glyph::OpenFolder, T(L"Recuperar una partición que Windows pide formatear"), T(L"Repara el arranque de la partición con la copia que guarda el propio disco. Los archivos no se tocan."), T(L"Recuperar"),
             boot != nullptr, T(st.analysed ? L"El análisis no ha encontrado ninguna partición en ese estado que se pueda recuperar." : L"Analiza antes el disco para saber si hace falta."), BtnStyle::Secondary))
        AskHeal(ui, ask_, s_, d);
    if (d.offline == 1 || d.readOnly == 1) {
        if (tool(3, Glyph::Unlock, T(L"Conectar el disco y permitir escritura"), T(L"Windows lo tiene desconectado o en solo lectura, algo habitual en servidores."), T(L"Conectar"), true, L"", BtnStyle::Secondary))
            s_.Start(d.number, false, Lazy(L"Conectando el disco..."), [this, d](Ctx&) { DWORD e = MakeUsable(d); Sleep(1500);
                return [this, d, e] { s_.Of(d).log = { e ? Line{ Tone::Err, Pat(L"No se pudo cambiar el estado del disco: {0}", ErrorText(e)) } : Line{ Tone::Ok, Lazy(L"El disco vuelve a estar conectado y admite escritura.") } }; }; });
    }
    if (!d.noLetter.empty() && tool(4, Glyph::Letter, T(L"Mostrar una partición sin letra"), T(L"Hay una partición con archivos que no aparece en el Explorador. Se le asigna una letra libre."), T(L"Mostrar"), true, L"", BtnStyle::Secondary))
        s_.Start(d.number, false, Lazy(L"Asignando una letra..."), [this, d](Ctx&) { wchar_t c = 0; DWORD e = AssignLetter(d.noLetter[0], &c);
            return [this, d, e, c] { s_.Of(d).log = { e ? Line{ Tone::Err, Pat(L"No se pudo asignar una letra: {0}", ErrorText(e)) } : Line{ Tone::Ok, Pat(L"La partición aparece ahora como {0}", Colon(c)) } }; }; });
    if (tool(5, Glyph::Sparkle, Lang::Fmt(T(L"Optimizar {0}"), { l }), T(d.kind == Kind::Hdd ? L"Desfragmenta la unidad si Windows lo recomienda." : L"Avisa al SSD de qué espacio está libre (TRIM) para que mantenga su velocidad."), T(L"Optimizar"),
             usable && CanOptimize(d) && Drives::Assess(d.kind, d.h).state != State::Bad, usable ? T(L"No es recomendable en este tipo de disco o en su estado actual.") : noVol, BtnStyle::Secondary))
        RunOptimize(d, *v);

    y += 8;
    y += Heading(ui, T(L"Almacenamiento falso"), a.x, y, a.w);
    const Protect g = s_.Guard(d);
    const std::wstring why = g == Protect::No ? L"" : T(ProtectText(g));
    const bool fake = st.cap && st.cap->verdict == Verdict::Fake && st.cap->real;
    if (tool(6, Glyph::Usb, T(L"Comprobar la capacidad real"), T(L"Detecta memorias y discos que anuncian más espacio del que tienen. Escribe unas marcas de prueba y después devuelve lo que había."), T(L"Comprobar"), g == Protect::No, why, BtnStyle::Secondary))
        ask_.Show(ui, Confirm::Careful, Glyph::Usb, T(L"¿Comprobar la capacidad real?"), name, {
            T(L"Se escriben marcas en unas zonas del disco y se mira si siguen ahí. Al terminar se devuelve lo que había."),
            T(L"El disco no se podrá usar mientras tanto. No lo desconectes.") }, T(L"Comprobar"), [this, d] { RunProbe(d); });
    if (tool(7, Glyph::Drive, T(L"Ajustar a su capacidad real"), fake ? Lang::Fmt(T(L"Borra el disco y crea una sola partición de {0}, su tamaño real. Funcionará bien en cualquier equipo mientras nadie lo vuelva a particionar."), { FormatBytes(st.cap->real) }) : L"",
             T(L"Ajustar"), g == Protect::No && fake, g != Protect::No ? why : std::wstring(T(L"Comprueba antes la capacidad real. Solo se activa si es falsa.")), BtnStyle::Danger))
        ask_.Show(ui, Confirm::Erase, Glyph::Drive, T(L"¿Borrar el disco y ajustar su capacidad?"), name + L"  \x00B7  " + FormatBytes(d.size), {
            Lang::Fmt(T(L"Se borra todo el disco y se crea una partición de {0}."), { FormatBytes(st.cap->real) }),
            T(L"Los archivos que se guardaron más allá de esa capacidad ya estaban perdidos."),
            T(L"El propio disco seguirá anunciando su capacidad falsa: eso está en su chip y no se puede cambiar desde Windows. No lo uses para nada importante.") },
            T(L"Borrar y ajustar"), [this, d, r = st.cap->real] { RunRenew(d, RenewMode::RealSize, r); });

    y += 8;
    y += Heading(ui, T(L"Dejar como nuevo (borra todo el disco)"), a.x, y, a.w);
    std::wstring letters; for (auto& x : d.vols) letters += (letters.empty() ? L"" : L", ") + Colon(x.letter);
    auto erase = [&](RenewMode m) {
        std::vector<std::wstring> b;
        b.push_back(letters.empty() ? std::wstring(T(L"Se borra todo el contenido del disco.")) : Lang::Fmt(T(L"Se borra todo el contenido del disco, incluidas estas unidades: {0}"), { letters }));
        if (m == RenewMode::Full) { b.push_back(T(L"Después se escribe y se comprueba cada sector. En discos grandes puede tardar muchas horas.")); b.push_back(T(L"Si quedan zonas dañadas se apartan, pero el disco seguirá siendo poco fiable: el daño físico no se arregla con programas.")); }
        b.push_back(T(L"Al terminar tendrá una sola partición vacía y lista para usar."));
        ask_.Show(ui, Confirm::Erase, Glyph::Delete, T(L"¿Borrar todo el disco?"), name + L"  \x00B7  " + FormatBytes(d.size), b, T(L"Borrar todo"), [this, d, m] { RunRenew(d, m, 0); });
    };
    if (tool(8, Glyph::Delete, T(L"Rápido"), T(L"Borra las particiones, crea una nueva y le da formato. Resuelve particiones dañadas que no se pueden recuperar."), T(L"Borrar..."), g == Protect::No, why, BtnStyle::Danger)) erase(RenewMode::Quick);
    if (tool(9, Glyph::Recycle, T(L"Completo"), T(L"Además escribe y comprueba cada sector: el disco sustituye los dañados por los de reserva y se detecta la capacidad falsa."), T(L"Borrar..."), g == Protect::No, why, BtnStyle::Danger)) erase(RenewMode::Full);
    return y - a.y;
}

// ---------- running the tools ----------
void Detail::RunSurface(const Disk& d, bool full) {
    s_.Of(d).surface = Surface{};
    s_.Start(d.number, true, Lazy(full ? L"Lectura completa" : L"Lectura rápida"), [this, d, full](Ctx& c) {
        DWORD e = 0; Surface s; std::vector<std::wstring> files; bool unknown = false;
        if (auto dev = OpenDisk(d, false, &e)) {
            c.say(Lazy(L"Leyendo el disco..."), 0);
            s = ScanSurface(*dev, full, c.cancel, [&](const Surface& x) { c.say(nullptr, x.frac); Host::Post([this, k = Shared::Key(d), x] { s_.states[k].surface = x; }); });
        } else s.error = e;
        if (!s.bad.empty()) { c.say(Lazy(L"Buscando los archivos afectados..."), -1); files = FilesAt(d, s.bad, 200, &unknown); }
        return [this, d, s, files, unknown] { auto& st = s_.Of(d); st.surface = s; st.files = files; st.filesUnknown = unknown; };
    });
}

void Detail::RunSpeed(const Disk& d) {
    const bool write = Drives::Assess(d.kind, d.h).state != State::Bad;   // a failing disk is only read
    s_.Start(d.number, true, Lazy(L"Midiendo la velocidad"), [this, d, write](Ctx& c) {
        c.say(Lazy(L"Es mejor no usar el disco durante la prueba."), 0);
        Speed r = MeasureSpeed(d, write, c.cancel, [&](float f) { c.say(nullptr, f); });
        return [this, d, r] { s_.Of(d).speed = r; };
    });
}

void Detail::RunCheck(const Disk& d, const Volume& v, bool surface) {
    s_.Start(d.number, false, Lazy(surface ? L"Rescatando datos" : L"Reparando el sistema de archivos"), [this, d, v, surface](Ctx& c) {
        c.say(Pat(L"Trabajando en {0}. No desconectes el disco.", Colon(v.letter)), -1);
        Line l = CheckLine(v, Drives::Chkdsk(v, surface, [&](float f) { c.say(nullptr, f); }));
        return [this, d, l] { auto& s = s_.Of(d); s.log = { l }; if (l.tone == Tone::Ok) std::erase_if(s.rep.found, [&](auto& f) { return f.p == Problem::FsCheck || f.p == Problem::FsSpot; }); };
    });
}

void Detail::RunOptimize(const Disk& d, const Volume& v) {
    s_.Start(d.number, true, Lazy(L"Optimizando"), [this, d, v](Ctx& c) { Line l = OptimizeLine(d, v, c); return [this, d, l] { s_.Of(d).log = { l }; }; });
}

void Detail::RunSectors(const Disk& d) {
    auto bad = s_.Of(d).surface ? s_.Of(d).surface->bad : std::vector<Extent>{};
    s_.Start(d.number, true, Lazy(L"Reparando sectores"), [this, d, bad](Ctx& c) {
        c.say(Lazy(L"No desconectes el disco."), 0);
        SectorRepair r = RepairDiskSectors(d, bad, c.cancel, [&](float f) { c.say(nullptr, f); });
        std::vector<Line> log;
        if (r.error) log.push_back({ Tone::Err, Pat(L"No se pudieron reparar: {0}", ErrorText(r.error)) });
        if (r.recovered) log.push_back({ Tone::Ok, Pat(L"{0} recuperados sin perder nada.", FormatBytes(r.recovered)) });
        if (r.rewritten) log.push_back({ Tone::Ok, Pat(L"{0} reparados: vuelven a leerse, pero su contenido anterior se ha perdido.", FormatBytes(r.rewritten)) });
        if (r.failed) log.push_back({ Tone::Err, Pat(L"{0} siguen fallando. Es daño físico: copia tus archivos y sustituye el disco.", FormatBytes(r.failed)) });
        if (r.cancelled) log.push_back({ Tone::Info, Lazy(L"Reparación detenida.") });
        // The zeros may have fallen on Windows' own records: look at the file system before anyone uses it.
        Report rep; bool looked = !r.error && r.rewritten;
        if (looked) { Disk now = d; for (auto& x : Drives::List()) if (Shared::Key(x) == Shared::Key(d)) now = x; rep = Analyze(now, c.cancel, [&](LazyText t) { c.say(t, -1); }); }
        return [this, d, log, r, rep, looked] {
            auto& s = s_.Of(d); s.log = log;
            if (looked && !rep.cancelled) { s.rep = rep; s.analysed = true; }
            if (s.surface && !r.error && !r.cancelled) { s.surface->bad = r.left; s.files.clear(); s.filesUnknown = false; for (auto& x : s.surface->cells) if (x == Bad) x = Good;
                for (auto& x : r.left) s.surface->cells[std::min<size_t>(kCells - 1, (size_t)((double)x.off / d.size * kCells))] = Bad; }
        };
    });
}

void Detail::RunProbe(const Disk& d) {
    s_.Start(d.number, true, Lazy(L"Comprobando la capacidad real"), [this, d](Ctx& c) {
        c.say(Lazy(L"No desconectes el disco."), 0);
        Capacity r = ProbeDisk(d, c.cancel, [&](float f) { c.say(nullptr, f); });
        std::vector<Line> log;
        switch (r.verdict) {
        case Verdict::Genuine: log.push_back({ Tone::Ok, Pat(L"La capacidad es real: {0}. Para comprobar además cada sector, usa «Completo».", FormatBytes(r.claimed)) }); break;
        case Verdict::Fake: log.push_back({ Tone::Err, Pat(L"Almacenamiento falso: anuncia {0}, pero solo guarda {1}. Lo que pase de ahí se pierde.", FormatBytes(r.claimed), FormatBytes(r.real)) }); break;
        case Verdict::Damaged: log.push_back({ Tone::Err, Lazy(L"No parece falso, sino dañado: falla en zonas sueltas. Haz una lectura completa en Sectores.") }); break;
        case Verdict::Cancelled: log.push_back({ Tone::Info, Lazy(L"Comprobación detenida.") }); break;
        default: log.push_back({ Tone::Err, Pat(L"No se pudo comprobar: {0}", ErrorText(r.error)) });
        }
        if (!r.restored) log.push_back({ Tone::Err, Lazy(L"El disco no dejó devolver todo lo que había: revisa tus archivos.") });
        return [this, d, r, log] { auto& s = s_.Of(d); s.log = log; if (r.verdict != Verdict::Cancelled && r.verdict != Verdict::Failed) s.cap = r; };
    });
}

void Detail::RunRenew(const Disk& d, RenewMode m, uint64_t real) {
    s_.Start(d.number, m == RenewMode::Full, Lazy(m == RenewMode::RealSize ? L"Ajustando la capacidad" : L"Dejando el disco como nuevo"), [this, d, m, real](Ctx& c) {
        Renewed r = Renew(d, m, real, c.cancel, [&](LazyText t, float f) { c.say(t, f); });
        std::vector<Line> log;
        if (r.ok) {
            log.push_back({ Tone::Ok, Pat(L"Disco listo: una partición vacía de {0} en {1}", FormatBytes(r.usable), Colon(r.letter)) });
            if (r.cancelled) log.push_back({ Tone::Info, Lazy(L"La comprobación se detuvo antes de terminar: no se sabe si todo el disco funciona.") });
            else if (m == RenewMode::Full && !r.badBytes && !r.fake) log.push_back({ Tone::Ok, Lazy(L"Se ha escrito y leído entero sin un solo error.") });
            if (r.fake && m == RenewMode::Full) log.push_back({ Tone::Err, Pat(L"La capacidad era falsa: anuncia {0}. Se ha ajustado a la real.", FormatBytes(d.size)) });
            if (r.badBytes) log.push_back({ Tone::Err, Pat(L"Hay {0} con daño físico, que Windows no usará. No guardes nada importante en este disco.", FormatBytes(r.badBytes)) });
        } else if (r.cancelled) log.push_back({ Tone::Info, Lazy(L"Operación detenida antes de cambiar nada.") });
        else log.push_back({ Tone::Err, Pat(L"No se pudo terminar: {0}", ErrorText(r.error)) });
        return [this, d, log, r, m] {
            auto& s = s_.Of(d); auto cap = s.cap; s = {}; s.log = log; s.cap = cap;
            if (r.ok && m == RenewMode::Full && !r.cancelled) { Capacity k; k.claimed = d.size; k.real = r.usable; k.verdict = r.fake ? Verdict::Fake : Verdict::Genuine; s.cap = k; }
        };
    });
}

}
