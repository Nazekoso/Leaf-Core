#pragma once
#include "Common.h"
#include <initializer_list>

// Interface language. Every text is written in Spanish in the code and looked up in a table
// compiled into the exe (LangTable.cpp): no files, no Internet. A text missing from the table is
// shown in Spanish. The choice is saved in settings.ini as "lang" ("" = follow Windows).
namespace Lang {
    enum Id { Es = 0, En, Fr, De, Count };

    void Load();                           // reads settings.ini; call once at startup
    Id Current();                          // safe from any thread
    int Choice();                          // -1 = follow Windows, otherwise an Id
    void SetChoice(int choice);            // applies at once and saves
    Id FromWindows();                      // Windows display language, English if not one of ours
    const wchar_t* NativeName(Id id);      // "Español", "English", "Français", "Deutsch"
    const wchar_t* Code(Id id);            // "es", "en", "fr", "de"

    const wchar_t* Tr(const wchar_t* es);  // translation in the current language
    // Pattern with {0}, {1}... placeholders, e.g. Fmt(T(L"Paso {0}: {1}"), { n, title }).
    std::wstring Fmt(const wchar_t* pattern, std::initializer_list<std::wstring> args);

    // For the selftest: number of table rows missing a translation in `id`, and whether `es` is in the table.
    int MissingRows(Id id);
    bool Has(const wchar_t* es);
    void SetForTest(Id id);
}

inline const wchar_t* T(const wchar_t* es) { return Lang::Tr(es); }
inline std::wstring T(const std::wstring& es) { return Lang::Tr(es.c_str()); }

// Text built when it is shown, so results already on screen follow a language change.
using LazyText = std::function<std::wstring()>;
inline LazyText Lazy(const wchar_t* es) { return [es] { return std::wstring(T(es)); }; }
inline std::wstring Show(const LazyText& t) { return t ? t() : std::wstring(); }
