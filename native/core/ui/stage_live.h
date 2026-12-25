// A window on its way to another size with what it shows there, not a picture of how it was (ui/stage_follow.cpp): the sums.
//
// The window itself is out of sight meanwhile and gets its new size at once, not step by step: an app lays itself out anew for
// each size, and needs another moment for each; asked for many, it is always behind, and its parts one behind the other.
// Asked for the last one only, it has the first part of the way to be done with it, and what it shows there is uncovered as
// the outline opens up. If the outline is there sooner than its app, it waits a little (StageElastic).
#pragma once

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

namespace wuyou {

// How much of a captured window its app has drawn. A window has its new size a moment before its app has drawn in it: the
// first frame of a size counts only as far as the last one went, until another one comes or it stays so.
struct StageDrawn {
    static constexpr double kStoodMs = 50;
    SIZE size{}, drawn{};
    double since = -1;
    int frames = 0;      // of that size
    bool stands = false; // it has drawn itself in it

    void Was(SIZE is, double now) // as it was before anything changed
    {
        size = drawn = is;
        since = now;
        frames = 0;
        stands = false;
    }
    void Frame(SIZE is, double now)
    {
        if (since < 0) {
            Was(is, now);
            stands = true;
        } else if (is.cx != size.cx || is.cy != size.cy) {
            drawn = SIZE{std::min(size.cx, is.cx), std::min(size.cy, is.cy)};
            size = is;
            since = now;
            frames = 0;
            stands = false;
        }
        if (frames++ == 0) {
            since = now;
        } else {
            drawn = size;
            stands = true;
        }
    }
    void Look(double now)
    {
        if (frames > 0 && now - since >= kStoodMs) {
            drawn = size;
            stands = true;
        }
    }
    void Forget() { *this = {}; } // what comes next is drawn already
};

// The time of a way that would open up further than there is something to see runs slower for a moment, softly; not for long:
// then it goes on, and what is missing is the plain colour of the window.
struct StageElastic {
    static constexpr double kSlowest = 0.3, kMostMs = 220, kSoftMs = 36;
    double speed = 1, lost = 0;

    double Step(double step, bool reaches)
    {
        const double to = reaches || lost >= kMostMs ? 1 : kSlowest;
        speed += (to - speed) * std::min(1.0, step / kSoftMs);
        const double gone = step * speed;
        lost += step - gone;
        return gone;
    }
};

// Where a window waits meanwhile: a corner of it, a few px, still on its own screen, the rest beside all screens. Wholly
// outside, an app that looks whether it can be seen stops drawing; on another screen it would be seen, and change its scale.
struct StageAsidePlace {
    bool right = true, bottom = true; // the corner of the screen
    POINT at{};                       // that the window's opposite corner is at
};
inline constexpr LONG kStageAsidePx = 2;

inline RECT StageAsideRect(const StageAsidePlace& p, SIZE size)
{
    const LONG left = p.right ? p.at.x : p.at.x - size.cx, top = p.bottom ? p.at.y : p.at.y - size.cy;
    return RECT{left, top, left + size.cx, top + size.cy};
}

inline constexpr size_t kStageCorners = 4;
inline StageAsidePlace StageCorner(const RECT& screen, size_t i)
{
    const bool right = i % 2 == 0, bottom = i < 2;
    return {right,
            bottom,
            {right ? screen.right - kStageAsidePx : screen.left + kStageAsidePx, bottom ? screen.bottom - kStageAsidePx : screen.top + kStageAsidePx}};
}

// most: the largest it will be on its way. Nothing: another screen lies everywhere beside this one. taken: corners another
// window lies over, or waits in: an app that sees itself covered stops drawing, too. Only if there is no other.
inline std::optional<StageAsidePlace> StageAside(const RECT& screen, std::span<const RECT> others, SIZE most, const std::array<bool, kStageCorners>& taken = {})
{
    std::optional<StageAsidePlace> second;
    for (size_t i = 0; i < kStageCorners; ++i) {
        const StageAsidePlace p = StageCorner(screen, i);
        const RECT r = StageAsideRect(p, most);
        if (std::ranges::any_of(others, [&](const RECT& o) { return r.left < o.right && o.left < r.right && r.top < o.bottom && o.top < r.bottom; }))
            continue;
        if (!taken[i])
            return p;
        if (!second)
            second = p;
    }
    return second;
}

// Left there: nothing of it is on any screen but such a corner. An app that keeps the place it has and goes back to it later
// (full screen and out of it again) can have asked while it was beside the screens.
inline bool StageStray(const RECT& frame, std::span<const RECT> screens)
{
    constexpr LONG most = 2 * kStageAsidePx, small_ = 40;
    if (frame.right - frame.left < small_ || frame.bottom - frame.top < small_)
        return false;
    bool corner = false;
    for (const RECT& s : screens) {
        const LONG w = std::min(frame.right, s.right) - std::max(frame.left, s.left), h = std::min(frame.bottom, s.bottom) - std::max(frame.top, s.top);
        if (w <= 0 || h <= 0)
            continue;
        if (w > most || h > most)
            return false;
        corner = true;
    }
    return corner;
}

// A click among the buttons an app draws itself, that near to one that changed nothing: the same button.
inline bool StageMissed(POINT miss, POINT at, UINT dpi)
{
    const LONG reach = LONG(14 * dpi / 96);
    return std::abs(miss.x - at.x) <= reach && std::abs(miss.y - at.y) <= reach;
}

} // namespace wuyou
