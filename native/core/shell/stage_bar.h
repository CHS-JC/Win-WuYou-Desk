// The taskbar while Stage Manager is on: as macOS's Dock, it stays where it is and maximized windows end before it. The
// user may put it aside for one window; then it waits at the screen's edge for the pointer. Without Stage Manager,
// and when chosen to be always hidden, it goes by its own settings alone.
#pragma once

#include "settings.h"

namespace wuyou {

inline Settings WithStageBar(Settings s, bool aside)
{
    s.stageBar = StageBar::Free;
    if (!s.bar || !s.stageManager || s.autoHide == L"always")
        return s;
    s.stageBar = aside ? StageBar::Aside : StageBar::Stays;
    s.autoHide = aside ? L"always" : L"never";
    s.barReserve = true;
    s.barDodge = false; // windows end before it: one that is dragged over it for a moment does not send it away
    return s;
}

} // namespace wuyou
