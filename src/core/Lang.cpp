#include "Lang.h"
#include "Settings.h"
#include <algorithm>
#include <unordered_map>

namespace {
struct Row { const wchar_t* es; const wchar_t* en; const wchar_t* fr; const wchar_t* de; };
#include "LangTable.inc"   // const Row kRows[]

std::atomic<int> g_lang{ Lang::En };
std::atomic<int> g_choice{ -1 };

const std::unordered_map<std::wstring_view, const Row*>& Index() {
    static const auto map = [] {
        std::unordered_map<std::wstring_view, const Row*> m;
        for (const Row& r : kRows) m.emplace(r.es, &r);
        return m;
    }();
    return map;
}
}

namespace Lang {

Id FromWindows() {
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
    case LANG_SPANISH: return Es;
    case LANG_FRENCH: return Fr;
    case LANG_GERMAN: return De;
    default: return En;   // English and every language we do not have
    }
}

const wchar_t* Code(Id id) { static const wchar_t* c[] = { L"es", L"en", L"fr", L"de" }; return c[std::clamp((int)id, 0, Count - 1)]; }
const wchar_t* NativeName(Id id) { static const wchar_t* n[] = { L"Español", L"English", L"Français", L"Deutsch" }; return n[std::clamp((int)id, 0, Count - 1)]; }

void Load() {
    std::wstring v = Settings::Get(L"lang");
    int choice = -1;
    for (int i = 0; i < Count; ++i) if (v == Code((Id)i)) choice = i;
    g_choice = choice;
    g_lang = choice < 0 ? FromWindows() : choice;
}

Id Current() { return (Id)g_lang.load(); }
int Choice() { return g_choice.load(); }

void SetChoice(int choice) {
    choice = choice < 0 || choice >= Count ? -1 : choice;
    g_choice = choice;
    g_lang = choice < 0 ? FromWindows() : choice;
    Settings::Set(L"lang", choice < 0 ? L"" : Code((Id)choice));
}

void SetForTest(Id id) { g_lang = id; }

const wchar_t* Tr(const wchar_t* es) {
    int l = g_lang.load();
    if (l == Es || !es) return es;
    auto it = Index().find(es);
    if (it == Index().end()) return es;
    const Row& r = *it->second;
    const wchar_t* t = l == En ? r.en : l == Fr ? r.fr : r.de;
    return t && *t ? t : es;
}

std::wstring Fmt(const wchar_t* pattern, std::initializer_list<std::wstring> args) {
    std::wstring out;
    for (const wchar_t* p = pattern; *p; ++p) {
        if (p[0] == L'{' && p[1] >= L'0' && p[1] <= L'9' && p[2] == L'}') {
            size_t i = (size_t)(p[1] - L'0');
            if (i < args.size()) out += *(args.begin() + i);
            p += 2;
        } else out += *p;
    }
    return out;
}

int MissingRows(Id id) {
    int n = 0;
    for (const Row& r : kRows) {
        const wchar_t* t = id == En ? r.en : id == Fr ? r.fr : id == De ? r.de : r.es;
        auto marks = [](const wchar_t* x) { std::wstring m; for (; *x; ++x) if (*x == L'{') m += x[1]; std::sort(m.begin(), m.end()); return m; };
        if (!t || !*t || marks(t) != marks(r.es)) ++n;
    }
    return n;
}

bool Has(const wchar_t* es) { return Index().count(es) != 0; }

}
