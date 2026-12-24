// A window on its way to another size with what it shows right now, not a picture of it (ui/stage_follow.cpp): the sums.
//
// The window itself is out of sight meanwhile and gets its size step by step; what it draws there is drawn where it is seen
// to be, as large as its outline is in that frame. An app needs a moment for each size, and the picture of it one more: so
// the window is asked for the size the outline has a little later (StageLead), and the outline waits a little where the app
// has not come that far yet (StageElastic). Then no part of it is ever empty.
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

    void Frame(SIZE is, double now)
    {
        if (since < 0) {
            size = drawn = is; // as it was before anything changed
        } else if (is.cx == size.cx && is.cy == size.cy) {
            drawn = size;
            return;
        } else {
            drawn = SIZE{std::min(size.cx, is.cx), std::min(size.cy, is.cy)};
            size = is;
        }
        since = now;
    }
    void Look(double now)
    {
        if (since >= 0 && now - since >= kStoodMs)
            drawn = size;
    }
    void Forget() { *this = {}; } // what comes next is drawn already
};

// How far ahead of its outline a window that grows is asked for its size: as long as it takes from asking until that much of
// it is drawn, and a step more.
struct StageLead {
    static constexpr double kFirstMs = 48, kLeastMs = 24, kMostMs = 110, kStepMs = 14;
    struct Asked {
        SIZE size{};
        double at = -1;
    };
    std::array<Asked, 24> asked{};
    size_t next = 0;
    double latency = kFirstMs;

    void Ask(SIZE size, double now)
    {
        const Asked& last = asked[(next + asked.size() - 1) % asked.size()];
        if (last.at >= 0 && last.size.cx == size.cx && last.size.cy == size.cy)
            return;
        asked[next] = {size, now};
        next = (next + 1) % asked.size();
    }
    void Drawn(SIZE drawn, double now)
    {
        double first = -1; // when that much was asked for
        for (const Asked& a : asked)
            if (a.at >= 0 && a.size.cx <= drawn.cx + 1 && a.size.cy <= drawn.cy + 1 && a.at > first)
                first = a.at;
        if (first >= 0)
            latency = latency * 0.6 + std::clamp(now - first, 0.0, kMostMs) * 0.4;
    }
    double Ms() const { return std::clamp(latency + kStepMs, kLeastMs, kMostMs); }
};

// The time of a way whose window cannot keep up runs slower for a moment, softly; not for long: then it goes on, and what is
// missing is the plain colour of the window.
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

// The size a window is asked for: as its outline will be `ahead` where it grows, as it is now where it shrinks (what is too
// much is cut off; what is missing would be seen).
inline SIZE StageAskSize(const RECT& now, const RECT& ahead)
{
    return {std::max(now.right - now.left, ahead.right - ahead.left), std::max(now.bottom - now.top, ahead.bottom - ahead.top)};
}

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

// most: the largest it will be on its way. Nothing: another screen lies everywhere beside this one.
inline std::optional<StageAsidePlace> StageAside(const RECT& screen, std::span<const RECT> others, SIZE most)
{
    for (const auto [right, bottom] : std::array<std::array<bool, 2>, 4>{{{true, true}, {false, true}, {true, false}, {false, false}}}) {
        const StageAsidePlace p{
            right,
            bottom,
            {right ? screen.right - kStageAsidePx : screen.left + kStageAsidePx, bottom ? screen.bottom - kStageAsidePx : screen.top + kStageAsidePx}};
        const RECT r = StageAsideRect(p, most);
        const bool free =
            std::ranges::none_of(others, [&](const RECT& o) { return r.left < o.right && o.left < r.right && r.top < o.bottom && o.top < r.bottom; });
        if (free)
            return p;
    }
    return std::nullopt;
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
