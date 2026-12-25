// Whether Stage Manager's strip is out over the windows because the pointer asks for it (auto-hidden, or its place
// covered): out as the pointer comes to its edge of the screen, back once the pointer has left it. Decided from where the
// pointer is each time, never from messages that may not come (WM_MOUSELEAVE is lost while the mouse is captured): the
// strip then stayed out for good.
#pragma once

#include "ui/stage_watch.h"

#include <windows.h>

#include <cstdlib>

namespace wuyou {

struct StagePeek {
    bool out = false;
    ULONGLONG edgeSince = 0, leftAt = 0;
    bool spent = false; // a card was picked: the pointer has what it came for, until it leaves or comes to the edge anew
    POINT spentAt{};
};

inline void SpendStagePeek(StagePeek& s, POINT pointer)
{
    s.spent = true;
    s.spentAt = pointer;
    s.edgeSince = 0;
}

struct StagePeekLook {
    StageEdgeResult edge;
    bool inZone = false;  // over the strip's place
    bool held = false;    // a card pressed or carried, pictures on their way there: it stays out
    bool blocked = false; // an app fills the screen
    POINT pointer{};
};

// `slack`: so far the pointer may tremble on a card it has picked, px.
inline bool StepStagePeek(StagePeek& s, const StagePeekLook& look, LONG slack, ULONGLONG now, ULONGLONG leaveMs)
{
    // On its way from the card to the window it has called it is still over the strip: that calls for nothing.
    const bool moved = std::abs(look.pointer.x - s.spentAt.x) > slack || std::abs(look.pointer.y - s.spentAt.y) > slack;
    if (s.spent && moved && (!look.inZone || look.edge.atEdge))
        s.spent = false;
    if (s.spent)
        leaveMs = 0;
    const bool asked = look.edge.atEdge && !s.spent;
    s.edgeSince = asked ? (s.edgeSince ? s.edgeSince : now) : 0;
    if (!s.out && asked && now - s.edgeSince >= look.edge.dwellMs && !look.blocked) {
        s.out = true;
        s.leftAt = 0;
    }
    if (s.out) {
        if (look.held || asked || (look.inZone && !s.spent))
            s.leftAt = 0;
        else if (!s.leftAt)
            s.leftAt = now;
        else if (now - s.leftAt >= leaveMs)
            s.out = false, s.leftAt = 0;
    }
    return s.out;
}

// How often the pointer is looked at while nothing goes on: a hand on the mouse can be at the edge the next moment (a look
// every quarter of a second missed one that only touched it).
inline constexpr ULONGLONG kStageHandMs = 3000;
inline bool StageHandOn(DWORD lastInput, DWORD now) { return now - lastInput < kStageHandMs; }

} // namespace wuyou
