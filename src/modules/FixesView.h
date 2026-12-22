#pragma once
#include "FixesEngine.h"
#include "../core/Host.h"
#include "../ui/Ui.h"
#include <map>

// The "Arreglos" half of Reparar: a searchable list of FixesEngine's repairs. What Windows reports
// as broken comes first. Every repair asks before it starts and only one runs at a time.
class FixesView {
public:
    void OnShow() { Refresh(); }
    bool Busy() const { return running_ >= 0; }
    bool OnEscape();
    bool Modal() const { return ask_ >= 0; }
    // `area` is below the page header; `page` is the whole page, which the confirmation covers.
    void Draw(Ui& ui, const RectF& area, bool live);
    void DrawAsk(Ui& ui, const RectF& page);
private:
    struct Item { Fixes::Diagnosis d; bool undo = false; bool done = false; Fixes::Outcome last; bool undone = false; };
    std::vector<Item> items_;
    bool loaded_ = false, loading_ = false, point_ = true, protection_ = false;
    int running_ = -1, ask_ = -1;
    bool askUndo_ = false;
    LazyText now_;
    std::wstring find_;
    float scroll_ = 0;
    Id lastFocus_ = 0;

    void Refresh();
    void Run(int fix, bool undo, bool point);
    void DrawRow(Ui& ui, int fix, const RectF& r, bool live);
    bool Matches(int fix) const;
};
