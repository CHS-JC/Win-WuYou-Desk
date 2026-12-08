// Stable popup viewport: arrivals move cards instead of resizing their glass window.
#pragma once

#include "notice.h"

#include <shellapi.h>
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace atrium::notification {

struct PopupLayout {
    RECT rect;
    float viewHeight, contentHeight;
    float contentTop; // notification centre reserves its control capsule above the cards
};

// A column in a corner of the work area, its full height: the newest card at the corner. The
// notification centre's controls are at the corner's end (above the cards at the top, below them
// at the bottom), so scrolling never hides them. `stack` > 0 (DIP): the cards are one stack, the
// newest in front at the corner and the others' edges peeking out behind it, and the viewport is
// only that tall (it never scrolls), so the rest of that side of the screen stays clear.
inline PopupLayout CornerLayout(const RECT& work, float scale, float width, float card, float gap, float edge, size_t count, float controls, bool left,
                                bool bottom, float stack = 0)
{
    const int availableW = std::max(1L, work.right - work.left), availableH = std::max(1L, work.bottom - work.top);
    const int margin = std::clamp(int(std::lround(edge * scale)), 0, (std::min(availableW, availableH) - 1) / 2);
    const int w = std::clamp(int(std::lround(width * scale)), 1, availableW - 2 * margin);
    int h = availableH - 2 * margin;
    if (stack > 0)
        h = std::clamp(int(std::lround((stack + controls) * scale)), 1, h);
    const LONG x = left ? work.left + margin : work.right - margin - w, top = bottom ? work.bottom - margin - h : work.top + margin;
    const float reserved = std::min(controls, float(h) / scale);
    const float view = float(h) / scale - reserved, column = count ? float(count) * card + float(count - 1) * gap : 0.f;
    return {{x, top, x + w, top + h}, view, stack > 0 ? std::min(column, view) : column, bottom ? 0.f : reserved};
}

inline PopupLayout TopRightLayout(const RECT& work, float scale, float width, float card, float gap, float edge, size_t count, float controls = 0,
                                  float stack = 0)
{
    return CornerLayout(work, scale, width, card, gap, edge, count, controls, false, false, stack);
}

// How tall a stack of `count` cards shows: the card in front and the edges of at most two behind it.
inline float StackHeight(size_t count, float card, float peek) { return count ? card + peek * float(std::min<size_t>(2, count - 1)) : 0.f; }

inline float CardTop(size_t index, float card, float gap, float scroll) { return float(index) * (card + gap) - scroll; }

inline bool AcceptsNotificationPopup(QUERY_USER_NOTIFICATION_STATE state, bool quietIsOurs, bool fullScreenInFront, bool notifyFullscreen, bool gameInFront)
{
    switch (state) {
    case QUNS_ACCEPTS_NOTIFICATIONS:
    case QUNS_APP:
    case QUNS_BUSY: return !fullScreenInFront || (notifyFullscreen && !gameInFront);
    case QUNS_QUIET_TIME: return quietIsOurs && (!fullScreenInFront || (notifyFullscreen && !gameInFront));
    case QUNS_RUNNING_D3D_FULL_SCREEN:
    case QUNS_PRESENTATION_MODE:
    case QUNS_NOT_PRESENT:
    default: return false;
    }
}

bool HasExternalId(const Notice& notice, uint32_t externalId);
void AddExternalId(Notice& notice, uint32_t externalId);
// True when `existing` should be removed by `withdrawal` (`unread == false`).
// For `externalId != 0`, removes that id from `existing.externalIds` and returns true only once none remain.
bool WithdrawNotice(Notice& existing, const Notice& withdrawal);

} // namespace atrium::notification
