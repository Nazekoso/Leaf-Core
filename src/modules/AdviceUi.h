#pragma once
#include "AdviceEngine.h"
#include "../core/Host.h"
#include "../ui/Dialog.h"

// The dialog behind the tag of a warning, the same in every section: what happened, what to know and
// its buttons. What any section would do alike is done here; the rest comes back to the caller.
struct AdviceBox {
    int item = -1;                 // what it is about, -1 = closed
    float scroll = 0;

    bool Open() const { return item >= 0; }
    bool Escape() { if (item < 0) return false; item = -1; return true; }
    void Show(Ui& ui, const char* pre, int i) { item = i; Dlg::Open(ui, pre, scroll); }

    // happened: first line, then its details. place: folder of Place. log: file of Log. Returns Retry, Rescan or Block, or 0.
    unsigned Draw(Ui& ui, const RectF& area, const char* pre, int page, const std::wstring& title, const std::wstring& happened, Advice::State s,
                  bool idle, unsigned hide = 0, const std::wstring& place = {}, const std::wstring& log = {}) {
        using namespace Advice;
        const Info in = Of(s);
        unsigned can = in.acts & ~hide;
        if (Host::IsAdmin()) can &= ~Elevate;
        if (place.empty()) can &= ~Place;
        if (log.empty()) can &= ~Log;
        std::vector<Dlg::Line> lines;
        for (size_t a = 0; a <= happened.size();) {   // one paragraph per line of text
            size_t b = std::min(happened.find(L'\n', a), happened.size());
            if (b > a) lines.push_back({ L"", happened.substr(a, b - a) });
            a = b + 1;
        }
        lines.push_back({ T(L"Qué puedes hacer"), T(in.help) });
        const bool bin = place == L"shell:RecycleBinFolder";
        if (can & Place) lines.push_back({ T(bin ? L"Lugar" : L"Carpeta"), bin ? std::wstring(T(L"Papelera de reciclaje")) : place, false, !bin, Place, T(bin ? L"Abrir papelera" : L"Abrir carpeta"), Glyph::OpenFolder });
        if (can & Log) lines.push_back({ T(L"Registro de Windows"), log, false, true, Log, T(L"Ver el registro"), Glyph::OpenFolder });
        std::vector<Dlg::Act> acts;
        if (can & Link) acts.push_back({ Link, T(in.linkText), BtnStyle::Secondary, Glyph::Windows, "link" });
        if (can & Block) acts.push_back({ Block, T(L"Bloquear"), BtnStyle::Secondary, Glyph::Lock, "block", idle });
        acts.push_back({ 0, T(L"Cerrar") });
        if (can & Elevate) acts.push_back({ Elevate, T(L"Reiniciar como administrador"), can & (Retry | Rescan) ? BtnStyle::Secondary : BtnStyle::Primary, Glyph::Shield, "elev", idle });
        if (can & Rescan) acts.push_back({ Rescan, T(L"Buscar de nuevo"), BtnStyle::Primary, Glyph::Refresh, "scan", idle });
        if (can & Retry) acts.push_back({ Retry, T(L"Reintentar"), BtnStyle::Primary, Glyph::Refresh, "retry", idle });
        const int hit = Dlg::Explain(ui, area, pre, Glyph::Warning, title, T(L"Qué ha pasado y cómo solucionarlo"), lines, acts, scroll);
        switch (hit) {
        case -1: return 0;
        case Place: Dlg::Launch(place); return 0;
        case Log: Dlg::Reveal(log); return 0;
        case Link: Dlg::Launch(in.link); return 0;
        case Elevate: item = -1; Host::RestartAsAdmin(page); return 0;
        }
        item = -1;
        return (unsigned)hit;
    }
};
