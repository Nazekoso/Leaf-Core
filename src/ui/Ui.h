#pragma once
#include "../core/Gfx.h"
#include "../core/Theme.h"
#include "../core/Lang.h"
#include <unordered_map>

using Id = uint64_t;
inline Id MakeId(const char* s, uint64_t salt = 0) {
    uint64_t h = 1469598103934665603ull ^ (salt * 0x9E3779B97F4A7C15ull);
    for (; *s; ++s) { h ^= (uint8_t)*s; h *= 1099511628211ull; }
    return h;
}
inline Id MakeId(const std::wstring& s, uint64_t salt = 0) {
    uint64_t h = 1469598103934665603ull ^ (salt * 0x9E3779B97F4A7C15ull);
    for (wchar_t c : s) { h ^= (uint16_t)c; h *= 1099511628211ull; }
    return h;
}

// Segoe Fluent Icons / MDL2 glyphs (present in both fonts).
namespace Glyph {
    constexpr wchar_t Delete = 0xE74D, Repair = 0xE90F, Update = 0xE895, Lock = 0xE72E, Unlock = 0xE785,
        Check = 0xE73E, Error = 0xEA39, Warning = 0xE7BA, Sun = 0xE706, Moon = 0xE708, Refresh = 0xE72C,
        Folder = 0xE8B7, Recycle = 0xE74D, Broom = 0xEA99, Shield = 0xEA18, Minimize = 0xE921, Maximize = 0xE922,
        Restore = 0xE923, Close = 0xE8BB, Package = 0xE7B8, Scan = 0xE7C3, Health = 0xE95E, Download = 0xE896,
        Windows = 0xE74C, Gear = 0xE713, Info = 0xE946, Admin = 0xE7EF, Cancel = 0xE711, Sparkle = 0xEA99,
        Search = 0xE721, Apps = 0xE71D, Store = 0xE719, OpenFolder = 0xE838, SortUp = 0xE74A, SortDown = 0xE74B,
        Monitor = 0xE9D9, Power = 0xE7E8, Drive = 0xEDA2, Back = 0xE72B, Forward = 0xE76C, Speed = 0xEC4A, Edit = 0xE70F, Letter = 0xE8AC, Usb = 0xE88E;
}

// Key of one of a widget's own animations. Hashed, so that it never lands on another widget's id or
// on the id + n of a page (a disabled button and the switch next to it once shared a value that way).
enum class Part { Hover, Press, Enabled, Value, Down, Tip, SegX, SegW };
constexpr Id PartId(Id id, Part p) {
    uint64_t h = id ^ (((uint64_t)p + 1) * 0x9E3779B97F4A7C15ull);
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull; h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
    return h ^ (h >> 31);
}

bool SystemAnimations();   // Windows' "animation effects" setting

enum class BtnStyle { Primary, Secondary, Subtle, Danger };

// Accessibility description of one widget, rebuilt every frame and exposed to
// UI Automation (Narrator) by Access.cpp.
enum class AccRole { Button, CheckBox, Text, Tab, Radio, Edit };   // Radio: one choice of a group, `selected` marks it; Edit: `value` holds its text
struct AccNode {
    Id id = 0;
    AccRole role = AccRole::Text;
    std::wstring name, help, value;
    RectF rect;
    bool enabled = true, focusable = false, toggled = false, selected = false, offscreen = false;
};

// Small immediate-mode UI layer: widgets are drawn and hit-tested in one pass;
// per-widget animation state lives in a map keyed by Id.
class Ui {
public:
    explicit Ui(Gfx& g) : g(g) {}
    Gfx& g;
    Palette pal{};
    float dark = 1.f;               // 0 light .. 1 dark (animated)
    float dt = 0.016f;
    double time = 0;

    // Input (DIPs), filled by the window.
    float mx = -1, my = -1;
    bool mouseDown = false, pressed = false, released = false;
    float wheel = 0;
    bool keyTab = false, keyShiftTab = false, keyActivate = false;
    std::wstring chars;             // typed text this frame (WM_CHAR), for the focused text box
    bool keyBack = false;
    bool wantHand = false;

    void BeginFrame();
    void EndFrame();                // draws tooltip overlay; consumes one-frame input
    bool Animating() const { return animating_; }
    void KeepAnimating() { animating_ = true; }

    // Smoothly approaches target; speed ~ 1/seconds. Snaps on first use.
    float Anim(Id id, float target, float speed = 14.f);
    void AnimSet(Id id, float v) { anims_[id] = v; }
    float AnimAt(Id id) const { auto it = anims_.find(id); return it == anims_.end() ? -1.f : it->second; }   // for the selftest

    bool Hover(const RectF& r) const { return r.contains(mx, my) && hitClip_.contains(mx, my); }
    // Restricts hit-testing (e.g. to a scrolling list's viewport).
    void SetHitClip(const RectF& r) { hitClip_ = r; }
    void ClearHitClip() { hitClip_ = { -1e6f, -1e6f, 2e6f, 2e6f }; }

    // Widgets. Return true when activated this frame.
    bool Button(Id id, const RectF& r, const std::wstring& label, BtnStyle st = BtnStyle::Secondary, bool enabled = true, wchar_t icon = 0);
    bool IconButton(Id id, const RectF& r, wchar_t icon, D2D1_COLOR_F color, bool enabled = true, const std::wstring& tip = L"");
    bool Checkbox(Id id, const RectF& box, bool& value, bool enabled = true, const RectF* extraHit = nullptr,
                  const std::wstring& name = L"", float hitRad = 0);   // hitRad: corner radius of extraHit when it is a card, which lights up instead of the box
    void InfoBadge(Id id, float cx, float cy, const std::wstring& tooltip, bool mono = true, const std::wstring& name = L"", const wchar_t* head = nullptr);   // head: caption of a mono tooltip, translated
    // Bubble shown this frame above everything (drawn in EndFrame, opaque, fades in and out).
    void ShowTip(Id id, const RectF& anchor, const std::wstring& text, bool mono = false) { tips_.push_back({ PartId(id, Part::Tip), anchor, text, mono }); }
    // Opaque bubble that opens sideways from `anchor` (right if it fits, else left), never below,
    // kept inside the window. Draw it after the content it belongs to, outside any clip.
    void SideTip(Id id, const RectF& anchor, const std::wstring& text, bool show);
    // On/off switch: thumb on the left = off, on the right = on. Returns true when clicked; the
    // caller decides whether the state really changes (`on` is always the real state).
    bool Switch(Id id, const RectF& r, bool on, bool enabled, const std::wstring& name);
    void Indeterminate(const RectF& r, D2D1_COLOR_F c);              // luminous sweep, no fake percentages
    void ProgressBar(const RectF& r, float frac, D2D1_COLOR_F c);    // real progress only
    void Spinner(float cx, float cy, float rad, D2D1_COLOR_F c, float w = 2.5f);
    void Card(const RectF& r, float rad = 12.f, float hover = 0.f);
    void Pill(const RectF& r, const std::wstring& text, D2D1_COLOR_F c);
    // One-line text box (search fields): typing appends, Backspace removes the last character,
    // the clear button empties it. Returns true when the text changed this frame.
    bool TextBox(Id id, const RectF& r, std::wstring& text, const std::wstring& placeholder, const std::wstring& name, bool enabled = true, wchar_t icon = Glyph::Search);
    // Segmented control (one choice of several, sliding highlight). Returns the index chosen
    // this frame, or -1. Width in *outW.
    struct SegItem { std::wstring label; wchar_t glyph; };
    int Segmented(Id id, float x, float y, float h, const std::vector<SegItem>& items, int sel, bool enabled, float* outW = nullptr);
    float SegmentedWidth(const std::vector<SegItem>& items);

    // Keyboard focus: widgets register in draw order; Tab cycles.
    bool Focusable(Id id, const RectF& r);   // true if this widget shows keyboard focus
    // Keyboard (Enter/Space) or UI Automation (Invoke/Toggle) activation.
    bool FocusActivated(Id id) { return (focus_ == id && keyActivate) || invoke_ == id; }
    void FocusRing(const RectF& r, float rad);
    // The highlight of everything that can be clicked. Lit() is its 0..1 amount: about 150 ms in and
    // out, at once when Windows' animations are off. Glow() draws it: a faint accent edge that fades
    // outwards (kGlow DIPs at most, less on small controls) and a light tint while pressed. Call it
    // after the background and before the content. dense: rows without gaps, a soft fill instead.
    static constexpr float kGlow = 8.f;
    float Lit(Id id, bool on) { return Anim(id, on ? 1.f : 0.f, motion_ ? 20.f : 1e6f); }
    void Glow(Id id, const RectF& r, float rad, float lit, const D2D1_COLOR_F* color = nullptr, bool dense = false);
    // Scrolling area. BeginList clips drawing and hit-testing to `list` (plus `bleed` for the glow of
    // the first and last rows; 0 when something sits right above) and fades the content out at an edge
    // that hides more of it, the more the further it is scrolled from that end. EndList also draws the
    // scroll thumb. Reveal() is the scroll offset that shows [top, top + h] of the content clear of the fade.
    static constexpr float kFade = 20.f;
    void BeginList(const RectF& list, float scroll, float maxScroll, float bleed = kGlow);
    void EndList();
    static float Reveal(float scroll, float top, float h, float viewH, float maxScroll);
    Id Focused() const { return focus_; }
    // Rect of the focused widget this frame, if it registered one.
    const RectF* FocusRect() const { return focusRectValid_ ? &focusRect_ : nullptr; }
    void SetFocus(Id id, bool visible) { focus_ = id; if (visible) focusVisible_ = true; }
    void RequestInvoke(Id id) { invoke_ = id; }
    void RequestSetValue(Id id, const std::wstring& v) { setValId_ = id; setVal_ = v; }   // UI Automation ValuePattern

    // Accessibility tree of the current frame.
    std::vector<AccNode> acc;
    AccNode& AccAdd(Id id, AccRole role, const std::wstring& name, const RectF& r, bool enabled = true);
    void AccHelp(const std::wstring& help) { if (!acc.empty()) acc.back().help = help; }   // last added node
    void AccText(Id id, const RectF& r, const std::wstring& text) { AccAdd(id, AccRole::Text, text, r); }

private:
    RectF focusRect_{};
    bool focusRectValid_ = false;
    Id invoke_ = 0;
    Id setValId_ = 0;
    std::wstring setVal_;

    std::unordered_map<Id, float> anims_;

    bool animating_ = false, motion_ = true;
    RectF list_{};                      // the list being drawn, between BeginList and EndList
    float listScroll_ = 0, listMax_ = 0;
    float pressX_ = -1, pressY_ = -1;   // where the button went down
    RectF hitClip_{ -1e6f, -1e6f, 2e6f, 2e6f };
    Id active_ = 0;
    Id focus_ = 0;
    std::vector<Id> focusOrder_, lastFocusOrder_;
    bool focusVisible_ = false;

    struct Tip { Id id; RectF anchor; std::wstring text; bool mono; bool show = true; const wchar_t* head = nullptr; };
    void Tooltip(Id id, const RectF& anchor, const std::wstring& text, bool mono, bool show, const wchar_t* head);
    std::vector<Tip> tips_;
    std::unordered_map<Id, Tip> tipState_;
};
