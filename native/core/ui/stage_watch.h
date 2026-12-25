// Pure helper logic for Stage Manager edge-reveal geometry and desktop-click vs. drag stowing.
#pragma once

#include <windows.h>

#include <span>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace wuyou {

struct StageEdgeResult {
    bool atEdge = false;
    ULONGLONG dwellMs = 40;
};

inline StageEdgeResult EvaluateStageEdge(RECT monitorRect, RECT workRect, POINT cursor, bool onRight, bool adjacentAtPointerY, float scale, bool dragging,
                                         bool hasDragWindow, ULONGLONG outerDwellMs = 40, ULONGLONG seamDwellMs = 100, float seamDip = 14.0f, float nearDip = 0,
                                         ULONGLONG nearDwellMs = 220)
{
    if ((dragging && !hasDragWindow) || !PtInRect(&monitorRect, cursor) || cursor.y >= workRect.bottom)
        return {false, outerDwellMs};
    if (adjacentAtPointerY) {
        const int bandPx = std::max(2, static_cast<int>(std::lround(seamDip * scale)));
        const bool hit = onRight ? (cursor.x >= monitorRect.right - bandPx) : (cursor.x < monitorRect.left + bandPx);
        return {hit, seamDwellMs};
    }
    const bool hit = onRight ? (cursor.x >= monitorRect.right - 2) : (cursor.x <= monitorRect.left + 1);
    if (hit || nearDip <= 0)
        return {hit, outerDwellMs};
    // Resting close to the edge counts too; a window dragged there is on its way to the strip.
    const int nearPx = int(std::lround((hasDragWindow ? 4 * nearDip : nearDip) * scale));
    const bool close = onRight ? cursor.x >= monitorRect.right - nearPx : cursor.x < monitorRect.left + nearPx;
    return {close, hasDragWindow ? outerDwellMs : nearDwellMs};
}

struct StageDesktopStowState {
    ULONGLONG desktopSince = 0;
    bool onDesktop = false;
    bool buttonDown = false;
    bool dragMoved = false;
    bool suppressUntilNewClick = false;
    bool clicked = false; // a click on the desktop since it came in front
    POINT pressPos{};
};

// A set was picked: the press that did it is none on the desktop, though the desktop is still in front, and the
// desktop in front until the set has come (Windows puts it there as the last window goes down) was not asked for.
inline void HoldStageDesktopStow(StageDesktopStowState& state)
{
    state.desktopSince = 0;
    state.onDesktop = state.clicked = false;
    state.suppressUntilNewClick = true;
}

// The desktop at `p` is one to click for an empty stage. Not the strip's side of the screen (`band`, empty: there is none), where
// it shows between the cards and beside them, nor the gaps between windows and around them (`slack` px): one who touches those
// meant the card or the window beside, and all windows were gone.
inline bool StageOpenDesktop(POINT p, const RECT& band, std::span<const RECT> windows, LONG slack)
{
    if (PtInRect(&band, p))
        return false;
    for (RECT r : windows) {
        InflateRect(&r, slack, slack);
        if (PtInRect(&r, p))
            return false;
    }
    return true;
}

// buttonDownNow: a button held that was pressed on the desktop. pointerThere: the pointer is on it; elsewhere, the desktop came
// in front by itself (the window before it gone, the next one not let there), and no one asked for it. settling: windows are on their way onto the stage; only
// a click on the desktop itself counts then (without this, a set brought back lost all but its front window: the
// desktop, in front for a moment, cleared the stage before they had landed).
inline bool StepStageDesktopStow(StageDesktopStowState& state, bool atDesktop, bool buttonDownNow, POINT cursorPos, int dragThresholdX, int dragThresholdY,
                                 ULONGLONG now, ULONGLONG desktopMs, bool settling = false, bool pointerThere = true)
{
    if (buttonDownNow && !state.buttonDown) {
        state.pressPos = cursorPos;
        state.dragMoved = false;
    } else if (buttonDownNow) {
        if (std::abs(cursorPos.x - state.pressPos.x) > dragThresholdX || std::abs(cursorPos.y - state.pressPos.y) > dragThresholdY)
            state.dragMoved = true;
    }
    const bool released = state.buttonDown && !buttonDownNow;
    state.buttonDown = buttonDownNow;

    if (!atDesktop) {
        state.desktopSince = 0;
        state.onDesktop = state.clicked = false;
        if (!settling)
            state.suppressUntilNewClick = false;
        return false;
    }
    if (buttonDownNow) {
        state.desktopSince = 0;
        if (state.dragMoved)
            state.suppressUntilNewClick = true;
        return false;
    }
    if (released) {
        if (state.dragMoved) {
            state.suppressUntilNewClick = true;
            state.desktopSince = 0;
            return false;
        }
        state.suppressUntilNewClick = false;
        state.clicked = true;
        state.onDesktop = false;
        state.desktopSince = now;
    }
    if (!state.clicked && (settling || (state.desktopSince == 0 && !pointerThere)))
        state.suppressUntilNewClick = true;
    if (state.suppressUntilNewClick) {
        state.desktopSince = 0;
        return false;
    }
    if (state.desktopSince == 0)
        state.desktopSince = now;
    const bool desktop = now - state.desktopSince >= desktopMs;
    const bool trigger = desktop && !state.onDesktop;
    state.onDesktop = desktop;
    return trigger;
}

} // namespace wuyou
