#pragma once
#include "Ui.h"

// What the sections share to turn a warning into something the user can do: the clickable tag, the
// dialog that explains it with its buttons, the confirmation, the list of saved copies, the bar for
// several at once and the notice with the result. `pre` is the prefix of the widget ids ("mo-fx").
// Every one draws over the page; the caller keeps the page behind it out of reach.
namespace Dlg {

constexpr wchar_t kUndo = 0xE7A7;

struct Line {
    std::wstring label, text;      // label: caption above the text, may be empty
    bool warn = false, mono = false;
    int what = -1;                 // >= 0: the line has a button of its own, which returns this
    std::wstring button;
    wchar_t icon = 0;
    bool enabled = true;
};
struct Act { int what; std::wstring label; BtnStyle st = BtnStyle::Secondary; wchar_t icon = 0; const char* id = "no"; bool enabled = true; float w = 0; };
struct Row { std::wstring name, detail, tip; bool can = true; };
struct Tick { bool shown = false, on = false; std::wstring label, note; };   // note: what to know before ticking it, or why it is not offered

// Scrim and card with icon and titles. Everything drawn until the caller restores the opacity `o` fades in with it.
RectF Card(Ui& ui, const RectF& area, Id in, float w, float h, wchar_t icon, D2D1_COLOR_F c, const std::wstring& title, const std::wstring& sub, float& o);

// Starts one of the dialogs below: fades in, with the keyboard on its Cancelar / Cerrar.
void Open(Ui& ui, const char* pre, float& scroll);
// The first line in bold, then the rest. Returns the `what` of the button pressed, or -1.
int Explain(Ui& ui, const RectF& area, const char* pre, wchar_t icon, const std::wstring& title, const std::wstring& sub,
            const std::vector<Line>& lines, std::vector<Act> acts, float& scroll);
// Names everything that will change. 1 = go ahead, 0 = cancelled, -1 = still open.
int Ask(Ui& ui, const RectF& area, const char* pre, const std::wstring& title, const std::wstring& sub, const std::wstring& body,
        const std::vector<Row>& rows, const std::wstring& yes, float& scroll, Tick* tick = nullptr);
// The copies that can be restored. Index of the one to restore, or one of these.
enum { Nothing = -1, Closed = -2, Elevate = -3 };
int Saved(Ui& ui, const RectF& area, const char* pre, const std::vector<Row>& rows, bool idle, float& scroll);

// A tag that opens the explanation of a warning, right-aligned in `slot`. Id + 1 and up are not used.
bool Tag(Ui& ui, Id id, const RectF& slot, const std::wstring& text, D2D1_COLOR_F c, const std::wstring& name, const std::wstring& tip, bool live, RectF* drawn = nullptr);
// Several warnings with the same solution. True when its button is pressed.
bool Bulk(Ui& ui, const char* pre, const RectF& b, const std::wstring& text, const std::wstring& button, bool enabled);

// Result of the last action. A warning carries the next step in its button.
struct Notice {
    LazyText text, button;
    bool warn = false;
    wchar_t icon = 0;
    std::function<void(Ui&)> go;
    int seq = 0;
    void Set(LazyText t, bool w, LazyText b = {}, wchar_t i = 0, std::function<void(Ui&)> f = {});
    void Clear() { text = nullptr; button = nullptr; go = nullptr; }
    explicit operator bool() const { return (bool)text; }
    bool Draw(Ui& ui, const char* pre, const RectF& b, bool live);   // true when there was something to show
};

bool Launch(const std::wstring& what);          // a folder, a Settings page or a tool of Windows
void Reveal(const std::wstring& file);          // selects it in File Explorer
}
