#pragma once
#include "../ui/Ui.h"

// Leaf Core's own updates on screen: the notice in the corner of the window (any section) and the
// Actualizaciones section of Ajustes. Both show the same state. UI thread only.
namespace SelfUpdateUi {
    void Start(const std::wstring& updatedFrom, int failed);   // failed: --update-failed code, 0 = none
    void CheckNow(bool manual);                 // manual: also reports "up to date" and errors, and ignores "later"
    RectF CardRect(Ui& ui, const RectF& content);   // empty when there is no notice; the page under it gets no pointer
    void DrawCard(Ui& ui, const RectF& content);
    void DrawSettings(Ui& ui, const RectF& a);
}
